/* pcs.h -- "PC Settings" for Clock Tower II: shared declarations.
 *
 * The PC Settings pages are drawn by the game itself: the title-screen
 * Options style (big capital font, centred rows, fading highlight) when they
 * are opened from the title Options screen, and the Pause Menu style when
 * they are opened from the in-game Pause Menu.
 *
 * Pieces:
 *   pcs_settings.cpp  settings registry: read, apply live, save to the port's
 *                     own settings.toml / keybinds.ini / input.ini (never the
 *                     game's memory card or its RAM option byte)
 *   pcs_input.cpp     host input: SDL events -> menu actions, rebind capture,
 *                     last-used device, pointer position, game-input capture
 *   pcs_ui.c          the menu model: pages, rows, cursor, scrolling, actions
 *   pcs_font.c        glyph tables of the game's fonts, label validation
 *   pcs_title.c       title Options hooks and the title-style renderer
 *   pcs_pause.c       in-game Pause Menu hooks and the pause-style renderer
 *   pcs_plugin.c      plugin registration and activation
 *
 * Everything runs on the emulation (main) thread: guest hooks, the VBlank
 * service and the SDL event sink all run there.
 */
#ifndef CT2_PCS_H
#define CT2_PCS_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct CPUState;

void ct2_smooth_enable(int on);     /* src/smooth: 60 pictures per second in gameplay */

/* ------------------------------------------------------------------------
 * Settings registry (pcs_settings.cpp)
 * ---------------------------------------------------------------------- */
enum PcsSetting {
    /* Display */
    PCS_S_SCREEN_MODE, PCS_S_WINDOW_SIZE, PCS_S_ASPECT, PCS_S_VSYNC, PCS_S_SMOOTHING,
    PCS_S_CRT, PCS_S_SCANLINES, PCS_S_SCANLINE_STRENGTH, PCS_S_SHADER,
    /* Graphics */
    PCS_S_RESOLUTION, PCS_S_TEXTURE_FILTER, PCS_S_AI_TEXTURES, PCS_S_MOVIE_FILTER, PCS_S_DITHERING,
    PCS_S_ANTIALIAS, PCS_S_PGXP, PCS_S_PERSPECTIVE, PCS_S_MIPMAPS,
    PCS_S_ANISOTROPY, PCS_S_BLENDING, PCS_S_BLOOM,
    /* Performance */
    PCS_S_RENDERER, PCS_S_RENDER_THREAD, PCS_S_PRESENT_THREAD, PCS_S_SMOOTH,
    PCS_S_SUPERSAMPLE, PCS_S_FAST_BOOT,
    /* Audio */
    PCS_S_VOLUME, PCS_S_ENHANCED_AUDIO, PCS_S_AUDIO_BUFFER,
    /* Controls */
    PCS_S_INPUT_DEVICE, PCS_S_DEADZONE, PCS_S_MOUSE_SPEED,
    PCS_S_MOUSE_CAPTURE,
    /* System */
    PCS_S_REWIND,
    PCS_S_COUNT
};

enum PcsValueKind { PCS_V_TOGGLE, PCS_V_CHOICE, PCS_V_SLIDER };

typedef struct PcsValueInfo {
    int kind;                  /* PcsValueKind */
    int minimum, maximum, step;/* slider range; choices: 0..count-1 */
    int count;                 /* number of choices (toggle: 2) */
    const char *const *caps;   /* choice labels for the big capital font */
    const char *const *text;   /* choice labels for the mixed-case font */
    int restart;               /* 1: only takes effect at the next start */
} PcsValueInfo;

/* Result of pcs_setting_set. */
enum { PCS_SET_REFUSED = 0, PCS_SET_LIVE = 1, PCS_SET_RESTART = 2 };

void pcs_settings_start(void);                /* before the window opens: its shape */
void pcs_settings_init(void);                 /* load boot values once */
int  pcs_setting_info(int id, PcsValueInfo *out);
int  pcs_setting_get(int id);
int  pcs_setting_default(int id);
void pcs_settings_sync_live(void);   /* re-read values that change outside the menu */
int  pcs_setting_set(int id, int value);      /* saves immediately */
int  pcs_setting_enabled(int id);             /* 0 = greyed out */
/* 1 while the saved value differs from the one this session started with and
 * the setting only applies at the next start. */
int  pcs_setting_pending_restart(int id);
int  pcs_any_restart_pending(void);
/* Text shown under a greyed-out row's reason, or NULL. */
const char *pcs_setting_disabled_reason(int id, int caps);

/* Bindings: PCS_BIND_KEY_FIRST + button, PCS_BIND_PAD_FIRST + button, where
 * button is a PcsButton (the 16 PlayStation pad buttons). */
enum PcsButton {
    PCS_BTN_UP, PCS_BTN_DOWN, PCS_BTN_LEFT, PCS_BTN_RIGHT,
    PCS_BTN_CROSS, PCS_BTN_CIRCLE, PCS_BTN_SQUARE, PCS_BTN_TRIANGLE,
    PCS_BTN_L1, PCS_BTN_R1, PCS_BTN_L2, PCS_BTN_R2,
    PCS_BTN_L3, PCS_BTN_R3, PCS_BTN_START, PCS_BTN_SELECT,
    PCS_BTN_COUNT
};
#define PCS_BIND_KEY_FIRST 0
#define PCS_BIND_PAD_FIRST PCS_BTN_COUNT
#define PCS_BIND_COUNT (2 * PCS_BTN_COUNT)
/* Name of what is bound, in the big capital font's alphabet (caps=1) or in
 * normal mixed case (caps=0). Written into out (cap bytes). */
void pcs_binding_name(int bind, int caps, char *out, int cap);
/* Store a captured key (SDL scancode) or gamepad source (input.ini token). */
int  pcs_binding_set_key(int bind, int scancode);
int  pcs_binding_set_pad(int bind, const char *token);
void pcs_bindings_reset(int keyboard, int gamepad);

enum PcsAction {
    PCS_A_DEFAULTS,        /* reset the current page */
    PCS_A_RESTART_GAME,
    PCS_A_RESET_ALL,
    PCS_A_QUIT,
    PCS_A_COUNT
};
/* Runs an action; returns 1 when it did something. */
int  pcs_action_run(int action, int page);
int  pcs_action_enabled(int action);
/* Reset every setting on a page (ids listed by the UI) to its default. */
void pcs_settings_reset(const int *ids, int count);

/* Called from the VBlank plugin: applies queued live changes at a frame
 * boundary. */
void pcs_settings_service(void);
/* The fullscreen key: windowed and the last fullscreen mode in turn. 0 when refused. */
int  pcs_settings_toggle_fullscreen(void);

/* ------------------------------------------------------------------------
 * Host input (pcs_input.cpp)
 * ---------------------------------------------------------------------- */
enum PcsInputAction {
    PCS_IN_NONE, PCS_IN_UP, PCS_IN_DOWN, PCS_IN_LEFT, PCS_IN_RIGHT,
    PCS_IN_CONFIRM, PCS_IN_BACK, PCS_IN_PAGE_UP, PCS_IN_PAGE_DOWN,
    PCS_IN_CLICK, PCS_IN_RCLICK, PCS_IN_WHEEL_UP, PCS_IN_WHEEL_DOWN
};
enum PcsDevice { PCS_DEV_KEYBOARD, PCS_DEV_GAMEPAD, PCS_DEV_MOUSE };
enum PcsPadStyle { PCS_PAD_PLAYSTATION, PCS_PAD_XBOX, PCS_PAD_NINTENDO };

void pcs_input_init(void);
/* While open, game input reads as released and every host event goes to the
 * menu. Closing keeps the game's input blocked until all keys and buttons
 * that were down are released, so no press leaks into the game's own menu. */
void pcs_input_set_open(int open);
int  pcs_input_is_open(void);
/* Next queued action, or PCS_IN_NONE. Repeats for held directions are
 * generated here. */
int  pcs_input_next(void);
void pcs_input_tick(void);                    /* once per frame */
void pcs_input_flush(void);
void pcs_input_savestate_loaded(void);
int  pcs_input_last_device(void);
int  pcs_input_pad_style(void);
/* Test bench: treat every controller as this style (-1: detect again). */
void pcs_input_force_pad_style(int style);
void pcs_input_set_game_pointer(int on);   /* game thread: the game draws a mouse pointer */
const char *pcs_input_debug(void);            /* test bench JSON fragment */
/* Pointer in game-screen pixels of the current display; 0 when the pointer
 * is outside the picture or has not moved. */
int  pcs_input_pointer(int *x, int *y);
/* Size of the game's current display in pixels (the pointer's space). */
void pcs_input_display(int *w, int *h);
/* Where the game's own 4:3 picture, which flat pieces keep to, is in a w x h window. */
void pcs_input_picture(int w, int h, int *rx, int *ry, int *rw, int *rh);
/* Moved since the last call (hover should follow the pointer only then). */
int  pcs_input_pointer_moved(void);
/* Port 1 is a pad until the host mouse moves in a scene only the game's own
 * PlayStation Mouse support covers; then a PS1 Mouse is plugged in, until the
 * next key or pad press. pad_screen = 1 on the screens our hooks drive (title
 * Options, the Pause Menu): those keep the pad. Once per VBlank. */
void pcs_input_port_tick(int pad_screen);
/* Test bench: a relative mouse event, as if the window had the focus. */
void pcs_input_test_mouse(float dx, float dy, int buttons);
/* Mouse clicks on the game's own screens while PC Settings is closed (the
 * game itself never sees host mouse buttons). 1 = left, 2 = right. */
int  pcs_input_take_click(void);
/* Rebind capture. kind 0 = keyboard key, 1 = gamepad source. */
void pcs_input_begin_capture(int kind, int bind);
int  pcs_input_capturing(void);
/* 1 = captured, -1 = cancelled, 0 = still waiting. */
int  pcs_input_capture_result(void);
/* Host services available? (window and OpenGL provider attached) */
int  pcs_host_attached(void);
const void *pcs_host(void);                   /* const PsxMenuHost* or NULL */

/* ------------------------------------------------------------------------
 * Menu model (pcs_ui.c)
 * ---------------------------------------------------------------------- */
enum PcsRowKind {
    PCS_ROW_HEADER,   /* section header: not selectable */
    PCS_ROW_VALUE,    /* id = PcsSetting */
    PCS_ROW_ACTION,   /* id = PcsAction */
    PCS_ROW_BIND,     /* id = binding index */
    PCS_ROW_PAGE,     /* id = page to open */
    PCS_ROW_BACK      /* leave the page */
};
typedef struct PcsRow {
    uint8_t kind;
    uint8_t id;
    const char *caps;   /* label in the big capital font's alphabet */
    const char *text;   /* label for the mixed-case Pause Menu font */
} PcsRow;

enum PcsPage {
    PCS_PAGE_ROOT, PCS_PAGE_DISPLAY, PCS_PAGE_GRAPHICS, PCS_PAGE_PERFORMANCE,
    PCS_PAGE_AUDIO, PCS_PAGE_CONTROLS, PCS_PAGE_BINDINGS, PCS_PAGE_SYSTEM,
    PCS_PAGE_COUNT
};
typedef struct PcsPageDef {
    const char *caps, *text;
    const PcsRow *rows;
    int count;
} PcsPageDef;
const PcsPageDef *pcs_page(int page);

enum PcsSound { PCS_SND_NONE, PCS_SND_MOVE, PCS_SND_CONFIRM, PCS_SND_BACK,
                PCS_SND_TOGGLE, PCS_SND_ERROR };

enum PcsStyle { PCS_STYLE_TITLE, PCS_STYLE_PAUSE };

typedef struct PcsUi {
    int open;
    int style;             /* PcsStyle: which screen opened the pages */
    int page;
    int cursor;            /* row index in the page */
    int scroll;            /* first visible row */
    int visible;           /* rows the style can show at once */
    int armed;             /* action row waiting for a second confirm */
    int capture_bind;      /* -1 or binding being captured */
    int notice_frames;     /* >0: show notice */
    const char *notice_caps, *notice_text;
    int sound;             /* PcsSound to play this frame */
    int close_request;     /* the page stack was left: return to the game */
    int stack_cursor[PCS_PAGE_COUNT];
} PcsUi;

extern PcsUi g_pcs;
void pcs_ui_open(int visible_rows, int style);
void pcs_ui_close(void);
/* Feed one host action. row_at_pointer: row under the pointer for clicks
 * (-1 none). */
void pcs_ui_handle(int action, int row_at_pointer);
/* Pointer hover: select the row (no sound when it is already selected). */
void pcs_ui_hover(int row);
/* Mouse on a slider's bar: set it from the position (0..1000). */
void pcs_ui_set_slider(int row, int fill_milli);
void pcs_ui_tick(void);
int  pcs_row_selectable(const PcsRow *row);
/* Value text of a row for drawing (caps or mixed case). */
void pcs_row_value(const PcsRow *row, int caps, char *out, int cap);
/* 0..1000 slider fill for slider rows, -1 otherwise. */
int  pcs_row_slider_fill(const PcsRow *row);
int  pcs_row_enabled(const PcsRow *row);
/* Prompt line for the current device: e.g. "ENTER SELECT  ESC BACK". */
void pcs_prompt(int caps, char *out, int cap);
void pcs_prompt_for(int device, int pad_style, int capture_bind, int caps, char *out, int cap);
#define PCS_RESTART_LINE_CAPS "RESTART NEEDED FOR MARKED ROWS"
#define PCS_RESTART_LINE_TEXT "* = applies after a restart"
/* Pause style: cells a row's text may use (the window is 30 cells wide and
 * the row's closing tab takes one), and cells left for a binding's name. */
#define PCS_PAUSE_ROW_CELLS 29
#define PCS_PAUSE_BIND_CELLS 19
/* Font coverage checks: append each string the font of a style cannot draw
 * to out (JSON strings, comma separated); return how many failed. caps = 1:
 * the title style's big capital font, 0: the Pause Menu's mixed-case font. */
int  pcs_ui_validate(int caps, char *out, int cap);
int  pcs_settings_validate(int caps, char *out, int cap);

/* ------------------------------------------------------------------------
 * Fonts (pcs_font.c)
 * ---------------------------------------------------------------------- */
/* Big title-menu font. Characters it has natively, plus Q and Z, which are
 * composed from pieces of other glyphs on the same texture page. */
int  pcs_big_font_has(char c);
/* 1 when every character of s can be drawn with the big font. */
int  pcs_big_font_supports(const char *s);
/* Up to 4 sprites per character: u, v, w, h, dx, dy, clut (0 = letters,
 * 1 = digits palette). Returns the sprite count. */
typedef struct PcsGlyphPart { uint8_t u, v, w, h; int8_t dx, dy; uint8_t digits; } PcsGlyphPart;
int  pcs_big_glyph(char c, PcsGlyphPart parts[4]);
#define PCS_BIG_ADVANCE 22

/* Pause Menu font (8x8 cells): every printable ASCII character, plus the
 * Shift-JIS button and arrow symbols the game itself prints (two cells
 * each). Bytes the game reads as layout codes are not text. */
int  pcs_pause_font_supports(const char *s);
/* Cells a string occupies in the Pause Menu font (SJIS symbols take two). */
int  pcs_pause_text_cells(const char *s);

#ifdef __cplusplus
}
#endif
#endif
