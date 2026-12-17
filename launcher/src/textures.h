// textures.h -- the AI Textures option of the game's PC Settings: enlarges the textures the game collected.
// Our own code, MIT licensed. The program that enlarges them is downloaded, and only after the player said yes.
#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <string>

namespace ct2 {

namespace fs = std::filesystem;

struct Progress {
    std::atomic<std::uint64_t> done{0}, total{0};
    std::atomic<bool> cancel{false}, download{false};
};

// All of them take the folder of the game. The option is saved there by the game, in mods/state.toml.
bool ai_textures_on(const fs::path& game);
bool have_upscaler(const fs::path& game);
bool fetch_upscaler(const fs::path& game, Progress& p, std::string& error);
// Makes a picture of 4 times the size for each collected texture that has none. True when none is left to make.
bool enlarge_textures(const fs::path& game, Progress& p, std::string& error);

}  // namespace ct2
