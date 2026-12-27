#pragma once
#include <filesystem>
#include <string>
#include <array>
namespace qb {
// In the same order as Emscripten's --preload-file assets.
inline constexpr std::array assetNames{
    "Lato-LICENSE.txt","SDL2-LICENSE.txt","arena.bmp","battle.wav","blast.wav",
    "confirm.wav","death.wav","fanfare.wav","finish.wav","heavy.font","icon.bmp","music.wav",
    "nav.wav","pickup.wav","place.wav","regular.font","title.mask"
};
std::string releasePackage(const std::filesystem::path& base,bool windows);
}
