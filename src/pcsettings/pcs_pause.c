/* pcs_pause.c -- PC Settings inside the in-game Pause Menu.
 *
 * The Pause Menu is a text window of the in-game module's window system
 * (docs/PAUSE_MENU_RE.md): a grid of 8x8 cells that the game fills each
 * frame with printf-style text carrying inline layout codes (colour, the
 * red selection bar, the underlined title), then draws with its own font,
 * box and fade-in. The pointer is the game's own; it picks the row under it.
 *
 * Here the menu gets one more row, PC Settings, under the last one: the
 * menu window is opened two cells taller (the game's opener runs with its
 * size record enlarged for that one call), the game's own menu code still
 * runs every frame, and the new row is printed into the same window with
 * the same codes the game uses for its rows. Choosing it hides the menu
 * window and opens a window of the same kind for the PC Settings pages.
 *
 * Guest functions replaced while the in-game module is resident (checked by
 * code words, because the title module loads over the same addresses):
 *   0x80075c14  pause screens' dispatcher     wraps the original: the host
 *               mouse drives the game's pointer, clicks become Cross/Circle
 *   0x80076068  open the Pause Menu window    runs the original, taller
 *   0x80076194  Pause Menu frame (state 2)    wraps the original
 *
 * Like the game's menu, the pause style plays no sounds (the game lowers the
 * music while paused and its menus are silent). The Event Cut and Vibration
 * rows stay the game's own; nothing here writes the game's option byte or
 * its memory card. */
#include "pcs.h"

#include "cpu_state.h"
#include "mod_plugins.h"

#include <stdio.h>
#include <string.h>

/* ---- the in-game module --------------------------------------------------- */
#define FN_PAUSE_DISPATCH 0x80075c14u  /* runs the current pause state */
#define FN_PAUSE_OPEN    0x80076068u   /* creates the Pause Menu window */
#define FN_PAUSE_FRAME   0x80076194u   /* menu state 2: hover, print, input */
#define FN_WIN_CREATE    0x80078f98u   /* (x, y, columns, rows) -> window */
#define FN_WIN_DESTROY   0x800790ccu
#define FN_WIN_PRINT     0x8007932cu   /* (window, format, ...) appends text */
#define FN_POINTER_SET   0x800a269cu   /* (x, y), also resets the pointer trail */

#define G_STATE          0x800d84e0u   /* pause menu state machine */
#define G_WIN_MENU       0x800b720cu
#define G_WIN_SLOT       0x800b7218u   /* Screen Adjust's window slot */
#define G_SNAP           0x800b71c4u   /* row rect the pointer settles in */
#define G_SNAP_RECT      0x800b71c8u
#define G_POINTER        0x800b7a5cu   /* x, y (screen centre = 0, 0) */
#define G_CLAMP_MAX      0x800b7888u
#define G_CLAMP_MIN      0x800b7890u
#define G_COMMAND_LIST   0x800da0f0u   /* the menu has a Command List row */
#define G_SIZE_MENU      0x800af124u   /* x, y, columns, rows, text */
#define G_SIZE_MENU_CMD  0x800af130u
#define G_PAD_PRESSED    0x8006f0c4u
#define G_PS_MOUSE       0x8007314au
#define G_HEAP           0x8006f328u   /* allocator's free-list sentinel */

/* Window record. */
#define W_X     0x00u
#define W_Y     0x02u
#define W_W     0x04u   /* pixels */
#define W_H     0x06u
#define W_COLS  0x08u
#define W_ROWS  0x0au
#define W_FLAGS 0x10u   /* 1 hide text, 2 keep text, 4 draw the box */

#define STATE_MENU   2
#define PAD_CROSS    0x0040u
#define PAD_CIRCLE   0x0020u

/* Inline codes of the game's text windows (see the RE notes). */
#define C_WHITE      "\xe7"
#define C_BLUE       "\xe1"   /* the game's greyed-out rows */
#define C_CYAN       "\xe5"   /* titles */
#define C_YELLOW     "\xe6"   /* box headings */
#define C_BAR_ON     "\x1d"   /* red selection bar */
#define C_BAR_OFF    "\x1c"
#define C_BAR_END    "\xf8\xfb\xf2\xef"   /* the bar's right end */
#define C_TITLE_ON   "\xea"   /* underline from here */
#define C_TITLE_END  "\xf5\xeb"           /* underline ends at the next cell */
#define SJIS_UP      "\x81\xaa"
#define SJIS_DOWN    "\x81\xab"

/* The pages window: 30 columns (240 px), 10 rows, centred. */
#define PAGE_COLS    30
#define PAGE_ROWS    10
#define PAGE_LINES   (2 * PAGE_ROWS + 3)   /* title, rows with spacers, prompt */
#define BAR_CELLS    8

#define SCREEN_GAP   20
#define POINTER_GAP  4u     /* vblanks without a pause screen: pointer gone */

static uint32_t rd32(uint32_t a) { return psx_mod_read_word(a); }
static int16_t rds16(uint32_t a) { return (int16_t)psx_mod_read_half(a); }
static uint16_t rd16(uint32_t a) { return psx_mod_read_half(a); }
static void wr32(uint32_t a, uint32_t v) { psx_mod_write_word(a, v); }
static void wr16(uint32_t a, uint16_t v) { psx_mod_write_half(a, v); }

static int pause_resident(void) {
    return rd32(FN_PAUSE_FRAME) == 0x27bdff28u &&       /* addiu sp,sp,-0xd8 */
           rd32(FN_PAUSE_DISPATCH) == 0x27bdffd8u &&    /* addiu sp,sp,-0x28 */
           rd32(FN_PAUSE_DISPATCH + 0x18) == 0x8e4284e0u && /* lw v0,-0x7b20(s2) */
           rd32(FN_PAUSE_OPEN) == 0x3c02800eu &&        /* lui v0,0x800e */
           rd32(FN_PAUSE_OPEN + 4) == 0x8c42a0f0u &&    /* lw v0,-0x5f10(v0) */
           rd32(FN_WIN_CREATE) == 0x27bdffd8u &&        /* addiu sp,sp,-0x28 */
           rd32(FN_WIN_DESTROY) == 0x27bdffe8u &&       /* addiu sp,sp,-0x18 */
           rd32(FN_WIN_PRINT) == 0xafa50004u &&         /* sw a1,4(sp) */
           rd32(FN_POINTER_SET) == 0x3c02800du;         /* lui v0,0x800d */
}

/* ---- state ------------------------------------------------------------------ */
static uint32_t s_frame, s_last_frame;
static uint32_t s_dispatch_frame = 0xffff0000u;   /* last frame a pause screen ran */
static int s_in_original;
static int s_in_dispatch;
static int s_active;
static uint32_t s_page_win;        /* our window (also in G_WIN_SLOT) */
static uint32_t s_menu_flags;      /* menu window flags before we hid it */
static int s_on_row;               /* the pointer is on PC Settings */
static int s_ptr_x = 0x7fff, s_ptr_y = 0x7fff;

static uint32_t call(struct CPUState *cpu, uint32_t ra, uint32_t fn,
                     uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3) {
    return psx_mod_call_guest(cpu, fn, ra, a0, a1, a2, a3);
}

/* Largest free block of the game's allocator. */
static uint32_t heap_largest(void) {
    uint32_t best = 0, a = rd32(G_HEAP + 0xc);
    for (int n = 0; a != G_HEAP && a && n < 4096; ++n) {
        const uint32_t next = rd32(a + 4);
        if (next > a + 0xc && next - a - 0xc > best) best = next - a - 0xc;
        a = rd32(a + 0xc);
    }
    return best;
}

/* ---- text into a game window --------------------------------------------------
 * The game's printf formats into a 256-byte buffer (0x800b7260), so text goes
 * in pieces, each passed as the argument of "%s" (no '%' is interpreted). The
 * strings live on the guest stack below the caller's frame. */
#define CHUNK 200
typedef struct Text {
    struct CPUState *cpu;
    uint32_t ra, win;
    char buf[CHUNK + 1];
    int len;
} Text;

static void text_flush(Text *t) {
    if (!t->len) return;
    struct CPUState *cpu = t->cpu;
    const uint32_t sp = cpu->gpr[29];
    const uint32_t base = (sp - 0x180u) & ~7u;
    psx_mod_write_byte(base + 0, '%');
    psx_mod_write_byte(base + 1, 's');
    psx_mod_write_byte(base + 2, 0);
    for (int i = 0; i < t->len; ++i) psx_mod_write_byte(base + 8 + (uint32_t)i, (uint8_t)t->buf[i]);
    psx_mod_write_byte(base + 8 + (uint32_t)t->len, 0);
    cpu->gpr[29] = base - 0x40u;
    call(cpu, t->ra, FN_WIN_PRINT, t->win, base, base + 8, 0);
    cpu->gpr[29] = sp;
    t->len = 0;
}

/* Appends s; a piece is never split inside a line written with one call. */
static void text_add(Text *t, const char *s) {
    const int n = (int)strlen(s);
    if (t->len + n > CHUNK) text_flush(t);
    if (n > CHUNK) return;
    memcpy(t->buf + t->len, s, (size_t)n);
    t->len += n;
}

/* Copies s into out cutting it to at most cells cells (SJIS pairs whole). */
static int fit(char *out, int cap, const char *s, int cells) {
    int o = 0, c = 0;
    for (const unsigned char *p = (const unsigned char *)s; *p && o < cap - 3;) {
        const int w = (*p == 0x81 && p[1]) ? 2 : 1;
        if (c + w > cells) break;
        for (int k = 0; k < w; ++k) out[o++] = (char)*p++;
        c += w;
    }
    out[o] = 0;
    return c;
}

static void spaces(char *out, int n) {
    int o = (int)strlen(out);
    while (n-- > 0) out[o++] = ' ';
    out[o] = 0;
}

/* ---- the Pause Menu with its new row ---------------------------------------- */
static int menu_rows(void) { return rd32(G_COMMAND_LIST) ? 8 : 7; }

/* Our row's index (under the game's rows) and its cell line. */
static int pc_row_index(void) { return menu_rows(); }

static int pointer_line(uint32_t win, int px, int py) {
    const int x = px - rds16(win + W_X), y = py - rds16(win + W_Y);
    if (x < 0 || x >= rds16(win + W_W) || y < 0) return -1;
    return y / 8;
}

static void pointer_set(struct CPUState *cpu, uint32_t ra, int x, int y) {
    if (x == s_ptr_x && y == s_ptr_y && rds16(G_POINTER) == x && rds16(G_POINTER + 2) == y) return;
    call(cpu, ra, FN_POINTER_SET, (uint32_t)x, (uint32_t)y, 0, 0);
    s_ptr_x = x;
    s_ptr_y = y;
}

/* Host mouse position in the game's centred coordinates. */
static int host_pointer(int *gx, int *gy) {
    int px, py, dw, dh;
    if (!pcs_input_pointer(&px, &py)) return 0;
    pcs_input_display(&dw, &dh);
    *gx = px - dw / 2;
    *gy = py - dh / 2;
    return 1;
}

/* Opener: the menu window gets two more cell rows (one row and its spacer). */
static int open_hook(struct CPUState *cpu, uint32_t address) {
    (void)address;
    if (s_in_original || !pause_resident()) return 0;
    const uint32_t size = rd32(G_COMMAND_LIST) ? G_SIZE_MENU_CMD : G_SIZE_MENU;
    const uint16_t y = rd16(size + 2), rows = rd16(size + 6);
    wr16(size + 2, (uint16_t)(y - 8));
    wr16(size + 6, (uint16_t)(rows + 2));
    s_in_original = 1;
    call(cpu, cpu->gpr[31], FN_PAUSE_OPEN, cpu->gpr[4], cpu->gpr[5], cpu->gpr[6], cpu->gpr[7]);
    s_in_original = 0;
    wr16(size + 2, y);
    wr16(size + 6, rows);
    (void)pcs_input_pointer_moved();   /* motion from before the pause is old */
    psx_mod_counter_add("ct2.pcs.pause_open", 1);
    return 1;
}

static void open_pages(struct CPUState *cpu, uint32_t ra, uint32_t menu);

/* Returns 0 when the game's menu should run unchanged instead. */
static int menu_frame(struct CPUState *cpu, uint32_t ra, uint32_t win) {
    const uint16_t pressed = rd16(G_PAD_PRESSED);   /* with host clicks */
    const int index = pc_row_index();
    /* A window opened without the extra row (one restored from a savestate
     * made before this hook existed): leave the menu as the game made it. */
    if (rds16(win + W_ROWS) < 2 * index + 3) {
        s_on_row = 0;
        return 0;
    }

    /* On our row: the game's snap band for a row (12 + 16 * row, 16 high),
     * open below because the pointer may go 3 pixels under the window. */
    const int line = pointer_line(win, rds16(G_POINTER), rds16(G_POINTER + 2));
    s_on_row = line >= 0 && rds16(G_POINTER + 2) >= rds16(win + W_Y) + 12 + 16 * index;
    const uint16_t eff = pressed;

    /* The game's menu: on our row it must not see Cross (its jump table
     * would take row 7 for Command List). */
    wr16(G_PAD_PRESSED, (uint16_t)(s_on_row ? eff & ~PAD_CROSS : eff));
    s_in_original = 1;
    call(cpu, ra, FN_PAUSE_FRAME, 0, 0, 0, 0);
    s_in_original = 0;
    wr16(G_PAD_PRESSED, pressed);

    if (rd32(G_WIN_MENU) != win) return 1;   /* the menu closed */
    Text t = {cpu, ra, win, {0}, 0};
    /* Printed like the game's rows: prefix, tab, 13 cells, bar end, tab. */
    text_add(&t, "\n");
    text_add(&t, s_on_row ? C_WHITE C_BAR_ON : C_WHITE C_BAR_OFF);
    text_add(&t, "\t PC Settings ");
    if (s_on_row) text_add(&t, C_BAR_END);
    text_add(&t, "\t");
    text_flush(&t);

    if (s_on_row && rd32(G_STATE) == STATE_MENU) {
        wr16(G_SNAP_RECT + 0, (uint16_t)rds16(win + W_X));
        wr16(G_SNAP_RECT + 2, (uint16_t)(rds16(win + W_Y) + 12 + 16 * index));
        wr16(G_SNAP_RECT + 4, (uint16_t)rds16(win + W_W));
        wr16(G_SNAP_RECT + 6, 16);
        wr32(G_SNAP, G_SNAP_RECT);
        if (eff & PAD_CROSS) open_pages(cpu, ra, win);
    }
    return 1;
}

/* ---- PC Settings pages, pause style -------------------------------------- */
static int page_x(void) { return -PAGE_COLS * 4; }
static int page_y(void) { return -PAGE_LINES * 4; }

static void set_clamp(int x0, int y0, int x1, int y1) {
    wr16(G_CLAMP_MIN, (uint16_t)x0);
    wr16(G_CLAMP_MIN + 2, (uint16_t)y0);
    wr16(G_CLAMP_MAX, (uint16_t)x1);
    wr16(G_CLAMP_MAX + 2, (uint16_t)y1);
}

/* The pointer limits the game sets for the menu window (0x80077d74). */
static void menu_clamp(uint32_t menu) {
    const int x = rds16(menu + W_X), y = rds16(menu + W_Y);
    set_clamp(x, y + 12, x + rds16(menu + W_W) - 1, y + rds16(menu + W_H) + 3);
}

static void open_pages(struct CPUState *cpu, uint32_t ra, uint32_t menu) {
    const uint32_t need = 0x30u + PAGE_COLS * PAGE_LINES * 10u + 0x40u;
    if (rd32(G_WIN_SLOT) || heap_largest() < need + 0x1000u) {
        psx_mod_counter_add("ct2.pcs.pause_no_room", 1);
        return;
    }
    const uint32_t win = call(cpu, ra, FN_WIN_CREATE, (uint32_t)page_x(), (uint32_t)page_y(),
                              PAGE_COLS, PAGE_LINES);
    if (!win) return;
    wr32(win + W_FLAGS, rd32(win + W_FLAGS) | 4u);
    wr32(G_WIN_SLOT, win);
    s_page_win = win;
    /* The menu window steps aside (its box and text are not drawn). */
    s_menu_flags = rd32(menu + W_FLAGS);
    wr32(menu + W_FLAGS, (s_menu_flags | 1u) & ~4u);
    wr32(G_SNAP, 0);
    set_clamp(page_x(), page_y(), page_x() + PAGE_COLS * 8 + 8, page_y() + PAGE_LINES * 8 - 1);
    pcs_ui_open(PAGE_ROWS, PCS_STYLE_PAUSE);
    s_ptr_x = s_ptr_y = 0x7fff;
    psx_mod_counter_add("ct2.pcs.open", 1);
}

static void close_pages(struct CPUState *cpu, uint32_t ra) {
    const uint32_t menu = rd32(G_WIN_MENU);
    if (s_page_win && rd32(G_WIN_SLOT) == s_page_win) {
        call(cpu, ra, FN_WIN_DESTROY, s_page_win, 0, 0, 0);
        wr32(G_WIN_SLOT, 0);
    }
    s_page_win = 0;
    pcs_ui_close();
    if (menu) {
        wr32(menu + W_FLAGS, s_menu_flags);
        menu_clamp(menu);
        /* Back on the PC Settings row. */
        pointer_set(cpu, ra, rds16(menu + W_X) + rds16(menu + W_W) / 2,
                    rds16(menu + W_Y) + 20 + 16 * pc_row_index());
    }
    psx_mod_counter_add("ct2.pcs.close", 1);
}

/* Row -> line of cells inside the pages window. */
static int row_line(int index) { return 2 + 2 * (index - g_pcs.scroll); }

static int page_row_at(int gx, int gy) {
    const PcsPageDef *p = pcs_page(g_pcs.page);
    const int x = gx - page_x(), y = gy - page_y();
    if (!p || x < -8 || x >= PAGE_COLS * 8 + 8 || y < 16) return -1;
    const int i = g_pcs.scroll + (y / 8 - 2) / 2;
    return i < p->count && i < g_pcs.scroll + PAGE_ROWS ? i : -1;
}

/* One row: exactly PAGE_COLS cells, like the game's rows. A row goes to the
 * game in one call: each call ends by terminating the cell at the write
 * position, which would drop the nudge flag of an opening tab. */
static void row_text(Text *t, const PcsRow *row, int selected) {
    char rb[256] = "";
    const int enabled = pcs_row_enabled(row);
    const char *colour = enabled ? C_WHITE : C_BLUE;
    char body[160] = "", piece[96];
    const int inner = PAGE_COLS - 1;          /* the closing tab takes a cell */

    if (row->kind == PCS_ROW_HEADER) {
        const int n = fit(piece, sizeof piece, row->text, PAGE_COLS);
        snprintf(body, sizeof body, "%s%s", C_BAR_OFF, C_YELLOW);
        spaces(body, (PAGE_COLS - n) / 2);
        strcat(body, piece);
        spaces(body, PAGE_COLS - n - (PAGE_COLS - n) / 2);
        strcat(rb, body);
        text_add(t, rb);
        return;
    }
    strcat(rb, colour);
    strcat(rb, selected ? C_BAR_ON : C_BAR_OFF);
    strcat(rb, "\t");
    if (row->kind == PCS_ROW_VALUE || row->kind == PCS_ROW_BIND) {
        const int mark = row->kind == PCS_ROW_VALUE && pcs_setting_pending_restart(row->id);
        const int fill = pcs_row_slider_fill(row);
        char value[64];
        pcs_row_value(row, 0, value, sizeof value);
        if (row->kind == PCS_ROW_BIND && g_pcs.capture_bind == row->id && ((s_frame >> 4) & 1u))
            value[0] = 0;                      /* waiting for a key: blinks */
        int n = fit(piece, sizeof piece, row->text, inner - 6);
        snprintf(body, sizeof body, "%s/", piece);
        ++n;
        if (fill >= 0) {
            /* Bar of the game's solid glyph halves, then the number. */
            char bar[96] = "";
            const int on = (fill * BAR_CELLS + 500) / 1000;
            strcat(bar, enabled ? C_WHITE : C_BLUE);
            for (int i = 0; i < BAR_CELLS; ++i) {
                if (i == on) strcat(bar, enabled ? C_BLUE : "\xe0");
                strcat(bar, (i & 1) ? "\xbb" : "\xba");
            }
            strcat(bar, colour);
            char num[8];
            snprintf(num, sizeof num, "%3s", value);
            strcat(rb, body);
            body[0] = 0;
            spaces(body, inner - n - BAR_CELLS - 1 - 3 - mark);
            strcat(rb, body);
            strcat(rb, bar);
            snprintf(body, sizeof body, " %s%s", num, mark ? "*" : "");
            strcat(rb, body);
        } else {
            char v[64];
            const int vn = fit(v, sizeof v, value, inner - n - mark);
            spaces(body, inner - n - vn - mark);
            strcat(body, v);
            if (mark) strcat(body, "*");
            strcat(rb, body);
        }
    } else {
        const int n = fit(piece, sizeof piece, row->text, inner);
        spaces(body, (inner - n) / 2);
        strcat(body, piece);
        spaces(body, inner - n - (inner - n) / 2);
        strcat(rb, body);
    }
    if (selected) strcat(rb, C_BAR_END);
    strcat(rb, "\t");
    text_add(t, rb);
}

static void draw_pages(struct CPUState *cpu, uint32_t ra) {
    const PcsPageDef *p = pcs_page(g_pcs.page);
    if (!p || !s_page_win) return;
    Text t = {cpu, ra, s_page_win, {0}, 0};
    char line[160], piece[96];

    /* Title: centred, underlined and cyan like "Pause Menu". */
    const int n = fit(piece, sizeof piece, p->text, PAGE_COLS - 2);
    line[0] = 0;
    spaces(line, (PAGE_COLS - n) / 2);
    const size_t l = strlen(piece);
    strcat(line, C_TITLE_ON C_CYAN);
    strncat(line, piece, l - 1);
    strcat(line, C_TITLE_END);
    strncat(line, piece + l - 1, 1);
    strcat(line, C_WHITE "\n");
    text_add(&t, line);

    /* Line 1: more rows above? */
    if (g_pcs.scroll > 0) {
        line[0] = 0;
        strcat(line, C_BAR_OFF C_CYAN);
        spaces(line, PAGE_COLS - 2);
        strcat(line, SJIS_UP);
        text_add(&t, line);
    } else {
        text_add(&t, "\n");
    }
    const int last = g_pcs.scroll + PAGE_ROWS < p->count ? g_pcs.scroll + PAGE_ROWS : p->count;
    for (int i = g_pcs.scroll; i < g_pcs.scroll + PAGE_ROWS; ++i) {
        if (i < last) {
            row_text(&t, &p->rows[i], i == g_pcs.cursor);
            /* The row filled its line; on the spacer line under the last
             * row there may be the "more below" arrow. */
            if (i == g_pcs.scroll + PAGE_ROWS - 1 && last < p->count) {
                line[0] = 0;
                strcat(line, C_BAR_OFF C_CYAN);
                spaces(line, PAGE_COLS - 2);
                strcat(line, SJIS_DOWN);
                text_add(&t, line);
            } else {
                text_add(&t, "\n");
            }
        } else {
            text_add(&t, "\n\n");
        }
    }
    /* Bottom line: a notice, else the prompts for the device in use. */
    char msg[96];
    const char *colour = C_WHITE;
    if (g_pcs.notice_frames > 0 && g_pcs.notice_text) {
        snprintf(msg, sizeof msg, "%s", g_pcs.notice_text);
        colour = C_YELLOW;
    } else if (pcs_any_restart_pending() && (s_frame / 150u) % 2u) {
        snprintf(msg, sizeof msg, "%s", PCS_RESTART_LINE_TEXT);
        colour = C_YELLOW;
    } else {
        pcs_prompt(0, msg, sizeof msg);
    }
    fit(piece, sizeof piece, msg, PAGE_COLS - 1);
    snprintf(line, sizeof line, "%s%s %s", C_BAR_OFF, colour, piece);
    text_add(&t, line);
    text_flush(&t);
}

static void pages_frame(struct CPUState *cpu, uint32_t ra) {
    const PcsPageDef *page = pcs_page(g_pcs.page);
    int gx = 0, gy = 0;
    const int valid = host_pointer(&gx, &gy);
    const int mouse = valid && pcs_input_last_device() == PCS_DEV_MOUSE;
    if (valid && pcs_input_pointer_moved()) {
        const int row = page_row_at(gx, gy);
        if (row >= 0) pcs_ui_hover(row);
    }
    for (int a; (a = pcs_input_next()) != PCS_IN_NONE;) {
        page = pcs_page(g_pcs.page);
        const int row = valid ? page_row_at(gx, gy) : -1;
        if (a == PCS_IN_CLICK && row >= 0 && page && page->rows[row].kind == PCS_ROW_VALUE &&
            pcs_row_slider_fill(&page->rows[row]) >= 0) {
            /* A click on the bar sets the slider. */
            const int mark = pcs_setting_pending_restart(page->rows[row].id);
            const int col0 = PAGE_COLS - 1 - mark - 3 - 1 - BAR_CELLS;
            const int bx = page_x() + col0 * 8, bw = BAR_CELLS * 8;
            if (gx >= bx - 4 && gx < bx + bw + 4) {
                pcs_ui_set_slider(row, (gx - bx) * 1000 / bw);
                continue;
            }
        }
        pcs_ui_handle(a, row);
        if (g_pcs.close_request) break;
    }
    pcs_ui_tick();
    g_pcs.sound = PCS_SND_NONE;   /* the Pause Menu is silent */
    if (g_pcs.close_request) {
        g_pcs.close_request = 0;
        close_pages(cpu, ra);
        return;
    }
    wr32(G_SNAP, 0);
    /* The game's pointer: on the host mouse, else at the selected row. */
    if (mouse) {
        pointer_set(cpu, ra, gx, gy);
    } else if (g_pcs.cursor >= g_pcs.scroll && g_pcs.cursor < g_pcs.scroll + PAGE_ROWS) {
        /* In the margin right of the text, pointing at the row. */
        pointer_set(cpu, ra, page_x() + PAGE_COLS * 8 + 1, page_y() + row_line(g_pcs.cursor) * 8 + 3);
    }
    draw_pages(cpu, ra);
}

/* Every pause screen (the menu, Save, Load, Screen Adjust, Reset, ...) reads
 * the game's pointer and pad. The game only knows the PlayStation Mouse, so
 * here the host mouse moves the pointer and its clicks become Cross (left)
 * and Circle (right) for that frame. The dispatcher only runs while paused. */
static int dispatch_hook(struct CPUState *cpu, uint32_t address) {
    (void)address;
    if (s_in_dispatch || !pause_resident()) return 0;
    s_dispatch_frame = s_frame;
    if (g_pcs.open || rd16(G_PS_MOUSE)) return 0;
    const uint32_t ra = cpu->gpr[31];
    const uint16_t pressed = rd16(G_PAD_PRESSED);
    uint16_t inject = 0;
    int gx, gy;
    const int valid = host_pointer(&gx, &gy);
    const int moved = pcs_input_pointer_moved();
    const int click = pcs_input_take_click();
    /* A left click also brings the game's pointer to the mouse: the game may
     * have moved its pointer (a screen opened) while the mouse stood still. */
    if (valid && (moved || click == 1)) pointer_set(cpu, ra, gx, gy);
    if (click == 1 && valid) inject = PAD_CROSS;
    else if (click == 2) inject = PAD_CIRCLE;
    wr16(G_PAD_PRESSED, (uint16_t)(pressed | inject));
    s_in_dispatch = 1;
    const uint32_t v0 = call(cpu, ra, FN_PAUSE_DISPATCH, cpu->gpr[4], cpu->gpr[5], cpu->gpr[6], cpu->gpr[7]);
    s_in_dispatch = 0;
    wr16(G_PAD_PRESSED, pressed);
    cpu->gpr[2] = v0;
    if (inject) psx_mod_counter_add("ct2.pcs.pause_click", 1);
    return 1;
}

static int frame_hook(struct CPUState *cpu, uint32_t address) {
    (void)address;
    if (s_in_original || !pause_resident()) return 0;
    const uint32_t win = rd32(G_WIN_MENU);
    if (!win) return 0;
    const uint32_t ra = cpu->gpr[31];
    s_last_frame = s_frame;
    if (g_pcs.open && g_pcs.style == PCS_STYLE_PAUSE) {
        if (!s_page_win || rd32(G_WIN_SLOT) != s_page_win) {
            /* Our window went away under us (a state was loaded). */
            s_page_win = 0;
            pcs_ui_close();
            wr32(win + W_FLAGS, s_menu_flags);
            return 0;
        }
        pages_frame(cpu, ra);
        cpu->gpr[2] = 0xffffffffu;
    } else {
        if (!menu_frame(cpu, ra, win)) return 0;
        cpu->gpr[2] = 0xffffffffu;
    }
    psx_mod_counter_add(g_pcs.open ? "ct2.pcs.pause_page" : "ct2.pcs.pause_menu", 1);
    return 1;
}

/* ---- plugin glue -------------------------------------------------------------- */
int pcs_pause_running(void) {
    return s_active && s_frame - s_dispatch_frame <= POINTER_GAP && pause_resident();
}

void pcs_pause_vblank(void) {
    ++s_frame;
    /* A pause screen draws the game's own pointer, which follows the mouse:
     * hide the desktop cursor over it (not with a PlayStation mouse, whose
     * pointer the runtime captures). */
    pcs_input_set_game_pointer(pcs_pause_running() && !rd16(G_PS_MOUSE));
    /* The Pause Menu stopped running while the pages were open (the game
     * left the menu some other way): drop the pages. The game's own close
     * destroys the window in our slot. */
    if (g_pcs.open && g_pcs.style == PCS_STYLE_PAUSE && s_frame - s_last_frame > SCREEN_GAP) {
        s_page_win = 0;
        pcs_ui_close();
        psx_mod_counter_add("ct2.pcs.close_lost_screen", 1);
    }
}

/* After a savestate load: guest memory is the saved one, ours is not. */
void pcs_pause_reset(void) {
    if (g_pcs.open && g_pcs.style == PCS_STYLE_PAUSE) pcs_ui_close();
    s_page_win = 0;
    s_on_row = 0;
    s_ptr_x = s_ptr_y = 0x7fff;
    s_last_frame = s_frame;
}

void pcs_pause_activate(void) {
    s_active = psx_mod_set_function_replacement(FN_PAUSE_DISPATCH, dispatch_hook) &&
               psx_mod_set_function_replacement(FN_PAUSE_OPEN, open_hook) &&
               psx_mod_set_function_replacement(FN_PAUSE_FRAME, frame_hook);
    pcs_pause_reset();
}

void pcs_pause_status(char *out, int cap) {
    const int res = pause_resident();
    PcsValueInfo size;
    if (!pcs_setting_info(PCS_S_WINDOW_SIZE, &size)) size.maximum = -1;
    const uint32_t menu = res ? rd32(G_WIN_MENU) : 0;
    snprintf(out, (size_t)cap,
             "{\"active\":%d,\"resident\":%d,\"state\":%d,\"menu\":%u,\"menu_flags\":%u,"
             "\"page_win\":%u,\"on_row\":%d,\"pointer\":[%d,%d],\"open\":%d,\"style\":%d,"
             "\"page\":%d,\"row\":%d,\"scroll\":%d,\"capture\":%d,\"heap\":%u,"
             "\"notice\":\"%s\",\"input_open\":%d,\"window_size_max\":%d,%s}",
             s_active, res, res ? (int)rd32(G_STATE) : -1, menu, menu ? rd32(menu + W_FLAGS) : 0,
             s_page_win, s_on_row, res ? rds16(G_POINTER) : 0, res ? rds16(G_POINTER + 2) : 0,
             g_pcs.open, g_pcs.style, g_pcs.page, g_pcs.cursor, g_pcs.scroll, g_pcs.capture_bind,
             res ? heap_largest() : 0,
             g_pcs.notice_frames > 0 && g_pcs.notice_text ? g_pcs.notice_text : "",
             pcs_input_is_open(), size.maximum, pcs_input_debug());
}
