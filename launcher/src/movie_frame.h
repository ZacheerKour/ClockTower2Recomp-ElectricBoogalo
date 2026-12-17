// movie_frame.h -- one picture out of a movie on the player's own disc.
// Our own code, MIT licensed. Contains no game data.
#pragma once

#include <cstdint>
#include <vector>

namespace ct2 {

struct Picture {
    int w = 0, h = 0;
    std::vector<std::uint8_t> rgb;     // w * h * 3
};

// Finds picture `number` in these sectors of a PlayStation movie (2048 bytes each,
// other sectors may lie between) and draws it. False when it is not all there.
bool movie_frame(const std::vector<std::uint8_t>& sectors, std::uint32_t number, Picture& out);

}  // namespace ct2
