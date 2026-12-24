#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <string_view>

namespace b21tfa::keypad {
struct Codeword { std::string_view word, clue; };
inline constexpr std::array<Codeword, 24> kCodewords{{
    {"BACKFIRE", "An engine's explosive misfire"}, {"BLACKOUT", "A complete loss of electrical power"},
    {"BLUEJAYS", "Crested blue birds"}, {"CHARMING", "Delightfully pleasant"},
    {"CLAMPING", "Holding tightly with a mechanical grip"}, {"COMPUTER", "An electronic calculating machine"},
    {"COVALENT", "A chemical bond that shares electrons"}, {"CRUMPLED", "Crushed into wrinkles"},
    {"DAUGHTER", "Someone's female child"}, {"DUMPLING", "A small parcel of dough"},
    {"FACTORED", "Expressed as a product of smaller numbers"}, {"FALCONER", "A person who trains hunting hawks"},
    {"FLASHING", "Giving off intermittent light"}, {"FLATIRON", "An old clothes-pressing tool"},
    {"GUNSMITH", "A maker and repairer of firearms"}, {"HOSPITAL", "A place for medical treatment"},
    {"KEYBOARD", "A panel of keys used for typing"}, {"NUMERALS", "Symbols that represent numbers"},
    {"OVERHANG", "A projecting edge above you"}, {"PAINTBOX", "An artist's container of colors"},
    {"PLAYTIME", "Time set aside for recreation"}, {"SHIPYARD", "A place where vessels are built"},
    {"TRIANGLE", "A shape with three sides"}, {"WORKABLE", "Practical enough to put into effect"}
}};
inline constexpr std::array<std::string_view, 9> kKeywords{
    "APPALACHIA", "RECLAMATION", "VAULTDWELLER", "WHITESPRING", "BROTHERHOOD",
    "ENCRYPTION", "MOUNTAINEER", "AUTOMATION", "WASTELAND"
};
inline constexpr std::array<std::string_view, 3> kSilos{"Alpha", "Bravo", "Charlie"};
struct CodePiece { char letter, digit; };
struct Cipher {
    std::string keyword;
    std::string alphabet;
    std::string word;
    std::string clue;
    std::string code;
    std::array<CodePiece, 8> pieces{};
};

inline std::uint32_t Mix(std::uint32_t value)
{
    value ^= value >> 16;
    value *= 0x7feb352dU;
    value ^= value >> 15;
    value *= 0x846ca68bU;
    return value ^ (value >> 16);
}

inline Cipher MakeCipher(std::uint32_t seed, unsigned revision, unsigned silo)
{
    Cipher result;
    result.keyword = kKeywords[(Mix(seed) % kKeywords.size() + revision + silo * 3) % kKeywords.size()];
    const auto& word = kCodewords[(Mix(seed ^ 0xC1F3U) % kCodewords.size() + revision * 7ULL + silo) % kCodewords.size()];
    result.word = word.word;
    result.clue = word.clue;
    for (const char letter : result.keyword + "ABCDEFGHIJKLMNOPQRSTUVWXYZ")
        if (result.alphabet.find(letter) == std::string::npos) result.alphabet += letter;
    auto random = Mix(seed ^ Mix(revision + 1) ^ Mix(silo + 97));
    for (std::size_t i = 0; i < 8; ++i) {
        random = Mix(random + static_cast<std::uint32_t>(i) + 1);
        const char digit = static_cast<char>('0' + random % 10);
        result.code += digit;
        result.pieces[i] = {result.alphabet[result.word[i] - 'A'], digit};
    }
    std::ranges::sort(result.pieces, {}, &CodePiece::letter);
    return result;
}

}
