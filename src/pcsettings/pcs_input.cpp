// pcs_input.cpp -- host input for PC Settings.
//
// While a PC Settings page is open, the game's own input reads as released
// (the runtime's UI capture) and the pages are driven straight from SDL
// events: keyboard (arrows, Enter, Esc and the player's own bound keys),
// gamepad (D-pad, left stick, south = select, east = back, shoulders = page)
// and mouse (hover selects, left click confirms, right click goes back,
// wheel scrolls). Because the game sees nothing while a page is open, a press
// that rebinds a button can never also move or close the game's menu. After
// the pages close, the game stays blocked until every key and button that was
// held is released, so the press that closed the pages does not reach the
// game's Options screen as a fresh press.
//
// This file is also the title's in-game menu provider (psx_menu_host.h): it
// draws nothing (the game draws the pages), but it receives the runtime's
// host services (live video, session rows, binding reload, restart/quit) and
// every SDL event first. Where the runtime attaches no provider (Vulkan,
// software renderer) the same sink is registered directly.
#include "pcs.h"
#include "host_keymap.h"
#include "host_osd.h"

#include "gpu.h"
#include "guncon_map.h"
#include "host_overlay.h"
#include "psx_keybinds.h"
#include "psx_menu_host.h"
#include "psx_sdl.h"
#include "sio.h"
#include "video_telemetry.h"

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

const PsxMenuHost* g_host = nullptr;
bool g_attached = false;
bool g_sink_direct = false;

bool g_open = false;
Uint64 g_opened_at = 0;       /* SDL_GetTicksNS */
bool g_guard = false;           /* closed, waiting for every press to be released */
int g_device = PCS_DEV_KEYBOARD;
int g_pad_style = PCS_PAD_XBOX;
int g_pad_style_forced = -1;   /* test bench override */

int g_queue[32];
int g_q_head = 0, g_q_tail = 0;

/* Held state (for the release guard and repeats). */
bool g_key_down[SDL_SCANCODE_COUNT];
int g_pad_buttons_down = 0;
int g_mouse_buttons_down = 0;
int g_repeat_dir = PCS_IN_NONE;
int g_repeat_frames = 0;
int g_stick_x = 0, g_stick_y = 0;   /* -1/0/+1 with hysteresis */

/* Pointer in game-screen pixels. */
int g_px = -1, g_py = -1;
bool g_pointer_valid = false, g_pointer_moved = false;
int g_display_w = 320, g_display_h = 240;
float g_last_mx = -1e9f, g_last_my = -1e9f;
/* Set when the window moves or changes size: the next motion event only
 * re-reads where the mouse is, because its window position changed while
 * the mouse itself stayed still. */
bool g_rebase = false;
int g_click = 0, g_click_age = 0;

/* Port 1 as a PS1 Mouse (pcs_input_port_tick). */
bool g_port_mouse = false;
bool g_port_ours = true;        /* port_is_ours() at the last vblank */
bool g_pad_screen = true;       /* our hooks drive this screen: keep the pad */
bool g_capture_wanted = true;   /* Ctrl+F10 */
SDL_Window* g_captured = nullptr;   /* window we put in relative mode */
float g_port_frac_x = 0.f, g_port_frac_y = 0.f, g_port_travel = 0.f;
int g_port_buttons = 0;         /* bit 0 left, bit 1 right */

/* The desktop cursor. A pause screen draws the game's own pointer, moved by
 * the mouse; showing both looks like two cursors. The flag comes from the
 * game thread; the cursor is changed on the event (main) thread. */
std::atomic<bool> g_game_pointer{false};
bool g_cursor_hidden = false;   /* we hid it (main thread only) */

/* Rebind capture. */
int g_cap_kind = -1, g_cap_bind = -1;
int g_cap_result = 0;
Uint64 g_cap_deadline = 0;

void push(int action) {
    const int next = (g_q_tail + 1) % 32;
    if (next == g_q_head) return;
    g_queue[g_q_tail] = action;
    g_q_tail = next;
}

bool bound(SDL_Scancode sc, int button) {
    return sc != SDL_SCANCODE_UNKNOWN && psx_keybinds_get_button(1, button) == sc;
}

int key_action(SDL_Scancode sc) {
    switch (sc) {
    case SDL_SCANCODE_UP: return PCS_IN_UP;
    case SDL_SCANCODE_DOWN: return PCS_IN_DOWN;
    case SDL_SCANCODE_LEFT: return PCS_IN_LEFT;
    case SDL_SCANCODE_RIGHT: return PCS_IN_RIGHT;
    case SDL_SCANCODE_RETURN: case SDL_SCANCODE_KP_ENTER: case SDL_SCANCODE_SPACE:
        return PCS_IN_CONFIRM;
    case SDL_SCANCODE_ESCAPE: case SDL_SCANCODE_BACKSPACE: return PCS_IN_BACK;
    case SDL_SCANCODE_PAGEUP: return PCS_IN_PAGE_UP;
    case SDL_SCANCODE_PAGEDOWN: return PCS_IN_PAGE_DOWN;
    default: break;
    }
    /* The player's own keyboard binds work too. */
    if (bound(sc, PSX_KB_UP)) return PCS_IN_UP;
    if (bound(sc, PSX_KB_DOWN)) return PCS_IN_DOWN;
    if (bound(sc, PSX_KB_LEFT)) return PCS_IN_LEFT;
    if (bound(sc, PSX_KB_RIGHT)) return PCS_IN_RIGHT;
    if (bound(sc, PSX_KB_CROSS) || bound(sc, PSX_KB_START)) return PCS_IN_CONFIRM;
    if (bound(sc, PSX_KB_CIRCLE) || bound(sc, PSX_KB_SQUARE)) return PCS_IN_BACK;
    if (bound(sc, PSX_KB_L1)) return PCS_IN_PAGE_UP;
    if (bound(sc, PSX_KB_R1)) return PCS_IN_PAGE_DOWN;
    return PCS_IN_NONE;
}

int pad_action(int button) {
    switch (button) {
    case SDL_GAMEPAD_BUTTON_DPAD_UP: return PCS_IN_UP;
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN: return PCS_IN_DOWN;
    case SDL_GAMEPAD_BUTTON_DPAD_LEFT: return PCS_IN_LEFT;
    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: return PCS_IN_RIGHT;
    case SDL_GAMEPAD_BUTTON_SOUTH: case SDL_GAMEPAD_BUTTON_START: return PCS_IN_CONFIRM;
    case SDL_GAMEPAD_BUTTON_EAST: return PCS_IN_BACK;
    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: return PCS_IN_PAGE_UP;
    case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: return PCS_IN_PAGE_DOWN;
    }
    return PCS_IN_NONE;
}

bool is_direction(int a) {
    return a == PCS_IN_UP || a == PCS_IN_DOWN || a == PCS_IN_LEFT || a == PCS_IN_RIGHT;
}

const char* pad_button_token(int button) {
    switch (button) {
    case SDL_GAMEPAD_BUTTON_SOUTH: return "a";
    case SDL_GAMEPAD_BUTTON_EAST: return "b";
    case SDL_GAMEPAD_BUTTON_WEST: return "x";
    case SDL_GAMEPAD_BUTTON_NORTH: return "y";
    case SDL_GAMEPAD_BUTTON_BACK: return "back";
    case SDL_GAMEPAD_BUTTON_START: return "start";
    case SDL_GAMEPAD_BUTTON_LEFT_STICK: return "leftstick";
    case SDL_GAMEPAD_BUTTON_RIGHT_STICK: return "rightstick";
    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: return "leftshoulder";
    case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: return "rightshoulder";
    case SDL_GAMEPAD_BUTTON_DPAD_UP: return "dpup";
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN: return "dpdown";
    case SDL_GAMEPAD_BUTTON_DPAD_LEFT: return "dpleft";
    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: return "dpright";
    }
    return nullptr;
}

void note_pad_style(SDL_JoystickID which) {
    if (g_pad_style_forced >= 0) { g_pad_style = g_pad_style_forced; return; }
    switch (SDL_GetGamepadTypeForID(which)) {
    case SDL_GAMEPAD_TYPE_PS3: case SDL_GAMEPAD_TYPE_PS4: case SDL_GAMEPAD_TYPE_PS5:
        g_pad_style = PCS_PAD_PLAYSTATION; break;
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR:
        g_pad_style = PCS_PAD_NINTENDO; break;
    default: g_pad_style = PCS_PAD_XBOX; break;
    }
}

void capture_done(int result) {
    g_cap_result = result;
    g_cap_kind = -1;
    g_repeat_dir = PCS_IN_NONE;
}

/* Window point -> game-screen pixel. */
void update_pointer(SDL_WindowID id, float mx, float my) {
    SDL_Window* win = SDL_GetWindowFromID(id);
    int w = 0, h = 0;
    if (!win || !SDL_GetWindowSize(win, &w, &h) || w <= 0 || h <= 0) return;
    int rx, ry, rw, rh;
    pcs_input_picture(w, h, &rx, &ry, &rw, &rh);
    GpuDisplayInfo info;
    gpu_get_display_info(&info);
    const int dw = info.width ? int(info.width) : 320, dh = info.height ? int(info.height) : 240;
    g_display_w = dw;
    g_display_h = dh;
    const float fx = (mx - float(rx)) / float(rw), fy = (my - float(ry)) / float(rh);
    g_pointer_valid = fx >= 0.f && fx < 1.f && fy >= 0.f && fy < 1.f;
    g_px = int(fx * float(dw));
    g_py = int(fy * float(dh));
    if (g_rebase) {
        g_rebase = false;
        g_last_mx = mx;
        g_last_my = my;
    } else if (std::fabs(mx - g_last_mx) + std::fabs(my - g_last_my) >= 2.f) {
        g_pointer_moved = true;
        g_last_mx = mx;
        g_last_my = my;
    }
}

/* ---- PS1 Mouse in port 1 ---------------------------------------------------- */
/* A seat the player set to a PS1 Mouse or GunCon is the runtime's own. */
bool port_is_ours() { return g_port_mouse || sio_get_port_device(0) == SIO_DEVICE_PAD; }

void port_release_capture() {
    if (!g_captured) return;
    SDL_SetWindowRelativeMouseMode(g_captured, false);
    g_captured = nullptr;
}

void port_use_pad() {
    if (!g_port_mouse) return;
    g_port_mouse = false;
    g_port_buttons = 0;
    g_port_travel = 0.f;
    sio_set_port_device(0, SIO_DEVICE_PAD);
}

void port_use_mouse() {
    if (g_port_mouse) return;
    g_port_mouse = true;
    g_port_frac_x = g_port_frac_y = 0.f;
    sio_set_port_device(0, SIO_DEVICE_MOUSE);
}

bool port_mouse_allowed() {
    return g_capture_wanted && !g_open && !g_guard && !g_pad_screen && port_is_ours() &&
           !psx_host_ui_capture_active();
}

void port_motion(float dx, float dy) {
    if (!port_mouse_allowed()) return;
    if (!g_port_mouse) {
        /* A nudged desk is not a choice of device. */
        g_port_travel += std::fabs(dx) + std::fabs(dy);
        if (g_port_travel < 12.f) return;
        port_use_mouse();
    }
    const float speed = float(pcs_setting_get(PCS_S_MOUSE_SPEED)) / 100.f;
    const float x = dx * speed + g_port_frac_x, y = dy * speed + g_port_frac_y;
    g_port_frac_x = x - std::trunc(x);
    g_port_frac_y = y - std::trunc(y);
    sio_mouse_add_motion(0, int(x), int(y));
}

void port_button(int bit, bool down) {
    if (down) {
        if (!port_mouse_allowed()) return;
        port_use_mouse();
        g_port_buttons |= bit;
        sio_mouse_latch_press(0, bit == 1, bit == 2);
    } else {
        g_port_buttons &= ~bit;
    }
    if (g_port_mouse) sio_set_mouse_buttons(0, g_port_buttons & 1, g_port_buttons & 2);
}

bool key_is_bound(SDL_Scancode sc) {
    for (int b = 0; b < PCS_BTN_COUNT; ++b) if (bound(sc, b)) return true;
    return false;
}

/* In a scene the game may draw its own pointer whichever device port 1 has, so
 * the desktop cursor stays away for as long as the window has the focus, not
 * only while the mouse is in use. */
bool scene_holds_mouse() {
    return g_capture_wanted && !g_open && !g_pad_screen && port_is_ours() &&
           !psx_host_ui_capture_active();
}
bool mouse_held_by_game() { return scene_holds_mouse() && SDL_GetKeyboardFocus(); }

void sync_cursor() {
    const bool want_hidden = g_game_pointer.load(std::memory_order_relaxed) || mouse_held_by_game();
    if (want_hidden && !g_cursor_hidden) {
        /* Already hidden (Borderless and Fullscreen hide it): leave it. */
        if (SDL_CursorVisible()) {
            SDL_HideCursor();
            g_cursor_hidden = true;
        }
    } else if (!want_hidden && g_cursor_hidden) {
        g_cursor_hidden = false;
        /* Only a window shows the desktop cursor. */
        if (pcs_setting_get(PCS_S_SCREEN_MODE) == 0) SDL_ShowCursor();
    }
}

/* The game reads the buttons before their events are handed out, so the press that opened the page still comes as one. */
bool before_opening(const SDL_Event* ev) { return ev->common.timestamp && ev->common.timestamp < g_opened_at; }

/* Returns 1 when the event is consumed. */
int handle_event(const SDL_Event* ev) {
    sync_cursor();
    switch (ev->type) {
    case SDL_EVENT_KEY_DOWN: {
        const SDL_Scancode sc = ev->key.scancode;
        if (sc < SDL_SCANCODE_COUNT) g_key_down[sc] = true;
        if (ev->key.repeat) return g_open || g_guard;
        g_device = PCS_DEV_KEYBOARD;
        /* The engine would resize the window while its render thread still draws to it. */
        if (host_keymap_match_event(HOST_KEYMAP_FULLSCREEN, int(ev->key.key), int(sc), int(ev->key.mod)) &&
            pcs_settings_toggle_fullscreen()) return 1;
        if (sc == SDL_SCANCODE_F10 && (ev->key.mod & SDL_KMOD_CTRL)) {
            g_capture_wanted = !g_capture_wanted;
            host_osd_push(g_capture_wanted ? "Mouse plays the game" : "Mouse released (Ctrl+F10 to play with it)", 2500);
        } else if (key_is_bound(sc)) port_use_pad();
        if (g_cap_kind >= 0) {
            if (sc == SDL_SCANCODE_ESCAPE) capture_done(-1);
            else if (g_cap_kind == 0) capture_done(pcs_binding_set_key(g_cap_bind, sc) ? 1 : -1);
            return 1;
        }
        if (!g_open) return g_guard;
        if (before_opening(ev)) return 1;
        const int a = key_action(sc);
        if (a != PCS_IN_NONE) {
            push(a);
            if (is_direction(a)) { g_repeat_dir = a; g_repeat_frames = 0; }
        }
        return 1;
    }
    case SDL_EVENT_KEY_UP: {
        const SDL_Scancode sc = ev->key.scancode;
        if (sc < SDL_SCANCODE_COUNT) g_key_down[sc] = false;
        if (g_repeat_dir != PCS_IN_NONE && key_action(sc) == g_repeat_dir) g_repeat_dir = PCS_IN_NONE;
        return g_open || g_guard;
    }
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN: {
        ++g_pad_buttons_down;
        g_device = PCS_DEV_GAMEPAD;
        port_use_pad();
        note_pad_style(ev->gbutton.which);
        if (g_cap_kind >= 0) {
            const char* token = pad_button_token(ev->gbutton.button);
            if (g_cap_kind == 1 && token)
                capture_done(pcs_binding_set_pad(g_cap_bind, token) ? 1 : -1);
            else if (g_cap_kind == 0)
                capture_done(-1);
            return 1;
        }
        if (!g_open) return 0;
        if (before_opening(ev)) return 1;
        const int a = pad_action(ev->gbutton.button);
        if (a != PCS_IN_NONE) {
            push(a);
            if (is_direction(a)) { g_repeat_dir = a; g_repeat_frames = 0; }
        }
        return 1;
    }
    case SDL_EVENT_GAMEPAD_BUTTON_UP:
        if (g_pad_buttons_down > 0) --g_pad_buttons_down;
        if (g_repeat_dir != PCS_IN_NONE && pad_action(ev->gbutton.button) == g_repeat_dir)
            g_repeat_dir = PCS_IN_NONE;
        return g_open || g_guard;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION: {
        const int axis = ev->gaxis.axis, v = ev->gaxis.value;
        if (g_cap_kind == 1) {
            const char* token = nullptr;
            if (axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER && v > 20000) token = "lefttrigger";
            else if (axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER && v > 20000) token = "righttrigger";
            else if (std::abs(v) > 24000) {
                static const char* const names[4][2] = {
                    {"leftx-", "leftx+"}, {"lefty-", "lefty+"}, {"rightx-", "rightx+"}, {"righty-", "righty+"}};
                if (axis <= SDL_GAMEPAD_AXIS_RIGHTY) token = names[axis][v > 0];
            }
            if (token) {
                g_device = PCS_DEV_GAMEPAD;
                capture_done(pcs_binding_set_pad(g_cap_bind, token) ? 1 : -1);
            }
            return 1;
        }
        if (axis != SDL_GAMEPAD_AXIS_LEFTX && axis != SDL_GAMEPAD_AXIS_LEFTY) return g_open;
        int& state = axis == SDL_GAMEPAD_AXIS_LEFTX ? g_stick_x : g_stick_y;
        int next = state;
        if (v > 16000) next = 1;
        else if (v < -16000) next = -1;
        else if (std::abs(v) < 8000) next = 0;
        if (next != state) {
            state = next;
            g_device = PCS_DEV_GAMEPAD;
            if (next != 0) port_use_pad();
            if (next != 0 && g_open && g_cap_kind < 0) {
                const int a = axis == SDL_GAMEPAD_AXIS_LEFTX ? (next < 0 ? PCS_IN_LEFT : PCS_IN_RIGHT)
                                                             : (next < 0 ? PCS_IN_UP : PCS_IN_DOWN);
                push(a);
                g_repeat_dir = a;
                g_repeat_frames = 0;
            } else if (next == 0) {
                g_repeat_dir = PCS_IN_NONE;
            }
        }
        return g_open;
    }
    case SDL_EVENT_MOUSE_MOTION:
        update_pointer(ev->motion.windowID, ev->motion.x, ev->motion.y);
        if (g_pointer_moved) g_device = PCS_DEV_MOUSE;
        if (SDL_GetKeyboardFocus()) port_motion(ev->motion.xrel, ev->motion.yrel);
        return g_open;
    case SDL_EVENT_MOUSE_BUTTON_DOWN: {
        ++g_mouse_buttons_down;
        update_pointer(ev->button.windowID, ev->button.x, ev->button.y);
        g_device = PCS_DEV_MOUSE;
        const int b = ev->button.button;
        if (g_cap_kind >= 0) {
            if (b == SDL_BUTTON_RIGHT) capture_done(-1);
            return 1;
        }
        if (g_open) {
            if (before_opening(ev)) return 1;
            if (b == SDL_BUTTON_LEFT) push(PCS_IN_CLICK);
            else if (b == SDL_BUTTON_RIGHT) push(PCS_IN_RCLICK);
            return 1;
        }
        if (b == SDL_BUTTON_LEFT || b == SDL_BUTTON_RIGHT) {
            g_click = b == SDL_BUTTON_LEFT ? 1 : 2;
            g_click_age = 0;
            if (SDL_GetKeyboardFocus()) port_button(b == SDL_BUTTON_LEFT ? 1 : 2, true);
        }
        return g_guard;
    }
    case SDL_EVENT_MOUSE_BUTTON_UP:
        if (g_mouse_buttons_down > 0) --g_mouse_buttons_down;
        if (ev->button.button == SDL_BUTTON_LEFT) port_button(1, false);
        else if (ev->button.button == SDL_BUTTON_RIGHT) port_button(2, false);
        return g_open || g_guard;
    case SDL_EVENT_MOUSE_WHEEL:
        if (!g_open || g_cap_kind >= 0) return g_open;
        g_device = PCS_DEV_MOUSE;
        if (ev->wheel.y > 0) push(PCS_IN_WHEEL_UP);
        else if (ev->wheel.y < 0) push(PCS_IN_WHEEL_DOWN);
        return 1;
    case SDL_EVENT_WINDOW_MOVED:
    case SDL_EVENT_WINDOW_RESIZED:
    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
    case SDL_EVENT_WINDOW_ENTER_FULLSCREEN:
    case SDL_EVENT_WINDOW_LEAVE_FULLSCREEN:
    case SDL_EVENT_WINDOW_DISPLAY_CHANGED:
        g_rebase = true;
        return 0;
    case SDL_EVENT_WINDOW_FOCUS_LOST:
        std::memset(g_key_down, 0, sizeof g_key_down);
        g_pad_buttons_down = g_mouse_buttons_down = 0;
        g_stick_x = g_stick_y = 0;
        g_port_buttons = 0;
        if (g_port_mouse) sio_mouse_clear_input(0);
        g_repeat_dir = PCS_IN_NONE;
        g_q_head = g_q_tail = 0;
        if (g_cap_kind >= 0) capture_done(-1);
        return 0;
    }
    return 0;
}

bool anything_held() {
    for (bool d : g_key_down) if (d) return true;
    return g_pad_buttons_down > 0 || g_mouse_buttons_down > 0 || g_stick_x || g_stick_y;
}

/* ---- the provider ------------------------------------------------------------- */
int p_attach(void*, void*, void*, const PsxMenuHost* host) {
    if (!host || host->abi_version != PSX_MENU_ABI_VERSION) return 0;
    g_host = host;
    g_attached = true;
    g_sink_direct = false;   /* the runtime now owns the sink and forwards to us */
    return 1;
}
int p_event(void*, const void* ev) { return handle_event(static_cast<const SDL_Event*>(ev)); }
/* "Open" for the runtime = the game's input must read as released. */
int p_is_open(void*) { return g_open || g_guard; }
void p_set_open(void*, int) {}
void p_draw(void*, int, int) {}
void p_detach(void*) { g_host = nullptr; g_attached = false; g_sink_direct = false; }

const PsxMenuProvider g_provider = {
    PSX_MENU_ABI_VERSION, "ct2-pc-settings", nullptr,
    p_attach, p_event, p_is_open, p_set_open, p_draw, p_detach,
};

int direct_sink(const void* ev, void*) { return handle_event(static_cast<const SDL_Event*>(ev)); }

/* Registered before the game window opens (static initialisation). */
const int g_registered = psx_menu_set_provider(&g_provider);

}  // namespace

extern "C" {

void pcs_input_init(void) { (void)g_registered; }
int pcs_host_attached(void) { return g_attached; }
const void* pcs_host(void) { return g_host; }

void pcs_input_set_open(int open) {
    if (open && !g_open) {
        g_q_head = g_q_tail = 0;
        g_repeat_dir = PCS_IN_NONE;
        g_guard = false;
        g_opened_at = SDL_GetTicksNS();
    }
    if (!open && g_open) g_guard = true;
    g_open = open != 0;
    if (!open) { g_cap_kind = -1; g_q_head = g_q_tail = 0; g_repeat_dir = PCS_IN_NONE; }
}
int pcs_input_is_open(void) { return g_open; }

int pcs_input_next(void) {
    if (g_q_head == g_q_tail) return PCS_IN_NONE;
    const int a = g_queue[g_q_head];
    g_q_head = (g_q_head + 1) % 32;
    return a;
}

void pcs_input_flush(void) { g_q_head = g_q_tail = 0; }

void pcs_input_savestate_loaded(void) {
    pcs_input_flush();
    /* The state also restored what was in port 1. Left alone, a mouse from it would count as the
     * player's own choice of seat, and neither the mouse nor the pad would reach the game. */
    if (g_port_ours) g_port_mouse = sio_get_port_device(0) == SIO_DEVICE_MOUSE;
}

void pcs_input_tick(void) {
    sync_cursor();
    /* Without an attached provider (Vulkan, software renderer) take the
     * events and the input capture directly. */
    if (!g_attached && !g_sink_direct) {
        psx_host_set_input_sink(direct_sink, nullptr);
        g_sink_direct = true;
    }
    if (g_guard && !anything_held()) g_guard = false;
    if (!g_attached) psx_host_set_ui_capture(g_open || g_guard);
    if (g_open && g_cap_kind < 0 && g_repeat_dir != PCS_IN_NONE) {
        ++g_repeat_frames;
        if (g_repeat_frames >= 20 && (g_repeat_frames - 20) % 5 == 0) push(g_repeat_dir);
    }
    if (g_cap_kind >= 0 && SDL_GetTicks() > g_cap_deadline) capture_done(-1);
    if (g_click && ++g_click_age > 3) g_click = 0;
}

void pcs_input_port_tick(int pad_screen) {
    g_pad_screen = pad_screen != 0;
    g_port_ours = port_is_ours();
    if (g_port_mouse) {
        if (port_mouse_allowed()) sio_set_port_device(0, SIO_DEVICE_MOUSE);   /* a hotplug re-asserts the pad */
        else port_use_pad();
    }
    SDL_Window* focus = SDL_GetKeyboardFocus();
    const bool want = mouse_held_by_game() && pcs_setting_get(PCS_S_MOUSE_CAPTURE);
    if (want && !g_captured) {
        if (SDL_SetWindowRelativeMouseMode(focus, true)) g_captured = focus;
    }
    else if (!want) port_release_capture();
}

void pcs_input_test_mouse(float dx, float dy, int buttons) {
    if (dx || dy) port_motion(dx, dy);
    for (int bit = 1; bit <= 2; ++bit)
        if ((buttons ^ g_port_buttons) & bit) port_button(bit, (buttons & bit) != 0);
}

int pcs_input_last_device(void) { return g_device; }

/* Test bench: device, release guard, keyboard focus (as a JSON fragment). */
const char* pcs_input_debug(void) {
    static char buf[224];
    int held = 0;
    for (bool d : g_key_down) held += d;
    std::snprintf(buf, sizeof buf,
                  "\"device\":%d,\"pad_style\":%d,\"guard\":%d,\"keys_held\":%d,"
                  "\"pad_held\":%d,\"mouse_held\":%d,\"focus\":%d,\"attached\":%d,"
                  "\"port_mouse\":%d,\"holds_mouse\":%d",
                  g_device, g_pad_style, g_guard, held, g_pad_buttons_down,
                  g_mouse_buttons_down, SDL_GetKeyboardFocus() != nullptr, g_attached, g_port_mouse,
                  scene_holds_mouse());
    return buf;
}
int pcs_input_pad_style(void) { return g_pad_style; }
void pcs_input_set_game_pointer(int on) { g_game_pointer.store(on != 0, std::memory_order_relaxed); }
void pcs_input_force_pad_style(int style) {
    g_pad_style_forced = style;
    if (style >= 0) g_pad_style = style;
}

int pcs_input_pointer(int* x, int* y) {
    if (x) *x = g_px;
    if (y) *y = g_py;
    return g_pointer_valid;
}
void pcs_input_display(int* w, int* h) {
    *w = g_display_w;
    *h = g_display_h;
}
void pcs_input_picture(int w, int h, int* rx, int* ry, int* rw, int* rh) {
    PsxVideoConfigTelemetry v;
    psx_video_config_telemetry(&v);
    const bool wide = v.widescreen && !gpu_ws_present_native_43();
    guncon_letterbox(w, h, wide ? v.aspect_num : 4, wide ? v.aspect_den : 3, rx, ry, rw, rh);
    if (!wide) return;
    const int narrow = *rh * 4 / 3;
    *rx += (*rw - narrow) / 2;
    *rw = narrow;
}
int pcs_input_pointer_moved(void) {
    const bool m = g_pointer_moved;
    g_pointer_moved = false;
    return m;
}
int pcs_input_take_click(void) {
    const int c = g_click;
    g_click = 0;
    return c;
}

void pcs_input_begin_capture(int kind, int bind) {
    g_cap_kind = kind;
    g_cap_bind = bind;
    g_cap_result = 0;
    g_cap_deadline = SDL_GetTicks() + 6000;
    g_repeat_dir = PCS_IN_NONE;
    g_q_head = g_q_tail = 0;
}
int pcs_input_capturing(void) { return g_cap_kind >= 0; }
int pcs_input_capture_result(void) {
    const int r = g_cap_result;
    g_cap_result = 0;
    return r;
}

}  // extern "C"
