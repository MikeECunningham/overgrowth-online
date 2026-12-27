#pragma once

#include <filesystem>
#include <string>

#ifdef LINUX
#include <Compat/compat.h>
#endif

namespace mapgen {
// Prefabs refer to stock models and textures using several capitalizations.
// Use the game's lookup for inputs only. The standalone Windows baker does
// not link the engine, and generated output paths must keep their spelling.
inline std::filesystem::path StockPath(const std::string& path) {
#ifdef LINUX
    return std::filesystem::u8path(caseCorrect(path));
#else
    return std::filesystem::u8path(path);
#endif
}
}  // namespace mapgen
