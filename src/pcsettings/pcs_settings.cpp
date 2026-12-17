// pcs_settings.cpp -- PC Settings registry: what each row reads, how a change
// applies (live where the runtime can, otherwise at the next start) and where
// it is saved. Everything is saved in the port's own files next to the
// executable, exactly where the launcher keeps them:
//   settings.toml  (video/audio/controller/system preferences)
//   keybinds.ini   (keyboard -> PlayStation buttons)
//   input.ini      (gamepad -> PlayStation buttons)
// Nothing here touches the game's own option byte (0x8006f090) or its memory
// card: the game's EVENT CUT and VIBRATION stay the game's business.
#include "pcs.h"

#include "config_loader.h"
#include "gpu_hd_textures.h"
#include "host_osd.h"
#include "host_overlay.h"
#include "internal_resolution.h"
#include "mod_plugins.h"
#include "psx_keybinds.h"
#include "psx_menu_host.h"
#include "psx_sdl.h"
#include "render_thread.h"
#if defined(RECOMP_LAUNCHER) && defined(__has_include)
#if __has_include("recomp_launcher.h")
#include "recomp_launcher.h"
#define PCS_HAS_LAUNCHER_ABI 1
#endif
#endif

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

extern "C" void psx_video_set_scanlines(int on, float strength);  // main.cpp
extern "C" int  psx_video_get_scanlines(float* strength);         // main.cpp
extern "C" void gl_renderer_set_post_shader(const char* path);    // gpu_gl_renderer.h; at once, "" = none
extern "C" int  psx_debug_window_size(int w, int h);              // main.cpp; drains render thread first
extern "C" int  psx_debug_display_aspect(int num, int den, int adaptive);   // main.cpp; every renderer, at once

namespace {

namespace fs = std::filesystem;
using PSXRecompV4::UserSettings;

/* ---- files ---------------------------------------------------------------- */
fs::path exe_dir() {
    static fs::path dir;
    if (!dir.empty()) return dir;
    if (const char* appimage = std::getenv("APPIMAGE"); appimage && *appimage) {
        dir = fs::path(appimage).parent_path();
    } else if (const char* base = SDL_GetBasePath(); base && *base) {
        dir = fs::path(base);
    } else {
        dir = fs::path(".");
    }
    return dir;
}
fs::path settings_path() { return exe_dir() / "settings.toml"; }
fs::path input_ini_path() { return exe_dir() / "input.ini"; }

UserSettings load() { return PSXRecompV4::load_user_settings(settings_path()); }
bool save(const UserSettings& s) {
    if (s.parse_error) return false;   /* never overwrite a file we could not read */
    /* The engine writes in place; a crash or full disk half-way would lose every setting. */
    fs::path part = settings_path();
    part += ".part";
    std::error_code ec;
    /* Its result does not cover the final flush: on a full disk the file is there but empty. */
    const bool written = PSXRecompV4::save_user_settings(part, s) && fs::file_size(part, ec) > 0 && !ec;
    if (written) fs::rename(part, settings_path(), ec);
    if (!written || ec) { std::error_code ignored; fs::remove(part, ignored); return false; }
    return true;
}

const PsxMenuHost* host() { return static_cast<const PsxMenuHost*>(pcs_host()); }

/* ---- choice labels ---------------------------------------------------------- */
const char* const kOffOnCaps[] = {"OFF", "ON"};
const char* const kOffOnText[] = {"Off", "On"};
const char* const kScreenCaps[] = {"WINDOW", "BORDERLESS", "FULLSCREEN"};
const char* const kScreenText[] = {"Window", "Borderless", "Fullscreen"};
/* The width, in steps of 320; the aspect gives the height. */
const char* const kScaleCaps[] = {"1X", "2X", "3X", "4X", "5X", "6X", "7X", "8X"};
const char* const kScaleText[] = {"1x", "2x", "3x", "4x", "5x", "6x", "7x", "8x"};
const char* const kAspectCaps[] = {"4:3", "16:9", "21:9", "32:9", "FIT WINDOW"};
const char* const kAspectText[] = {"4:3 (Original)", "16:9", "21:9", "32:9", "Fit Window"};
const char* const kAspectIds[] = {"4:3", "16:9", "21:9", "32:9", "fit"};
const struct { int num, den; } kAspects[] = {{4, 3}, {16, 9}, {21, 9}, {32, 9}, {16, 9}};   /* fit: the first window */
const int kAspectFit = 4;
const char* const kVsyncCaps[] = {"OFF", "ON", "ADAPTIVE"};
const char* const kVsyncText[] = {"Off", "On", "Adaptive"};
const int kVsyncValues[] = {0, 1, -1};
const char* const kCrtCaps[] = {"OFF", "CRT", "COMPOSITE", "TRINITRON"};
const char* const kCrtText[] = {"Off", "CRT", "Composite", "Trinitron"};
const char* const kCrtIds[] = {"raw", "crt", "composite", "trinitron"};
/* Files of this package: the engine reads the path from the game's folder at the next start. */
const char* const kShaderCaps[] = {"OFF", "SHARP", "VIVID", "FILM"};
const char* const kShaderText[] = {"Off", "Sharp", "Vivid", "Film"};
#define SHADER(name) "mods/bundled/ct2.pc-settings/1.0.0/shaders/" name ".pfx"
const char* const kShaderIds[] = {"", SHADER("sharp"), SHADER("vivid"), SHADER("film")};
const char* const kResCaps[] = {"1X", "2X", "3X", "4X", "5X", "6X", "8X", "AUTO"};
const char* const kResText[] = {"1x (Original)", "2x", "3x", "4x", "5x", "6x", "8x", "Automatic"};
const int kResScales[] = {1, 2, 3, 4, 5, 6, 8, 0};
const char* const kTexCaps[] = {"NEAREST", "BILINEAR", "STABLE", "XBR"};
const char* const kTexText[] = {"Nearest", "Bilinear", "Stable", "xBR"};
const char* const kTexIds[] = {"nearest", "bilinear", "stable", "xbr"};
const char* const kFmvCaps[] = {"NEAREST", "BILINEAR", "SHARP", "BICUBIC"};
const char* const kFmvText[] = {"Nearest", "Bilinear", "Sharp", "Bicubic"};
const char* const kFmvIds[] = {"nearest", "bilinear", "sharp", "bicubic"};
const char* const kDitherCaps[] = {"OFF", "ON", "FINE"};
const char* const kDitherText[] = {"Off", "On", "Fine"};
const char* const kDitherIds[] = {"off", "on", "fine"};
const char* const kAaCaps[] = {"OFF", "FXAA", "FXAA HQ"};
const char* const kAaText[] = {"Off", "FXAA", "FXAA (High)"};
const char* const kAaIds[] = {"off", "fxaa", "fxaa_hq"};
const char* const kRendererCaps[] = {"OPENGL", "SOFTWARE", "VULKAN"};
const char* const kRendererText[] = {"OpenGL", "Software", "Vulkan"};
const int kRendererValues[] = {1, 0, 2};
const char* const kDeviceCaps[] = {"KEYBOARD", "CONTROLLER"};
const char* const kDeviceText[] = {"Keyboard", "Controller"};

/* ---- registry ---------------------------------------------------------------- */
enum Store { ST_VIDEO, ST_EXTRA, ST_TYPED, ST_LAUNCHER };
struct Spec {
    int kind;                         // PcsValueKind
    int minimum, maximum, step;
    int count;
    const char* const* caps;
    const char* const* text;
    int restart;                      // applies only at the next start
    int def;                          // default (the runtime's baseline)
    const char* key;                  // settings.toml player-setting id, if any
};

#define TOGGLE(def, restart, key) {PCS_V_TOGGLE, 0, 1, 1, 2, kOffOnCaps, kOffOnText, restart, def, key}
#define CHOICE(caps, text, def, restart, key) \
    {PCS_V_CHOICE, 0, int(sizeof caps / sizeof caps[0]) - 1, 1, int(sizeof caps / sizeof caps[0]), caps, text, restart, def, key}
#define SLIDER(lo, hi, step, def, restart, key) {PCS_V_SLIDER, lo, hi, step, 0, nullptr, nullptr, restart, def, key}

const Spec kSpecs[PCS_S_COUNT] = {
    /* SCREEN_MODE */       CHOICE(kScreenCaps, kScreenText, 0, 0, nullptr),
    /* WINDOW_SIZE */       CHOICE(kScaleCaps, kScaleText, 3, 0, nullptr),
    /* ASPECT */            CHOICE(kAspectCaps, kAspectText, 0, 0, nullptr),   /* mods/state.toml, option of ct2.smooth */
    /* VSYNC */             CHOICE(kVsyncCaps, kVsyncText, 1, 0, nullptr),
    /* SMOOTHING */         TOGGLE(1, 1, "video.antialiasing"),
    /* CRT */               CHOICE(kCrtCaps, kCrtText, 0, 1, "video.crt_filter"),
    /* SCANLINES */         TOGGLE(0, 0, "video.scanlines"),
    /* SCANLINE_STRENGTH */ SLIDER(0, 100, 5, 50, 0, "video.scanline_strength"),
    /* SHADER */            CHOICE(kShaderCaps, kShaderText, 0, 0, "video.post_shader"),
    /* RESOLUTION */        CHOICE(kResCaps, kResText, 3, 0, nullptr),
    /* TEXTURE_FILTER */    CHOICE(kTexCaps, kTexText, 0, 1, "video.texture_filtering"),
    /* AI_TEXTURES */       TOGGLE(0, 1, nullptr),   /* mods/state.toml, the engine's own HD texture package */
    /* MOVIE_FILTER */      CHOICE(kFmvCaps, kFmvText, 0, 1, "video.fmv_filter"),
    /* DITHERING */         CHOICE(kDitherCaps, kDitherText, 1, 0, "video.dithering"),
    /* ANTIALIAS */         CHOICE(kAaCaps, kAaText, 0, 0, "video.antialiasing_mode"),
    /* PGXP */              TOGGLE(0, 1, "video.geometry_correction"),
    /* PERSPECTIVE */       TOGGLE(0, 1, "video.perspective_texturing"),
    /* MIPMAPS */           TOGGLE(0, 1, "video.texture_lod"),
    /* ANISOTROPY */        SLIDER(1, 16, 1, 1, 1, "video.anisotropic_filtering"),
    /* BLENDING */          TOGGLE(1, 1, "video.accurate_blending"),
    /* BLOOM */             SLIDER(0, 20, 1, 0, 1, "video.bloom"),
    /* RENDERER */          CHOICE(kRendererCaps, kRendererText, 0, 1, nullptr),
    /* RENDER_THREAD */     TOGGLE(1, 1, nullptr),   /* game.toml [video] render_thread = true */
    /* PRESENT_THREAD */    TOGGLE(1, 1, nullptr),
    /* SMOOTH */            TOGGLE(1, 0, nullptr),   /* mods/state.toml, option of ct2.smooth */
    /* SUPERSAMPLE */       SLIDER(1, 4, 1, 1, 1, "video.supersample"),
    /* FAST_BOOT */         TOGGLE(0, 1, "video.fast_boot"),
    /* VOLUME */            SLIDER(0, 100, 5, 100, 0, nullptr),
    /* ENHANCED_AUDIO */    TOGGLE(0, 1, "audio.spu_hq"),
    /* AUDIO_BUFFER */      SLIDER(30, 500, 10, 180, 1, "audio.buffer_ms"),
    /* INPUT_DEVICE */      CHOICE(kDeviceCaps, kDeviceText, 0, 0, nullptr),
    /* DEADZONE */          SLIDER(0, 100, 5, 10, 0, nullptr),
    /* MOUSE_SPEED */       SLIDER(5, 400, 5, 100, 0, nullptr),
    /* MOUSE_CAPTURE */     TOGGLE(1, 0, nullptr),
    /* REWIND */            TOGGLE(0, 1, "video.rewind"),
};

int g_boot[PCS_S_COUNT];
int g_value[PCS_S_COUNT];       /* what the menu shows (the saved value) */
bool g_pending[PCS_S_COUNT];    /* saved, but this session runs another value */
bool g_inited = false;
/* The session started with Automatic resolution. Only then did the GL
 * backend allocate the levels dynamic resolution steps between, so a live
 * change into Automatic sets the scale now but steps only after a restart. */
bool g_boot_auto_res = false;
bool g_vulkan = false;
/* Enlarged textures are on the screen. The half-way pictures cannot show them, so Smooth Motion would flicker. */
bool g_ai_textures = false;
const char kHdPackage[] = "psx.enhancement.hd-textures", kHdFeature[] = "hd-textures";
PsxHostVideoSettings g_video{};
bool g_video_dirty = false;
int g_window_scale_post = 0;
bool g_aspect_post = false;
bool g_aa_post = false, g_dither_post = false, g_launcher_post = false;
bool g_scanlines_post = false, g_bindings_reload = false;

/* ---- helpers ------------------------------------------------------------------ */
std::string extra(const UserSettings& s, const char* key) {
    auto it = s.extra_player_settings.find(key);
    return it == s.extra_player_settings.end() ? std::string() : it->second;
}
int index_of(const char* const* ids, int n, const std::string& v, int def) {
    for (int i = 0; i < n; ++i) if (v == ids[i]) return i;
    return def;
}
int parse_bool(const std::string& v, int def) {
    if (v == "true") return 1;
    if (v == "false") return 0;
    return def;
}
std::string number_text(double v) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", v);
    return buf;
}

/* The game window (the runtime opens one). */
SDL_Window* game_window() {
    int n = 0;
    SDL_Window** wins = SDL_GetWindows(&n);
    SDL_Window* w = wins && n > 0 ? wins[0] : nullptr;
    SDL_free(wins);
    return w;
}

/* Window Size choice (0 = 1x .. 3x = 4x) of the window as it is now, or -1. */
int window_size_now() {
    SDL_Window* win = game_window();
    int w = 0, h = 0;
    if (!win || !SDL_GetWindowSize(win, &w, &h) || w <= 0) return -1;
    return std::clamp((w + 160) / 320, 1, 8) - 1;
}

/* Largest Window Size choice whose window, frame included, fits the usable
 * area of the screen the game is on. */
int window_size_max() {
    SDL_Window* win = game_window();
    const SDL_DisplayID d = win ? SDL_GetDisplayForWindow(win) : SDL_GetPrimaryDisplay();
    SDL_Rect r{};
    /* psx_sdl.h keeps the SDL2 convention here: 0 means success. */
    if (!d || psx_sdl_get_display_usable_bounds(d, &r) != 0 || r.w <= 0 || r.h <= 0) return 3;
    int top = 0, left = 0, bottom = 0, right = 0;
    if (win) (void)SDL_GetWindowBordersSize(win, &top, &left, &bottom, &right);
    int best = 0;
    const auto a = kAspects[g_value[PCS_S_ASPECT]];
    for (int scale = 2; scale <= 8; ++scale)
        if (scale * 320 + left + right <= r.w && scale * 320 * a.den / a.num + top + bottom <= r.h) best = scale - 1;
    return best;
}

/* A setting's default; Window Size's is the largest that fits the screen. */
int spec_default(int id) {
    if (id == PCS_S_WINDOW_SIZE) return std::min(kSpecs[id].def, window_size_max());
    return kSpecs[id].def;
}

int video_resolution_index(int ir) {
    if (psx_ir_is_auto(ir)) return 7;
    for (int i = 0; i < 7; ++i) if (ir == PSX_IR_SCALE(kResScales[i])) return i;
    if (ir == PSX_IR_NATIVE) return 0;
    return -1;
}

/* Not called "aspect" there: the engine acts on an option of that name itself, and differently. */
int saved_aspect() {
    char id[16] = "";
    (void)psx_mod_option_value("ct2.smooth", "smooth", "shape", id, sizeof id);
    return index_of(kAspectIds, 5, id, 0);
}

/* The value a setting has in a settings.toml (or the baseline when unset). */
int read_saved(int id, const UserSettings& s) {
    const Spec& sp = kSpecs[id];
    std::string v = sp.key ? extra(s, sp.key) : std::string();
    switch (id) {
    case PCS_S_SCREEN_MODE: return s.has_fullscreen ? std::clamp(s.fullscreen, 0, 2) : sp.def;
    case PCS_S_WINDOW_SIZE:
        return s.has_window_width ? std::clamp((s.window_width + 160) / 320, 1, 8) - 1 : sp.def;
    case PCS_S_ASPECT: return saved_aspect();
    case PCS_S_VSYNC:
        if (!s.has_vsync) return sp.def;
        for (int i = 0; i < 3; ++i) if (kVsyncValues[i] == s.vsync) return i;
        return sp.def;
    case PCS_S_CRT: return index_of(kCrtIds, 4, v, sp.def);
    case PCS_S_SHADER: return index_of(kShaderIds, 4, v, sp.def);
    case PCS_S_SCANLINE_STRENGTH:
        return v.empty() ? sp.def : std::clamp(int(std::lround(std::atof(v.c_str()) * 100.0)), 0, 100);
    case PCS_S_RESOLUTION: {
        if (parse_bool(extra(s, "video.dynamic_resolution"), 0)) return 7;
        v = extra(s, "video.internal_resolution");
        int ir = 0;
        if (v.empty() || !psx_ir_parse(v.c_str(), &ir)) return sp.def;
        const int idx = video_resolution_index(ir);
        return idx >= 0 ? idx : sp.def;
    }
    case PCS_S_TEXTURE_FILTER: return index_of(kTexIds, 4, v, sp.def);
    case PCS_S_AI_TEXTURES: return psx_mod_feature_selected(kHdPackage, kHdFeature);
    case PCS_S_MOVIE_FILTER: return index_of(kFmvIds, 4, v, sp.def);
    case PCS_S_DITHERING: return index_of(kDitherIds, 3, v, sp.def);
    case PCS_S_ANTIALIAS: return index_of(kAaIds, 3, v, sp.def);
    case PCS_S_MIPMAPS: return v.empty() ? sp.def : v == "mipmap";
    case PCS_S_ANISOTROPY: return v.empty() ? sp.def : std::clamp(std::atoi(v.c_str()), 1, 16);
    case PCS_S_BLOOM:
        return v.empty() ? sp.def : std::clamp(int(std::lround(std::atof(v.c_str()) * 10.0)), 0, 20);
    case PCS_S_RENDERER:
        if (!s.has_renderer) return sp.def;
        for (int i = 0; i < 3; ++i) if (kRendererValues[i] == s.renderer) return i;
        return sp.def;
    case PCS_S_RENDER_THREAD: return s.has_render_thread ? s.render_thread : sp.def;
    case PCS_S_PRESENT_THREAD: return s.has_present_thread ? s.present_thread : sp.def;
    case PCS_S_SMOOTH: {     /* this session's start value: settings.toml has no key the engine leaves alone */
        char on[8] = "";
        return !(psx_mod_option_value("ct2.smooth", "smooth", "on", on, sizeof on) && !std::strcmp(on, "false"));
    }
    case PCS_S_SUPERSAMPLE: return v.empty() ? sp.def : std::clamp(int(std::lround(std::atof(v.c_str()))), 1, 4);
    case PCS_S_FAST_BOOT: return s.has_fast_boot ? s.fast_boot : sp.def;
    case PCS_S_VOLUME: return s.has_volume ? std::clamp(s.volume, 0, 100) : sp.def;
    case PCS_S_AUDIO_BUFFER: return v.empty() ? sp.def : std::clamp(std::atoi(v.c_str()), 30, 500);
    case PCS_S_INPUT_DEVICE:
        if (!s.has_p_device[0] || s.p_device[0].empty()) return sp.def;
        /* "mouse": a mouse-only seat from an earlier build. */
        return s.p_device[0] == "keyboard" || s.p_device[0] == "mouse" ? 0 : 1;
    case PCS_S_DEADZONE:
        return s.has_p_deadzone[0] ? std::clamp((s.p_deadzone[0] * 100 + 16383) / 32767, 0, 100) : sp.def;
    case PCS_S_MOUSE_SPEED:
        return s.has_mouse_sensitivity ? std::clamp(int(std::lround(s.mouse_sensitivity * 100.0)), 5, 400) : sp.def;
    case PCS_S_MOUSE_CAPTURE: return s.has_mouse_capture ? s.mouse_capture : sp.def;
    default:
        if (sp.kind == PCS_V_TOGGLE) return v.empty() ? sp.def : parse_bool(v, sp.def);
        return sp.def;
    }
}

/* Write one value into a settings object. value = -1 removes a player
 * setting (back to the game's baseline). */
void write_saved(int id, int value, UserSettings& s) {
    const Spec& sp = kSpecs[id];
    const bool reset = value < 0;
    auto put = [&](const char* key, const std::string& v) {
        if (reset) s.extra_player_settings.erase(key);
        else s.extra_player_settings[key] = v;
    };
    switch (id) {
    case PCS_S_SCREEN_MODE: s.has_fullscreen = !reset; s.fullscreen = reset ? 0 : value; return;
    case PCS_S_WINDOW_SIZE:
        s.has_window_width = !reset;
        s.window_width = (reset ? spec_default(id) + 1 : value + 1) * 320;
        return;
    case PCS_S_ASPECT:
        (void)psx_mod_feature_set_option("ct2.smooth", "smooth", "shape", kAspectIds[reset ? 0 : value]);
        (void)psx_mod_save_selection();
        return;
    case PCS_S_VSYNC: s.has_vsync = !reset; s.vsync = kVsyncValues[reset ? sp.def : value]; return;
    case PCS_S_CRT: put(sp.key, kCrtIds[value < 0 ? 0 : value]); return;
    case PCS_S_SHADER: put(sp.key, kShaderIds[value < 0 ? 0 : value]); return;
    case PCS_S_SCANLINE_STRENGTH: put(sp.key, number_text(value / 100.0)); return;
    case PCS_S_RESOLUTION:
        if (reset) { s.extra_player_settings.erase("video.internal_resolution");
                     s.extra_player_settings.erase("video.dynamic_resolution"); return; }
        if (value == 7) {
            /* Automatic is Match display with dynamic resolution, as it is
             * live; saving only the dynamic flag would start the next session
             * with the old fixed scale as its ceiling. */
            s.extra_player_settings["video.internal_resolution"] = "auto";
            s.extra_player_settings["video.dynamic_resolution"] = "true";
            return;
        }
        s.extra_player_settings["video.dynamic_resolution"] = "false";
        s.extra_player_settings["video.internal_resolution"] = psx_ir_id_for(PSX_IR_SCALE(kResScales[value]));
        return;
    case PCS_S_TEXTURE_FILTER: put(sp.key, kTexIds[value < 0 ? 0 : value]); return;
    case PCS_S_AI_TEXTURES:     /* show the enlarged ones and collect the others for the launcher */
        (void)psx_mod_feature_set_option(kHdPackage, kHdFeature, "replacements", "true");
        (void)psx_mod_feature_set_option(kHdPackage, kHdFeature, "dump", "true");
        (void)psx_mod_feature_enable(kHdPackage, kHdFeature, value > 0);
        (void)psx_mod_save_selection();
        return;
    case PCS_S_MOVIE_FILTER: put(sp.key, kFmvIds[value < 0 ? 0 : value]); return;
    case PCS_S_DITHERING: put(sp.key, kDitherIds[value < 0 ? 0 : value]); return;
    case PCS_S_ANTIALIAS: put(sp.key, kAaIds[value < 0 ? 0 : value]); return;
    case PCS_S_MIPMAPS: put(sp.key, value > 0 ? "mipmap" : "off"); return;
    case PCS_S_ANISOTROPY: case PCS_S_AUDIO_BUFFER: put(sp.key, std::to_string(value)); return;
    case PCS_S_BLOOM: put(sp.key, number_text(value / 10.0)); return;
    case PCS_S_SUPERSAMPLE: put(sp.key, std::to_string(value)); return;
    case PCS_S_RENDERER: s.has_renderer = !reset; s.renderer = kRendererValues[reset ? sp.def : value]; return;
    case PCS_S_RENDER_THREAD: s.has_render_thread = !reset; s.render_thread = value > 0; return;
    case PCS_S_PRESENT_THREAD: s.has_present_thread = !reset; s.present_thread = value > 0; return;
    case PCS_S_SMOOTH:
        (void)psx_mod_feature_set_option("ct2.smooth", "smooth", "on", value == 0 ? "false" : "true");
        (void)psx_mod_save_selection();
        return;
    case PCS_S_FAST_BOOT: s.has_fast_boot = !reset; s.fast_boot = value > 0; return;
    case PCS_S_VOLUME: s.has_volume = !reset; s.volume = reset ? 100 : value; return;
    case PCS_S_INPUT_DEVICE:
        s.has_p_device[0] = !reset;
        s.p_device[0] = (reset ? sp.def : value) == 0 ? "keyboard" : "gamepad";
        return;
    case PCS_S_DEADZONE:
        s.has_p_deadzone[0] = !reset;
        s.p_deadzone[0] = (reset ? sp.def : value) * 32767 / 100;
        return;
    case PCS_S_MOUSE_SPEED: s.has_mouse_sensitivity = !reset; s.mouse_sensitivity = (reset ? 100 : value) / 100.0; return;
    case PCS_S_MOUSE_CAPTURE: s.has_mouse_capture = !reset; s.mouse_capture = reset ? true : value > 0; return;
    default:
        if (sp.key && sp.kind == PCS_V_TOGGLE) put(sp.key, value > 0 ? "true" : "false");
        return;
    }
}

bool renderer_is_gl() { return kRendererValues[g_value[PCS_S_RENDERER]] == 1; }

/* ---- input.ini (gamepad map) ---------------------------------------------------- */
const char* const kPadKeys[PCS_BTN_COUNT] = {
    "up", "down", "left", "right", "cross", "circle", "square", "triangle",
    "l1", "r1", "l2", "r2", "l3", "r3", "start", "select"};
const char* const kPadDefaults[PCS_BTN_COUNT] = {
    "dpup", "dpdown", "dpleft", "dpright", "a", "b", "x", "y",
    "leftshoulder", "rightshoulder", "lefttrigger", "righttrigger",
    "leftstick", "rightstick", "start", "back"};

std::string trim(const std::string& s) {
    const auto b = s.find_first_not_of(" \t\r");
    if (b == std::string::npos) return std::string();
    const auto e = s.find_last_not_of(" \t\r");
    return s.substr(b, e - b + 1);
}

/* The [mapping] value for a pad button, or the runtime default. */
std::string pad_mapping(int button) {
    std::ifstream in(input_ini_path());
    std::string line, section;
    while (in && std::getline(in, line)) {
        const std::string t = trim(line);
        if (t.empty() || t[0] == ';' || t[0] == '#') continue;
        if (t[0] == '[') { section = t; continue; }
        if (section != "[mapping]") continue;
        const auto eq = t.find('=');
        if (eq == std::string::npos) continue;
        if (trim(t.substr(0, eq)) == kPadKeys[button]) return trim(t.substr(eq + 1));
    }
    return kPadDefaults[button];
}

/* Replace [mapping] key = value lines, keeping every other line of the file. */
bool pad_mapping_write(const std::vector<std::pair<int, std::string>>& edits) {
    std::vector<std::string> lines;
    {
        std::ifstream in(input_ini_path());
        std::string line;
        while (in && std::getline(in, line)) lines.push_back(line);
    }
    if (lines.empty()) {
        lines = {"; PSXRecomp input mapping (written by PC Settings).", "[controller]",
                 "enabled = true", "", "[mapping]"};
        for (int b = 0; b < PCS_BTN_COUNT; ++b)
            lines.push_back(std::string(kPadKeys[b]) + " = " + kPadDefaults[b]);
    }
    for (const auto& edit : edits) {
        std::string section;
        int mapping_end = -1;
        bool done = false;
        for (size_t i = 0; i < lines.size() && !done; ++i) {
            const std::string t = trim(lines[i]);
            if (!t.empty() && t[0] == '[') { section = t; continue; }
            if (section != "[mapping]") continue;
            mapping_end = int(i);
            const auto eq = t.find('=');
            if (eq != std::string::npos && trim(t.substr(0, eq)) == kPadKeys[edit.first]) {
                lines[i] = std::string(kPadKeys[edit.first]) + " = " + edit.second;
                done = true;
            }
        }
        if (done) continue;
        if (mapping_end < 0) { lines.push_back("[mapping]"); mapping_end = int(lines.size()) - 1; }
        lines.insert(lines.begin() + mapping_end + 1,
                     std::string(kPadKeys[edit.first]) + " = " + edit.second);
    }
    const fs::path tmp = input_ini_path().string() + ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) return false;
        for (const auto& l : lines) out << l << "\n";
        if (!out) return false;
    }
    std::error_code ec;
    fs::rename(tmp, input_ini_path(), ec);
    return !ec;
}

/* ---- names ------------------------------------------------------------------------ */
/* Keys whose SDL names use characters the big title font does not have. */
struct KeyWord { int sc; const char* caps; };
const KeyWord kKeyWords[] = {
    {SDL_SCANCODE_APOSTROPHE, "QUOTE"}, {SDL_SCANCODE_COMMA, "COMMA"},
    {SDL_SCANCODE_PERIOD, "PERIOD"}, {SDL_SCANCODE_SEMICOLON, "SEMICOLON"},
    {SDL_SCANCODE_LEFTBRACKET, "L BRACKET"}, {SDL_SCANCODE_RIGHTBRACKET, "R BRACKET"},
    {SDL_SCANCODE_BACKSLASH, "BACKSLASH"}, {SDL_SCANCODE_EQUALS, "EQUALS"},
    {SDL_SCANCODE_GRAVE, "GRAVE"}, {SDL_SCANCODE_MINUS, "MINUS"},
    {SDL_SCANCODE_SLASH, "SLASH"}, {SDL_SCANCODE_KP_PERIOD, "PAD PERIOD"},
    {SDL_SCANCODE_KP_PLUS, "PAD PLUS"}, {SDL_SCANCODE_KP_MINUS, "PAD MINUS"},
    {SDL_SCANCODE_KP_MULTIPLY, "PAD TIMES"}, {SDL_SCANCODE_KP_DIVIDE, "PAD DIVIDE"},
    {SDL_SCANCODE_RETURN, "ENTER"}, {SDL_SCANCODE_KP_ENTER, "PAD ENTER"},
    {SDL_SCANCODE_LSHIFT, "L SHIFT"}, {SDL_SCANCODE_RSHIFT, "R SHIFT"},
    {SDL_SCANCODE_LCTRL, "L CTRL"}, {SDL_SCANCODE_RCTRL, "R CTRL"},
    {SDL_SCANCODE_LALT, "L ALT"}, {SDL_SCANCODE_RALT, "R ALT"},
    {SDL_SCANCODE_UNKNOWN, "NONE"},
};

void key_name(int sc, int caps, char* out, int cap) {
    if (sc == SDL_SCANCODE_UNKNOWN) { std::snprintf(out, size_t(cap), "%s", caps ? "NONE" : "None"); return; }
    if (PSXKB_IS_MOUSE_SC(sc)) {
        std::snprintf(out, size_t(cap), caps ? "MOUSE %d" : "Mouse %d", sc - PSXKB_MOUSE_SC_BASE);
        return;
    }
    if (caps)
        for (const auto& k : kKeyWords)
            if (k.sc == sc) { std::snprintf(out, size_t(cap), "%s", k.caps); return; }
    const char* name = SDL_GetScancodeName(SDL_Scancode(sc));
    if (!name || !*name) { std::snprintf(out, size_t(cap), caps ? "KEY %d" : "Key %d", sc); return; }
    if (!caps) {
        /* The Pause Menu font is ASCII only (plus button symbols). */
        if (pcs_pause_font_supports(name)) std::snprintf(out, size_t(cap), "%s", name);
        else std::snprintf(out, size_t(cap), "Key %d", sc);
        return;
    }
    std::string up;
    for (const char* p = name; *p; ++p) up += char(std::toupper((unsigned char)*p));
    if (up.rfind("KEYPAD ", 0) == 0) up = "PAD " + up.substr(7);
    if (!pcs_big_font_supports(up.c_str())) up = "KEY " + std::to_string(sc);
    std::snprintf(out, size_t(cap), "%s", up.c_str());
}

void pad_name(const std::string& token_list, int caps, char* out, int cap,
              int style = pcs_input_pad_style()) {
    std::string token = trim(token_list.substr(0, token_list.find(',')));
    const bool more = token_list.find(',') != std::string::npos;
    struct Name { const char* token; const char* ps; const char* xbox; const char* nin; };
    static const Name kNames[] = {
        {"a", "CROSS", "A", "B"}, {"b", "CIRCLE", "B", "A"}, {"x", "SQUARE", "X", "Y"},
        {"y", "TRIANGLE", "Y", "X"}, {"leftshoulder", "L1", "LB", "L"},
        {"rightshoulder", "R1", "RB", "R"}, {"lefttrigger", "L2", "LT", "ZL"},
        {"righttrigger", "R2", "RT", "ZR"}, {"leftstick", "L3", "LS", "L STICK"},
        {"rightstick", "R3", "RS", "R STICK"}, {"start", "START", "MENU", "PLUS"},
        {"back", "SELECT", "VIEW", "MINUS"}, {"guide", "PS", "GUIDE", "HOME"},
        {"dpup", "UP", "UP", "UP"}, {"dpdown", "DOWN", "DOWN", "DOWN"},
        {"dpleft", "LEFT", "LEFT", "LEFT"}, {"dpright", "RIGHT", "RIGHT", "RIGHT"},
        {"leftx-", "L STICK LEFT", "L STICK LEFT", "L STICK LEFT"},
        {"leftx+", "L STICK RIGHT", "L STICK RIGHT", "L STICK RIGHT"},
        {"lefty-", "L STICK UP", "L STICK UP", "L STICK UP"},
        {"lefty+", "L STICK DOWN", "L STICK DOWN", "L STICK DOWN"},
        {"rightx-", "R STICK LEFT", "R STICK LEFT", "R STICK LEFT"},
        {"rightx+", "R STICK RIGHT", "R STICK RIGHT", "R STICK RIGHT"},
        {"righty-", "R STICK UP", "R STICK UP", "R STICK UP"},
        {"righty+", "R STICK DOWN", "R STICK DOWN", "R STICK DOWN"},
    };
    std::string bare = token;
    if (!bare.empty() && (bare.back() == '+' ) && bare.find("trigger") != std::string::npos) bare.pop_back();
    std::string label;
    for (const auto& n : kNames)
        if (bare == n.token)
            label = style == PCS_PAD_XBOX ? n.xbox : style == PCS_PAD_NINTENDO ? n.nin : n.ps;
    if (label.empty()) {
        for (char c : token) label += char(std::toupper((unsigned char)c));
        if (!pcs_big_font_supports(label.c_str())) label = "OTHER";
    }
    if (more) label += " +";
    if (!caps) {
        /* Mixed case for the Pause Menu font: "L STICK UP" -> "L Stick Up";
         * short button names stay as printed on the pads (L1, LB, ZR, PS). */
        size_t w = 0;
        while (w < label.size()) {
            size_t e = label.find(' ', w);
            if (e == std::string::npos) e = label.size();
            const std::string word = label.substr(w, e - w);
            if (word.size() > 2 || word == "UP")
                for (size_t i = w + 1; i < e; ++i)
                    label[i] = char(std::tolower((unsigned char)label[i]));
            w = e + 1;
        }
    } else if (more) {
        label.resize(label.size() - 2);   /* the big font has no '+' */
    }
    std::snprintf(out, size_t(cap), "%s", label.c_str());
}

}  // namespace

/* ======================================================================== */
extern "C" {

int pcs_settings_validate(int caps, char* out, int cap) {
    int bad = 0;
    /* Pause style: binding names get PCS_PAUSE_BIND_CELLS cells, reasons
     * the bottom line. */
    int max_cells = 0;
    auto check = [&](const std::string& text) {
        if (caps ? pcs_big_font_supports(text.c_str())
                 : pcs_pause_font_supports(text.c_str()) &&
                       (max_cells <= 0 || pcs_pause_text_cells(text.c_str()) <= max_cells)) return;
        ++bad;
        const size_t n = std::strlen(out);
        if (int(n) < cap - 1)
            std::snprintf(out + n, size_t(cap - int(n)), "%s\"%s\"", n ? "," : "", text.c_str());
    };
    char buf[96];
    for (int id = 0; id < PCS_S_COUNT; ++id) {
        const Spec& sp = kSpecs[id];
        const char* const* labels = caps ? sp.caps : sp.text;
        for (int v = 0; labels && v < sp.count; ++v) check(labels[v]);
        if (sp.kind == PCS_V_SLIDER)
            for (int v = sp.minimum; v <= sp.maximum; v += sp.step) check(std::to_string(v));
        max_cells = PCS_PAUSE_ROW_CELLS - 1;
        if (const char* why = pcs_setting_disabled_reason(id, caps)) check(why);
        max_cells = 0;
    }
    max_cells = PCS_PAUSE_BIND_CELLS;
    for (int sc = 0; sc < SDL_SCANCODE_COUNT; ++sc) {
        key_name(sc, caps, buf, sizeof buf);
        check(buf);
    }
    for (int m = 1; m <= 5; ++m) {
        key_name(PSXKB_MOUSE_SC(m), caps, buf, sizeof buf);
        check(buf);
    }
    static const char* const kTokens[] = {
        "a", "b", "x", "y", "leftshoulder", "rightshoulder", "lefttrigger", "righttrigger",
        "leftstick", "rightstick", "start", "back", "guide", "dpup", "dpdown", "dpleft",
        "dpright", "leftx-", "leftx+", "lefty-", "lefty+", "rightx-", "rightx+", "righty-",
        "righty+", "lefttrigger+", "righttrigger+", "misc1", "paddle1", "touchpad", "a, b"};
    for (int style = 0; style < 3; ++style)
        for (const char* t : kTokens) {
            pad_name(t, caps, buf, sizeof buf, style);
            check(buf);
        }
    return bad;
}

/* Read back the session's live state. Runtime hotkeys (Alt+Enter, F6) can
 * change these outside the menu, so stale copies must never be sent back to
 * video_apply. Restart-only fields are left alone: g_video carries the
 * player's saved choices for those until the next start. */
static void refresh_live_values(void) {
    PsxHostVideoSettings cur{};
    psx_video_current(&cur);
    g_video.fullscreen = cur.fullscreen;
    g_video.vsync = cur.vsync;
    g_video.internal_resolution = cur.internal_resolution;
    g_value[PCS_S_SCREEN_MODE] = std::clamp(cur.fullscreen, 0, 2);
    for (int i = 0; i < 3; ++i)
        if (kVsyncValues[i] == cur.vsync) { g_value[PCS_S_VSYNC] = i; break; }
    const int idx = video_resolution_index(cur.internal_resolution);
    if (idx >= 0) g_value[PCS_S_RESOLUTION] = idx;
    g_value[PCS_S_VOLUME] = host_volume_get();
    float strength = 0.f;
    g_value[PCS_S_SCANLINES] = psx_video_get_scanlines(&strength) ? 1 : 0;
    g_value[PCS_S_SCANLINE_STRENGTH] = std::clamp(int(std::lround(strength * 100.f)), 0, 100);
    if (g_value[PCS_S_SCREEN_MODE] == 0) {
        const int size = window_size_now();
        if (size >= 0) g_value[PCS_S_WINDOW_SIZE] = size;
    }
    for (int i = 0; i < PCS_S_COUNT; ++i)
        if (!kSpecs[i].restart) g_boot[i] = g_value[i];
}

void pcs_settings_start(void) {
    const int aspect = saved_aspect();
    (void)psx_mod_set_fixed_display_aspect(kAspects[aspect].num, kAspects[aspect].den);
    if (aspect == kAspectFit) (void)psx_mod_set_adaptive_display_aspect(0, 0);
}

void pcs_settings_init(void) {
    if (g_inited) return;
    g_inited = true;
    const UserSettings s = load();
    psx_video_current(&g_video);
    for (int i = 0; i < PCS_S_COUNT; ++i) g_value[i] = g_boot[i] = read_saved(i, s);
    refresh_live_values();
    g_boot_auto_res = g_value[PCS_S_RESOLUTION] == 7;
    GpuHdTextureDiag hd{};
    gpu_hd_textures_get_diag(&hd);
    g_ai_textures = hd.replacements && hd.replacement_count && renderer_is_gl();
    ct2_smooth_enable(g_value[PCS_S_SMOOTH] && !g_ai_textures);
}

int pcs_setting_info(int id, PcsValueInfo* out) {
    if (id < 0 || id >= PCS_S_COUNT || !out) return 0;
    const Spec& sp = kSpecs[id];
    out->kind = sp.kind;
    out->minimum = sp.minimum;
    out->maximum = sp.maximum;
    out->step = sp.step;
    out->count = sp.count;
    out->caps = sp.caps;
    out->text = sp.text;
    out->restart = sp.restart;
    if (id == PCS_S_RENDERER && !g_vulkan) { out->count = 2; out->maximum = 1; }
    if (id == PCS_S_WINDOW_SIZE) {
        /* Offer only the sizes that fit the screen. */
        out->maximum = window_size_max();
        out->count = out->maximum + 1;
    }
    return 1;
}

/* Pages opening: read back live state that can change outside the menu
 * (window resizing, fullscreen/scanline hotkeys, runtime-picked size). */
void pcs_settings_sync_live(void) {
    if (!g_inited) return;
    refresh_live_values();
}

int pcs_setting_get(int id) {
    if (id == PCS_S_SMOOTH && g_ai_textures) return 0;      /* what runs; the player's own choice stays in g_value */
    return id >= 0 && id < PCS_S_COUNT ? g_value[id] : 0;
}
int pcs_setting_default(int id) { return id >= 0 && id < PCS_S_COUNT ? spec_default(id) : 0; }

int pcs_setting_enabled(int id) {
    const PsxMenuHost* h = host();
    switch (id) {
    case PCS_S_WINDOW_SIZE: return g_value[PCS_S_SCREEN_MODE] == 0;
    case PCS_S_SCANLINE_STRENGTH: return g_value[PCS_S_SCANLINES] != 0;
    case PCS_S_SHADER: case PCS_S_AI_TEXTURES: return renderer_is_gl();
    case PCS_S_PERSPECTIVE: return g_value[PCS_S_PGXP] != 0;
    case PCS_S_ANISOTROPY: return g_value[PCS_S_MIPMAPS] != 0;
    case PCS_S_RENDER_THREAD: return renderer_is_gl();
    case PCS_S_PRESENT_THREAD: return renderer_is_gl() && g_value[PCS_S_RENDER_THREAD];
    case PCS_S_SMOOTH: return kRendererValues[g_value[PCS_S_RENDERER]] != 0 && !g_ai_textures;
    case PCS_S_SUPERSAMPLE: return g_value[PCS_S_RESOLUTION] == 7;
    }
    (void)h;
    return 1;
}

const char* pcs_setting_disabled_reason(int id, int caps) {
    switch (id) {
    case PCS_S_WINDOW_SIZE: return caps ? "WINDOW MODE ONLY" : "Only in Window mode.";
    case PCS_S_SCANLINE_STRENGTH: return caps ? "TURN ON SCANLINES" : "Turn on Scanlines first.";
    case PCS_S_PERSPECTIVE: return caps ? "TURN ON PGXP" : "Turn on Wobble Fix first.";
    case PCS_S_ANISOTROPY: return caps ? "TURN ON MIPMAPS" : "Turn on Mipmaps first.";
    case PCS_S_SHADER: case PCS_S_AI_TEXTURES: case PCS_S_RENDER_THREAD: return caps ? "OPENGL ONLY" : "OpenGL renderer only.";
    case PCS_S_PRESENT_THREAD: return caps ? "NEEDS RENDER THREAD" : "Turn on Render Thread first.";
    case PCS_S_SMOOTH:
        if (g_ai_textures) return caps ? "OFF WITH AI TEXTURES" : "Off while AI Textures is on.";
        return caps ? "OPENGL OR VULKAN ONLY" : "OpenGL or Vulkan only.";
    case PCS_S_SUPERSAMPLE: return caps ? "NEEDS AUTOMATIC SCALE" : "Needs Automatic scale.";
    }
    return nullptr;
}

int pcs_setting_pending_restart(int id) {
    return id >= 0 && id < PCS_S_COUNT && g_pending[id];
}

int pcs_any_restart_pending(void) {
    for (int i = 0; i < PCS_S_COUNT; ++i) if (pcs_setting_pending_restart(i)) return 1;
    return g_bindings_reload && !host();
}

/* Apply a value: save it first, then make it live where the runtime can. */
int pcs_setting_set(int id, int value) {
    if (id < 0 || id >= PCS_S_COUNT) return PCS_SET_REFUSED;
    PcsValueInfo info;
    pcs_setting_info(id, &info);
    if (info.kind == PCS_V_SLIDER) value = std::clamp(value, info.minimum, info.maximum);
    else if (value < 0 || value >= info.count) return PCS_SET_REFUSED;
    if (!pcs_setting_enabled(id)) return PCS_SET_REFUSED;

    /* Persist before touching live state; a parse error or read-only file
     * must leave both the running session and the menu untouched. */
    UserSettings s = load();
    if (s.parse_error) return PCS_SET_REFUSED;
    write_saved(id, value, s);
    if (!save(s)) return PCS_SET_REFUSED;

    const PsxMenuHost* h = host();
    bool live = !kSpecs[id].restart;
    switch (id) {
    /* Video fields go through the runtime's live video path, which also saves
     * them to settings.toml (applied at the next frame boundary). */
    case PCS_S_SCREEN_MODE: g_video.fullscreen = value; g_video_dirty = true; break;
    case PCS_S_VSYNC: g_video.vsync = kVsyncValues[value]; g_video_dirty = true; break;
    case PCS_S_RESOLUTION:
        g_video.internal_resolution = value == 7 ? PSX_IR_AUTO : PSX_IR_SCALE(kResScales[value]);
        g_video_dirty = true;
        break;
    case PCS_S_RENDERER: g_video.renderer = kRendererValues[value]; g_video_dirty = true; break;
    case PCS_S_RENDER_THREAD: g_video.render_thread = value; g_video_dirty = true; break;
    case PCS_S_PRESENT_THREAD: g_video.present_thread = value; g_video_dirty = true; break;
    case PCS_S_WINDOW_SIZE: g_window_scale_post = value + 1; break;
    case PCS_S_ASPECT: g_aspect_post = true; break;
    case PCS_S_SCANLINES: case PCS_S_SCANLINE_STRENGTH: g_scanlines_post = true; break;
    case PCS_S_ANTIALIAS: live = h != nullptr; g_aa_post = live; break;
    case PCS_S_DITHERING: live = h != nullptr; g_dither_post = live; break;
    case PCS_S_SHADER: gl_renderer_set_post_shader(kShaderIds[value]); break;
    case PCS_S_VOLUME: break;
    case PCS_S_SMOOTH: ct2_smooth_enable(value); break;
    case PCS_S_INPUT_DEVICE: case PCS_S_DEADZONE:
#if defined(PCS_HAS_LAUNCHER_ABI)
        live = h && h->launcher_settings_get && h->launcher_settings_apply;
#else
        live = false;
#endif
        g_launcher_post = live;
        break;
    }
    g_value[id] = value;
    if (kSpecs[id].restart) {
        g_pending[id] = value != g_boot[id];
    } else if (live) {
        g_boot[id] = value;          /* the session now runs with it */
        g_pending[id] = false;
    } else {
        g_pending[id] = value != g_boot[id];
    }
    if (id == PCS_S_RESOLUTION) g_pending[id] = value == 7 && !g_boot_auto_res;
    if (id == PCS_S_VOLUME) host_volume_set(value);
    return g_pending[id] ? PCS_SET_RESTART : PCS_SET_LIVE;
}

void pcs_settings_reset(const int* ids, int count) {
    std::vector<int> restart_resets;
    for (int i = 0; i < count; ++i) {
        const int id = ids[i];
        if (id < 0 || id >= PCS_S_COUNT) continue;
        /* Live fields: set through the normal path so they apply now. */
        if (!kSpecs[id].restart && id != PCS_S_ANTIALIAS && id != PCS_S_DITHERING) {
            const int def = spec_default(id);
            if (g_value[id] != def) {
                /* An earlier reset on the page can have greyed this one out
                 * (Scanlines off greys Scanline Depth): store it anyway. */
                if (pcs_setting_enabled(id)) {
                    (void)pcs_setting_set(id, def);
                } else {
                    UserSettings t = load();
                    if (!t.parse_error) {
                        write_saved(id, -1, t);
                        if (save(t)) {
                            g_value[id] = def;
                            if (id == PCS_S_SCANLINE_STRENGTH) g_scanlines_post = true;
                        }
                    }
                }
            }
            continue;
        }
        restart_resets.push_back(id);
    }
    /* After the live rows: each of those saves the file itself. */
    UserSettings s = load();
    if (s.parse_error) return;
    for (int id : restart_resets) write_saved(id, -1, s);
    if (!restart_resets.empty() && save(s)) {
        for (int id : restart_resets) {
            g_value[id] = spec_default(id);
            g_pending[id] = g_value[id] != g_boot[id];
        }
    }
}

/* ---- bindings ------------------------------------------------------------------------ */
void pcs_binding_name(int bind, int caps, char* out, int cap) {
    if (bind >= PCS_BIND_KEY_FIRST && bind < PCS_BIND_PAD_FIRST)
        key_name(psx_keybinds_get_button(1, bind - PCS_BIND_KEY_FIRST), caps, out, cap);
    else if (bind >= PCS_BIND_PAD_FIRST && bind < PCS_BIND_COUNT)
        pad_name(pad_mapping(bind - PCS_BIND_PAD_FIRST), caps, out, cap);
    else if (cap > 0) out[0] = 0;
}

int pcs_binding_set_key(int bind, int scancode) {
    const int b = bind - PCS_BIND_KEY_FIRST;
    if (b < 0 || b >= PCS_BTN_COUNT) return 0;
    const SDL_Scancode old = psx_keybinds_get_button(1, b);
    /* One key drives one button: a key taken from another button swaps. */
    for (int o = 0; o < PCS_BTN_COUNT; ++o)
        if (o != b && psx_keybinds_get_button(1, o) == SDL_Scancode(scancode))
            psx_keybinds_set_button(1, o, old);
    psx_keybinds_set_button(1, b, SDL_Scancode(scancode));
    psx_keybinds_save();   /* keybinds.ini; the runtime reads binds every frame */
    return 1;
}

int pcs_binding_set_pad(int bind, const char* token) {
    const int b = bind - PCS_BIND_PAD_FIRST;
    if (b < 0 || b >= PCS_BTN_COUNT || !token || !*token) return 0;
    std::vector<std::pair<int, std::string>> edits;
    const std::string old = pad_mapping(b);
    for (int o = 0; o < PCS_BTN_COUNT; ++o)
        if (o != b && trim(pad_mapping(o)) == token) edits.push_back({o, old});
    edits.push_back({b, token});
    if (!pad_mapping_write(edits)) return 0;
    const PsxMenuHost* h = host();
    if (h && h->reload_bindings) h->reload_bindings();
    else g_bindings_reload = true;
    return 1;
}

void pcs_bindings_reset(int keyboard, int gamepad) {
    if (keyboard) { psx_keybinds_reset_player(1); psx_keybinds_save(); }
    if (gamepad) {
        std::vector<std::pair<int, std::string>> edits;
        for (int b = 0; b < PCS_BTN_COUNT; ++b) edits.push_back({b, kPadDefaults[b]});
        if (pad_mapping_write(edits)) {
            const PsxMenuHost* h = host();
            if (h && h->reload_bindings) h->reload_bindings();
            else g_bindings_reload = true;
        }
    }
}

/* ---- actions ----------------------------------------------------------------------- */
int pcs_action_enabled(int action) {
    const PsxMenuHost* h = host();
    switch (action) {
    case PCS_A_RESTART_GAME:
        return h && h->session_enabled && h->session_enabled(PSX_MENU_SESSION_RESTART_GAME) &&
               h->request_exit;
    default: return 1;
    }
}

static void reset_page(int page) {
    const PcsPageDef* p = pcs_page(page);
    if (!p) return;
    std::vector<int> ids;
    for (int i = 0; i < p->count; ++i)
        if (p->rows[i].kind == PCS_ROW_VALUE) ids.push_back(p->rows[i].id);
    if (!ids.empty()) pcs_settings_reset(ids.data(), int(ids.size()));
    if (page == PCS_PAGE_BINDINGS) pcs_bindings_reset(1, 1);
}

int pcs_action_run(int action, int page) {
    const PsxMenuHost* h = host();
    switch (action) {
    case PCS_A_DEFAULTS: reset_page(page); return 1;
    case PCS_A_RESET_ALL:
        for (int p = PCS_PAGE_DISPLAY; p < PCS_PAGE_COUNT; ++p) reset_page(p);
        return 1;
    case PCS_A_RESTART_GAME:
        if (!pcs_action_enabled(action) || !h->session_set(PSX_MENU_SESSION_RESTART_GAME, 1)) return 0;
        h->request_exit(PSX_MENU_EXIT_RELAUNCH);
        return 1;
    case PCS_A_QUIT:
        if (h && h->request_exit) { h->request_exit(PSX_MENU_EXIT_QUIT); return 1; }
        {
            SDL_Event ev;
            SDL_zero(ev);
            ev.type = SDL_EVENT_QUIT;
            return SDL_PushEvent(&ev) ? 1 : 0;
        }
    }
    return 0;
}

/* VBlank: apply what was queued (a frame boundary, outside guest code). */
int pcs_settings_toggle_fullscreen(void) {
    if (!g_inited) return 0;
    refresh_live_values();
    static int full = 1;
    const int now = g_value[PCS_S_SCREEN_MODE];
    if (now) full = now;
    return pcs_setting_set(PCS_S_SCREEN_MODE, now ? 0 : full) != PCS_SET_REFUSED;
}

void pcs_settings_service(void) {
    if (!g_inited) return;
    const PsxMenuHost* h = host();
    if (h && h->launcher_game_info) {
#if defined(PCS_HAS_LAUNCHER_ABI)
        static bool asked = false;
        if (!asked) {
            asked = true;
            RecompLauncherCGameInfo gi{};
            h->launcher_game_info(&gi);
            g_vulkan = gi.num_renderers >= 3;
            /* A saved "vulkan" this build does not have: the engine runs OpenGL then. */
            if (!g_vulkan && g_value[PCS_S_RENDERER] == 2) g_value[PCS_S_RENDERER] = g_boot[PCS_S_RENDERER] = 0;
        }
#endif
    }
    if (g_video_dirty) {
        g_video_dirty = false;
        /* A screen mode change resizes the window: like psx_debug_window_size,
         * keep the render thread off the drawable meanwhile. */
        PsxHostVideoSettings cur{};
        psx_video_current(&cur);
        const bool sync = cur.fullscreen != g_video.fullscreen && !rt_held();
        if (sync) rt_acquire("pcs_screen_mode");
        const unsigned restart = h && h->video_apply ? h->video_apply(&g_video)
                                                     : psx_video_apply_live(&g_video);
        if (sync) rt_release();
        if (restart & PSX_VIDEO_RESTART_RESOLUTION) g_pending[PCS_S_RESOLUTION] = true;
    }
    if (g_aspect_post) {
        g_aspect_post = false;
        const int aspect = g_value[PCS_S_ASPECT];
        const auto a = kAspects[aspect];
        (void)psx_debug_display_aspect(a.num, a.den, 0);
        if (aspect == kAspectFit) (void)psx_debug_display_aspect(0, 0, 1);
        SDL_Window* win = game_window();
        int w = 0, h = 0;
        if (win && !(SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN) && SDL_GetWindowSize(win, &w, &h)) {
            w = std::min(w, (window_size_max() + 1) * 320);     /* the same width, if the new height fits the screen */
            (void)psx_debug_window_size(w, w * a.den / a.num);
        }
    }
    if (g_window_scale_post) {
        const int scale = g_window_scale_post;
        g_window_scale_post = 0;
        SDL_Window* win = game_window();
        if (win && !(SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN)) {
            int cw = 0, ch = 0;
            SDL_GetWindowSize(win, &cw, &ch);
            const int w = scale * 320;
            const int h = (cw > 0 && ch > 0) ? (w * ch / cw) : (scale * 240);
            // The runtime applies this through its render-thread sync point:
            // resizing an OpenGL window while the render thread still draws
            // races the drawable swap on Windows.
            (void)psx_debug_window_size(w, h > 0 ? h : scale * 240);
        }
    }
    if (g_scanlines_post) {
        g_scanlines_post = false;
        psx_video_set_scanlines(g_value[PCS_S_SCANLINES], g_value[PCS_S_SCANLINE_STRENGTH] / 100.f);
    }
    if (h && h->session_set) {
        if (g_aa_post) (void)h->session_set(PSX_MENU_SESSION_ANTIALIASING, g_value[PCS_S_ANTIALIAS]);
        if (g_dither_post) (void)h->session_set(PSX_MENU_SESSION_DITHERING, g_value[PCS_S_DITHERING]);
    }
    g_aa_post = g_dither_post = false;
#if defined(PCS_HAS_LAUNCHER_ABI)
    if (g_launcher_post && h && h->launcher_settings_get && h->launcher_settings_apply) {
        RecompLauncherCSettings ls{};
        h->launcher_settings_get(&ls);
        /* The apply saves every field it carries: send the saved choices for
         * the restart-only ones, not what this session runs with. */
        ls.renderer = g_video.renderer;
        ls.render_thread = g_video.render_thread;
        ls.present_thread = g_video.present_thread;
        /* Launcher sources: 0 none, 1 keyboard, 2 controller. */
        ls.player_src[0] = g_value[PCS_S_INPUT_DEVICE] == 0 ? 1 : 2;
        ls.deadzone[0] = g_value[PCS_S_DEADZONE];
        ls.volume = g_value[PCS_S_VOLUME];
        (void)h->launcher_settings_apply(&ls);
    }
#endif
    g_launcher_post = false;
}

}  // extern "C"
