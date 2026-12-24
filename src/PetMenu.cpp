#include "PetMenu.h"
#include "UiText.h"
#include "TalesUiClient.h"
#include "Pets.h"
#include "fusionui/Abi.h"
#include "fusionui/FusionUI.h"
#include "fusionui/fo76/Theme.h"
#include "fusionui/modern/Theme.h"
#include "styles/Frames.h"
#include <imgui.h>
#include <algorithm>
#include <atomic>
#include <array>
#include <functional>

namespace b21tfa::pets::menu {
namespace {
namespace kit = fusionui::fo4;
namespace hd = fusionui::styles::hudDraw;
namespace ctl = fusionui::styles::controls;
namespace frames = fusionui::styles::frames;

std::atomic_uint32_t selected{};
std::atomic_uint32_t opened{};

constexpr float kWidth = 460, kHeight = 440, kRowPitch = 34, kFieldHeight = 34;
constexpr int kVisibleRows = 9;

struct Row {
    std::string label;
    std::function<void()> act;
    // -1 no marker, 0 an empty box, 1 a filled one (the apparel the pet wears).
    int marker{-1};
};

// The text field of Fusion HUD's Looks menu: the style's frame round ImGui's editing and pad keyboard.
void NameField(ctl::Rect box, std::array<char, 4097>& text, ImU32 ink, bool& focus)
{
    hd::Box(box.x, box.y, box.width, box.height, fusionui::modern::theme::Backdrop(IM_COL32(0, 0, 0, 120)));
    kit::Canvas()->AddRect(hd::At(box.x, box.y), hd::At(box.x + box.width, box.y + box.height), hd::Fade(ink, 0.7F), 0, 0, hd::Px(1));
    ImGui::PushFont(hd::Font(false), hd::Px(17));
    ImGui::PushStyleColor(ImGuiCol_FrameBg, IM_COL32(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_Text, ink);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0F);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {hd::Px(8), std::max(0.0F, (hd::Px(box.height) - ImGui::GetFontSize()) / 2)});
    ImGui::SetCursorScreenPos(hd::At(box.x, box.y));
    ImGui::SetNextItemWidth(hd::Px(box.width));
    if (std::exchange(focus, false)) ImGui::SetKeyboardFocusHere();
    ImGui::InputText("##name", text.data(), text.size());
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(2);
    ImGui::PopFont();
}

class PetMenu final : public b21tfa::talesui::Client {
    std::uint32_t previous{};
    int page{};
    int cursor{};
    bool focusName{};
    std::array<char, 4097> name{};

    void Action(const char* action) { Request(action, selected); fusionui::Close(*this); }

    // A kit menu: ImGui's own navigation off (the rows take the keys themselves), the kit's window style.
    void OnContextCreated(const fusionui::FrameContext&) override { kit::InitContext(); }

    void GoTo(int next, bool field = false)
    {
        page = next;
        cursor = 0;
        focusName = field;
    }

    std::vector<Row> Rows(const nlohmann::json& pet, std::uint32_t id)
    {
        std::vector<Row> rows;
        if (page == 0) {
            rows.push_back({i18n::Text("Interact"), [this] { GoTo(1); }});
            rows.push_back({i18n::Text("Customize"), [this] { GoTo(2); }});
            rows.push_back({i18n::Text("Edit Name"), [this, &pet] {
                const auto text = pet.at("name").get<std::string>();
                std::copy_n(text.data(), std::min(text.size(), name.size() - 1), name.data());
                GoTo(3, true);
            }});
            if (!pet.value("stored", false)) {
                const bool world = pet.value("world", false);
                rows.push_back({world ? i18n::Text("Dismiss world pet") : i18n::Text("Assign world pet"),
                    [this, world] { Action(world ? "dismiss" : "assign"); }});
                if (world) {
                    const std::array<std::pair<const char*, std::string>, 5> commands{{
                        {"follow", i18n::Text("follow")}, {"stay", i18n::Text("stay")}, {"protect", i18n::Text("protect")},
                        {"attack", i18n::Text("attack")}, {"heal", i18n::Text("heal")}}};
                    for (const auto& [action, label] : commands)
                        rows.push_back({label, [this, action] { Action(action); }});
                }
            }
        } else if (page == 1) {
            const std::array<std::string, 3> labels{i18n::Text("Pet"), i18n::Text("Speak"), i18n::Text("Sit")};
            const std::array actions{"pet", "speak", "sit"};
            for (unsigned i = 0; i < labels.size(); ++i)
                rows.push_back({labels[i], [this, action = actions[i]] { Action(action); }});
        } else if (page == 2) {
            rows.push_back({i18n::Text("Remove apparel"), [id] { Request("unequip", id); }});
            for (const auto& item : pet.at("clothes")) {
                const auto itemId = item.at("id").get<unsigned>();
                rows.push_back({item.at("name").get<std::string>(), [id, itemId] { Request("equip", id, std::to_string(itemId)); },
                    item.value("equipped", false) ? 1 : 0});
            }
        } else {
            rows.push_back({i18n::Text("Save name"), [this, id] { Request("rename", id, name.data()); GoTo(0); }});
        }
        if (page) rows.push_back({i18n::Text("Back"), [this] { GoTo(0); }});
        return rows;
    }

    void Draw(const fusionui::FrameContext&) override
    {
        const auto data = Snapshot();
        const auto id = selected.load();
        const nlohmann::json* pet{};
        for (const auto& row : data.at("pets")) if (row.at("id") == id) { pet = &row; break; }
        if (!pet) { fusionui::Close(*this); return; }
        if (previous != opened) { previous = opened; GoTo(0); name.fill(0); }
        const auto rows = Rows(*pet, id);
        const int count = static_cast<int>(rows.size());
        cursor = std::clamp(cursor, 0, count - 1);

        kit::BeginMenu("##b21tfa-pets", 0.0F, kit::kFo76Stage);
        const auto ink = fusionui::fo76::theme::MenuInk();
        const auto title = pet->at("name").get<std::string>();
        const float cx = kit::CurrentStage().w / hd::Scale() / 2, x = cx - kWidth / 2, top = frames::kScreenBoxTop;
        frames::MenuPlate(title);
        float y = frames::TitledPanel(x, top, kWidth, kHeight, title, ink);

        const bool typing = ImGui::GetIO().WantTextInput;
        const auto nav = kit::ReadNav();
        const float wheel = ImGui::GetIO().MouseWheel;
        if (!typing) cursor = std::clamp(cursor + nav.dy + (wheel > 0 ? -1 : wheel < 0 ? 1 : 0), 0, count - 1);
        const bool moved = ImGui::GetIO().MouseDelta.x != 0 || ImGui::GetIO().MouseDelta.y != 0;
        bool accept = !typing && nav.accept;

        if (page == 3) {
            NameField({x + 24, y + 8, kWidth - 48, kFieldHeight}, name, ink, focusName);
            y += kFieldHeight + 24;
        }
        const int first = std::clamp(cursor - kVisibleRows / 2, 0, std::max(0, count - kVisibleRows));
        for (int i = first; i < count && i < first + kVisibleRows; ++i, y += kRowPitch) {
            const ctl::Rect box{x + 24, y, kWidth - 48, kRowPitch - 3};
            if (ctl::Hover(box) && moved) cursor = i;
            if (ctl::Click(box)) { cursor = i; accept = true; }
            if (i == cursor) frames::Highlight(box, ink);
            const auto color = i == cursor ? frames::OnHighlight(ink) : ink;
            float labelX = box.x + 10;
            if (rows[static_cast<std::size_t>(i)].marker >= 0) {
                const float size = 12, markerTop = box.y + (box.height - size) / 2;
                if (rows[static_cast<std::size_t>(i)].marker) hd::Box(labelX, markerTop, size, size, color);
                else kit::Canvas()->AddRect(hd::At(labelX, markerTop), hd::At(labelX + size, markerTop + size), color, 0, 0, hd::Px(1));
                labelX += size + 10;
            }
            hd::Text(labelX, hd::TextTop(box.y, box.height, 19, false), 19, rows[static_cast<std::size_t>(i)].label, color,
                kit::Align::Left, false, box.width - (labelX - box.x) - 10);
        }
        if (page == 2)
            hd::Wrapped(x + 24, top + kHeight - 58, 15, kWidth - 48, i18n::Text("Craft compatible pet apparel at an armor workbench."),
                hd::Fade(ink, 0.85F), false, kit::Align::Left);

        const auto select = i18n::Text("Select"), close = i18n::Text("Close");
        const std::array<kit::Hint, 2> hints{{{FUSIONUI_PAD_A, "Enter", select.c_str()}, {FUSIONUI_PAD_B, "Esc", close.c_str()}}};
        const int hint = ctl::ScreenHints(hints, ink);
        kit::EndMenu();

        if (ImGui::IsKeyPressed(ImGuiKey_Escape) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight) || hint == 1) {
            fusionui::Close(*this);
            return;
        }
        if (page == 3 && typing && (ImGui::IsKeyPressed(ImGuiKey_Enter) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter))) {
            rows[0].act();
            return;
        }
        if (accept || hint == 0) rows[static_cast<std::size_t>(cursor)].act();
    }
} menu;
}
void Install() { fusionui::Register(menu, {.name = "B21_TFAPets", .modal = true, .pausesGame = true}); }
void Open(std::uint32_t home) { selected = home; ++opened; fusionui::Open(menu); }
void Close() { selected = 0; fusionui::Close(menu); }
}
