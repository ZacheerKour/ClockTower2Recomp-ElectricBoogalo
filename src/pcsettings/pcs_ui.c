/* pcs_ui.c -- the PC Settings menu model: pages, rows, cursor, scrolling,
 * value changes, confirm-twice actions and rebind capture. Drawing and the
 * game's look live in the style renderers (pcs_title.c, pause style). */
#include "pcs.h"

#include <stdio.h>
#include <string.h>

PcsUi g_pcs;

#define V(id, caps, text) {PCS_ROW_VALUE, id, caps, text}
#define H(caps, text) {PCS_ROW_HEADER, 0, caps, text}
#define A(id, caps, text) {PCS_ROW_ACTION, id, caps, text}
#define P(id, caps, text) {PCS_ROW_PAGE, id, caps, text}
#define KB(b, caps, text) {PCS_ROW_BIND, PCS_BIND_KEY_FIRST + (b), caps, text}
#define PB(b, caps, text) {PCS_ROW_BIND, PCS_BIND_PAD_FIRST + (b), caps, text}
#define DEFAULTS A(PCS_A_DEFAULTS, "DEFAULTS", "Reset Page")
#define EXIT {PCS_ROW_BACK, 0, "EXIT", "Back"}

static const PcsRow kRoot[] = {
    P(PCS_PAGE_DISPLAY, "DISPLAY", "Display"),
    P(PCS_PAGE_GRAPHICS, "GRAPHICS", "Graphics"),
    P(PCS_PAGE_PERFORMANCE, "PERFORMANCE", "Performance"),
    P(PCS_PAGE_AUDIO, "AUDIO", "Audio"),
    P(PCS_PAGE_CONTROLS, "CONTROLS", "Controls"),
    P(PCS_PAGE_BINDINGS, "BUTTONS AND KEYS", "Buttons and Keys"),
    P(PCS_PAGE_SYSTEM, "SYSTEM", "System"),
    EXIT,
};
static const PcsRow kDisplay[] = {
    H("WINDOW", "Window"),
    V(PCS_S_SCREEN_MODE, "SCREEN", "Screen Mode"),
    V(PCS_S_WINDOW_SIZE, "WINDOW SIZE", "Window Size"),
    V(PCS_S_ASPECT, "ASPECT", "Aspect Ratio"),
    V(PCS_S_VSYNC, "VSYNC", "VSync"),
    H("PICTURE", "Picture"),
    V(PCS_S_SMOOTHING, "SMOOTHING", "Smoothing"),
    V(PCS_S_CRT, "TV LOOK", "TV Look"),
    V(PCS_S_SCANLINES, "SCANLINES", "Scanlines"),
    V(PCS_S_SCANLINE_STRENGTH, "LINE DEPTH", "Scanline Depth"),
    V(PCS_S_SHADER, "SHADER", "Shader"),
    DEFAULTS, EXIT,
};
static const PcsRow kGraphics[] = {
    H("RESOLUTION", "Resolution"),
    V(PCS_S_RESOLUTION, "RENDER SCALE", "Render Scale"),
    V(PCS_S_ANTIALIAS, "ANTIALIASING", "Antialiasing"),
    V(PCS_S_DITHERING, "DITHERING", "Dithering"),
    H("TEXTURES", "Textures"),
    V(PCS_S_TEXTURE_FILTER, "TEXTURES", "Texture Filter"),
#ifdef _WIN32                          /* the launcher enlarges them with a Windows program */
    V(PCS_S_AI_TEXTURES, "AI TEXTURES", "AI Textures"),
#endif
    V(PCS_S_MOVIE_FILTER, "MOVIES", "Movie Filter"),
    V(PCS_S_MIPMAPS, "MIPMAPS", "Mipmaps"),
    V(PCS_S_ANISOTROPY, "ANISOTROPY", "Anisotropy"),
    H("GEOMETRY", "Geometry"),
    V(PCS_S_PGXP, "PGXP", "Wobble Fix (PGXP)"),
    V(PCS_S_PERSPECTIVE, "PERSPECTIVE", "Perspective Fix"),
    V(PCS_S_BLENDING, "BLENDING", "Accurate Blending"),
    V(PCS_S_BLOOM, "BLOOM", "Bloom"),
    DEFAULTS, EXIT,
};
static const PcsRow kPerformance[] = {
    H("RENDERER", "Renderer"),
    V(PCS_S_RENDERER, "RENDERER", "Renderer"),
    V(PCS_S_RENDER_THREAD, "RENDER THREAD", "Render Thread"),
    V(PCS_S_PRESENT_THREAD, "PRESENT THREAD", "Present Thread"),
    V(PCS_S_SMOOTH, "SMOOTH MOTION", "Smooth Motion"),
    H("LOAD", "Load"),
    V(PCS_S_SUPERSAMPLE, "SUPERSAMPLE", "Supersampling"),
    V(PCS_S_FAST_BOOT, "FAST BOOT", "Skip Console Logo"),
    DEFAULTS, EXIT,
};
static const PcsRow kAudio[] = {
    V(PCS_S_VOLUME, "VOLUME", "Volume"),
    V(PCS_S_ENHANCED_AUDIO, "HQ AUDIO", "Enhanced Audio"),
    V(PCS_S_AUDIO_BUFFER, "BUFFER", "Audio Buffer"),
    DEFAULTS, EXIT,
};
static const PcsRow kControls[] = {
    H("CONTROLLER", "Controller"),
    V(PCS_S_INPUT_DEVICE, "PLAYER 1", "Player 1 Uses"),
    V(PCS_S_DEADZONE, "DEADZONE", "Stick Deadzone"),
    H("PS1 MOUSE", "PS1 Mouse"),
    V(PCS_S_MOUSE_SPEED, "MOUSE SPEED", "Mouse Speed"),
    V(PCS_S_MOUSE_CAPTURE, "CAPTURE", "Capture Pointer"),
    DEFAULTS, EXIT,
};
static const PcsRow kBindings[] = {
    H("KEYBOARD", "Keyboard"),
    KB(PCS_BTN_UP, "UP", "Up"), KB(PCS_BTN_DOWN, "DOWN", "Down"),
    KB(PCS_BTN_LEFT, "LEFT", "Left"), KB(PCS_BTN_RIGHT, "RIGHT", "Right"),
    KB(PCS_BTN_CROSS, "CROSS", "Cross"), KB(PCS_BTN_CIRCLE, "CIRCLE", "Circle"),
    KB(PCS_BTN_SQUARE, "SQUARE", "Square"), KB(PCS_BTN_TRIANGLE, "TRIANGLE", "Triangle"),
    KB(PCS_BTN_L1, "L1", "L1"), KB(PCS_BTN_R1, "R1", "R1"),
    KB(PCS_BTN_L2, "L2", "L2"), KB(PCS_BTN_R2, "R2", "R2"),
    KB(PCS_BTN_L3, "L3", "L3"), KB(PCS_BTN_R3, "R3", "R3"),
    KB(PCS_BTN_START, "START", "Start"), KB(PCS_BTN_SELECT, "SELECT", "Select"),
    H("CONTROLLER", "Controller"),
    PB(PCS_BTN_UP, "UP", "Up"), PB(PCS_BTN_DOWN, "DOWN", "Down"),
    PB(PCS_BTN_LEFT, "LEFT", "Left"), PB(PCS_BTN_RIGHT, "RIGHT", "Right"),
    PB(PCS_BTN_CROSS, "CROSS", "Cross"), PB(PCS_BTN_CIRCLE, "CIRCLE", "Circle"),
    PB(PCS_BTN_SQUARE, "SQUARE", "Square"), PB(PCS_BTN_TRIANGLE, "TRIANGLE", "Triangle"),
    PB(PCS_BTN_L1, "L1", "L1"), PB(PCS_BTN_R1, "R1", "R1"),
    PB(PCS_BTN_L2, "L2", "L2"), PB(PCS_BTN_R2, "R2", "R2"),
    PB(PCS_BTN_L3, "L3", "L3"), PB(PCS_BTN_R3, "R3", "R3"),
    PB(PCS_BTN_START, "START", "Start"), PB(PCS_BTN_SELECT, "SELECT", "Select"),
    DEFAULTS, EXIT,
};
static const PcsRow kSystem[] = {
    V(PCS_S_REWIND, "REWIND", "Rewind"),
    A(PCS_A_RESTART_GAME, "RESTART GAME", "Restart Game"),
    A(PCS_A_RESET_ALL, "RESET ALL", "Reset All PC Settings"),
    A(PCS_A_QUIT, "QUIT GAME", "Quit Game"),
    EXIT,
};

#define PAGE(caps, text, rows) {caps, text, rows, (int)(sizeof rows / sizeof rows[0])}
static const PcsPageDef kPages[PCS_PAGE_COUNT] = {
    PAGE("PC SETTINGS", "PC Settings", kRoot),
    PAGE("DISPLAY", "Display", kDisplay),
    PAGE("GRAPHICS", "Graphics", kGraphics),
    PAGE("PERFORMANCE", "Performance", kPerformance),
    PAGE("AUDIO", "Audio", kAudio),
    PAGE("CONTROLS", "Controls", kControls),
    PAGE("BUTTONS AND KEYS", "Buttons and Keys", kBindings),
    PAGE("SYSTEM", "System", kSystem),
};

const PcsPageDef *pcs_page(int page) {
    return page >= 0 && page < PCS_PAGE_COUNT ? &kPages[page] : NULL;
}

int pcs_row_selectable(const PcsRow *row) { return row && row->kind != PCS_ROW_HEADER; }

int pcs_row_enabled(const PcsRow *row) {
    if (!row) return 0;
    switch (row->kind) {
    case PCS_ROW_VALUE: return pcs_setting_enabled(row->id);
    case PCS_ROW_ACTION: return pcs_action_enabled(row->id);
    default: return 1;
    }
}

static const PcsRow *current_row(void) {
    const PcsPageDef *p = pcs_page(g_pcs.page);
    return p && g_pcs.cursor >= 0 && g_pcs.cursor < p->count ? &p->rows[g_pcs.cursor] : NULL;
}

static void notice(const char *caps, const char *text, int frames) {
    g_pcs.notice_caps = caps;
    g_pcs.notice_text = text;
    g_pcs.notice_frames = frames;
}

static void keep_visible(void) {
    const PcsPageDef *p = pcs_page(g_pcs.page);
    const int vis = g_pcs.visible > 0 ? g_pcs.visible : 1;
    if (!p) return;
    int top = g_pcs.cursor;
    /* Show the section header directly above the cursor with it. */
    if (top > 0 && p->rows[top - 1].kind == PCS_ROW_HEADER) --top;
    if (top < g_pcs.scroll) g_pcs.scroll = top;
    if (g_pcs.cursor >= g_pcs.scroll + vis) g_pcs.scroll = g_pcs.cursor - vis + 1;
    if (g_pcs.scroll > p->count - vis) g_pcs.scroll = p->count - vis;
    if (g_pcs.scroll < 0) g_pcs.scroll = 0;
}

static int first_selectable(int page) {
    const PcsPageDef *p = pcs_page(page);
    for (int i = 0; p && i < p->count; ++i)
        if (pcs_row_selectable(&p->rows[i])) return i;
    return 0;
}

static void enter_page(int page, int cursor) {
    g_pcs.page = page;
    g_pcs.cursor = cursor >= 0 ? cursor : first_selectable(page);
    g_pcs.scroll = 0;
    g_pcs.armed = -1;
    keep_visible();
}

void pcs_ui_open(int visible_rows, int style) {
    memset(&g_pcs, 0, sizeof g_pcs);
    g_pcs.open = 1;
    g_pcs.style = style;
    g_pcs.visible = visible_rows;
    g_pcs.capture_bind = -1;
    for (int i = 0; i < PCS_PAGE_COUNT; ++i) g_pcs.stack_cursor[i] = -1;
    pcs_settings_sync_live();
    enter_page(PCS_PAGE_ROOT, -1);
    pcs_input_set_open(1);
}

void pcs_ui_close(void) {
    g_pcs.open = 0;
    g_pcs.capture_bind = -1;
    pcs_input_set_open(0);
}

static int move_cursor(int dir, int wrap) {
    const PcsPageDef *p = pcs_page(g_pcs.page);
    if (!p) return 0;
    int i = g_pcs.cursor;
    for (int n = 0; n < p->count; ++n) {
        i += dir;
        if (i < 0 || i >= p->count) {
            if (!wrap) return 0;
            i = i < 0 ? p->count - 1 : 0;
        }
        if (pcs_row_selectable(&p->rows[i])) {
            if (i == g_pcs.cursor) return 0;
            g_pcs.cursor = i;
            g_pcs.armed = -1;
            keep_visible();
            return 1;
        }
    }
    return 0;
}

static void go_back(void) {
    g_pcs.armed = -1;
    if (g_pcs.page == PCS_PAGE_ROOT) {
        g_pcs.close_request = 1;
        g_pcs.sound = PCS_SND_BACK;
        return;
    }
    const int from = g_pcs.page;
    const PcsPageDef *root = pcs_page(PCS_PAGE_ROOT);
    int cursor = -1;
    for (int i = 0; i < root->count; ++i)
        if (root->rows[i].kind == PCS_ROW_PAGE && root->rows[i].id == from) cursor = i;
    enter_page(PCS_PAGE_ROOT, cursor);
    g_pcs.sound = PCS_SND_BACK;
}

static void refused(const PcsRow *row) {
    const char *caps = NULL, *text = NULL;
    if (row && row->kind == PCS_ROW_VALUE) {
        caps = pcs_setting_disabled_reason(row->id, 1);
        text = pcs_setting_disabled_reason(row->id, 0);
    }
    notice(caps ? caps : "NOT AVAILABLE NOW", text ? text : "Not available right now.", 150);
    g_pcs.sound = PCS_SND_ERROR;
}

static void change_value(const PcsRow *row, int dir, int wrap) {
    PcsValueInfo info;
    if (!pcs_setting_info(row->id, &info)) return;
    if (!pcs_setting_enabled(row->id)) { refused(row); return; }
    const int cur = pcs_setting_get(row->id);
    int next;
    if (info.kind == PCS_V_SLIDER) {
        next = cur + dir * info.step;
        if (next > info.maximum) next = wrap ? info.minimum : info.maximum;
        if (next < info.minimum) next = wrap ? info.maximum : info.minimum;
    } else {
        next = cur + dir;
        if (next >= info.count) next = wrap || info.kind == PCS_V_TOGGLE ? 0 : info.count - 1;
        if (next < 0) next = wrap || info.kind == PCS_V_TOGGLE ? info.count - 1 : 0;
    }
    if (next == cur) return;
    const int rc = pcs_setting_set(row->id, next);
    if (rc == PCS_SET_REFUSED) { refused(row); return; }
    g_pcs.sound = PCS_SND_TOGGLE;
    if (rc == PCS_SET_RESTART)
        notice("RESTART TO APPLY", "Applies after a restart.", 150);
}

static int action_needs_confirm(int action) {
    return action == PCS_A_RESTART_GAME || action == PCS_A_RESET_ALL ||
           action == PCS_A_QUIT || action == PCS_A_DEFAULTS;
}

static void run_action(const PcsRow *row) {
    if (!pcs_action_enabled(row->id)) { refused(row); return; }
    if (action_needs_confirm(row->id) && g_pcs.armed != g_pcs.cursor) {
        g_pcs.armed = g_pcs.cursor;
        notice("PRESS AGAIN", "Press again to confirm.", 240);
        g_pcs.sound = PCS_SND_CONFIRM;
        return;
    }
    g_pcs.armed = -1;
    if (pcs_action_run(row->id, g_pcs.page)) {
        g_pcs.sound = PCS_SND_CONFIRM;
        if (row->id == PCS_A_DEFAULTS || row->id == PCS_A_RESET_ALL)
            notice("DEFAULTS RESTORED", "Default settings restored.", 150);
    } else {
        refused(row);
    }
}

static void confirm(void) {
    const PcsRow *row = current_row();
    if (!row) return;
    switch (row->kind) {
    case PCS_ROW_PAGE:
        g_pcs.stack_cursor[PCS_PAGE_ROOT] = g_pcs.cursor;
        enter_page(row->id, -1);
        g_pcs.sound = PCS_SND_CONFIRM;
        break;
    case PCS_ROW_BACK:
        go_back();
        break;
    case PCS_ROW_VALUE: {
        PcsValueInfo info;
        if (pcs_setting_info(row->id, &info) && info.kind != PCS_V_SLIDER)
            change_value(row, +1, 1);
        else if (!pcs_setting_enabled(row->id))
            refused(row);
        break;
    }
    case PCS_ROW_ACTION:
        run_action(row);
        break;
    case PCS_ROW_BIND:
        g_pcs.capture_bind = row->id;
        pcs_input_begin_capture(row->id >= PCS_BIND_PAD_FIRST, row->id);
        g_pcs.sound = PCS_SND_CONFIRM;
        break;
    }
}

void pcs_ui_hover(int row) {
    const PcsPageDef *p = pcs_page(g_pcs.page);
    if (!p || row < 0 || row >= p->count || row == g_pcs.cursor ||
        !pcs_row_selectable(&p->rows[row]) || g_pcs.capture_bind >= 0) return;
    g_pcs.cursor = row;
    g_pcs.armed = -1;
    keep_visible();
    g_pcs.sound = PCS_SND_MOVE;
}

void pcs_ui_handle(int action, int row_at_pointer) {
    if (!g_pcs.open || g_pcs.capture_bind >= 0) return;
    const PcsRow *row = current_row();
    switch (action) {
    case PCS_IN_UP: case PCS_IN_WHEEL_UP:
        if (move_cursor(-1, action == PCS_IN_UP)) g_pcs.sound = PCS_SND_MOVE;
        break;
    case PCS_IN_DOWN: case PCS_IN_WHEEL_DOWN:
        if (move_cursor(+1, action == PCS_IN_DOWN)) g_pcs.sound = PCS_SND_MOVE;
        break;
    case PCS_IN_PAGE_UP: case PCS_IN_PAGE_DOWN: {
        int moved = 0;
        for (int i = 0; i < (g_pcs.visible > 1 ? g_pcs.visible - 1 : 1); ++i)
            moved |= move_cursor(action == PCS_IN_PAGE_UP ? -1 : +1, 0);
        if (moved) g_pcs.sound = PCS_SND_MOVE;
        break;
    }
    case PCS_IN_LEFT: case PCS_IN_RIGHT:
        if (row && row->kind == PCS_ROW_VALUE) {
            PcsValueInfo info;
            const int wrap = pcs_setting_info(row->id, &info) && info.kind != PCS_V_SLIDER;
            change_value(row, action == PCS_IN_LEFT ? -1 : +1, wrap);
        }
        break;
    case PCS_IN_CONFIRM:
        confirm();
        break;
    case PCS_IN_CLICK: {
        const PcsPageDef *p = pcs_page(g_pcs.page);
        if (!p || row_at_pointer < 0 || row_at_pointer >= p->count ||
            !pcs_row_selectable(&p->rows[row_at_pointer])) break;
        if (row_at_pointer != g_pcs.cursor) {
            g_pcs.cursor = row_at_pointer;
            g_pcs.armed = -1;
            keep_visible();
        }
        row = current_row();
        if (row->kind == PCS_ROW_VALUE) {
            PcsValueInfo info;
            if (pcs_setting_info(row->id, &info) && info.kind == PCS_V_SLIDER)
                change_value(row, +1, 1);   /* the renderer sets sliders by position */
            else
                confirm();
        } else {
            confirm();
        }
        break;
    }
    case PCS_IN_BACK: case PCS_IN_RCLICK:
        go_back();
        break;
    }
}

/* Mouse on a slider's bar: set it from the pointer position (0..1000). */
void pcs_ui_set_slider(int row_index, int fill_milli) {
    const PcsPageDef *p = pcs_page(g_pcs.page);
    if (!p || row_index < 0 || row_index >= p->count) return;
    const PcsRow *row = &p->rows[row_index];
    PcsValueInfo info;
    if (row->kind != PCS_ROW_VALUE || !pcs_setting_info(row->id, &info) ||
        info.kind != PCS_V_SLIDER) return;
    g_pcs.cursor = row_index;
    keep_visible();
    if (!pcs_setting_enabled(row->id)) { refused(row); return; }
    if (fill_milli < 0) fill_milli = 0;
    if (fill_milli > 1000) fill_milli = 1000;
    const int span = info.maximum - info.minimum;
    int v = info.minimum + (span * fill_milli + 500) / 1000;
    v = info.minimum + ((v - info.minimum + info.step / 2) / info.step) * info.step;
    if (v > info.maximum) v = info.maximum;
    if (v == pcs_setting_get(row->id)) return;
    const int rc = pcs_setting_set(row->id, v);
    if (rc == PCS_SET_REFUSED) { refused(row); return; }
    g_pcs.sound = PCS_SND_TOGGLE;
    if (rc == PCS_SET_RESTART)
        notice("RESTART TO APPLY", "Applies after a restart.", 150);
}

void pcs_ui_tick(void) {
    if (g_pcs.notice_frames > 0) --g_pcs.notice_frames;
    if (g_pcs.capture_bind >= 0) {
        const int r = pcs_input_capture_result();
        if (r != 0) {
            g_pcs.sound = r > 0 ? PCS_SND_TOGGLE : PCS_SND_BACK;
            g_pcs.capture_bind = -1;
        }
    }
}

void pcs_row_value(const PcsRow *row, int caps, char *out, int cap) {
    out[0] = 0;
    if (!row) return;
    if (row->kind == PCS_ROW_BIND) {
        if (g_pcs.capture_bind == row->id)
            snprintf(out, (size_t)cap, "%s", caps ? "?" : "...");
        else
            pcs_binding_name(row->id, caps, out, cap);
        return;
    }
    if (row->kind != PCS_ROW_VALUE) return;
    PcsValueInfo info;
    if (!pcs_setting_info(row->id, &info)) return;
    const int v = pcs_setting_get(row->id);
    if (info.kind == PCS_V_SLIDER) {
        snprintf(out, (size_t)cap, "%d", v);
        return;
    }
    const char *const *labels = caps ? info.caps : info.text;
    if (v >= 0 && v < info.count && labels) snprintf(out, (size_t)cap, "%s", labels[v]);
}

int pcs_row_slider_fill(const PcsRow *row) {
    PcsValueInfo info;
    if (!row || row->kind != PCS_ROW_VALUE || !pcs_setting_info(row->id, &info) ||
        info.kind != PCS_V_SLIDER || info.maximum <= info.minimum) return -1;
    return (pcs_setting_get(row->id) - info.minimum) * 1000 / (info.maximum - info.minimum);
}

void pcs_prompt_for(int dev, int style, int capture, int caps, char *out, int cap) {
    if (capture >= 0) {
        const int pad = capture >= PCS_BIND_PAD_FIRST;
        snprintf(out, (size_t)cap, "%s", caps
                 ? (pad ? "PRESS A BUTTON  ESC CANCEL" : "PRESS A KEY  ESC CANCEL")
                 : (pad ? "Press a button  Esc: Cancel" : "Press a key  Esc: Cancel"));
        return;
    }
    const char *c;
    if (dev == PCS_DEV_MOUSE)
        c = caps ? "CLICK SELECT  RIGHT CLICK BACK" : "L-Click Select  R-Click Back";
    else if (dev == PCS_DEV_GAMEPAD && style == PCS_PAD_XBOX)
        c = caps ? "A SELECT  B BACK" : "A Select  B Back";
    else if (dev == PCS_DEV_GAMEPAD && style == PCS_PAD_NINTENDO)
        c = caps ? "B SELECT  A BACK" : "B Select  A Back";
    else if (dev == PCS_DEV_GAMEPAD)
        c = caps ? "CROSS SELECT  CIRCLE BACK" : "\x81\x7e Select  \x81\x9b Back";
    else
        c = caps ? "ENTER SELECT  ESC BACK" : "Enter Select  Esc Back";
    snprintf(out, (size_t)cap, "%s", c);
}

void pcs_prompt(int caps, char *out, int cap) {
    pcs_prompt_for(pcs_input_last_device(), pcs_input_pad_style(), g_pcs.capture_bind, caps, out, cap);
}

/* Every fixed string the pages can draw (titles, rows, notices). */
static const char *const kNoticesCaps[] = {
    "NOT AVAILABLE NOW", "RESTART TO APPLY", "PRESS AGAIN", "DEFAULTS RESTORED",
    PCS_RESTART_LINE_CAPS,
};
static const char *const kNoticesText[] = {
    "Not available right now.", "Applies after a restart.",
    "Press again to confirm.", "Default settings restored.", PCS_RESTART_LINE_TEXT,
};

/* max_cells > 0 (pause style): the string must also fit in that many cells. */
static int check_fit(int caps, const char *s, int max_cells, char *out, int cap, int *bad) {
    if ((caps ? pcs_big_font_supports(s) : pcs_pause_font_supports(s)) &&
        (caps || max_cells <= 0 || pcs_pause_text_cells(s) <= max_cells)) return 1;
    ++*bad;
    const size_t n = strlen(out);
    if ((int)n < cap - 1) snprintf(out + n, (size_t)(cap - (int)n), "%s\"%s\"", n ? "," : "", s);
    return 0;
}

static int check(int caps, const char *s, char *out, int cap, int *bad) {
    return check_fit(caps, s, 0, out, cap, bad);
}

/* Pause style: label, '/', the longest value and the restart mark. */
static void row_with_value(const PcsRow *row, char *buf, int cap) {
    int vmax = 0;
    const char *longest = "";
    PcsValueInfo info;
    if (row->kind == PCS_ROW_BIND) {
        vmax = PCS_PAUSE_BIND_CELLS;   /* names are checked by the settings */
    } else if (pcs_setting_info(row->id, &info)) {
        if (info.kind == PCS_V_SLIDER) vmax = 8 + 1 + 3;   /* bar, space, number */
        for (int v = 0; info.kind != PCS_V_SLIDER && info.text && v < info.count; ++v)
            if (pcs_pause_text_cells(info.text[v]) > vmax) {
                vmax = pcs_pause_text_cells(info.text[v]);
                longest = info.text[v];
            }
    }
    snprintf(buf, (size_t)cap, "%s/%*s%s*", row->text, vmax - (int)strlen(longest), "", longest);
}

int pcs_ui_validate(int caps, char *out, int cap) {
    int bad = 0;
    char buf[96];
    for (int p = 0; p < PCS_PAGE_COUNT; ++p) {
        const PcsPageDef *page = pcs_page(p);
        check_fit(caps, caps ? page->caps : page->text, PCS_PAUSE_ROW_CELLS - 1, out, cap, &bad);
        for (int i = 0; i < page->count; ++i) {
            const PcsRow *row = &page->rows[i];
            const char *label = caps ? row->caps : row->text;
            if (row->kind == PCS_ROW_HEADER)
                snprintf(buf, sizeof buf, caps ? "- %s -" : "%s", label);
            else if (row->kind == PCS_ROW_VALUE || row->kind == PCS_ROW_BIND) {
                if (caps) snprintf(buf, sizeof buf, "%s/", label);
                else row_with_value(row, buf, sizeof buf);
            } else
                snprintf(buf, sizeof buf, "%s", label);
            check_fit(caps, buf, PCS_PAUSE_ROW_CELLS, out, cap, &bad);
        }
    }
    const char *const *notices = caps ? kNoticesCaps : kNoticesText;
    for (size_t i = 0; i < sizeof kNoticesCaps / sizeof kNoticesCaps[0]; ++i)
        check_fit(caps, notices[i], PCS_PAUSE_ROW_CELLS - 1, out, cap, &bad);
    check(caps, caps ? "?" : "...", out, cap, &bad);   /* binding being captured */
    for (int dev = 0; dev < 3; ++dev)
        for (int style = 0; style < 3; ++style)
            for (int c = 0; c < 3; ++c) {
                static const int kCapture[3] = {-1, PCS_BIND_KEY_FIRST, PCS_BIND_PAD_FIRST};
                pcs_prompt_for(dev, style, kCapture[c], caps, buf, sizeof buf);
                check_fit(caps, buf, PCS_PAUSE_ROW_CELLS - 1, out, cap, &bad);
            }
    return bad;
}
