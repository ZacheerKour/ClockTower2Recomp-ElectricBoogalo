// textures.cpp -- see textures.h. What it does to a picture was tried out in tools/textures.py first.
#include "textures.h"

#include "miniz.h"
#include "sha256.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>
#include <vector>

namespace ct2 {
#ifdef _WIN32       // only the Windows program was tested, and the menu has no such row elsewhere (SDL_LoadPNG needs SDL 3.4 too)
namespace {

constexpr const char* kUrl =
    "https://github.com/xinntao/Real-ESRGAN/releases/download/v0.2.5.0/realesrgan-ncnn-vulkan-20220424-windows.zip";
constexpr const char* kSha256 = "abc02804e17982a3be33675e4d471e91ea374e65b70167abc09e31acb412802d";
constexpr std::uint64_t kBytes = 45474481;
constexpr const char* kProgram = "realesrgan-ncnn-vulkan.exe";
constexpr const char* kFiles[] = {"realesrgan-ncnn-vulkan.exe", "vcomp140.dll", "models/realesr-animevideov3-x4.bin",
                                  "models/realesr-animevideov3-x4.param"};
constexpr int kEdge = 8, kScale = 4;       // the border repeats the edge, or the program draws frames of its own

fs::path pack_dir(const fs::path& game) { return game / "mods" / "texture-packs" / "SLUS-00695"; }

// Runs a program without a window until it ends, or the player cancels. What it did is seen in its files.
template <class Tick>
bool run(const std::vector<std::string>& args, const Progress& p, Tick tick) {
    std::vector<const char*> argv;
    for (const std::string& a : args) argv.push_back(a.c_str());
    argv.push_back(nullptr);
    const SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, argv.data());
    SDL_SetBooleanProperty(props, SDL_PROP_PROCESS_CREATE_BACKGROUND_BOOLEAN, true);
    SDL_Process* process = SDL_CreateProcessWithProperties(props);
    SDL_DestroyProperties(props);
    if (!process) return false;
    while (!SDL_WaitProcess(process, false, nullptr)) {
        if (p.cancel) {
            SDL_KillProcess(process, true);
            SDL_WaitProcess(process, true, nullptr);
            break;
        }
        tick();
        SDL_Delay(50);
    }
    SDL_DestroyProcess(process);
    return !p.cancel;
}

std::vector<fs::path> pictures(const fs::path& dir) {
    std::vector<fs::path> out;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec))
        if (it->path().extension() == ".png") out.push_back(it->path());
    return out;
}

struct Picture {
    int w = 0, h = 0;
    std::vector<std::uint8_t> px;          // RGBA
    std::uint8_t* at(int x, int y) { return &px[(std::size_t(y) * std::size_t(w) + std::size_t(x)) * 4]; }
    const std::uint8_t* at(int x, int y) const { return const_cast<Picture*>(this)->at(x, y); }
};

bool read_png(const fs::path& file, Picture& out) {
    SDL_Surface* raw = SDL_LoadPNG(file.u8string().c_str());
    SDL_Surface* s = raw ? SDL_ConvertSurface(raw, SDL_PIXELFORMAT_RGBA32) : nullptr;
    SDL_DestroySurface(raw);
    if (!s) return false;
    out.w = s->w;
    out.h = s->h;
    out.px.resize(std::size_t(s->w) * std::size_t(s->h) * 4);
    for (int y = 0; y < s->h; ++y)
        SDL_memcpy(out.at(0, y), static_cast<const std::uint8_t*>(s->pixels) + y * s->pitch, std::size_t(s->w) * 4);
    SDL_DestroySurface(s);
    return true;
}

bool write_png(const fs::path& file, Picture& p) {
    SDL_Surface* s = SDL_CreateSurfaceFrom(p.w, p.h, SDL_PIXELFORMAT_RGBA32, p.px.data(), p.w * 4);
    const bool ok = s && SDL_SavePNG(s, file.u8string().c_str());
    SDL_DestroySurface(s);
    return ok;
}

// What the program gets to see: no transparency (the nearest colours grow into it) and the border.
Picture prepared(const Picture& in) {
    Picture p = in;
    std::vector<char> known(std::size_t(p.w) * std::size_t(p.h));
    for (std::size_t i = 0; i < known.size(); ++i) known[i] = p.px[i * 4 + 3] > 0;
    for (bool grew = true; grew;) {
        grew = false;
        const std::vector<char> before = known;
        for (int y = 0; y < p.h; ++y)
            for (int x = 0; x < p.w; ++x) {
                const std::size_t i = std::size_t(y) * std::size_t(p.w) + std::size_t(x);
                if (before[i]) continue;
                int sum[3] = {0, 0, 0}, n = 0;
                for (const auto& d : {SDL_Point{-1, 0}, SDL_Point{1, 0}, SDL_Point{0, -1}, SDL_Point{0, 1}}) {
                    const int nx = x + d.x, ny = y + d.y;
                    if (nx < 0 || ny < 0 || nx >= p.w || ny >= p.h ||
                        !before[std::size_t(ny) * std::size_t(p.w) + std::size_t(nx)]) continue;
                    for (int c = 0; c < 3; ++c) sum[c] += p.at(nx, ny)[c];
                    ++n;
                }
                if (!n) continue;
                for (int c = 0; c < 3; ++c) p.at(x, y)[c] = std::uint8_t((sum[c] + n / 2) / n);
                known[i] = 1;
                grew = true;
            }
    }
    Picture out;
    out.w = p.w + 2 * kEdge;
    out.h = p.h + 2 * kEdge;
    out.px.resize(std::size_t(out.w) * std::size_t(out.h) * 4);
    for (int y = 0; y < out.h; ++y)
        for (int x = 0; x < out.w; ++x) {
            const std::uint8_t* from = p.at(std::clamp(x - kEdge, 0, p.w - 1), std::clamp(y - kEdge, 0, p.h - 1));
            std::copy(from, from + 3, out.at(x, y));
            out.at(x, y)[3] = 255;
        }
    return out;
}

// How much of the original is there at a point of the enlarged picture, 0 to 1, with smooth edges (bicubic).
float cover(const Picture& p, float x, float y) {
    const auto weight = [](float t) {
        t = std::fabs(t);
        return t < 1 ? (1.5f * t - 2.5f) * t * t + 1 : t < 2 ? ((-0.5f * t + 2.5f) * t - 4) * t + 2 : 0.f;
    };
    const int x0 = int(std::floor(x)), y0 = int(std::floor(y));
    float sum = 0;
    for (int j = y0 - 1; j <= y0 + 2; ++j)
        for (int i = x0 - 1; i <= x0 + 2; ++i)
            if (p.at(std::clamp(i, 0, p.w - 1), std::clamp(j, 0, p.h - 1))[3])
                sum += weight(x - float(i)) * weight(y - float(j));
    return sum;
}

// The program's picture without its border, and with the original's transparency: only the values that one has, as
// the game draws 143 half transparent.
Picture finished(const Picture& old, const Picture& big) {
    Picture out;
    out.w = old.w * kScale;
    out.h = old.h * kScale;
    out.px.resize(std::size_t(out.w) * std::size_t(out.h) * 4);
    std::uint8_t most = 0;
    for (std::size_t i = 3; i < old.px.size(); i += 4) most = std::max(most, old.px[i]);
    for (int y = 0; y < out.h; ++y)
        for (int x = 0; x < out.w; ++x) {
            const std::uint8_t* from = big.at(x + kEdge * kScale, y + kEdge * kScale);
            std::copy(from, from + 3, out.at(x, y));
            const std::uint8_t near = old.at(x / kScale, y / kScale)[3];
            const bool there = cover(old, (float(x) + 0.5f) / kScale - 0.5f, (float(y) + 0.5f) / kScale - 0.5f) >= 0.5f;
            out.at(x, y)[3] = !there ? 0 : near ? near : most;
        }
    return out;
}

}  // namespace

bool ai_textures_on(const fs::path& game) {
    std::ifstream f(game / "mods" / "state.toml");
    bool ours = false;
    for (std::string line; std::getline(f, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.rfind("[[", 0) == 0) ours = false;
        else if (line == "package_id = \"psx.enhancement.hd-textures\"") ours = true;
        else if (ours && line == "enabled = true") return true;
    }
    return false;
}

bool have_upscaler(const fs::path& game) {
    std::error_code ec;
    return fs::exists(game / "upscaler" / kProgram, ec);
}

bool fetch_upscaler(const fs::path& game, Progress& p, std::string& error) {
    const fs::path zip = game / "upscaler.zip.part", part = game / "upscaler.part", out = game / "upscaler";
    const auto fail = [&](const char* why) {
        std::error_code rc;
        fs::remove(zip, rc);
        fs::remove_all(part, rc);
        error = p.cancel ? "" : why;
        return false;
    };
    std::error_code ec;
    p.download = true;
    p.done = 0;
    p.total = kBytes;
    fs::remove(zip, ec);
    const char* root = SDL_getenv("SystemRoot");
    const char* test = SDL_getenv("CT2_LAUNCHER_TEST_UPSCALER");        // another address; what comes must be the same file
    run({std::string(root ? root : "C:\\Windows") + "\\System32\\curl.exe", "-L", "--fail", "--silent", "--connect-timeout", "20",
         "--speed-limit", "1000", "--speed-time", "30", "--max-filesize", std::to_string(kBytes), "-o", zip.u8string(),
         test ? test : kUrl},
        p, [&] {
            const std::uintmax_t n = fs::file_size(zip, ec);
            if (!ec) p.done = n;
        });
    std::string data;
    {
        std::ifstream f(zip, std::ios::binary);
        data.assign(std::istreambuf_iterator<char>(f), {});
    }
    p.download = false;
    if (p.cancel || data.empty()) return fail("The download did not work");
    if (sha256_hex(data.data(), data.size()) != kSha256) return fail("The download is not the expected file");
    mz_zip_archive archive{};
    if (!mz_zip_reader_init_mem(&archive, data.data(), data.size(), 0)) return fail("The download could not be unpacked");
    fs::remove_all(part, ec);
    fs::create_directories(part / "models", ec);
    bool ok = true;
    for (const char* name : kFiles)
        ok = ok && mz_zip_reader_extract_file_to_file(&archive, name, (part / name).u8string().c_str(), 0);
    mz_zip_reader_end(&archive);
    if (!ok) return fail("The download could not be unpacked");
    fs::remove_all(out, ec);
    fs::rename(part, out, ec);             // last, so the folder is there only when it is complete
    if (ec) return fail("The download could not be unpacked");
    fs::remove(zip, ec);
    return true;
}

bool enlarge_textures(const fs::path& game, Progress& p, std::string& error) {
    const fs::path pack = pack_dir(game), done = pack / "replacements", work = pack / "work";
    std::error_code ec;
    std::vector<fs::path> todo;
    for (const fs::path& f : pictures(pack / "dumps"))
        if (!fs::exists(done / f.filename(), ec)) todo.push_back(f);
    p.done = 0;
    p.total = todo.size();
    if (todo.empty()) return true;
    const auto end = [&](const char* why) {
        std::error_code rc;
        fs::remove_all(work, rc);
        error = p.cancel ? "" : why;
        return !*why;
    };
    fs::remove_all(work, ec);
    fs::create_directories(work / "small", ec);
    fs::create_directories(work / "big", ec);
    fs::create_directories(done, ec);
    for (const fs::path& f : todo) {
        Picture small;
        if (p.cancel) return end("Cancelled");
        if (!read_png(f, small)) continue;
        Picture padded = prepared(small);
        if (!write_png(work / "small" / f.filename(), padded)) return end("The textures could not be written");
    }
    if (!run({(game / "upscaler" / kProgram).u8string(), "-i", (work / "small").u8string(), "-o", (work / "big").u8string(),
              "-n", "realesr-animevideov3", "-s", std::to_string(kScale), "-f", "png"},
             p, [&] { p.done = pictures(work / "big").size(); }))
        return end("The program that enlarges the textures did not start");
    bool all = true;
    for (const fs::path& f : todo) {
        Picture small, big;
        const bool fits = read_png(f, small) && read_png(work / "big" / f.filename(), big) &&
                          big.w == (small.w + 2 * kEdge) * kScale && big.h == (small.h + 2 * kEdge) * kScale;
        if (p.cancel) return end("Cancelled");
        if (!fits) { all = false; continue; }
        Picture out = finished(small, big);
        const fs::path ready = work / f.filename();
        if (!write_png(ready, out)) return end("The textures could not be written");
        fs::rename(ready, done / f.filename(), ec);      // last, so a texture is there only when it is complete
        if (ec) return end("The textures could not be written");
    }
    return end(all ? "" : "Some textures could not be enlarged");
}
#else
bool ai_textures_on(const fs::path&) { return false; }
bool have_upscaler(const fs::path&) { return false; }
bool fetch_upscaler(const fs::path&, Progress&, std::string&) { return false; }
bool enlarge_textures(const fs::path&, Progress&, std::string&) { return true; }
#endif

}  // namespace ct2
