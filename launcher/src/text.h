// text.h -- TrueType text on an SDL_Renderer (stb_truetype atlases baked at
// the exact pixel size, so text stays sharp at any window size). MIT.
#pragma once

#include <SDL3/SDL.h>

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace ct2 {

struct Rgba { float r, g, b, a; };
inline Rgba rgb(int r, int g, int b, float a = 1.f) { return {r / 255.f, g / 255.f, b / 255.f, a}; }

class Font {
public:
    Font();
    ~Font();
    Font(const Font&) = delete;
    Font& operator=(const Font&) = delete;
    bool load(const unsigned char* ttf, std::size_t len);

    // Sizes are in output pixels.
    float width(SDL_Renderer* r, float px, const std::string& utf8, float tracking = 0.f);
    float ascent(SDL_Renderer* r, float px);      // baseline below the top
    // Draws with a vertical gradient from top (cap top) to bottom (baseline).
    void draw(SDL_Renderer* r, float px, const std::string& utf8, float x, float y_top, Rgba top, Rgba bottom,
              float tracking = 0.f);
    // Cut text with "..." to fit max_w.
    std::string fit(SDL_Renderer* r, float px, const std::string& utf8, float max_w, float tracking = 0.f);
    void drop_atlases();                          // after the renderer is recreated

private:
    struct Face;
    Face* face(SDL_Renderer* r, float px);
    std::vector<unsigned char> data_;
    void* info_ = nullptr;                        // stbtt_fontinfo
    std::map<int, std::unique_ptr<Face>> faces_;
};

std::vector<std::uint32_t> utf8_decode(const std::string& s);

}  // namespace ct2
