// text.cpp -- see text.h. MIT.
#include "text.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include "stb_truetype.h"

namespace ct2 {

namespace {
// Latin-1 plus typographic punctuation.
struct Range { int first, count; };
const Range kRanges[] = {{0x20, 0x5f}, {0xa0, 0x60}, {0x2010, 0x17}, {0x2190, 0x4}};
constexpr int kRangeCount = sizeof kRanges / sizeof kRanges[0];
}  // namespace

std::vector<std::uint32_t> utf8_decode(const std::string& s) {
    std::vector<std::uint32_t> out;
    for (std::size_t i = 0; i < s.size();) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        std::uint32_t cp = '?';
        int n = 1;
        if (c < 0x80) cp = c;
        else if ((c >> 5) == 6 && i + 1 < s.size()) { cp = ((c & 0x1f) << 6) | (s[i + 1] & 0x3f); n = 2; }
        else if ((c >> 4) == 14 && i + 2 < s.size()) {
            cp = ((c & 0x0f) << 12) | ((s[i + 1] & 0x3f) << 6) | (s[i + 2] & 0x3f); n = 3;
        } else if ((c >> 3) == 30 && i + 3 < s.size()) {
            cp = ((c & 0x07) << 18) | ((s[i + 1] & 0x3f) << 12) | ((s[i + 2] & 0x3f) << 6) | (s[i + 3] & 0x3f);
            n = 4;
        }
        out.push_back(cp);
        i += n;
    }
    return out;
}

struct Font::Face {
    SDL_Texture* tex = nullptr;
    int atlas = 0;
    float scale = 0, ascent = 0;
    std::vector<stbtt_packedchar> chars[kRangeCount];
    ~Face() { if (tex) SDL_DestroyTexture(tex); }
    const stbtt_packedchar* find(std::uint32_t cp, int& range, int& index) const {
        for (int r = 0; r < kRangeCount; ++r)
            if (cp >= std::uint32_t(kRanges[r].first) && cp < std::uint32_t(kRanges[r].first + kRanges[r].count)) {
                range = r;
                index = int(cp) - kRanges[r].first;
                return &chars[r][index];
            }
        return nullptr;
    }
};

Font::Font() = default;

bool Font::load(const unsigned char* ttf, std::size_t len) {
    data_.assign(ttf, ttf + len);
    auto* info = new stbtt_fontinfo;
    if (!stbtt_InitFont(info, data_.data(), stbtt_GetFontOffsetForIndex(data_.data(), 0))) {
        delete info;
        return false;
    }
    info_ = info;
    return true;
}

Font::~Font() {
    faces_.clear();
    delete static_cast<stbtt_fontinfo*>(info_);
}

void Font::drop_atlases() { faces_.clear(); }

Font::Face* Font::face(SDL_Renderer* r, float px) {
    const int key = std::max(4, int(std::lround(px)));
    auto it = faces_.find(key);
    if (it != faces_.end()) return it->second.get();
    auto f = std::make_unique<Face>();
    const auto* info = static_cast<stbtt_fontinfo*>(info_);
    f->scale = stbtt_ScaleForPixelHeight(info, float(key));
    int asc = 0, desc = 0, gap = 0;
    stbtt_GetFontVMetrics(info, &asc, &desc, &gap);
    f->ascent = asc * f->scale;
    for (int size = 512; size <= 8192; size *= 2) {
        std::vector<unsigned char> pixels(std::size_t(size) * size);
        stbtt_pack_context pc;
        if (!stbtt_PackBegin(&pc, pixels.data(), size, size, 0, 2, nullptr)) break;
        stbtt_pack_range ranges[kRangeCount];
        for (int i = 0; i < kRangeCount; ++i) {
            f->chars[i].assign(kRanges[i].count, stbtt_packedchar{});
            ranges[i] = {};
            ranges[i].font_size = float(key);
            ranges[i].first_unicode_codepoint_in_range = kRanges[i].first;
            ranges[i].num_chars = kRanges[i].count;
            ranges[i].chardata_for_range = f->chars[i].data();
        }
        const int ok = stbtt_PackFontRanges(&pc, data_.data(), 0, ranges, kRangeCount);
        stbtt_PackEnd(&pc);
        if (!ok) continue;
        std::vector<std::uint32_t> rgba(std::size_t(size) * size);
        for (std::size_t i = 0; i < rgba.size(); ++i)
            rgba[i] = 0x00ffffffu | (std::uint32_t(pixels[i]) << 24);
        f->tex = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, size, size);
        if (!f->tex) break;
        SDL_UpdateTexture(f->tex, nullptr, rgba.data(), size * 4);
        SDL_SetTextureBlendMode(f->tex, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(f->tex, SDL_SCALEMODE_LINEAR);
        f->atlas = size;
        break;
    }
    Face* raw = f.get();
    faces_[key] = std::move(f);
    return raw;
}

float Font::ascent(SDL_Renderer* r, float px) { return face(r, px)->ascent; }

float Font::width(SDL_Renderer* r, float px, const std::string& utf8, float tracking) {
    Face* f = face(r, px);
    float w = 0;
    const auto cps = utf8_decode(utf8);
    for (std::size_t i = 0; i < cps.size(); ++i) {
        int range, index;
        const stbtt_packedchar* pc = f->find(cps[i], range, index);
        if (!pc) pc = f->find('?', range, index);
        w += pc->xadvance + (i + 1 < cps.size() ? tracking : 0.f);
        if (i + 1 < cps.size())
            w += f->scale * stbtt_GetCodepointKernAdvance(static_cast<stbtt_fontinfo*>(info_), int(cps[i]),
                                                          int(cps[i + 1]));
    }
    return w;
}

std::string Font::fit(SDL_Renderer* r, float px, const std::string& utf8, float max_w, float tracking) {
    if (width(r, px, utf8, tracking) <= max_w) return utf8;
    auto cps = utf8_decode(utf8);
    while (!cps.empty()) {
        cps.pop_back();
        std::string s;
        for (std::uint32_t c : cps) {
            if (c < 0x80) s += char(c);
            else if (c < 0x800) { s += char(0xc0 | (c >> 6)); s += char(0x80 | (c & 0x3f)); }
            else { s += char(0xe0 | (c >> 12)); s += char(0x80 | ((c >> 6) & 0x3f)); s += char(0x80 | (c & 0x3f)); }
        }
        s += "\xe2\x80\xa6";
        if (width(r, px, s, tracking) <= max_w) return s;
    }
    return "\xe2\x80\xa6";
}

void Font::draw(SDL_Renderer* r, float px, const std::string& utf8, float x, float y_top, Rgba top, Rgba bottom,
                float tracking) {
    Face* f = face(r, px);
    if (!f->tex) return;
    const auto cps = utf8_decode(utf8);
    std::vector<SDL_Vertex> v;
    std::vector<int> idx;
    v.reserve(cps.size() * 4);
    idx.reserve(cps.size() * 6);
    const float base = y_top + f->ascent;
    const float cap_top = y_top + f->ascent * 0.18f;    // gradient spans the capitals
    auto color_at = [&](float y) {
        float t = (y - cap_top) / std::max(1.f, base - cap_top);
        t = std::clamp(t, 0.f, 1.f);
        return SDL_FColor{top.r + (bottom.r - top.r) * t, top.g + (bottom.g - top.g) * t,
                          top.b + (bottom.b - top.b) * t, top.a + (bottom.a - top.a) * t};
    };
    float pen = x;
    for (std::size_t i = 0; i < cps.size(); ++i) {
        int range, index;
        if (!f->find(cps[i], range, index)) f->find('?', range, index);
        stbtt_aligned_quad q;
        float qx = pen, qy = base;
        stbtt_GetPackedQuad(f->chars[range].data(), f->atlas, f->atlas, index, &qx, &qy, &q, 0);
        const int b = int(v.size());
        const SDL_FColor c0 = color_at(q.y0), c1 = color_at(q.y1);
        v.push_back({{q.x0, q.y0}, c0, {q.s0, q.t0}});
        v.push_back({{q.x1, q.y0}, c0, {q.s1, q.t0}});
        v.push_back({{q.x1, q.y1}, c1, {q.s1, q.t1}});
        v.push_back({{q.x0, q.y1}, c1, {q.s0, q.t1}});
        idx.insert(idx.end(), {b, b + 1, b + 2, b, b + 2, b + 3});
        pen = qx + tracking;
        if (i + 1 < cps.size())
            pen += f->scale * stbtt_GetCodepointKernAdvance(static_cast<stbtt_fontinfo*>(info_), int(cps[i]),
                                                            int(cps[i + 1]));
    }
    if (!v.empty()) SDL_RenderGeometry(r, f->tex, v.data(), int(v.size()), idx.data(), int(idx.size()));
}

}  // namespace ct2
