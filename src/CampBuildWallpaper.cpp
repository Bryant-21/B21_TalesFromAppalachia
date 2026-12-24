#include "pch.h"
#include "CampBuildWallpaper.h"
#include "CampBuildCatalog.h"
#include "CatalogReaderSupport.h"
#include "FormLookup.h"
#include "UiText.h"

#include <RE/B/BGSMaterialSwap.h>
#include <RE/E/ExtraMaterialSwap.h>

#include <fstream>
#include <mutex>
#include <unordered_set>

// FO4 has no MDSP and its walls take no OMODs, so a wall carries FO76's two swaps as extras: ExtraModelSwap, which
// every 3D load reads through GetTESModel (Load3D, QueuedReference::QueueModels, InitHavok), and ExtraMaterialSwap,
// which Load3D applies after it. Neither survives a save, so the co-save keeps each wall's wallpaper and they go
// back on as walls load.
namespace b21tfa::campbuild::campwallpaper {
namespace {
class ExtraModelSwap : public RE::BSExtraData {
public:
    static constexpr auto RTTI{RE::RTTI::ExtraModelSwap};
    static constexpr auto VTABLE{RE::VTABLE::ExtraModelSwap};
    static constexpr auto TYPE{RE::EXTRA_DATA_TYPE::kModelSwap};
    ExtraModelSwap() : BSExtraData(TYPE) { REX::EMPLACE_VTABLE(this); }
    RE::TESModel* model{};  // 18
    // ExtraDataList::SaveGame looks the model up among this form's destruction stages, finds none and the load drops it.
    RE::TESForm* form{};  // 20
};
static_assert(sizeof(ExtraModelSwap) == 0x28);
static_assert(std::to_underlying(RE::EXTRA_DATA_TYPE::kModelSwap) == 0x58);

constexpr std::uint32_t kSaveTag = 0x50574654;  // "TFWP"
constexpr std::uint32_t kRecordVersion = 1;
struct SavedRow {
    std::uint32_t ref, wallpaper;
};

WallpaperCatalog catalog;
std::vector<RE::TESFormID> rowIDs;
std::mutex mutex;
// Wall -> wallpaper OMOD.
std::unordered_map<RE::TESFormID, RE::TESFormID> applied;
// The models and material swaps Tales puts on walls, so Remove takes off only its own.
std::mutex swapsMutex;
std::unordered_set<const RE::TESModel*> swapModels;
std::unordered_set<const RE::BGSMaterialSwap*> swapMaterials;

// The swap extra only points at its model, so Tales keeps one per wallpaper mesh for the whole session.
RE::TESModel* SwapModel(const std::string& path)
{
    static std::unordered_map<std::string, RE::TESModel*> models;
    const std::lock_guard lock(swapsMutex);
    auto& model = models[path];
    if (!model) {
        model = new RE::TESModel{};
        REX::EMPLACE_VTABLE(model);
        model->model = path;
        swapModels.insert(model);
    }
    return model;
}

bool Ours(const RE::TESModel* model)
{
    const std::lock_guard lock(swapsMutex);
    return swapModels.contains(model);
}

bool Ours(const RE::BGSMaterialSwap* material)
{
    const std::lock_guard lock(swapsMutex);
    return swapMaterials.contains(material);
}

std::string BaseModel(const RE::TESObjectREFR& ref)
{
    const auto* model = RE::fallout_cast<const RE::TESModel*>(ref.GetObjectReference());
    return model ? std::string(model->model.c_str()) : std::string{};
}

ExtraModelSwap* ModelSwap(const RE::TESObjectREFR& ref)
{
    return ref.extraList ? static_cast<ExtraModelSwap*>(ref.extraList->GetByType(RE::EXTRA_DATA_TYPE::kModelSwap)) : nullptr;
}

std::size_t IndexOf(RE::TESFormID wallpaper)
{
    const auto found = std::ranges::find(rowIDs, wallpaper);
    return wallpaper && found != rowIDs.end() ? static_cast<std::size_t>(found - rowIDs.begin()) : kNoWallpaper;
}

RE::BGSMaterialSwap* Material(std::size_t index)
{
    const auto& form = catalog.wallpapers[index].materialSwap;
    return forms::LookupForm<RE::BGSMaterialSwap>(form.object, form.plugin);
}

struct Swaps {
    RE::TESModel* model{};
    RE::BGSMaterialSwap* material{};
};

Swaps SwapsFor(const RE::TESObjectREFR& ref, std::size_t index)
{
    if (index >= catalog.wallpapers.size()) return {};
    const auto* mesh = WallpaperMesh(catalog, catalog.wallpapers[index], BaseModel(ref));
    auto* material = mesh ? Material(index) : nullptr;
    if (!material) return {};
    {
        const std::lock_guard lock(swapsMutex);
        swapMaterials.insert(material);
    }
    return {SwapModel(*mesh), material};
}

bool Carries(const RE::TESObjectREFR& ref, const Swaps& swaps)
{
    const auto* model = ModelSwap(ref);
    const auto* material = ref.extraList ? ref.extraList->GetByType<RE::ExtraMaterialSwap>() : nullptr;
    return model && model->model == swaps.model && material && material->swap == swaps.material;
}

void Attach(RE::TESObjectREFR& ref, const Swaps& swaps)
{
    auto* model = ModelSwap(ref);
    if (!model) {
        model = new ExtraModelSwap();
        ref.extraList->AddExtra(model);
    }
    model->model = swaps.model;
    model->form = ref.GetObjectReference();
    auto* material = ref.extraList->GetByType<RE::ExtraMaterialSwap>();
    if (!material) {
        material = new RE::ExtraMaterialSwap();
        ref.extraList->AddExtra(material);
    }
    material->swap = swaps.material;
}

void Detach(RE::TESObjectREFR& ref)
{
    if (const auto* model = ModelSwap(ref); model && Ours(model->model)) ref.extraList->RemoveExtra(RE::EXTRA_DATA_TYPE::kModelSwap);
    if (const auto* material = ref.extraList->GetByType<RE::ExtraMaterialSwap>(); material && Ours(material->swap))
        ref.extraList->RemoveExtra(RE::EXTRA_DATA_TYPE::kMaterialSwap);
}

// The 3D is dropped and loaded again, since only a load reads the new extras.
void Reload(RE::TESObjectREFR& ref)
{
    if (!ref.Get3D()) return;
    ref.Set3D(nullptr, true);
    ref.UpdateReference3D();
}

// Puts the wallpaper's swaps on the wall, or takes them off, and reloads it when they change. Main thread.
void Show(RE::TESFormID id, std::size_t index)
{
    const RE::NiPointer<RE::TESObjectREFR> ref(RE::TESForm::GetFormByID<RE::TESObjectREFR>(id));
    if (!ref || !ref->extraList) return;
    if (index < catalog.wallpapers.size() && !catalog.wallpapers[index].Remove()) {
        const auto swaps = SwapsFor(*ref, index);
        if (!swaps.model || Carries(*ref, swaps)) return;
        Attach(*ref, swaps);
    } else Detach(*ref);
    Reload(*ref);
}

// Puts a tracked wall's wallpaper back after a load or cell attach dropped its extras. Main thread.
void Restore(RE::TESFormID id)
{
    const RE::NiPointer<RE::TESObjectREFR> ref(RE::TESForm::GetFormByID<RE::TESObjectREFR>(id));
    std::size_t index{kNoWallpaper};
    {
        const std::lock_guard lock(mutex);
        const auto found = applied.find(id);
        if (found == applied.end()) return;
        // Store and scrap delete the wall, and its wallpaper with it.
        if (ref && ref->IsDeleted()) {
            applied.erase(found);
            return;
        }
        index = IndexOf(found->second);
    }
    if (ref && index != kNoWallpaper && Refusal(*ref).empty()) Show(id, index);
}

void RestoreAll()
{
    std::vector<RE::TESFormID> ids;
    {
        const std::lock_guard lock(mutex);
        for (const auto& [ref, wallpaper] : applied) ids.push_back(ref);
    }
    for (const auto id : ids) Restore(id);
}

class LoadedSink final : public RE::BSTEventSink<RE::TESObjectLoadedEvent> {
public:
    RE::BSEventNotifyControl ProcessEvent(const RE::TESObjectLoadedEvent& event, RE::BSTEventSource<RE::TESObjectLoadedEvent>*) override
    {
        if (!event.loaded) return RE::BSEventNotifyControl::kContinue;
        {
            const std::lock_guard lock(mutex);
            if (!applied.contains(event.formID)) return RE::BSEventNotifyControl::kContinue;
        }
        if (auto* tasks = F4SE::GetTaskInterface()) tasks->AddTask([id = event.formID] { Restore(id); });
        return RE::BSEventNotifyControl::kContinue;
    }
};
}

void Install()
{
    static bool installed{};
    if (installed) return;
    installed = true;
    const auto documents = b21tfa::catalog::KnownDocuments("CampWallpapers", 1);
    if (documents.empty()) {
        spdlog::info("CAMP wallpapers: catalog absent; Wallpapers stays unavailable");
        return;
    }
    catalog = ParseWallpaperCatalog(documents);
    std::size_t unresolved{};
    for (const auto& wallpaper : catalog.wallpapers) {
        rowIDs.push_back(forms::LookupFormID(wallpaper.form.object, wallpaper.form.plugin));
        if (!rowIDs.back()) ++unresolved;
    }
    if (auto* source = RE::TESObjectLoadedEvent::GetEventSource()) {
        static LoadedSink sink;
        source->RegisterSink(&sink);
    } else spdlog::error("CAMP wallpapers: no object-loaded events; wallpapers won't come back after a load");
    std::size_t meshes{};
    for (const auto& [name, models] : catalog.modelSets) meshes += models.size();
    spdlog::info("CAMP wallpapers: {} wallpapers, {} wall meshes, {} unresolved", catalog.wallpapers.size(), meshes, unresolved);
}

const WallpaperCatalog& Catalog() { return catalog; }

std::string Refusal(RE::TESObjectREFR& ref)
{
    if (catalog.wallpapers.empty()) return "no wallpapers converted";
    if (&ref == campbuild::Workshop()) return "a CAMP object";
    if (!TakesWallpaper(catalog, BaseModel(ref))) return "can't take wallpaper";
    if (const auto* model = ModelSwap(ref); model && !Ours(model->model)) return "damaged";
    return {};
}

std::size_t Current(const RE::TESObjectREFR& ref)
{
    const std::lock_guard lock(mutex);
    const auto found = applied.find(ref.GetFormID());
    return found != applied.end() ? IndexOf(found->second) : kNoWallpaper;
}

std::string Label(std::size_t index)
{
    if (index >= catalog.wallpapers.size()) return {};
    const auto& form = catalog.wallpapers[index].form;
    const auto* wallpaper = forms::LookupForm(form.object, form.plugin);
    const auto name = wallpaper ? RE::TESFullName::GetFullName(*wallpaper) : std::string_view{};
    return !name.empty() ? std::string(name) : catalog.wallpapers[index].Remove() ? i18n::Text("Remove Wallpaper") : i18n::Text("Wallpaper");
}

std::uint32_t RowID(std::size_t index) { return index < rowIDs.size() ? rowIDs[index] : 0; }

std::size_t IndexFor(std::uint32_t rowID) { return IndexOf(rowID); }

bool Apply(std::uint32_t target, std::size_t index, std::string& failure)
{
    const RE::NiPointer<RE::TESObjectREFR> ref(RE::TESForm::GetFormByID<RE::TESObjectREFR>(target));
    if (!ref || !ref->extraList || !campbuild::Workshop()) failure = "the object is gone";
    else if (EditingObject() || !ModifyMode()) failure = "the workshop is busy";
    else if (const auto refusal = Refusal(*ref); !refusal.empty()) failure = refusal;
    else if (!WallpaperApplies(catalog, index, Current(*ref))) failure = "it already has that wallpaper";
    else if (!RowID(index) || (!catalog.wallpapers[index].Remove() &&
                 (!WallpaperMesh(catalog, catalog.wallpapers[index], BaseModel(*ref)) || !Material(index))))
        failure = "this wallpaper wasn't converted";
    if (!failure.empty()) {
        RE::UIUtils::PlayMenuSound("UIWorkshopModeItemPutDownFail");
        return false;
    }
    {
        const std::lock_guard lock(mutex);
        if (catalog.wallpapers[index].Remove()) applied.erase(target);
        else applied[target] = rowIDs[index];
    }
    // The menu dispatches on the UI thread; extras and 3D change on the main one.
    if (auto* tasks = F4SE::GetTaskInterface()) tasks->AddTask([target, index] { Show(target, index); });
    RE::UIUtils::PlayMenuSound("UIWorkshopModeItemPutDownGeneric");
    spdlog::info("CAMP build menu: wallpaper {:08X}: {}", target, Label(index));
    return true;
}

void Save(const F4SE::SerializationInterface* serial)
{
    std::vector<SavedRow> rows;
    {
        const std::lock_guard lock(mutex);
        for (const auto& [ref, wallpaper] : applied) rows.push_back({ref, wallpaper});
    }
    if (rows.empty()) return;
    if (!serial->OpenRecord(kSaveTag, kRecordVersion) ||
        !serial->WriteRecordData(rows.data(), static_cast<std::uint32_t>(rows.size() * sizeof(SavedRow))))
        spdlog::error("CAMP wallpapers: could not save");
}

bool LoadRecord(const F4SE::SerializationInterface* serial, std::uint32_t type, std::uint32_t version, std::uint32_t length)
{
    if (type != kSaveTag) return false;
    if (version != kRecordVersion || length % sizeof(SavedRow) != 0) return true;
    std::vector<SavedRow> rows(length / sizeof(SavedRow));
    if (length && serial->ReadRecordData(rows.data(), length) != length) return true;
    {
        const std::lock_guard lock(mutex);
        for (const auto& row : rows) {
            const auto ref = serial->ResolveFormID(row.ref), wallpaper = serial->ResolveFormID(row.wallpaper);
            if (ref && wallpaper) applied[*ref] = *wallpaper;
        }
    }
    // Walls attached before the co-save loaded already have their 3D.
    if (auto* tasks = F4SE::GetTaskInterface(); tasks && !rows.empty()) tasks->AddTask([] { RestoreAll(); });
    return true;
}

void Revert()
{
    const std::lock_guard lock(mutex);
    applied.clear();
}
}
