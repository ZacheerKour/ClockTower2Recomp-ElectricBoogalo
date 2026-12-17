/* pcs_plugin.c -- registers PC Settings with the runtime.
 *
 * Shipped as a hidden, always-on preloaded package (mods/preloaded/packages/
 * ct2.pc-settings), so it is part of the port rather than an optional mod.
 * Mod plans are cleared online, so it is inactive in netplay. */
#include "pcs.h"

#include "gpu.h"
#include "guncon_map.h"
#include "mod_plugins.h"
#include "psx_sdl.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void pcs_title_activate(void);
void pcs_title_vblank(void);
void pcs_title_status(char *out, int cap);
void pcs_title_reset(void);
void pcs_pause_activate(void);
void pcs_pause_vblank(void);
void pcs_pause_status(char *out, int cap);
void pcs_pause_reset(void);
int pcs_pause_running(void);
int pcs_title_options_open(void);

static int s_settings_ready;

static void pcs_activate(void) {
    pcs_settings_start();
    pcs_input_init();
    pcs_title_activate();
    pcs_pause_activate();
}

/* A savestate was loaded: the pages' host state no longer matches the
 * guest's, so they close and the style modules forget what they saw. */
static void pcs_savestate_loaded(void) {
    pcs_title_reset();
    pcs_pause_reset();
    pcs_input_savestate_loaded();
}

static void pcs_vblank(void) {
    if (!s_settings_ready) {
        pcs_settings_init();
        s_settings_ready = 1;
    }
    pcs_title_vblank();
    pcs_pause_vblank();
    pcs_input_tick();
    pcs_input_port_tick(pcs_title_options_open() || pcs_pause_running());
    pcs_settings_service();
}

/* ---- test bench (TCP: {"cmd":"mod_cmd","name":"pcs",...}) ---------------- */
static int cmd_status(const char *args, char *reply, int cap) {
    (void)args;
    pcs_title_status(reply, cap);
    return 1;
}

static int cmd_pause_status(const char *args, char *reply, int cap) {
    (void)args;
    pcs_pause_status(reply, cap);
    return 1;
}

/* "pcs_fontcheck": every string the pages can draw, checked against the
 * glyphs of the font that draws them: the title style's big capital font
 * (built-in and composed glyphs) and the Pause Menu's mixed-case font. */
static int cmd_fontcheck(const char *args, char *reply, int cap) {
    (void)args;
    char big[1024] = "", pause[1024] = "";
    const int nb = pcs_ui_validate(1, big, (int)sizeof big) +
                   pcs_settings_validate(1, big, (int)sizeof big);
    const int np = pcs_ui_validate(0, pause, (int)sizeof pause) +
                   pcs_settings_validate(0, pause, (int)sizeof pause);
    snprintf(reply, (size_t)cap,
             "{\"ok\":%s,\"title_font\":{\"unsupported\":%d,\"strings\":[%s]},"
             "\"pause_font\":{\"unsupported\":%d,\"strings\":[%s]}}",
             nb + np ? "false" : "true", nb, big, np, pause);
    return nb + np == 0;
}

/* "pcs_mouse X Y [move|left|right|wheelup|wheeldown|none]": X Y in game-screen
 * pixels; pushes real SDL events into the window, like a player would. */
static int cmd_mouse(const char *args, char *reply, int cap) {
    int gx = 0, gy = 0;
    char what[16] = "move";
    if (!args || sscanf(args, "%d %d %15s", &gx, &gy, what) < 2) {
        snprintf(reply, (size_t)cap, "{\"ok\":false,\"error\":\"usage: X Y [move|left|right|wheelup|wheeldown]\"}");
        return 0;
    }
    int count = 0;
    SDL_Window **windows = SDL_GetWindows(&count);
    SDL_Window *win = windows && count > 0 ? windows[0] : NULL;
    SDL_free(windows);
    int w = 0, h = 0;
    if (!win || !SDL_GetWindowSize(win, &w, &h) || w <= 0 || h <= 0) {
        snprintf(reply, (size_t)cap, "{\"ok\":false,\"error\":\"no window\"}");
        return 0;
    }
    int rx, ry, rw, rh;
    guncon_letterbox(w, h, 4, 3, &rx, &ry, &rw, &rh);
    GpuDisplayInfo info;
    gpu_get_display_info(&info);
    const int dw = info.width ? (int)info.width : 320, dh = info.height ? (int)info.height : 240;
    const float wx = (float)rx + ((float)gx + 0.5f) * (float)rw / (float)dw;
    const float wy = (float)ry + ((float)gy + 0.5f) * (float)rh / (float)dh;
    const SDL_WindowID id = SDL_GetWindowID(win);

    if (!strcmp(what, "none")) {   /* only report where X Y is in the window */
        snprintf(reply, (size_t)cap, "{\"ok\":true,\"window\":[%d,%d],\"at\":[%.1f,%.1f]}", w, h, wx, wy);
        return 1;
    }
    SDL_Event ev;
    memset(&ev, 0, sizeof ev);
    ev.type = SDL_EVENT_MOUSE_MOTION;
    ev.motion.windowID = id;
    ev.motion.x = wx;
    ev.motion.y = wy;
    SDL_PushEvent(&ev);
    if (!strcmp(what, "left") || !strcmp(what, "right")) {
        memset(&ev, 0, sizeof ev);
        ev.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
        ev.button.windowID = id;
        ev.button.button = !strcmp(what, "left") ? SDL_BUTTON_LEFT : SDL_BUTTON_RIGHT;
        ev.button.down = true;
        ev.button.clicks = 1;
        ev.button.x = wx;
        ev.button.y = wy;
        SDL_PushEvent(&ev);
        ev.type = SDL_EVENT_MOUSE_BUTTON_UP;
        ev.button.down = false;
        SDL_PushEvent(&ev);
    } else if (!strcmp(what, "wheelup") || !strcmp(what, "wheeldown")) {
        memset(&ev, 0, sizeof ev);
        ev.type = SDL_EVENT_MOUSE_WHEEL;
        ev.wheel.windowID = id;
        ev.wheel.y = !strcmp(what, "wheelup") ? 1.0f : -1.0f;
        ev.wheel.mouse_x = wx;
        ev.wheel.mouse_y = wy;
        SDL_PushEvent(&ev);
    }
    snprintf(reply, (size_t)cap, "{\"ok\":true,\"window\":[%d,%d],\"at\":[%.1f,%.1f]}", w, h, wx, wy);
    return 1;
}

/* "pcs_axis AXIS VALUE": a gamepad axis event (for stick and trigger
 * capture tests; the debug server's host_button covers buttons). */
static int cmd_axis(const char *args, char *reply, int cap) {
    int axis = 0, value = 0;
    if (!args || sscanf(args, "%d %d", &axis, &value) != 2) {
        snprintf(reply, (size_t)cap, "{\"ok\":false}");
        return 0;
    }
    SDL_Event ev;
    memset(&ev, 0, sizeof ev);
    ev.type = SDL_EVENT_GAMEPAD_AXIS_MOTION;
    ev.gaxis.axis = (Uint8)axis;
    ev.gaxis.value = (Sint16)value;
    SDL_PushEvent(&ev);
    snprintf(reply, (size_t)cap, "{\"ok\":true}");
    return 1;
}

/* "pcs_padstyle N": prompts as for a PlayStation (0), Xbox (1) or Nintendo
 * (2) controller whatever is connected; -1 detects again. Test bench only. */
static int cmd_padstyle(const char *args, char *reply, int cap) {
    int style = -1;
    if (args) sscanf(args, "%d", &style);
    if (style > PCS_PAD_NINTENDO) style = -1;
    pcs_input_force_pad_style(style);
    snprintf(reply, (size_t)cap, "{\"ok\":true,\"style\":%d}", style);
    return 1;
}

/* "pcs_rel DX DY BUTTONS": relative mouse motion and held buttons (1 left,
 * 2 right) for the PS1 Mouse. Test bench only. */
static int cmd_rel(const char *args, char *reply, int cap) {
    int dx = 0, dy = 0, buttons = 0;
    if (!args || sscanf(args, "%d %d %d", &dx, &dy, &buttons) < 2) {
        snprintf(reply, (size_t)cap, "{\"ok\":false}");
        return 0;
    }
    pcs_input_test_mouse((float)dx, (float)dy, buttons);
    snprintf(reply, (size_t)cap, "{\"ok\":true}");
    return 1;
}

PSX_MOD_CONSTRUCTOR(ct2_register_pc_settings) {
    (void)psx_mod_register_activation_plugin("ct2.pc-settings", pcs_activate);
    (void)psx_mod_register_vblank_plugin("ct2.pc-settings", pcs_vblank);
    (void)psx_mod_register_savestate_plugin("ct2.pc-settings", pcs_savestate_loaded);
    (void)psx_mod_register_command("pcs", cmd_status);
    (void)psx_mod_register_command("pcs_pause", cmd_pause_status);
    (void)psx_mod_register_command("pcs_mouse", cmd_mouse);
    (void)psx_mod_register_command("pcs_fontcheck", cmd_fontcheck);
    (void)psx_mod_register_command("pcs_axis", cmd_axis);
    (void)psx_mod_register_command("pcs_rel", cmd_rel);
    (void)psx_mod_register_command("pcs_padstyle", cmd_padstyle);
}
