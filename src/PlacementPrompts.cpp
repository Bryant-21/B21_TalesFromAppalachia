#include "pch.h"
#include "PlacementPrompts.h"

#include <chrono>
#include <mutex>
#include <utility>

namespace b21tfa::placementhud {
namespace {
constexpr auto kStatusDuration{ std::chrono::seconds{ 4 } };

std::mutex                            g_lock;
std::string                           g_title;
std::string                           g_subtitle;
std::vector<Prompt>                   g_prompts;
std::string                           g_status;
std::chrono::steady_clock::time_point g_statusExpiry;
bool                                  g_active{ false };

// What the last claim handed to Fusion HUD; it stays valid until the next advance.
struct Claimed
{
    std::string                    title, subtitle, status;
    std::vector<Prompt>            prompts;
    std::vector<FUSIONHUD_Prompt>  c;
    FUSIONHUD_PromptPanel          panel{};
} g_claimed;
} // namespace

void Show(std::string a_title, std::string a_subtitle, std::vector<Prompt> a_prompts)
{
    const std::lock_guard lock{ g_lock };
    g_title = std::move(a_title);
    g_subtitle = std::move(a_subtitle);
    g_prompts = std::move(a_prompts);
    g_active = true;
}

void Status(std::string a_text)
{
    {
        const std::lock_guard lock{ g_lock };
        if (g_active) {
            g_status = std::move(a_text);
            g_statusExpiry = std::chrono::steady_clock::now() + kStatusDuration;
            return;
        }
    }
    RE::SendHUDMessage::ShowHUDMessage(a_text.c_str(), nullptr, true, true);
}

void Hide()
{
    const std::lock_guard lock{ g_lock };
    g_active = false;
    g_status.clear();
}

void Claim(FUSIONHUD_Overlays* a_out)
{
    if (!FUSIONHUD_HAS(FUSIONHUD_Overlays, a_out, prompts)) return;
    {
        const std::lock_guard lock{ g_lock };
        if (!g_active) return;
        if (!g_status.empty() && std::chrono::steady_clock::now() >= g_statusExpiry) g_status.clear();
        g_claimed.title = g_title;
        g_claimed.subtitle = g_subtitle;
        g_claimed.status = g_status;
        g_claimed.prompts = g_prompts;
    }
    g_claimed.c.clear();
    for (const auto& prompt : g_claimed.prompts)
        g_claimed.c.push_back({ sizeof(FUSIONHUD_Prompt), prompt.key.c_str(), prompt.label.c_str() });
    g_claimed.panel = { sizeof(FUSIONHUD_PromptPanel), g_claimed.title.c_str(), g_claimed.subtitle.c_str(), g_claimed.status.c_str(),
                        static_cast<std::uint32_t>(g_claimed.c.size()), g_claimed.c.data() };
    a_out->prompts = &g_claimed.panel;
    a_out->set |= FUSIONHUD_OVERLAY_PROMPTS;
}

} // namespace b21tfa::placementhud
