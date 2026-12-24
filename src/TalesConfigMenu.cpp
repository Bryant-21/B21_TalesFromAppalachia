#include "TalesConfigMenu.h"

#include "TalesSettings.h"
#include "PlayerGhoul.h"
#include "HotkeyCatalog.h"
#include "TalesConfigRules.h"
#include "UiText.h"

#include "fusionui/FusionUI.h"
#include "fusionui/Keybindings.h"
#include "fusionui/Settings.h"
#include "fusionui/modern/SkinWidgets.h"
#include "fusionui/modern/Support.h"
#include "fusionui/modern/Theme.h"
#include "fusionui/modern/Widgets.h"

#include <imgui.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <format>
#include <functional>
#include <map>
#include <utility>
#include <vector>

namespace b21tfa::talesconfig {
namespace {

namespace theme = fusionui::modern::theme;
namespace icon = fusionui::modern::icon;
namespace w = fusionui::modern::w;
using config::Kind;
using config::Setting;
using Rows = std::vector<std::reference_wrapper<const Setting>>;

constexpr std::string_view kWindowName = "B21_TalesConfig";

std::string Id(const Setting& s) { return std::format("{}/{}", s.section, s.key); }

// Teams' and Vehicles' overview tile.
bool Tile(const config::Page& page, float width)
{
    namespace skin = w::skin;
    const auto accent = skin::Active() ? skin::P().accent : theme::Accent;
    const auto ink = skin::Active() ? skin::P().text : theme::Text;
    const auto dim = skin::Active() ? skin::P().dim : theme::Muted;
    const float font = ImGui::GetFontSize(), height = std::max(theme::Px(62), font * 2.8F);
    const auto a = ImGui::GetCursorScreenPos();
    const ImVec2 b{a.x + width, a.y + height};
    const std::string title = i18n::Text(page.title), summary = i18n::Text(page.summary);
    const bool pressed = ImGui::InvisibleButton(page.title.data(), {width, height}, ImGuiButtonFlags_EnableNav);
    const bool hot = ImGui::IsItemHovered() || ImGui::IsItemFocused();
    auto* draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled(a, b, theme::Backdrop(skin::Active() ? skin::P().field : theme::Surface));
    draw->AddRect(a, b, hot ? accent : skin::Active() ? skin::P().faint : theme::Border);
    const float mid = (a.y + b.y) * 0.5F, x = a.x + theme::Px(52);
    auto* icons = theme::CurrentFonts().body;
    draw->AddText(icons, font, {a.x + theme::Px(16), mid - font / 2}, accent, page.icon.data(), page.icon.data() + page.icon.size());
    draw->PushClipRect(a, {b.x - theme::Px(30), b.y}, true);
    draw->AddText({x, mid - font - theme::Px(2)}, hot ? accent : ink, title.c_str());
    draw->AddText({x, mid + theme::Px(2)}, dim, summary.c_str());
    draw->PopClipRect();
    draw->AddText(icons, font, {b.x - theme::Px(24), mid - font / 2}, accent, icon::Right);
    return pressed;
}

// A plain client: settings keep the shared modern settings look; the Tales style (sStyle) skins game UI only.
// Page 0 is the overview, 1..n the config pages, n+1 the shared Support page.
class ConfigMenu final : public fusionui::Client {
public:
    static ConfigMenu& Get()
    {
        static ConfigMenu instance;
        return instance;
    }

    void Register() { fusionui::Register(*this, {.name = kWindowName.data(), .modal = true, .pausesGame = true,
        .settings = true, .settingsLabel = "Tales from Appalachia", .settingsIcon = "\xEF\x86\xBB" /* f1bb tree */, .settingsCategory = "BACUP",
        .settingsReset = [] { Get().ResetAll(); }});
        std::vector<fusionui::SettingsEntry> index;
        const auto pages = config::Pages();
        for (std::size_t p = 0; p < pages.size(); ++p)
            for (const auto& group : pages[p].groups)
                for (const auto& s : group.settings)
                    index.push_back({std::string{s.label}, std::string{pages[p].title}, std::string{s.help}, std::format("{}|{}", p, Id(s))});
        fusionui::SetSettingsIndex(*this, index);
    }
    void Open() { fusionui::Open(*this); }

    void DrawSettingsNavigation(const fusionui::FrameContext&) override
    {
        const auto pages = config::Pages();
        if (w::NavigationItem("##overview", i18n::Text("Overview").c_str(), "\xEF\x80\x95", !Searching() && page_ == 0)) SetPage(0);
        for (std::size_t i = 1; i <= pages.size() + 1; ++i) {
            const bool support = i == pages.size() + 1;
            const std::string_view glyph = support ? std::string_view(icon::Heart) : pages[i - 1].icon;
            const std::string title = support ? i18n::Text("Support") : i18n::Text(pages[i - 1].title);
            ImGui::PushID(static_cast<int>(i));
            if (w::NavigationItem("##page", title.c_str(), glyph.data(), !Searching() && i == page_)) SetPage(i);
            ImGui::PopID();
        }
    }

    void Draw(const fusionui::FrameContext&) override
    {
        theme::SyncColors();
        doc_ = settings::Load();
        if (const auto jump = fusionui::TakeSettingsJump(*this)) OpenSearchTarget(jump->page);
        // The MOD SETTINGS header box filters this page. Only a change is taken, so picking a page leaves search.
        if (const auto query = fusionui::SettingsSearch(); query != header_) {
            header_ = query;
            search_ = query;
            ResetView();
        }
        HandleKeys();
        ImGui::SetCursorPos({theme::Px(24), theme::Px(20)});
        ImGui::BeginChild("##content", {-theme::Px(24), -theme::Px(16)});
        if (std::exchange(resetScroll_, false)) ImGui::SetScrollY(0);
        if (Searching()) DrawResults();
        else if (page_ == 0) Overview();
        else if (page_ > config::Pages().size()) fusionui::modern::SupportPage();
        else DrawPage(config::Pages()[page_ - 1]);
        ImGui::Dummy({0, theme::Px(12)});
        ImGui::EndChild();
    }

    void ResetAll()
    {
        if (!settings::Reset()) spdlog::warn("tales config: could not reset the settings");
        drafts_.clear();
    }

private:
    // `target` is "<page index>|<section>/<key>" from the settings index.
    void OpenSearchTarget(std::string_view target)
    {
        const auto split = target.find('|');
        if (split == std::string_view::npos) return;
        std::size_t page{};
        std::from_chars(target.data(), target.data() + split, page);
        if (page >= config::Pages().size()) return;
        SetPage(page + 1);
        focus_ = std::string{target.substr(split + 1)};
    }

    void Write(const Setting& s, const std::string& value)
    {
        Save(s, value, [&](config::Document& doc) { config::Write(doc, s, value); });
    }

    // A user's pick also writes the row's `selects` (Own Color for the Quick-Boy mode); Reset does not.
    void WriteColor(const Setting& s, std::uint32_t rgb, bool picked)
    {
        Save(s, config::FormatColor(rgb), [&](config::Document& doc) {
            config::WriteColor(doc, s, rgb);
            if (picked && !s.selects.empty()) {
                const auto split = s.selects.find('=');
                config::WriteValue(doc, s.section, s.selects.substr(0, split), s.selects.substr(split + 1));
            }
        });
    }

    template <class Edit>
    void Save(const Setting& s, std::string_view value, Edit&& edit)
    {
        if (!settings::Update(std::forward<Edit>(edit))) {
            spdlog::warn("tales config: could not save [{}] {}", s.section, s.key);
            return;
        }
        doc_ = settings::Load();
        spdlog::info("tales config: [{}] {}={}", s.section, s.key, value);
    }

    static void RunAction(std::string_view action)
    {
        if (action == "ghoul.weathered") ghoul::SelectAppearance(1);
        else if (action == "ghoul.smooth") ghoul::SelectAppearance(2);
        else if (action == "ghoul.eyes") ghoul::SelectAppearance(-1);
        else if (action == "ghoul.original") ghoul::SelectAppearance(0);
        else if (action == "ghoul.reverse") ghoul::RequestReverse();
    }

    // Picking a page also leaves search, so LB/RB and the sidebar always land on a page.
    void SetPage(std::size_t page)
    {
        if (page == page_ && !Searching()) return;
        page_ = page;
        search_.clear();
        ResetView();
    }

    bool Searching() const { return !search_.empty(); }

    void ResetView()
    {
        drafts_.clear();
        focus_.clear();
        resetScroll_ = true;
    }

    void Overview()
    {
        w::Title(i18n::Text("Tales from Appalachia"));
        w::Muted(i18n::Text("Fallout 76's systems, events and menus in Fallout 4."));
        ImGui::Dummy({0, theme::Px(4)});
        const float width = ImGui::GetContentRegionAvail().x, gap = theme::Px(12);
        const int columns = width > theme::Px(760) ? 2 : 1;
        const float tile = columns == 2 ? (width - gap) / 2 : width;
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {gap, theme::Px(8)});
        std::size_t i = 0;
        for (const auto& page : config::Pages()) {
            if (columns == 2 && i % 2) ImGui::SameLine();
            ++i;
            if (Tile(page, tile)) SetPage(i);
        }
        ImGui::PopStyleVar();
    }

    void DrawPage(const config::Page& page)
    {
        w::Title(i18n::Text(page.title));
        std::string_view hiddenBy;
        for (const auto& group : page.groups) {
            Rows rows;
            for (const auto& s : group.settings)
                if (config::Shown(doc_, page, group, s)) rows.emplace_back(s);
            if (rows.empty()) hiddenBy = group.needs;
            else DrawGroup(group.title, rows);
        }
        for (const auto& group : page.groups)
            for (const auto& s : group.settings)
                if (!hiddenBy.empty() && s.key == hiddenBy)
                    w::Callout(i18n::Format("{} is off. Switch it on to see all of its settings.", i18n::Text(s.label)), w::Tone::Neutral);
    }

    void DrawResults()
    {
        w::Title(i18n::Text("Search results"));
        const auto& results = searchResults_.Get(search_);
        for (const auto& group : results) DrawGroup(group.heading, group.rows);
        if (results.empty()) w::Muted(i18n::Format("No settings match \"{}\".", search_));
    }

    // An untitled group is the page's master switches, drawn under the page title.
    void DrawGroup(std::string_view heading, const Rows& rows)
    {
        if (!heading.empty()) w::Heading(i18n::Text(heading));
        ImGui::PushID(heading.data(), heading.data() + heading.size());
        for (const Setting& s : rows) DrawRow(s);
        ImGui::PopID();
    }

    void DrawRow(const Setting& s)
    {
        ImGui::PushID(s.section.data(), s.section.data() + s.section.size());
        ImGui::PushID(s.key.data(), s.key.data() + s.key.size());
        const bool changed = s.kind != Kind::Action && !Matches(s);
        w::BeginRow(i18n::Text(s.label), changed);
        if (!focus_.empty() && focus_ == Id(s)) {
            ImGui::SetScrollHereY(0.25F);
            focus_.clear();
        }
        const bool reset = s.kind != Kind::Action && w::RowReset(changed, i18n::Text("Reset to default").c_str());
        DrawControl(s);
        if (reset) {
            drafts_.erase(Id(s));
            if (s.kind == Kind::Color) WriteColor(s, config::ParseColor(s.fallback), false);
            else Write(s, std::string{s.fallback});
        }
        std::string help = i18n::Text(s.help);
        if (s.applies == config::Applies::Restart) help += " " + i18n::Text("Restart Fallout 4 to apply.");
        else if (s.applies == config::Applies::NextUse) help += " " + i18n::Text("Applies the next time it's used.");
        w::EndRow(help);
        ImGui::PopID();
        ImGui::PopID();
    }

    // "1.0" in the file and "1" as the default are the same value.
    bool Matches(const Setting& s) const
    {
        if (s.kind == Kind::Toggle) return config::ReadToggle(doc_, s) == (s.fallback == "1");
        if (s.kind == Kind::Int || s.kind == Kind::Float)
            return std::abs(config::ReadNumber(doc_, s) - std::stod(std::string{s.fallback})) < 1e-6;
        if (s.kind == Kind::Key) return true;  // its editor has its own Clear
        if (s.kind == Kind::Color) return config::ReadColor(doc_, s) == config::ParseColor(s.fallback);
        return config::Read(doc_, s) == s.fallback;
    }

    void DrawControl(const Setting& s)
    {
        switch (s.kind) {
        case Kind::Toggle: {
            const bool on = config::ReadToggle(doc_, s);
            if (w::Switch("##on", on)) Write(s, on ? "0" : "1");
            break;
        }
        case Kind::Choice: DrawChoice(s); break;
        case Kind::Int:
        case Kind::Float: DrawNumber(s); break;
        case Kind::Key: fusionui::keys::HotkeyEditor(hotkeys::kProvider, std::string{s.key}.c_str()); break;
        case Kind::Text: DrawText(s); break;
        case Kind::Color: DrawColor(s); break;
        case Kind::Action: {
            const bool ghoulOnly = s.key.starts_with("ghoul."), ghoul = !ghoulOnly || ghoul::IsGhoul();
            if (w::Button(i18n::Text(s.label).c_str(), ghoul)) RunAction(s.key);
            if (!ghoul && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                w::Tooltip(i18n::Text("Available while you are a ghoul").c_str());
            break;
        }
        }
    }

    void DrawChoice(const Setting& s)
    {
        const auto current = config::Read(doc_, s);
        int selected = -1;
        std::vector<std::string> names;
        for (std::size_t i = 0; i < s.choices.size(); ++i) {
            if (s.choices[i].value == current) selected = static_cast<int>(i);
            names.push_back(i18n::Text(s.choices[i].label));
        }
        std::vector<const char*> labels;
        for (const auto& name : names) labels.push_back(name.c_str());
        if (const int clicked = w::Segmented("##choice", labels, selected); clicked >= 0 && clicked != selected)
            Write(s, std::string{s.choices[static_cast<std::size_t>(clicked)].value});
    }

    void DrawNumber(const Setting& s)
    {
        const auto id = Id(s);
        const auto draft = drafts_.find(id);
        auto value = static_cast<float>(draft != drafts_.end() ? std::stod(draft->second) : config::ReadNumber(doc_, s));
        const auto format = s.kind == Kind::Int ? std::string{"%.0f"}
                                                : std::format("%.{}f", std::max<int>(1, static_cast<int>(
                                                      config::FormatNumber(s.step, s.step).size()) - 2));
        if (w::SliderFloat("##value", value, static_cast<float>(s.min), static_cast<float>(s.max), format.c_str()))
            drafts_[id] = std::to_string(std::round(value / s.step) * s.step);
        if (ImGui::IsItemDeactivatedAfterEdit()) {
            const double stepped = std::clamp(std::round(value / s.step) * s.step, s.min, s.max);
            drafts_.erase(id);
            Write(s, config::FormatNumber(stepped, s.step));
        }
    }

    void DrawColor(const Setting& s)
    {
        struct Preset {
            const char* name;
            std::uint32_t rgb;
        };
        static constexpr std::array kPresets{Preset{"FO76 Quick-Boy blue", 0x7BAAD9}, Preset{"FO76 Pip-Boy blue", 0x1A80FF},
            Preset{"FO4 Pip-Boy green", 0x12FF15}, Preset{"Amber", 0xFFB542}, Preset{"White", 0xDBEBFF},
            Preset{"Red", 0xFF4F4F}};
        const auto id = Id(s);
        const auto draft = drafts_.find(id);
        const auto rgb = draft != drafts_.end() ? config::ParseColor(draft->second) : config::ReadColor(doc_, s);
        float value[3]{(rgb >> 16 & 0xFF) / 255.0F, (rgb >> 8 & 0xFF) / 255.0F, (rgb & 0xFF) / 255.0F};
        if (ImGui::ColorEdit3("##color", value, ImGuiColorEditFlags_DisplayHex | ImGuiColorEditFlags_PickerHueWheel)) {
            const auto byte = [](float channel) { return static_cast<std::uint32_t>(std::lround(std::clamp(channel, 0.0F, 1.0F) * 255)); };
            drafts_[id] = config::FormatColor(byte(value[0]) << 16 | byte(value[1]) << 8 | byte(value[2]));
        }
        const float swatch = ImGui::GetFrameHeight() * 0.8F;
        for (std::size_t i = 0; i < kPresets.size(); ++i) {
            if (i) ImGui::SameLine(0, theme::Px(6));
            const auto color = kPresets[i].rgb;
            const ImVec4 shown{(color >> 16 & 0xFF) / 255.0F, (color >> 8 & 0xFF) / 255.0F, (color & 0xFF) / 255.0F, 1.0F};
            ImGui::PushID(static_cast<int>(i));
            if (ImGui::ColorButton(i18n::Text(kPresets[i].name).c_str(), shown, ImGuiColorEditFlags_None, {swatch, swatch})) drafts_[id] = config::FormatColor(color);
            ImGui::PopID();
        }
        // Picker drags save when the mouse is released rather than rewriting the config every frame.
        if (const auto pending = drafts_.find(id); pending != drafts_.end() && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            const auto picked = config::ParseColor(pending->second);
            drafts_.erase(pending);
            WriteColor(s, picked, true);
        }
    }

    void DrawText(const Setting& s)
    {
        const auto id = Id(s);
        auto [it, added] = drafts_.try_emplace(id, std::string{config::Read(doc_, s)});
        char buffer[512]{};
        it->second.copy(buffer, sizeof(buffer) - 1);
        ImGui::SetNextItemWidth(-FLT_MIN);
        if (ImGui::InputText("##text", buffer, sizeof(buffer))) it->second = buffer;
        if (ImGui::IsItemDeactivatedAfterEdit()) Write(s, it->second);
    }

    void HandleKeys()
    {
        const auto pressed = [](ImGuiKey key) { return ImGui::IsKeyPressed(key, false); };
        if (ImGui::GetIO().WantTextInput || ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel))
            return;
        const auto count = config::Pages().size() + 2;  // + Overview and Support
        if (pressed(ImGuiKey_GamepadR1)) SetPage((page_ + 1) % count);
        if (pressed(ImGuiKey_GamepadL1)) SetPage((page_ + count - 1) % count);
    }

    config::Document doc_;
    std::size_t page_{};
    std::map<std::string, std::string> drafts_;
    std::string focus_;  // the row a search jump scrolls to
    std::string search_;  // the MOD SETTINGS header box, as of its last change
    std::string header_;
    config::SearchResults searchResults_;
    bool resetScroll_{};
};

}

void RegisterMenu() { ConfigMenu::Get().Register(); }
void OpenMenu() { ConfigMenu::Get().Open(); }
}
