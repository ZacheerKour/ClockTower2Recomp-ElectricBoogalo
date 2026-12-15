/* pcs_font.c -- the title menus' big capital font (see docs/OPTIONS_MENU_RE.md).
 *
 * The game's draw_text (0x800829b0) maps characters to 22-pixel cells of a
 * 4bpp texture page at VRAM (768,256): A-K on row v=0, L-P and R-W on row
 * v=16 (there is no Q), X Y / ? and a blank on row v=32, digits and ':' on
 * row v=50 (19 tall, second palette), '-' at (224,68) (second palette).
 * The table below reproduces that mapping exactly. The page has no free
 * cells, so the two missing letters are composed when drawing from pieces of
 * glyphs that are on the same page with the same palette (palette index 15
 * is colour 0, which the PlayStation treats as transparent):
 *   Q = O + the diagonal leg of R, one pixel lower and to the right
 *   Z = the top and bottom bars of E + the diagonal of '/'
 * Nothing is written to VRAM; game files are not modified. */
#include "pcs.h"

#include <ctype.h>
#include <stddef.h>

static int part(PcsGlyphPart *p, int u, int v, int w, int h, int dx, int dy, int digits) {
    p->u = (uint8_t)u; p->v = (uint8_t)v; p->w = (uint8_t)w; p->h = (uint8_t)h;
    p->dx = (int8_t)dx; p->dy = (int8_t)dy; p->digits = (uint8_t)digits;
    return 1;
}

int pcs_big_glyph(char ch, PcsGlyphPart parts[4]) {
    const int c = toupper((unsigned char)ch);
    if (c >= 'A' && c <= 'K') return part(&parts[0], (c - 'A') * 22, 0, 22, 16, 0, 0, 0);
    if (c >= 'L' && c <= 'P') return part(&parts[0], (c - 'L') * 22, 16, 22, 16, 0, 0, 0);
    if (c >= 'R' && c <= 'W') return part(&parts[0], (c - 'M') * 22, 16, 22, 16, 0, 0, 0);
    if (c == 'X' || c == 'Y') return part(&parts[0], (c - 'X') * 22, 32, 22, 16, 0, 0, 0);
    if (c >= '0' && c <= '9') return part(&parts[0], (c - '0') * 22, 50, 22, 19, 0, 0, 1);
    switch (c) {
    case '/': return part(&parts[0], 44, 32, 22, 16, 0, 0, 0);
    case '?': return part(&parts[0], 66, 32, 22, 16, 0, 0, 0);
    case ':': return part(&parts[0], 220, 50, 22, 19, 0, 0, 1);
    case '-': return part(&parts[0], 224, 68, 22, 16, 0, 0, 1);
    case ' ': return part(&parts[0], 88, 32, 22, 10, 0, 0, 0);
    case 'Q':
        part(&parts[0], ('O' - 'L') * 22, 16, 22, 16, 0, 0, 0);
        /* R's leg: columns 11..21, rows 10..14 of its cell. */
        part(&parts[1], ('R' - 'M') * 22 + 11, 16 + 10, 11, 5, 12, 11, 0);
        return 2;
    case 'Z':
        part(&parts[0], 44, 32 + 1, 22, 14, 0, 1, 0);                  /* '/' */
        part(&parts[1], ('E' - 'A') * 22 + 3, 0 + 1, 15, 2, 3, 1, 0);  /* top bar */
        part(&parts[2], ('E' - 'A') * 22 + 3, 0 + 13, 16, 2, 3, 13, 0);/* bottom bar */
        return 3;
    }
    return 0;
}

int pcs_big_font_has(char ch) {
    PcsGlyphPart p[4];
    return pcs_big_glyph(ch, p) > 0;
}

int pcs_big_font_supports(const char *s) {
    if (!s) return 0;
    for (; *s; ++s)
        if (!pcs_big_font_has(*s)) return 0;
    return 1;
}
