#pragma once
// Tales' own native UI text, in its own table B21_TalesFromAppalachiaUI (never the BACUP-generated
// B21_TalesFromAppalachia table). The plugin points `textSource` at fusionframework::translations::Text at load; the
// preview and tests draw the English. `modkit mod translate-ui B21_TalesFromAppalachia --table B21_TalesFromAppalachiaUI
// --out assets/translations` collects Text("...") / Format("...", ...) literals, so pass literals; labels that arrive
// as data go in translations/B21_TalesFromAppalachiaUI.labels.txt.
#include <format>
#include <string>
#include <string_view>

namespace b21tfa::i18n {
    inline std::string (*textSource)(std::string_view english){};

    inline std::string Text(std::string_view english) {
        return textSource ? textSource(english) : std::string(english);
    }

    // A translated pattern whose {} fields do not fit the arguments falls back to the English instead of throwing.
    template <class... Args>
    std::string Format(std::string_view english, const Args&... args) {
        try {
            return std::vformat(Text(english), std::make_format_args(args...));
        } catch (const std::format_error&) {
            return std::vformat(english, std::make_format_args(args...));
        }
    }
}
