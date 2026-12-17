/* pcs_title.c -- PC Settings inside the title screen's Options menu.
 *
 * The title module's Options screen (docs/OPTIONS_MENU_RE.md) gets one more
 * row, PC SETTINGS, between ??? and EXIT. Choosing it opens the PC Settings
 * pages, drawn in the same style: the same background and decorations, the
 * same big capital font (the game's own glyphs on the game's own texture
 * page, read from the player's disc at run time), the same grey fade on the
 * selected row and the same sound effects.
 *
 * Two guest functions are replaced while the title module is resident:
 *   0x80080024  Options input   wrapped: the original still runs every frame
 *   0x80085224  Options draw    reimplemented: same calls, plus the new row
 * Both check the module's code words first, because the in-game module loads
 * over the same addresses.
 *
 * Nothing here writes the game's option byte (0x8006f090), its memory card or
 * VRAM: the extra text is our own GPU primitives that sample the font page. */
#include "pcs.h"

#include "cpu_state.h"
#include "mod_plugins.h"

#include <stdio.h>
#include <string.h>

/* ---- the title module ----------------------------------------------------- */
#define FN_OPTIONS_INPUT   0x80080024u
#define FN_OPTIONS_DRAW    0x80085224u
#define FN_DRAW_TEXT       0x800829b0u
#define FN_TASK_START      0x800773b8u
#define FN_TASK_FIND       0x800774d0u
#define FN_FADE_BRIGHTEN   0x80077670u
#define FN_FADE_DIM        0x800776ecu
#define FN_SCREEN_FADE     0x800778a0u
#define FN_DRAW_STUB       0x80082090u
#define FN_LINK_TEXT       0x80085fc0u
#define FN_LINK_DECOR      0x80086094u
#define FN_SOUND           0x8004ceb4u

#define G_MENU             0x800877a8u   /* title menu state */
#define G_CURSOR           (G_MENU + 0x08u)
#define G_PREV_CURSOR      (G_MENU + 0x98u)
#define G_STRINGS          0x80087610u
#define G_ROWS             0x80086d7cu   /* 20-byte row records */
#define G_TASKS            0x80087728u   /* 8 x 16-byte task slots */
#define G_DB               0x800975a8u   /* current draw buffer */
#define G_OPTIONS          0x8006f090u   /* game options (read only here) */
#define G_OPTIONS_SHADOW   0x80089f44u
#define G_UNLOCKS          0x80057d67u
#define G_PS_MOUSE         0x8007314au
#define G_PAD_PRESSED      0x8006f0c4u
#define G_PAD_REPEAT       0x8006f10cu

#define SFX_MOVE           0x80087d40u
#define SFX_CONFIRM        0x80087d1cu
#define SFX_BACK           0x80087d34u
#define SFX_TOGGLE         0x80087d4cu

#define PAD_UP     0x1000u
#define PAD_DOWN   0x4000u
#define PAD_CONFIRM 0x0840u   /* Start, Cross */
#define PAD_BACK   0x00a0u    /* Circle, Square */
#define PAD_CROSS  0x0040u
#define PAD_CIRCLE 0x0020u

#define DB_OT_TEXT   0x1200u
#define DB_OT_BACK   0x1c70u
#define DB_BACK_A    0x4e04u
#define DB_BACK_B    0x4e2cu
#define DB_POOL      0x4e54u
#define DB_TPAGE     0x5854u

/* VBlanks without an Options frame after which the screen counts as left. */
#define SCREEN_GAP 20

#define LEVEL_ON   0xb0
#define LEVEL_OFF  0x48

/* Options layout: the game's rows, PC SETTINGS inserted, EXIT moved down. */
#define Y_SECRET   137
#define Y_PC       168
#define Y_EXIT     199
#define X_VALUE    344

/* Virtual Options rows (the game's cursor values, plus ours). */
#define VROW_PC    5

/* PC Settings page layout (512 x 240 title screen). */
#define SCREEN_W   512
#define TITLE_Y    18
#define ROW_Y0     56
#define ROW_STEP   20
#define PAGE_ROWS  8     /* last row ends at y 212, above the copyright */
#define LINE_Y     230   /* below the copyright (y 218..228) */
#define LINE_X     24
#define LINE_MAX_X 488
#define LOGO_RIGHT 150   /* the title logo occupies x < 150 at the top */
#define SMALL_NUM  11    /* small text = big font scaled 11/20 */
#define SMALL_DEN  20

static uint32_t rd32(uint32_t a) { return psx_mod_read_word(a); }
static uint16_t rd16(uint32_t a) { return psx_mod_read_half(a); }
static uint8_t rd8(uint32_t a) { return psx_mod_read_byte(a); }
static void wr32(uint32_t a, uint32_t v) { psx_mod_write_word(a, v); }
static void wr16(uint32_t a, uint16_t v) { psx_mod_write_half(a, v); }

/* The title module is resident (the in-game module loads at the same
 * addresses): check code words of every function we replace or call. */
static int title_resident(void) {
    return rd32(FN_OPTIONS_INPUT) == 0x27bdffc8u &&        /* addiu sp,sp,-0x38 */
           rd32(FN_OPTIONS_INPUT + 0x40) == 0x0c0209a7u && /* jal 0x8008269c */
           rd32(FN_OPTIONS_DRAW) == 0x27bdff80u &&         /* addiu sp,sp,-0x80 */
           rd32(FN_OPTIONS_DRAW + 0x34) == 0x8c570008u &&  /* lw s7,8(v0) */
           rd32(FN_DRAW_TEXT) == 0x27bdffc8u &&            /* addiu sp,sp,-0x38 */
           rd32(FN_LINK_TEXT + 0) != 0 && rd32(FN_LINK_DECOR) != 0;
}

/* ---- state ------------------------------------------------------------------ */
static uint32_t s_frame;          /* VBlanks */
static uint32_t s_last_seen;      /* last frame the Options screen ran */
static int s_pc_row;              /* the virtual cursor is on PC SETTINGS */
static int s_vprev;               /* virtual cursor drawn last frame */
static int s_pc_level = LEVEL_OFF;
static int s_in_original;
static int s_levels[64];          /* fade level per page row */
static int s_levels_page = -1;
static uint32_t s_arena;          /* GPU-reachable primitive memory */
static uint32_t s_db_seen[2];
static int s_active;              /* hooks registered */

static const int kRowRecord[5] = {3, 4, 5, 6, 17};   /* game cursor -> record */

void pcs_title_vblank(void) {
    ++s_frame;
    /* The Options screen went away (a reset, a load, the in-game module)
     * while the pages were open: close them, which also ends the capture. */
    if (g_pcs.open && g_pcs.style == PCS_STYLE_TITLE && s_frame - s_last_seen > SCREEN_GAP) {
        pcs_ui_close();
        psx_mod_counter_add("ct2.pcs.close_lost_screen", 1);
    }
}

static void screen_seen(void) {
    if (s_frame - s_last_seen > SCREEN_GAP) {
        /* (Re)entered the Options screen. */
        s_pc_row = 0;
        s_pc_level = LEVEL_OFF;
        s_vprev = (int)rd32(G_CURSOR);
        if (g_pcs.open && g_pcs.style == PCS_STYLE_TITLE) pcs_ui_close();
    }
    s_last_seen = s_frame;
}

static uint32_t call(struct CPUState *cpu, uint32_t ra, uint32_t fn,
                     uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3) {
    return psx_mod_call_guest(cpu, fn, ra, a0, a1, a2, a3);
}

static void play(struct CPUState *cpu, uint32_t ra, uint32_t sound) {
    call(cpu, ra, FN_SOUND, sound, 0, 0x3f, 0x3f);
}

static void play_ui_sound(struct CPUState *cpu, uint32_t ra, int s) {
    switch (s) {
    case PCS_SND_MOVE: play(cpu, ra, SFX_MOVE); break;
    case PCS_SND_CONFIRM: play(cpu, ra, SFX_CONFIRM); break;
    case PCS_SND_BACK: play(cpu, ra, SFX_BACK); break;
    case PCS_SND_TOGGLE: play(cpu, ra, SFX_TOGGLE); break;
    case PCS_SND_ERROR: play(cpu, ra, SFX_BACK); break;
    default: break;
    }
}

int pcs_title_options_open(void) { return s_frame - s_last_seen <= SCREEN_GAP; }

/* ---- primitive builder -------------------------------------------------- */
#define ARENA_BYTES 0x10000u
static uint32_t s_buf[ARENA_BYTES / 4];
static uint32_t s_words;
static uint32_t s_last_prim = 0xffffffffu;   /* word index of the last packet */
static uint32_t s_base;                      /* guest address of s_buf[0] */

static void prims_begin(uint32_t db) {
    int sel;
    if (db == s_db_seen[0]) sel = 0;
    else if (db == s_db_seen[1]) sel = 1;
    else { sel = s_db_seen[0] && !s_db_seen[1] ? 1 : 0; s_db_seen[sel] = db; }
    s_base = s_arena + (uint32_t)sel * ARENA_BYTES;
    s_words = 0;
    s_last_prim = 0xffffffffu;
}

static uint32_t *prim(uint32_t words) {
    if (!s_arena || (s_words + 1 + words) * 4 > ARENA_BYTES) return NULL;
    uint32_t *p = &s_buf[s_words];
    if (s_last_prim != 0xffffffffu)
        s_buf[s_last_prim] = (s_buf[s_last_prim] & 0xff000000u) |
                             ((s_base + s_words * 4) & 0xffffffu);
    p[0] = words << 24;   /* link filled by the next packet or the OT */
    s_last_prim = s_words;
    s_words += 1 + words;
    return p + 1;
}

/* Link the chain into an OT entry (drawn in packet order). */
static void prims_end(uint32_t ot_entry) {
    if (!s_words) return;
    const uint32_t ot = rd32(ot_entry);
    s_buf[s_last_prim] = (s_buf[s_last_prim] & 0xff000000u) | (ot & 0xffffffu);
    if (!psx_mod_write_gpu_draw_memory(s_base, s_buf, s_words * 4)) return;
    wr32(ot_entry, (ot & 0xff000000u) | (s_base & 0xffffffu));
    psx_mod_counter_add("ct2.pcs.prim_words", s_words);
}

static uint32_t s_tpage_e1 = 0xe100001cu;
static uint8_t s_sprite_code = 0x64;

static void emit_tpage(uint32_t db) {
    const uint32_t e1 = rd32(db + DB_TPAGE + 4);
    if ((e1 >> 24) == 0xe1u) s_tpage_e1 = e1;
    uint32_t *p = prim(1);
    if (p) p[0] = s_tpage_e1;
}

static uint32_t grey(int level) {
    const uint32_t l = (uint32_t)(level < 0 ? 0 : level > 255 ? 255 : level);
    return l | l << 8 | l << 16;
}

static void emit_sprite(int x, int y, const PcsGlyphPart *g, uint32_t rgb) {
    uint32_t *p = prim(4);
    if (!p) return;
    const uint32_t clut = g->digits ? 0x4873u : 0x4833u;
    p[0] = (uint32_t)s_sprite_code << 24 | (rgb & 0xffffffu);
    p[1] = (uint32_t)(uint16_t)(y + g->dy) << 16 | (uint16_t)(x + g->dx);
    p[2] = clut << 16 | (uint32_t)g->v << 8 | g->u;
    p[3] = (uint32_t)g->h << 16 | g->w;
}

static void emit_scaled(int x, int y, const PcsGlyphPart *g, uint32_t rgb, int num, int den) {
    uint32_t *p = prim(9);
    if (!p) return;
    const uint32_t clut = g->digits ? 0x4873u : 0x4833u;
    const uint32_t tpage = s_tpage_e1 & 0x9ffu;
    const int x0 = x + g->dx * num / den, y0 = y + g->dy * num / den;
    const int x1 = x0 + (g->w * num + den / 2) / den, y1 = y0 + (g->h * num + den / 2) / den;
    const uint32_t u0 = g->u, v0 = g->v, u1 = g->u + g->w, v1 = g->v + g->h;
    p[0] = 0x2cu << 24 | (rgb & 0xffffffu);
    p[1] = (uint32_t)(uint16_t)y0 << 16 | (uint16_t)x0;
    p[2] = clut << 16 | v0 << 8 | u0;
    p[3] = (uint32_t)(uint16_t)y0 << 16 | (uint16_t)x1;
    p[4] = tpage << 16 | v0 << 8 | (u1 > 255 ? 255 : u1);
    p[5] = (uint32_t)(uint16_t)y1 << 16 | (uint16_t)x0;
    p[6] = (v1 > 255 ? 255 : v1) << 8 | u0;
    p[7] = (uint32_t)(uint16_t)y1 << 16 | (uint16_t)x1;
    p[8] = (v1 > 255 ? 255 : v1) << 8 | (u1 > 255 ? 255 : u1);
}

static void emit_tile(int x, int y, int w, int h, uint32_t rgb) {
    if (w <= 0 || h <= 0) return;
    uint32_t *p = prim(3);
    if (!p) return;
    p[0] = 0x60u << 24 | (rgb & 0xffffffu);
    p[1] = (uint32_t)(uint16_t)y << 16 | (uint16_t)x;
    p[2] = (uint32_t)(uint16_t)h << 16 | (uint16_t)w;
}

static void emit_triangle(int x0, int y0, int x1, int y1, int x2, int y2, uint32_t rgb) {
    uint32_t *p = prim(4);
    if (!p) return;
    p[0] = 0x20u << 24 | (rgb & 0xffffffu);
    p[1] = (uint32_t)(uint16_t)y0 << 16 | (uint16_t)x0;
    p[2] = (uint32_t)(uint16_t)y1 << 16 | (uint16_t)x1;
    p[3] = (uint32_t)(uint16_t)y2 << 16 | (uint16_t)x2;
}

/* Big font text. advance 22 is the game's spacing; x < 0 centres on 512. */
static int text_width(const char *s, int advance) { return (int)strlen(s) * advance; }

static void emit_text(const char *s, int x, int y, uint32_t rgb, int advance) {
    if (x < 0) x = (SCREEN_W - text_width(s, advance)) / 2;
    for (; *s; ++s, x += advance) {
        PcsGlyphPart parts[4];
        const int n = *s == ' ' ? 0 : pcs_big_glyph(*s, parts);
        for (int i = 0; i < n; ++i) emit_sprite(x, y, &parts[i], rgb);
    }
}

static int small_advance(void) { return PCS_BIG_ADVANCE * SMALL_NUM / SMALL_DEN; }

static void emit_small(const char *s, int x, int y, uint32_t rgb) {
    const int adv = small_advance();
    for (; *s; ++s, x += adv) {
        PcsGlyphPart parts[4];
        const int n = *s == ' ' ? 0 : pcs_big_glyph(*s, parts);
        for (int i = 0; i < n; ++i) emit_scaled(x, y, &parts[i], rgb, SMALL_NUM, SMALL_DEN);
    }
}

/* ---- the game's fade bookkeeping (as 0x80085224 does it) ---------------- */
static void cancel_tasks(uint32_t callback, int record) {
    for (int i = 0; i < 8; ++i) {
        const uint32_t slot = G_TASKS + (uint32_t)i * 16u;
        const uint32_t flags = rd32(slot);
        if ((flags & 1u) && rd32(slot + 8) == callback && rd16(slot + 12) == (uint16_t)record) {
            wr32(slot, flags & ~1u);
            if (callback == FN_FADE_BRIGHTEN) {
                const uint32_t rec = G_ROWS + (uint32_t)record * 20u;
                psx_mod_write_byte(rec + 0x10, LEVEL_ON);
                psx_mod_write_byte(rec + 0x11, LEVEL_ON);
                psx_mod_write_byte(rec + 0x12, LEVEL_ON);
            }
        }
    }
}

static void start_fade(struct CPUState *cpu, uint32_t ra, uint32_t callback, int record) {
    const uint32_t level = rd8(G_ROWS + (uint32_t)record * 20u + 0x10);
    call(cpu, ra, FN_TASK_START, callback, (uint32_t)record | level << 16, 0, 0);
}

static void fade_options_rows(struct CPUState *cpu, uint32_t ra, int vcur) {
    if (vcur == s_vprev) return;
    if (vcur >= 0 && vcur < 5) {
        cancel_tasks(FN_FADE_DIM, kRowRecord[vcur]);
        start_fade(cpu, ra, FN_FADE_BRIGHTEN, kRowRecord[vcur]);
    }
    if (s_vprev >= 0 && s_vprev < 5) {
        cancel_tasks(FN_FADE_BRIGHTEN, kRowRecord[s_vprev]);
        start_fade(cpu, ra, FN_FADE_DIM, kRowRecord[s_vprev]);
    }
    s_vprev = vcur;
}

static int step_level(int level, int target) {
    if (level < target) return level + 5 > target ? target : level + 5;
    if (level > target) return level - 5 < target ? target : level - 5;
    return level;
}

/* Background, decorations and the text pool, exactly as the original. */
static void finish_screen(struct CPUState *cpu, uint32_t ra, uint32_t db) {
    call(cpu, ra, FN_LINK_TEXT, 0, 0, 0, 0);
    call(cpu, ra, FN_LINK_DECOR, 0, 0, 0, 0);
    const uint32_t ot = db + DB_OT_BACK;
    const uint32_t a = db + DB_BACK_A, b = db + DB_BACK_B;
    uint32_t o = rd32(ot);
    wr32(a, (rd32(a) & 0xff000000u) | (o & 0xffffffu));
    o = (o & 0xff000000u) | (a & 0xffffffu);
    wr32(b, (rd32(b) & 0xff000000u) | (o & 0xffffffu));
    o = (o & 0xff000000u) | (b & 0xffffffu);
    wr32(ot, o);
}

/* ---- the Options screen ----------------------------------------------------- */
static int secret_unlocked(void) { return (rd8(G_UNLOCKS) & 0x28u) != 0; }
static uint32_t str(int i) { return rd32(G_STRINGS + (uint32_t)i * 4u); }
static uint32_t rec(int i) { return G_ROWS + (uint32_t)i * 20u; }

static void draw_game_text(struct CPUState *cpu, uint32_t ra, uint32_t s, int x, int y, int record) {
    call(cpu, ra, FN_DRAW_TEXT, s, (uint32_t)x, (uint32_t)y, rd32(rec(record) + 0x10));
}

static void draw_options(struct CPUState *cpu, uint32_t ra) {
    const int cursor = (int)rd32(G_CURSOR);
    fade_options_rows(cpu, ra, s_pc_row ? VROW_PC : cursor);
    s_pc_level = step_level(s_pc_level, s_pc_row ? LEVEL_ON : LEVEL_OFF);

    call(cpu, ra, FN_DRAW_STUB, 0, 0, 0, 0);
    draw_game_text(cpu, ra, str(2), -1, (int)rd32(rec(2) + 4), 2);      /* OPTIONS */
    draw_game_text(cpu, ra, str(5), 124, (int)rd32(rec(3) + 4), 3);     /* EVENT CUT/ */
    draw_game_text(cpu, ra, str(6), 124, (int)rd32(rec(4) + 4), 4);     /* VIBRATION/ */
    wr32(rec(6) + 4, Y_SECRET);
    draw_game_text(cpu, ra, str(secret_unlocked() ? 8 : 14), -1, Y_SECRET, 6);
    wr32(rec(17) + 4, Y_EXIT);
    draw_game_text(cpu, ra, str(9), -1, Y_EXIT, 17);                    /* EXIT */
    const uint32_t options = rd32(G_OPTIONS);
    wr32(G_OPTIONS_SHADOW, options);
    draw_game_text(cpu, ra, str(10 + (int)(options & 1u)), X_VALUE, (int)rd32(rec(3) + 4), 3);
    draw_game_text(cpu, ra, str(10 + (int)((options >> 1) & 1u)), X_VALUE, (int)rd32(rec(4) + 4), 4);

    const uint32_t db = rd32(G_DB);
    prims_begin(db);
    emit_tpage(db);
    emit_text("PC SETTINGS", -1, Y_PC, grey(s_pc_level), PCS_BIG_ADVANCE);
    finish_screen(cpu, ra, db);
    prims_end(db + DB_OT_TEXT);
    wr32(G_PREV_CURSOR, (uint32_t)cursor);
}

/* Host pointer over the Options rows: virtual row or -1. */
static int options_row_at(int px, int py) {
    static const int ys[5] = {72, 104, Y_SECRET, Y_PC, Y_EXIT};
    static const int rows[5] = {0, 1, 3, VROW_PC, 4};
    if (px < 100 || px > 430) return -1;
    for (int i = 0; i < 5; ++i) {
        if (py >= ys[i] - 6 && py < ys[i] + 22) {
            if (rows[i] == 3 && !secret_unlocked()) return -1;
            return rows[i];
        }
    }
    return -1;
}

static void open_pages(struct CPUState *cpu, uint32_t ra) {
    pcs_ui_open(PAGE_ROWS, PCS_STYLE_TITLE);
    s_levels_page = -1;
    play(cpu, ra, SFX_CONFIRM);
    psx_mod_counter_add("ct2.pcs.open", 1);
}

static uint32_t run_original_input(struct CPUState *cpu, uint32_t ra) {
    s_in_original = 1;
    const uint32_t v0 = call(cpu, ra, FN_OPTIONS_INPUT, cpu->gpr[4], cpu->gpr[5], cpu->gpr[6], cpu->gpr[7]);
    s_in_original = 0;
    return v0;
}

static void options_input(struct CPUState *cpu, uint32_t ra) {
    const uint16_t pressed = rd16(G_PAD_PRESSED), repeat = rd16(G_PAD_REPEAT);
    const int ps_mouse = rd16(G_PS_MOUSE) != 0;
    const int above = secret_unlocked() ? 3 : 1;
    int cursor = (int)rd32(G_CURSOR);
    uint16_t inject = 0, strip = 0;
    int moved = 0;

    /* The host mouse (the game only knows the PlayStation Mouse). */
    if (!ps_mouse) {
        int px, py;
        const int valid = pcs_input_pointer(&px, &py);
        const int row = valid ? options_row_at(px, py) : -1;
        if (pcs_input_pointer_moved() && row >= 0) {
            const int vcur = s_pc_row ? VROW_PC : cursor;
            if (row != vcur) {
                s_pc_row = row == VROW_PC;
                cursor = s_pc_row ? 4 : row;
                moved = 1;
            }
        }
        const int click = pcs_input_take_click();
        if (click == 1 && row >= 0) {
            s_pc_row = row == VROW_PC;
            cursor = s_pc_row ? 4 : row;
            inject = PAD_CROSS;
        } else if (click == 2) {
            inject = PAD_CIRCLE;
        }
    }

    const int dir = (repeat & PAD_UP) ? -1 : (repeat & PAD_DOWN) ? 1 : 0;
    if (s_pc_row) {
        /* PC SETTINGS: our row. The game sees only Back. */
        strip = (uint16_t)(PAD_UP | PAD_DOWN | 0xa840u);
        if (dir < 0) { s_pc_row = 0; cursor = above; moved = 1; }
        else if (dir > 0) { s_pc_row = 0; cursor = 4; moved = 1; }
        else if (((pressed | inject) & PAD_CONFIRM) &&
                 (int32_t)call(cpu, ra, FN_TASK_FIND, FN_SCREEN_FADE, 0, 0, 0) == -1) {
            open_pages(cpu, ra);
        }
    } else if ((dir > 0 && cursor == above) || (dir < 0 && cursor == 4)) {
        s_pc_row = 1;
        cursor = 4;   /* parked on EXIT; only Back reaches the game */
        strip = (uint16_t)(PAD_UP | PAD_DOWN);
        moved = 1;
    }
    if (moved) play(cpu, ra, SFX_MOVE);
    wr32(G_CURSOR, (uint32_t)cursor);

    if (g_pcs.open) {
        /* Opened this frame: the game must not see the confirm. */
        strip = 0xffffu;
    }
    wr16(G_PAD_PRESSED, (uint16_t)((pressed | inject) & ~strip));
    wr16(G_PAD_REPEAT, (uint16_t)(repeat & ~strip));
    cpu->gpr[2] = run_original_input(cpu, ra);
    wr16(G_PAD_PRESSED, pressed);
    wr16(G_PAD_REPEAT, repeat);
}

/* ---- PC Settings pages, title style -------------------------------------- */
typedef struct Layout {
    int advance;     /* letter spacing */
    int label_x;     /* aligned "LABEL/" column */
    int value_x;     /* value column */
    int value_w;     /* value column width in pixels */
} Layout;

static int value_chars(const PcsRow *row) {
    if (row->kind == PCS_ROW_BIND) return 12;
    PcsValueInfo info;
    if (!pcs_setting_info(row->id, &info)) return 3;
    if (info.kind == PCS_V_SLIDER) return 9;   /* "100" + the bar */
    int n = 0;
    for (int i = 0; i < info.count; ++i) {
        const int l = info.caps ? (int)strlen(info.caps[i]) : 0;
        if (l > n) n = l;
    }
    return n;
}

static Layout page_layout(const PcsPageDef *p) {
    int lmax = 0, vmax = 0;
    for (int i = 0; i < p->count; ++i) {
        const PcsRow *r = &p->rows[i];
        if (r->kind != PCS_ROW_VALUE && r->kind != PCS_ROW_BIND) continue;
        const int l = (int)strlen(r->caps) + 1;
        const int v = value_chars(r);
        if (l > lmax) lmax = l;
        if (v > vmax) vmax = v;
    }
    Layout lay;
    const int chars = lmax + vmax;
    lay.advance = PCS_BIG_ADVANCE;
    if (chars * lay.advance > 480) lay.advance = 480 / (chars ? chars : 1);
    if (lay.advance < 17) lay.advance = 17;
    const int total = chars * lay.advance;
    lay.label_x = (SCREEN_W - total) / 2;
    lay.value_x = lay.label_x + lmax * lay.advance;
    lay.value_w = vmax * lay.advance;
    if (lay.value_w < 88) lay.value_w = 88;
    return lay;
}

static int row_y(int index) { return ROW_Y0 + (index - g_pcs.scroll) * ROW_STEP; }

static int page_row_at(int px, int py) {
    const PcsPageDef *p = pcs_page(g_pcs.page);
    if (!p || px < 16 || px > SCREEN_W - 16) return -1;
    for (int i = g_pcs.scroll; i < p->count && i < g_pcs.scroll + PAGE_ROWS; ++i) {
        const int y = row_y(i);
        if (py >= y - 4 && py < y - 4 + ROW_STEP) return i;
    }
    return -1;
}

/* Slider geometry: the number (big font, three digits wide) then the bar. */
static void slider_bar(const Layout *lay, int y, int *bx, int *by, int *bw) {
    *bx = lay->value_x + 3 * lay->advance + 8;
    *by = y + 5;
    *bw = lay->value_x + lay->value_w - 6 - *bx;
    if (*bw > 132) *bw = 132;
    if (*bw < 40) *bw = 40;
}

static void pages_input(struct CPUState *cpu, uint32_t ra) {
    const PcsPageDef *page = pcs_page(g_pcs.page);
    int px = -1, py = -1;
    const int valid = pcs_input_pointer(&px, &py);
    if (pcs_input_pointer_moved() && valid) {
        const int row = page_row_at(px, py);
        if (row >= 0) pcs_ui_hover(row);
    }
    for (int a; (a = pcs_input_next()) != PCS_IN_NONE;) {
        page = pcs_page(g_pcs.page);
        const int row = valid ? page_row_at(px, py) : -1;
        if (a == PCS_IN_CLICK && row >= 0 && page && page->rows[row].kind == PCS_ROW_VALUE &&
            pcs_row_slider_fill(&page->rows[row]) >= 0) {
            const Layout lay = page_layout(page);
            int bx, by, bw;
            slider_bar(&lay, row_y(row), &bx, &by, &bw);
            if (px >= bx - 4 && px <= bx + bw + 4) {
                pcs_ui_set_slider(row, (px - bx) * 1000 / (bw > 0 ? bw : 1));
                continue;
            }
        }
        pcs_ui_handle(a, row);
        if (g_pcs.close_request) break;
    }
    pcs_ui_tick();
    if (g_pcs.sound) {
        play_ui_sound(cpu, ra, g_pcs.sound);
        g_pcs.sound = PCS_SND_NONE;
    }
    if (g_pcs.close_request) {
        g_pcs.close_request = 0;
        pcs_ui_close();
        psx_mod_counter_add("ct2.pcs.close", 1);
    }
}

static int row_target(const PcsRow *row, int selected) {
    const int enabled = pcs_row_enabled(row);
    if (selected) return enabled ? LEVEL_ON : 0x70;
    return enabled ? LEVEL_OFF : 0x28;
}

static void draw_slider(const Layout *lay, int y, int fill, int level) {
    int bx, by, bw;
    slider_bar(lay, y, &bx, &by, &bw);
    const int on = bw * fill / 1000;
    /* The font's main colour (palette 0x4833 index 5) at this level. */
    const uint32_t r = (uint32_t)(56 * level / 0x80), b = (uint32_t)(128 * level / 0x80);
    const uint32_t lit = r | r << 8 | (b > 255 ? 255 : b) << 16;
    const uint32_t dark = (uint32_t)(r / 3) | (uint32_t)(r / 3) << 8 | (uint32_t)(b / 3) << 16;
    emit_tile(bx, by, on, 6, lit);
    emit_tile(bx + on, by, bw - on, 6, dark);
    emit_tile(bx + on - 1 < bx ? bx : bx + on - 1, by - 2, 3, 10, grey(level));
}

static void draw_pages(struct CPUState *cpu, uint32_t ra) {
    const PcsPageDef *p = pcs_page(g_pcs.page);
    const uint32_t db = rd32(G_DB);
    call(cpu, ra, FN_DRAW_STUB, 0, 0, 0, 0);
    prims_begin(db);
    emit_tpage(db);
    if (p) {
        if (s_levels_page != g_pcs.page) {
            for (int i = 0; i < 64; ++i) s_levels[i] = LEVEL_OFF;
            if (g_pcs.cursor >= 0 && g_pcs.cursor < 64) s_levels[g_pcs.cursor] = LEVEL_ON;
            s_levels_page = g_pcs.page;
        }
        /* Page title in the OPTIONS header's place and colour. */
        /* Centred like OPTIONS; a long title moves right of the logo and,
         * if it still does not fit, closes up its letter spacing. */
        int adv = PCS_BIG_ADVANCE, tw = text_width(p->caps, adv), tx = (SCREEN_W - tw) / 2;
        if (tx < LOGO_RIGHT) {
            const int room = SCREEN_W - 12 - LOGO_RIGHT;
            while (adv > 17 && text_width(p->caps, adv) > room) --adv;
            tw = text_width(p->caps, adv);
            tx = LOGO_RIGHT + (room - tw) / 2;
        }
        emit_text(p->caps, tx, TITLE_Y, rd32(rec(2) + 0x10), adv);
        const Layout lay = page_layout(p);
        for (int i = 0; i < p->count && i < 64; ++i)
            s_levels[i] = step_level(s_levels[i], row_target(&p->rows[i], i == g_pcs.cursor));
        const int last = g_pcs.scroll + PAGE_ROWS < p->count ? g_pcs.scroll + PAGE_ROWS : p->count;
        for (int i = g_pcs.scroll; i < last; ++i) {
            const PcsRow *row = &p->rows[i];
            const int y = row_y(i);
            const int level = i < 64 ? s_levels[i] : LEVEL_OFF;
            char buf[64];
            switch (row->kind) {
            case PCS_ROW_HEADER:
                snprintf(buf, sizeof buf, "- %s -", row->caps);
                emit_text(buf, -1, y, grey(0x60), lay.advance);
                break;
            case PCS_ROW_VALUE:
            case PCS_ROW_BIND: {
                snprintf(buf, sizeof buf, "%s/", row->caps);
                emit_text(buf, lay.label_x, y, grey(level), lay.advance);
                const int fill = pcs_row_slider_fill(row);
                if (fill >= 0) {
                    draw_slider(&lay, y, fill, level);
                    char num[16];
                    pcs_row_value(row, 1, num, sizeof num);
                    /* Right-aligned in a three-digit field. */
                    emit_text(num, lay.value_x + (3 - (int)strlen(num)) * lay.advance, y,
                              grey(level), lay.advance);
                } else {
                    pcs_row_value(row, 1, buf, sizeof buf);
                    const int blink = row->kind == PCS_ROW_BIND && g_pcs.capture_bind == row->id;
                    if (!blink || ((s_frame >> 4) & 1u)) {
                        int adv = lay.advance;
                        const int room = SCREEN_W - 8 - lay.value_x;
                        while (adv > 12 && text_width(buf, adv) > room) --adv;
                        emit_text(buf, lay.value_x, y, grey(level), adv);
                    }
                }
                if (row->kind == PCS_ROW_VALUE && pcs_setting_pending_restart(row->id)) {
                    /* Marked row: saved, applies at the next start. */
                    const int mx = lay.label_x - 9, my = y + 8;
                    emit_triangle(mx, my - 5, mx - 5, my, mx + 5, my, grey(level));
                    emit_triangle(mx - 5, my, mx + 5, my, mx, my + 5, grey(level));
                }
                break;
            }
            default:
                emit_text(row->caps, -1, y, grey(level), PCS_BIG_ADVANCE);
                break;
            }
        }
        /* Scroll marks. */
        const uint32_t mark = grey(0x80);
        if (g_pcs.scroll > 0)
            emit_triangle(492, ROW_Y0 + 2, 484, ROW_Y0 + 12, 500, ROW_Y0 + 12, mark);
        if (last < p->count) {
            const int y = row_y(last - 1) + 4;
            emit_triangle(484, y, 500, y, 492, y + 10, mark);
        }
        /* Bottom line: a notice, else the prompts for the device in use. */
        char line[64];
        uint32_t colour = grey(0x80);
        if (g_pcs.notice_frames > 0 && g_pcs.notice_caps) {
            snprintf(line, sizeof line, "%s", g_pcs.notice_caps);
            colour = grey(0xd0);
        } else if (pcs_any_restart_pending() && (s_frame / 150u) % 2u) {
            snprintf(line, sizeof line, "%s", PCS_RESTART_LINE_CAPS);
        } else {
            pcs_prompt(1, line, sizeof line);
        }
        while ((int)strlen(line) * small_advance() > LINE_MAX_X - LINE_X && strlen(line) > 1)
            line[strlen(line) - 1] = 0;
        emit_small(line, LINE_X, LINE_Y, colour);
    }
    finish_screen(cpu, ra, db);
    prims_end(db + DB_OT_TEXT);
}

/* ---- the hooks --------------------------------------------------------------- */
static int options_input_hook(struct CPUState *cpu, uint32_t address) {
    (void)address;
    if (s_in_original || !title_resident()) return 0;
    const uint32_t ra = cpu->gpr[31];
    screen_seen();
    if (g_pcs.open) {
        pages_input(cpu, ra);
        /* Game input reads as released while the pages are open (the
         * runtime's UI capture); the pad words are also cleared for the
         * original, which still runs for its per-frame work, so no input
         * source (a replay, the debug server) can act on the screen behind
         * the pages. */
        const uint16_t pressed = rd16(G_PAD_PRESSED), repeat = rd16(G_PAD_REPEAT);
        wr16(G_PAD_PRESSED, 0);
        wr16(G_PAD_REPEAT, 0);
        cpu->gpr[2] = run_original_input(cpu, ra);
        wr16(G_PAD_PRESSED, pressed);
        wr16(G_PAD_REPEAT, repeat);
    } else {
        options_input(cpu, ra);
    }
    return 1;
}

static int options_draw_hook(struct CPUState *cpu, uint32_t address) {
    (void)address;
    if (!title_resident()) return 0;
    const uint32_t ra = cpu->gpr[31];
    screen_seen();
    if (s_sprite_code == 0x64) {
        const uint8_t code = rd8(rd32(G_DB) + DB_POOL + 7);
        if ((code & 0xfc) == 0x64) s_sprite_code = code;
    }
    if (g_pcs.open) draw_pages(cpu, ra);
    else draw_options(cpu, ra);
    psx_mod_counter_add(g_pcs.open ? "ct2.pcs.draw_page" : "ct2.pcs.draw_options", 1);
    return 1;
}

/* After a savestate load: guest memory is the saved one, ours is not. */
void pcs_title_reset(void) {
    if (g_pcs.open && g_pcs.style == PCS_STYLE_TITLE) pcs_ui_close();
    s_last_seen = 0;
    s_pc_row = 0;
    s_levels_page = -1;
    s_db_seen[0] = s_db_seen[1] = 0;
}

void pcs_title_activate(void) {
    if (!s_arena) s_arena = psx_mod_alloc_gpu_dma_memory(2 * ARENA_BYTES, 16);
    s_active = psx_mod_set_function_replacement(FN_OPTIONS_INPUT, options_input_hook) &&
               psx_mod_set_function_replacement(FN_OPTIONS_DRAW, options_draw_hook);
    s_db_seen[0] = s_db_seen[1] = 0;
    s_last_seen = 0;
    s_frame = 100;
}

/* For the test command. */
void pcs_title_status(char *out, int cap) {
    const PcsPageDef *page = g_pcs.open ? pcs_page(g_pcs.page) : NULL;
    const PcsRow *row = page && g_pcs.cursor >= 0 && g_pcs.cursor < page->count ? &page->rows[g_pcs.cursor] : NULL;
    char value[64] = "";
    if (row && row->kind == PCS_ROW_VALUE) pcs_row_value(row, 1, value, sizeof value);
    snprintf(out, (size_t)cap,
             "{\"active\":%d,\"arena\":%u,\"resident\":%d,\"options\":%d,\"pc_row\":%d,"
             "\"cursor\":%d,\"open\":%d,\"page\":%d,\"row\":%d,\"scroll\":%d,\"capture\":%d,"
             "\"value\":\"%s\",\"restart\":%d,\"notice\":\"%s\",\"input_open\":%d,%s}",
             s_active, s_arena, title_resident(), pcs_title_options_open(), s_pc_row,
             (int)rd32(G_CURSOR), g_pcs.open, g_pcs.page, g_pcs.cursor, g_pcs.scroll,
             g_pcs.capture_bind, value, value[0] ? pcs_setting_pending_restart(row->id) : 0,
             g_pcs.notice_frames > 0 && g_pcs.notice_caps ? g_pcs.notice_caps : "",
             pcs_input_is_open(), pcs_input_debug());
}
