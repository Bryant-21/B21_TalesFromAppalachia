#pragma once
#include "core/ConfigDocument.h"

#include <filesystem>
#include <functional>

namespace b21tfa::settings {
    // Data/F4SE/Plugins/B21_TalesFromAppalachia.toml
    std::filesystem::path Path();
    // Reads the file (written from the shipped defaults when missing); the parsed result is reused for up
    // to a second and dropped by Update().
    config::Document Load();
    // Read-modify-write of the whole file, serialised and replaced atomically.
    bool Update(const std::function<void(config::Document&)>& edit);
    bool Reset();
}
