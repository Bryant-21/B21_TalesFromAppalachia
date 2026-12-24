#include "pch.h"
#include "UiText.h"
#include "TalesUiClient.h"
#include "fusionui/fo4/Style.h"
#include "Keypad.h"
#include "KeypadInput.h"
#include "NukeCipher.h"
#include "fusionui/FusionUI.h"
#include "fusionui/Icons.h"
#include "fusionui/screens/Keypad.h"

#include <atomic>
#include <mutex>
#include <optional>
#include <unordered_map>

namespace b21tfa::keypad {
namespace {
using VM = RE::BSScript::IVirtualMachine;
constexpr auto kMenu = "B21_TFAKeypadMenu";
constexpr auto kScript = "B21:KeypadNative";
std::atomic_uint64_t generation{1};
std::uint64_t nextSession{};
std::atomic_bool installed{false};
struct Request {
    VM* vm{};
    std::uint32_t stack{};
    unsigned digits{};
    std::uint64_t session{}, epoch{};
    std::string title;
};
std::mutex mutex;
std::optional<Request> request;
// Digits each keypad was last asked for (FusionPapyrus GetKeypadCodeLength), under mutex.
std::unordered_map<std::uint32_t, std::int32_t> codeLengths;

void Return(VM& vm, std::uint32_t stack, std::int32_t result)
{
    if (!vm.IsWaitingOnLatent(stack)) return;
    RE::BSScript::Variable value;
    RE::BSScript::PackVariable(value, result);
    vm.ReturnFromLatent(stack, value);
}

// Game thread: hands the result to the waiting ReadCode once per session.
void Finish(std::uint64_t session, std::int32_t result)
{
    std::optional<Request> completed;
    {
        std::lock_guard lock(mutex);
        if (!request || request->session != session || request->epoch != generation) return;
        completed = std::move(request);
        request.reset();
    }
    Return(*completed->vm, completed->stack, result);
}

class Menu final : public b21tfa::talesui::Client {
public:
    void OnContextCreated(const fusionui::FrameContext& frame) override
    {
        fusionui::fo4::InitContext();
        fusionui::icons::Load(frame.d3d);
    }
    void Draw(const fusionui::FrameContext& frame) override
    {
        fusionui::icons::Load(frame.d3d);
        {
            std::unique_lock lock(mutex);
            if (!request) {
                lock.unlock();
                fusionui::Close(*this);
                return;
            }
            if (request->session != session_) {
                session_ = request->session;
                model_ = {};
                model_.Configure(static_cast<int>(request->digits), request->title);
                spdlog::info("keypad: ready for {} digits", request->digits);
            }
        }
        fusionui::fo4::BeginMenu("##b21tfa-keypad", 0.0F, fusionui::fo4::kFo76Stage);
        const auto outcome = fusionui::screens::Keypad(model_);
        fusionui::fo4::EndMenu();
        using Kind = fusionui::screens::KeypadOutcome::Kind;
        if (outcome.kind == Kind::None) return;
        const auto code = outcome.kind == Kind::Submit ? ParseCode(outcome.code, static_cast<unsigned>(model_.digits)) : std::optional<std::int32_t>{};
        if (outcome.kind == Kind::Submit && !code) { model_.pending = false; return; }
        fusionui::Close(*this);
        F4SE::GetTaskInterface()->AddTask([session = session_, result = code.value_or(-1)] { Finish(session, result); });
    }
private:
    fusionui::screens::KeypadModel model_;
    std::uint64_t session_{};
};
Menu menu;

bool ReadCode(VM& vm, std::uint32_t stack, std::monostate, RE::TESObjectREFR* keypad, std::int32_t digits)
{
    const auto token = generation.load();
    const auto owner = keypad ? keypad->GetHandle() : RE::ObjectRefHandle{};
    if (keypad && digits > 0) {
        std::lock_guard lock(mutex);
        codeLengths[keypad->GetFormID()] = digits;
    }
    F4SE::GetTaskInterface()->AddTask([&vm, stack, token, owner, digits] {
        if (token != generation || !vm.IsWaitingOnLatent(stack)) return;
        const auto ref = owner.get();
        if (!installed || !ref || digits < 1 || digits > 8 || fusionui::IsOpen(menu)) {
            Return(vm, stack, -1);
            return;
        }
        std::uint64_t session{};
        {
            std::lock_guard lock(mutex);
            if (request) { Return(vm, stack, -1); return; }
            const auto* title = ref->GetDisplayFullName();
            session = ++nextSession;
            request = Request{&vm, stack, static_cast<unsigned>(digits), session, token, title ? title : ""};
        }
        if (!fusionui::Open(menu)) {
            spdlog::warn("keypad: FusionUI could not open the keypad");
            Finish(session, -1);
        }
    });
    return true;
}

bool ValidPuzzle(std::int32_t seed, std::int32_t revision, std::int32_t silo)
{
    return seed > 0 && revision >= 0 && silo >= 0 && silo < 3;
}
bool ValidateLaunchCode(std::monostate, std::int32_t seed, std::int32_t revision, std::int32_t silo, std::int32_t code)
{
    return ValidPuzzle(seed, revision, silo) && ParseCode(MakeCipher(seed, revision, silo).code, 8) == code;
}
std::string PieceText(std::monostate, std::int32_t seed, std::int32_t revision, std::int32_t silo, std::int32_t piece)
{
    if (!ValidPuzzle(seed, revision, silo) || piece < 0 || piece > 7) return i18n::Text("Unavailable code piece");
    const auto pair = MakeCipher(seed, revision, silo).pieces[piece];
    return i18n::Format("Silo {} Code Piece {}-{} (cycle {})", kSilos[silo], pair.letter, pair.digit, revision + 1);
}
std::string Briefing(std::monostate, std::int32_t seed, std::int32_t revision, std::int32_t silo, float /*days*/)
{
    if (!ValidPuzzle(seed, revision, silo)) return i18n::Text("The cipher is unavailable.");
    const auto cipher = MakeCipher(seed, revision, silo);
    return i18n::Format("SILO {} - CYCLE {}", kSilos[silo], revision + 1) + "\n" +
        i18n::Format("CIPHER KEYWORD: {}", cipher.keyword) + "\n" + i18n::Format("Codeword clue: {}.", i18n::Text(cipher.clue)) + "\n\n" +
        i18n::Text("Collect eight letter-digit pieces for this silo. Begin the cipher alphabet with the keyword, omitting repeated letters, then append the unused A-Z letters. Map each piece's letter back to the ordinary alphabet. Unscramble those letters into the eight-letter word; move their paired digits with them. Enter those digits at the launch keypad.") + "\n\n" +
        i18n::Text("This cipher stays valid until a successful launch and that silo's reset. Other silos keep their existing codes.");
}
std::vector<std::string> KeywordLetters(std::monostate, std::int32_t seed, std::int32_t revision, std::int32_t silo, float /*days*/)
{
    std::vector<std::string> letters;
    if (!ValidPuzzle(seed, revision, silo)) return letters;
    for (const char letter : MakeCipher(seed, revision, silo).keyword)
        letters.emplace_back(1, letter);
    return letters;
}
void RenamePiece(std::monostate, RE::TESForm* form, std::int32_t seed, std::int32_t revision, std::int32_t silo, std::int32_t piece)
{
    if (!form || !form->As<RE::TESObjectBOOK>() || !ValidPuzzle(seed, revision, silo) || piece < 0 || piece > 7) return;
    const auto token = generation.load();
    F4SE::GetTaskInterface()->AddTask([id = form->GetFormID(), name = PieceText({}, seed, revision, silo, piece), token] {
        if (token != generation) return;
        if (auto* book = RE::TESForm::GetFormByID<RE::TESObjectBOOK>(id)) RE::TESFullName::SetFullName(*book, name);
    });
}

}

std::int32_t CodeLength(RE::TESObjectREFR* keypad)
{
    std::lock_guard lock(mutex);
    const auto found = keypad ? codeLengths.find(keypad->GetFormID()) : codeLengths.end();
    return found != codeLengths.end() ? found->second : 0;
}

namespace {
bool Bind(VM* vm)
{
    auto* method = new RE::BSScript::NativeFunction(kScript, "ReadCode", ReadCode, true);
    method->retType = RE::BSScript::GetTypeInfo<std::int32_t>().value_or(nullptr);
    if (!vm->BindNativeMethod(method)) return false;
    vm->SetCallableFromTasklets(kScript, "ReadCode", false);
    vm->BindNativeMethod(kScript, "Ready", +[](std::monostate) { return installed.load(); });
    vm->BindNativeMethod(kScript, "ValidateLaunchCode", ValidateLaunchCode);
    vm->BindNativeMethod(kScript, "PieceText", PieceText);
    vm->BindNativeMethod(kScript, "Briefing", Briefing);
    vm->BindNativeMethod(kScript, "KeywordLetters", KeywordLetters);
    vm->BindNativeMethod(kScript, "RenamePiece", RenamePiece);
    return true;
}
}

bool RegisterPapyrus()
{
    auto* papyrus = F4SE::GetPapyrusInterface();
    return papyrus && F4SE::GetTaskInterface() && papyrus->Register(Bind);
}
void Install()
{
    if (!installed && fusionui::Register(menu, {.name = kMenu, .modal = true, .pausesGame = true})) installed = true;
}
void BeforeLoad()
{
    {
        std::lock_guard lock(mutex);
        ++generation;
        request.reset();
    }
    fusionui::Close(menu);
}
}
