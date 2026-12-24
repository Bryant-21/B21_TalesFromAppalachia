#pragma once
#include "fusionframework/Translations.h"

namespace b21tfa::translations {

inline void Load()
{
    fusionframework::translations::Load("B21_TalesFromAppalachia");
    // Tales' own native UI text (i18n::Text), a table of its own so it never shadows the converted one.
    fusionframework::translations::Load("B21_TalesFromAppalachiaUI");
}

using ::fusionframework::translations::Translate;

// A key's translation, or `english` when the loaded tables lack it.
inline std::string TranslateOr(std::string_view key, const char* english)
{
    auto text = Translate(key);
    return text == key ? std::string(english) : text;
}

}
