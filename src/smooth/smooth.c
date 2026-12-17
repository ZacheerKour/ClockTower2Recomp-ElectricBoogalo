/* smooth.c -- draws the picture half-way between two gameplay pictures, so
 * gameplay shows 60 pictures per second. docs/FRAME_RATE_RE.md has the why.
 *
 * The game draws a picture every second vblank and shows it twice. This file
 * only watches: it notes every vertex the game projects and the matrix used,
 * reads the finished draw lists, moves each 3D vertex half-way back to where
 * the previous picture's matrix puts it, and draws the result into a private
 * target. The runtime shows that target where the game repeats a picture.
 * Nothing in the game's memory, registers or timing changes. */
#include "cpu_state.h"
#include "gpu.h"
#include "gpu_gl_renderer.h"
#include "gpu_primitive_reject.h"
#include "gpu_render.h"
#include "mod_plugins.h"
#include "pgxp.h"
#include "presentation_gpu.h"
#include "../../psxrecomp/runtime/src/gpu_uv.h"
#include "../pcsettings/pcs.h"

#include <math.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PLUGIN "ct2.smooth"

/* psxrecomp/runtime/src/gte.cpp; no header has it */
extern int gte_precision_load_word(uint32_t addr, uint32_t packed, int32_t *x16, int32_t *y16, uint16_t *z);
extern void gte_ws_set_suppress(int on);        /* no squeeze for points at least this far away */
extern void gte_ws_set_far_threshold(int z);

/* Main executable */
#define GS_SORT_UNIT 0x80023CCCu  /* GsSortUnit(unit, ot, scratch) */
#define DRAW_OTAG    0x8001DC0Cu
#define PUT_DRAW_ENV 0x8001DC7Cu  /* sent to the GPU between the lists: the letterbox is a clip area set here */
#define MAIN_LIST_SENT 0x80023890u  /* where DrawOTag returns to for the scene; all other lists are flat: text, windows, pointer, fade */
#define NEXT_PACKET  0x8006F110u
#define SKIN_VERTEX  0x80035F58u  /* projects the skin between body parts into a shared array */
#define VIEW_MATRIX  0x8006F7E8u  /* the camera: 3x3 s16, then three s32 from +20 */
/* In-game module: hooks act only while its code is loaded */
#define FRAME_END    0x8007E424u
#define FRAME_BEGIN  0x8007E2ACu
#define FRAME_END_WORD   0x27BDFFC8u
#define FRAME_BEGIN_WORD 0x3C02800Bu
#define POINTER_DRAW 0x800A2700u  /* everything that belongs to the pointer, and nothing else */
#define POINTER_DONE 0x8007FF1Cu  /* what the main loop calls next */
#define POINTER_DRAW_WORD 0x27BDFF80u
#define POINTER_DONE_WORD 0x3C028006u
#define POINTER      0x800B7A5Cu  /* s16 x, y */
#define POINTER_PAST 0x800D7AF8u  /* its last 32 positions, s16 x, y: the fading trail is drawn from them */
#define POINTER_NEXT 0x800B663Cu  /* u16: which of the 32 is written next */
#define POINTER_MOVE 0x800A1FD0u
#define POINTER_MIN  0x800B7890u  /* s16 x, y: where the pointer may go; menus set their own */
#define POINTER_MAX  0x800B7888u
#define FULL_MIN_X   (-256)       /* the whole 4:3 picture */
#define FULL_MAX_X   248

static const uint32_t k_rtps_sites[] = {
#include "gte_rtps_sites.inc"
};
static const uint32_t k_rtpt_sites[] = {
#include "gte_rtpt_sites.inc"
};
#define RTPS 0x4A180001u
#define RTPT 0x4A280030u

enum { MAX_UNITS = 1024, MAX_MATRICES = 2048, MAX_VERTS = 32768, MAX_TRIS = 24576,
       MAX_SENT = 16, BUCKETS = 8192, SLOTS = 6, MAX_SAME = 4 };
/* Between two pictures half a camera move stays under 12 pixels, but is 20 or more at a cut; the
 * fastest runner covers 76 units, and one that is put elsewhere 468 (opening scenes, measured). */
#define CUT_PIXELS 14.0
#define JUMP_UNITS 200.0

typedef struct Matrix { double r[9], t[3], h, ox, oy; int previous; } Matrix;
typedef struct Unit {
    uint32_t address, coord, packets;   /* objects can share a model: the game then swaps its coord */
    uint16_t use;               /* nth time this picture draws the unit with that coord */
    uint8_t skin;               /* drawn from the shared skin array */
    int matrix, matrices;
    int vert, verts;            /* its own vertices; for a skin unit, its character's */
} Unit;
typedef struct Vertex { uint32_t xy; int16_t v[3]; uint8_t skin; int matrix, next; } Vertex;

/* What one picture's game code did: filled between two FrameBegins. */
typedef struct Picture {
    int units, matrices, verts, overflow;
    uint32_t pointer_from, pointer_to, pointer;     /* its packets, and where it is */
    Unit unit[MAX_UNITS];
    Matrix matrix[MAX_MATRICES];
    Vertex vert[MAX_VERTS];
    int bucket[BUCKETS];
    Matrix camera;
} Picture;

/* A drawn vertex: where this picture has it, and how far from there it is half-way. */
typedef struct Move { double x, y, dx, dy, z, dz; } Move;

typedef struct Scene {
    _Atomic int busy;
    uint32_t tris, materials;
    int area_x, area_y, shown_y;        /* this picture's buffer, and the previous one's */
    int compare;
    uint64_t version;                   /* the textures it was drawn with */
    int age, shown;                     /* vblanks since it came; its half-way picture was shown */
    Move move[MAX_TRIS][3];
    PsxPresentationTriangle tri[MAX_TRIS];
    PsxPresentationMaterial mat[MAX_TRIS];
} Scene;

typedef struct Stats {
    uint32_t pictures, built, skipped, polygons, flat2d, moved, partial, ambiguous,
             no_previous, copies, rendered, refused, shown, not_ready, tris, cuts, jumps, extra;
    double mean_move;
} Stats;

static Picture s_pictures[2], *s_now = &s_pictures[0], *s_before;
static Scene s_scenes[SLOTS];
static Stats s_stats;
/* What FrameEnd sends, in order: a draw list, or (list 0) the GPU commands of a drawing environment. */
static struct { uint32_t list, env[6]; int flat; } s_sent[MAX_SENT];
static int s_sent_count, s_in_frame_end, s_pending_from, s_skin_from, s_previous_area_y = -1;
static const char *s_why = "";
/* 0 off, 1 half-way pictures, 2 redraw the game's own picture (check) */
static _Atomic int s_mode = 1;
static int s_compare;
/* Widescreen: the GTE squeezes X by num/den and the picture is shown that much wider. 1/1 at 4:3. */
static int s_squeeze_num = 1, s_squeeze_den = 1;
static int wide(void) { return s_squeeze_num != s_squeeze_den; }

/* ---- watching the game ---------------------------------------------------- */

static void picture_reset(Picture *p) {
    p->units = p->matrices = p->verts = p->overflow = 0;
    p->pointer_from = p->pointer_to = 0;
    memset(p->bucket, 0xFF, sizeof p->bucket);
    s_pending_from = s_skin_from = 0;
}

static unsigned bucket_of(uint32_t xy) { return (xy * 2654435761u) >> 19; }

/* The hook runs before the instruction, so the last projection's results are
 * read when the next one (or the next unit) comes. */
static void take_results(const struct CPUState *cpu) {
    const int count = s_now->verts - s_pending_from;
    for (int i = 0; i < count; i++) {
        Vertex *v = &s_now->vert[s_pending_from + i];
        v->xy = cpu->gte_data[15 - count + i];
        const unsigned b = bucket_of(v->xy);
        v->next = s_now->bucket[b];
        s_now->bucket[b] = s_pending_from + i;
    }
    s_pending_from = s_now->verts;
}

static void matrix_read(const struct CPUState *cpu, Matrix *m) {
    const uint32_t *c = cpu->gte_ctrl;
    memset(m, 0, sizeof *m);    /* padding too: matrices are compared with memcmp */
    for (int i = 0; i < 9; i++)
        m->r[i] = (int16_t)(c[i / 2] >> (i & 1 ? 16 : 0)) / 4096.0;
    for (int i = 0; i < 3; i++) m->t[i] = (int32_t)c[5 + i];
    m->ox = (int32_t)c[24] / 65536.0;
    m->oy = (int32_t)c[25] / 65536.0;
    m->h = (uint16_t)c[26];
    m->previous = -1;
}

static void project(struct CPUState *cpu, uint32_t address, int count) {
    Picture *p = s_now;
    if (!s_mode || !p->units) return;
    take_results(cpu);
    Unit *u = &p->unit[p->units - 1];
    Matrix m;
    matrix_read(cpu, &m);
    if (!u->matrices || memcmp(&p->matrix[p->matrices - 1], &m, sizeof m)) {
        if (p->matrices == MAX_MATRICES) { p->overflow = 1; return; }
        p->matrix[p->matrices++] = m;
        u->matrices++;
    }
    if (p->verts + count > MAX_VERTS) { p->overflow = 1; return; }
    for (int i = 0; i < count; i++) {
        Vertex *v = &p->vert[p->verts++];
        const uint32_t xy = cpu->gte_data[2 * i];
        v->v[0] = (int16_t)xy;
        v->v[1] = (int16_t)(xy >> 16);
        v->v[2] = (int16_t)cpu->gte_data[2 * i + 1];
        v->skin = (address | 0x80000000u) == SKIN_VERTEX;
        v->matrix = p->matrices - 1;
        if (!u->skin) u->verts++;
    }
}
static void on_rtps(struct CPUState *cpu, uint32_t address) { project(cpu, address, 1); }
static void on_rtpt(struct CPUState *cpu, uint32_t address) { project(cpu, address, 3); }

static void on_sort_unit(struct CPUState *cpu, uint32_t address) {
    (void)address;
    Picture *p = s_now;
    if (!s_mode) return;
    take_results(cpu);
    if (p->units == MAX_UNITS) { p->overflow = 1; return; }
    Unit *u = &p->unit[p->units];
    memset(u, 0, sizeof *u);
    u->address = cpu->gpr[4];
    u->packets = psx_mod_read_word(NEXT_PACKET) & 0x1FFFFFu;
    u->coord = psx_mod_read_word(u->address);
    for (int i = 0; i < p->units; i++) u->use += p->unit[i].address == u->address && p->unit[i].coord == u->coord;
    u->matrix = p->matrices;
    u->vert = p->verts;
    u->skin = u->coord == 0;
    if (u->skin) {
        u->vert = s_skin_from;
        u->verts = p->verts - s_skin_from;
        s_skin_from = p->verts;
    }
    p->units++;
}

static void on_pointer(struct CPUState *cpu, uint32_t address) {
    (void)cpu;
    const int draw = (address | 0x80000000u) == POINTER_DRAW;
    if (psx_mod_read_word(address) != (draw ? POINTER_DRAW_WORD : POINTER_DONE_WORD)) return;
    *(draw ? &s_now->pointer_from : &s_now->pointer_to) = psx_mod_read_word(NEXT_PACKET) & 0x1FFFFFu;
    s_now->pointer = psx_mod_read_word(POINTER);
}

static void on_frame_end(struct CPUState *cpu, uint32_t address) {
    if (psx_mod_read_word(address) != FRAME_END_WORD) return;
    take_results(cpu);
    s_sent_count = 0;
    s_in_frame_end = 1;
}

static void tag_list(uint32_t list);
static void on_draw_list(struct CPUState *cpu, uint32_t address) {
    (void)address;
    if (!s_in_frame_end || s_sent_count == MAX_SENT) return;
    const int flat = wide() && (cpu->gpr[31] | 0x80000000u) != MAIN_LIST_SENT;
    s_sent[s_sent_count].flat = flat;
    s_sent[s_sent_count++].list = cpu->gpr[4];
    if (flat) tag_list(cpu->gpr[4]);
}

static void on_put_draw_env(struct CPUState *cpu, uint32_t address) {
    (void)address;
    if (!s_in_frame_end || s_sent_count == MAX_SENT) return;
    /* The game's DRAWENV. shortcut: its background clear (isbg) is not drawn; gameplay never sets it. */
    uint32_t e[6], *out = s_sent[s_sent_count].env;
    for (int i = 0; i < 6; i++) e[i] = psx_mod_read_word(cpu->gpr[4] + 4u * (uint32_t)i);
    const uint32_t x = e[0] & 0xFFFF, y = e[0] >> 16, w = e[1] & 0xFFFF, h = e[1] >> 16;
    const uint32_t window_w = e[4] & 0xFFFF, window_h = e[4] >> 16;
    out[0] = 0xE1000000u | (e[5] & 0x9FF) | (e[5] >> 16 & 255 ? 0x200 : 0) | (e[5] >> 24 ? 0x400 : 0);
    out[1] = 0xE2000000u | (e[3] >> 16 & 255) >> 3 << 15 | (e[3] & 255) >> 3 << 10 |
             ((0u - window_h) & 255) >> 3 << 5 | ((0u - window_w) & 255) >> 3;
    out[2] = 0xE3000000u | (y & 511) << 10 | (x & 1023);
    out[3] = 0xE4000000u | ((y + h - 1) & 511) << 10 | ((x + w - 1) & 1023);
    out[4] = 0xE5000000u | (e[2] >> 16 & 0x7FF) << 11 | (e[2] & 0x7FF);
    out[5] = 0xE6000000u;
    s_sent[s_sent_count++].list = 0;
}

/* ---- from draw lists to triangles ------------------------------------------ */

typedef struct Draw {
    Scene *scene;
    int offset_x, offset_y, clip[4];
    uint32_t mode, window, mask;
    const Unit *unit;
    uint32_t packet;            /* address of the command being drawn */
    double total_move;
    int failed, fill;
    int flat;                   /* this list is not part of the scene: keep its shape in a wide picture */
    int tag;                    /* not drawing: telling the engine which pieces are flat */
} Draw;

/* dx, dy: between pixels. z: depth for perspective texturing, 0 = none. mx, my, dz: from here to half-way. */
typedef struct Corner { int x, y, u, v; uint32_t color; double dx, dy, z, dz, mx, my; int precise; } Corner;

static const Unit *unit_of(const Picture *p, uint32_t packet) {
    int lo = 0, hi = p->units;
    while (lo < hi) {
        const int mid = (lo + hi) / 2;
        if (p->unit[mid].packets <= packet) lo = mid + 1; else hi = mid;
    }
    return lo ? &p->unit[lo - 1] : NULL;
}

static void view(const Matrix *m, const int16_t v[3], double out[3]) {
    for (int i = 0; i < 3; i++)
        out[i] = m->r[i * 3] * v[0] + m->r[i * 3 + 1] * v[1] + m->r[i * 3 + 2] * v[2] + m->t[i];
}

static void screen(const Matrix *m, const double p[3], double *x, double *y) {
    const double z = p[2] > m->h / 2 ? p[2] : m->h / 2 + 1;     /* the GTE's near limit */
    *x = m->ox + p[0] * m->h / z * s_squeeze_num / s_squeeze_den;
    *y = m->oy + p[1] * m->h / z;
}

/* From where a vertex was to where it is, in the camera's space: half of it is how far the
 * half-way picture moves it back on the screen. */
static void half_back(const Matrix *now, const Matrix *old, const int16_t v[3], double *dx, double *dy, double *dz) {
    double a[3], b[3], x0, y0, x1, y1;
    view(now, v, a);
    view(old, v, b);
    screen(now, a, &x0, &y0);
    for (int k = 0; k < 3; k++) b[k] = (a[k] + b[k]) / 2;
    screen(now, b, &x1, &y1);
    *dx = x1 - x0;
    *dy = y1 - y0;
    *dz = b[2] - a[2];
}

/* Finds which vertices a polygon was made from, by the screen positions the
 * game stored, and how far back half-way is for each. */
static void move_back(Draw *d, Corner *c, const uint32_t *xy, int n) {
    Picture *p = s_now;
    const Unit *u = d->unit;
    int found[4][MAX_SAME], count[4], pick[4] = {0}, best[4] = {0}, hits = 0, several = 0;
    for (int i = 0; i < n; i++) {
        count[i] = 0;
        for (int k = u ? p->bucket[bucket_of(xy[i])] : -1; k >= 0 && count[i] < MAX_SAME; k = p->vert[k].next) {
            const Vertex *v = &p->vert[k];
            if (v->xy != xy[i] || k < u->vert || k >= u->vert + u->verts || (u->skin && !v->skin)) continue;
            int same = 0;
            for (int j = 0; j < count[i] && !same; j++) {
                const Vertex *w = &p->vert[found[i][j]];
                same = w->matrix == v->matrix && !memcmp(w->v, v->v, sizeof v->v);
            }
            if (!same) found[i][count[i]++] = k;
        }
        hits += count[i] > 0;
        several |= count[i] > 1;
    }
    if (!hits) { s_stats.flat2d++; return; }
    if (hits < n) { s_stats.partial++; return; }
    if (several) {
        /* Two vertices on one pixel: take the choice that makes the smallest polygon. */
        s_stats.ambiguous++;
        double least = 1e300;
        for (;;) {
            double at[4][3], size = 0;
            for (int i = 0; i < n; i++) {
                const Vertex *v = &p->vert[found[i][pick[i]]];
                view(&p->matrix[v->matrix], v->v, at[i]);
                for (int j = 0; j < i; j++)
                    for (int a = 0; a < 3; a++) size += (at[i][a] - at[j][a]) * (at[i][a] - at[j][a]);
            }
            if (size < least) { least = size; memcpy(best, pick, sizeof best); }
            int i = 0;
            while (i < n && ++pick[i] == count[i]) pick[i++] = 0;
            if (i == n) break;
        }
    }
    for (int i = 0; i < n; i++)
        if (p->matrix[p->vert[found[i][best[i]]].matrix].previous < 0) { s_stats.no_previous++; return; }
    s_stats.moved++;
    if (s_mode != 1) return;
    for (int i = 0; i < n; i++) {
        const Vertex *v = &p->vert[found[i][best[i]]];
        const Matrix *now = &p->matrix[v->matrix];
        double dx, dy;
        half_back(now, &s_before->matrix[now->previous], v->v, &dx, &dy, &c[i].dz);
        c[i].mx = dx;
        c[i].my = dy;
        d->total_move += fabs(dx) + fabs(dy);
    }
}

/* The pointer is drawn flat: move each part half-way to where it was one picture ago. */
static void pointer_back(const Draw *d, Corner *c, int n) {
    if (s_mode != 1 || d->packet < s_now->pointer_from || d->packet >= s_now->pointer_to) return;
    const uint32_t next = psx_mod_read_word(POINTER_NEXT) & 31, xy = (uint32_t)c[0].y << 16 | (c[0].x & 0xFFFF);
    uint32_t now = s_now->pointer, old = s_before ? s_before->pointer : now;
    for (uint32_t ago = 2; ago < 32 && xy != now; ago++)        /* a part of the trail */
        if (psx_mod_read_word(POINTER_PAST + 4 * ((next - ago) & 31)) == xy) {
            now = xy;
            old = psx_mod_read_word(POINTER_PAST + 4 * ((next - ago - 1) & 31));
        }
    for (int i = 0; i < n; i++) {
        c[i].mx += ((int16_t)old - (int16_t)now) / 2.0;
        c[i].my += ((int16_t)(old >> 16) - (int16_t)(now >> 16)) / 2.0;
    }
}

static PsxPresentationMaterial material(const Draw *d, int semi) {
    PsxPresentationMaterial m;
    memset(&m, 0, sizeof m);
    m.flags = (d->mask & 1 ? PSX_PRESENTATION_MASK_SET : 0) | (d->mask & 2 ? PSX_PRESENTATION_MASK_CHECK : 0);
    m.semi = (int16_t)(semi ? (int)((d->mode >> 5) & 3) : -1);
    for (int i = 0; i < 4; i++) m.clip[i] = (int16_t)d->clip[i];
    return m;
}

static void triangle(Draw *d, const PsxPresentationMaterial *m, const Corner *c, int a, int b, int e,
                     const int *us, const int *vs) {
    Scene *s = d->scene;
    if (s->tris == MAX_TRIS) { d->failed = 1; s_why = "too many triangles"; return; }
    if (!s->materials || memcmp(&s->mat[s->materials - 1], m, sizeof *m)) s->mat[s->materials++] = *m;
    Move *to = s->move[s->tris];
    PsxPresentationTriangle *t = &s->tri[s->tris++];
    memset(t, 0, sizeof *t);
    t->resource = s->materials - 1;
    const int corner[3] = {a, b, e};
    const int textured = (m->flags & PSX_PRESENTATION_TEXTURED) != 0;
    const int full_range = d->fill && !gl_renderer_accurate_blending();     /* as the renderer stores fills */
    for (int i = 0; i < 3; i++) {
        const Corner *k = &c[corner[i]];
        PsxPresentationDrawVertex *v = &t->vertices[i];
        to[i] = (Move){k->x + k->dx + d->offset_x, k->y + k->dy + d->offset_y, k->mx, k->my, k->z, k->dz};
        v->color[3] = 1;
        for (int j = 0; j < 3; j++) {
            const int value = (k->color >> (8 * j)) & 255;
            v->color[j] = textured ? value / 255.0f : full_range ? (value >> 3) / 31.0f : (value & 0xF8) / 255.0f;
        }
        if (textured) { v->uv[0] = (float)us[i]; v->uv[1] = (float)vs[i]; }
    }
}

static void textured_triangle(Draw *d, PsxPresentationMaterial m, const Corner *c, int a, int b, int e) {
    const int xs[3] = {c[a].x, c[b].x, c[e].x}, ys[3] = {c[a].y, c[b].y, c[e].y};
    int us[3] = {c[a].u, c[b].u, c[e].u}, vs[3] = {c[a].v, c[b].v, c[e].v}, lim[4];
    psx_uv_tri_center_sample(xs, ys, us, vs, c[a].z > 0 && c[b].z > 0 && c[e].z > 0, lim);
    if (gr_texture_filter() == 2 && (c[a].precise || c[b].precise || c[e].precise)) m.filter = 2;
    for (int i = 0; i < 4; i++) m.uv_limits[i] = (uint16_t)lim[i];
    triangle(d, &m, c, a, b, e, us, vs);
}

/* corners: top left, top right, bottom left, bottom right */
static void textured_rect(Draw *d, PsxPresentationMaterial m, const Corner c[4]) {
    int u0 = c[0].u, v0 = c[0].v, u1 = c[3].u, v1 = c[3].v, lim[4];
    psx_uv_rect_limits(u0, v0, u1, v1, lim);
    psx_uv_rect_mirror_offset(&u0, &v0, &u1, &v1);
    for (int i = 0; i < 4; i++) m.uv_limits[i] = (uint16_t)lim[i];
    m.flags &= ~(uint32_t)PSX_PRESENTATION_DITHER;
    const int ua[3] = {u0, u1, u0}, va[3] = {v0, v0, v1}, ub[3] = {u1, u0, u1}, vb[3] = {v0, v1, v1};
    triangle(d, &m, c, 0, 1, 2, ua, va);
    triangle(d, &m, c, 1, 2, 3, ub, vb);
}

static int sign11(uint32_t v) { return (int)((v & 0x7FF) ^ 0x400) - 0x400; }

/* As the engine rounds it (gpu.c: ws_scale_about, ws_scale_len), or the two pictures would differ. */
static int flat_x(int x) {
    return (x * s_squeeze_num + (x >= 0 ? s_squeeze_den / 2 : -s_squeeze_den / 2)) / s_squeeze_den;
}

/* Fades and other covers: they have to reach both edges, so they keep their width. */
static int full_width(const uint32_t *w) {
    const uint32_t op = w[0] >> 24;
    if (op >= 0x60) return !(op & 0x18) && (w[op & 4 ? 3 : 2] & 0xFFFF) >= 512;
    const int step = 1 + !!(op & 4) + !!(op & 16);
    int least = sign11(w[1]), most = least;
    for (int i = 1; i < (op & 8 ? 4 : 3); i++) {
        const int x = sign11(w[1 + i * step]);
        least = x < least ? x : least;
        most = x > most ? x : most;
    }
    return most - least >= 512;
}

static void set_texture(PsxPresentationMaterial *m, const Draw *d, uint32_t clut, int raw) {
    const int filter = gr_texture_filter();
    m->flags |= PSX_PRESENTATION_TEXTURED | (raw ? PSX_PRESENTATION_RAW_TEXTURE : 0);
    m->texture_window = d->window;
    m->texpage = (uint16_t)(d->mode & 0x1FF);
    if (((m->texpage >> 7) & 3) == 3) m->texpage &= 0xFF7F;
    m->clut_x = (uint16_t)((clut & 0x3F) * 16);
    m->clut_y = (uint16_t)((clut >> 6) & 511);
    m->filter = (uint8_t)(filter == 2 ? 0 : filter);    /* as the renderer does without precise vertices */
}

/* With Wobble Fix or perspective texturing on, the renderer draws a vertex where the GTE really put it,
 * between pixels. Ask it for the same position and depth. Returns 1 when that is exact. */
static int precise_corner(Corner *c, uint32_t address, uint32_t xy) {
    int32_t x, y;
    uint16_t z = 0;
    const int geometry = gte_geometry_correction_enabled(), texture = gpu_texture_correction_enabled();
    if (!geometry && !texture) return 0;
    const int source = pgxp_get_precise_vertex(address, xy, c->x, c->y, &x, &y, &z);
    if (geometry && source != PGXP_SRC_NATIVE) {
        c->dx = x / 65536.0 - c->x;
        c->dy = y / 65536.0 - c->y;
        c->precise = 1;
    }
    if (texture && gte_precision_load_word(address, xy, NULL, NULL, &z) && z) {
        const float full = z == 65535u ? pgxp_get_unclamped_depth(address, xy) : 0;
        c->z = full > 0 ? full : z;
    }
    return source == PGXP_SRC_DATAFLOW;
}

static void polygon(Draw *d, const uint32_t *w) {
    const uint32_t op = w[0] >> 24;
    const int n = op & 8 ? 4 : 3, textured = op & 4, shaded = op & 16;
    Corner c[4];
    uint32_t xy[4], clut = 0;
    int px[4], py[4], at = 0, exact = 0;
    memset(c, 0, sizeof c);
    for (int i = 0; i < n; i++) {
        c[i].color = shaded || !i ? w[at++] & 0xFFFFFF : c[0].color;
        xy[i] = w[at++];
        px[i] = c[i].x = sign11(xy[i]);
        py[i] = c[i].y = sign11(xy[i] >> 16);
        exact += precise_corner(&c[i], d->packet + 4u * (uint32_t)(at - 1), xy[i]);
        if (textured) {
            c[i].u = w[at] & 255;
            c[i].v = (w[at] >> 8) & 255;
            if (i == 0) clut = w[at] >> 16;
            if (i == 1) d->mode = (d->mode & ~0x1FFu) | ((w[at] >> 16) & 0x1FF);
            at++;
        }
    }
    s_stats.polygons++;
    const int no_a = psx_gpu_triangle_oversize(px, py, 0, 1, 2);
    const int no_b = n == 3 || psx_gpu_triangle_oversize(px, py, 2, 1, 3);
    if (no_a && no_b) return;
    if (!d->flat) move_back(d, c, xy, n);
    pointer_back(d, c, n);
    for (int i = 0; d->flat && n == 4 && !full_width(w) && i < n; i++) {    /* the engine leaves triangles alone */
        c[i].x = flat_x(c[i].x);
        c[i].dx = c[i].dx * s_squeeze_num / s_squeeze_den;
        c[i].mx = c[i].mx * s_squeeze_num / s_squeeze_den;
    }
    PsxPresentationMaterial m = material(d, op & 2);
    if ((d->mode & 0x200) && (textured ? !(op & 1) : shaded)) m.flags |= PSX_PRESENTATION_DITHER;
    if (!textured) {
        if (!no_a) triangle(d, &m, c, 0, 1, 2, NULL, NULL);
        if (!no_b) triangle(d, &m, c, 2, 1, 3, NULL, NULL);
        return;
    }
    set_texture(&m, d, clut, op & 1);
    if (n == 4 && !shaded && exact < 4 && c[0].y == c[1].y && c[2].y == c[3].y && c[0].x == c[2].x && c[1].x == c[3].x &&
        c[0].u == c[2].u && c[1].u == c[3].u && c[0].v == c[1].v && c[2].v == c[3].v &&
        c[0].x != c[1].x && c[0].y != c[2].y) {
        const int l = c[0].x > c[1].x, t = c[0].y > c[2].y ? 2 : 0;
        const Corner r[4] = {c[t + l], c[t + 1 - l], c[2 - t + l], c[2 - t + 1 - l]};
        textured_rect(d, m, r);
        return;
    }
    if (!no_a) textured_triangle(d, m, c, 0, 1, 2);
    if (!no_b) textured_triangle(d, m, c, 2, 1, 3);
}

static void rectangle(Draw *d, const uint32_t *w) {
    static const int sizes[4] = {0, 1, 8, 16};
    const uint32_t op = w[0] >> 24;
    const int textured = op & 4;
    int width = sizes[(op >> 3) & 3], height = width;
    if (!width) {
        const uint32_t size = w[textured ? 3 : 2];
        width = (int)(size & (textured ? 0x3FF : 0xFFFF));
        height = (int)((size >> 16) & (textured ? 0x1FF : 0xFFFF));
        if (width > 1023) width = 1023;
        if (height > 511) height = 511;
    }
    if (!width || !height) return;
    Corner c[4];
    memset(c, 0, sizeof c);
    for (int i = 0; i < 4; i++) {
        c[i].x = sign11(w[1]) + (i & 1 ? width : 0);
        c[i].y = sign11(w[1] >> 16) + (i & 2 ? height : 0);
        c[i].color = w[0] & 0xFFFFFF;
        if (textured) {
            c[i].u = (int)(w[2] & 255) + (i & 1 ? width : 0);
            c[i].v = (int)((w[2] >> 8) & 255) + (i & 2 ? height : 0);
        }
    }
    pointer_back(d, c, 4);
    if (d->flat && !full_width(w)) {
        const int left = flat_x(c[0].x), squeezed = (width * s_squeeze_num + s_squeeze_den / 2) / s_squeeze_den;
        for (int i = 0; i < 4; i++) {
            c[i].x = left + (!(i & 1) ? 0 : squeezed > 1 ? squeezed : 1);
            c[i].mx = c[i].mx * s_squeeze_num / s_squeeze_den;
        }
    }
    PsxPresentationMaterial m = material(d, op & 2);
    if (textured) {
        set_texture(&m, d, w[2] >> 16, op & 1);
        textured_rect(d, m, c);
    } else {
        triangle(d, &m, c, 0, 1, 2, NULL, NULL);
        triangle(d, &m, c, 1, 2, 3, NULL, NULL);
    }
}

static void line(Draw *d, const uint32_t *w) {
    const uint32_t op = w[0] >> 24;
    const int shaded = op & 16;
    Corner e[2], c[4];
    memset(e, 0, sizeof e);
    const uint32_t xy[2] = {w[1], w[shaded ? 3 : 2]};
    for (int i = 0; i < 2; i++) {
        e[i].x = sign11(xy[i]);
        e[i].y = sign11(xy[i] >> 16);
        e[i].color = (shaded && i ? w[2] : w[0]) & 0xFFFFFF;
    }
    if (psx_gpu_line_oversize(e[0].x, e[0].y, e[1].x, e[1].y)) return;
    move_back(d, e, xy, 2);
    /* As the renderer does: one pixel wide with both end pixels covered (its line_to_quad), but at
     * 1x a real line, which has no last pixel. */
    const double last = gr_scale() > 1 ? 1 : 0;
    const double w_x = e[1].x + e[1].mx - e[0].x - e[0].mx, w_y = e[1].y + e[1].my - e[0].y - e[0].my;
    const int steep = fabs(w_y) > fabs(w_x);
    const double end = (steep ? w_y : w_x) < 0 ? -0.5 : 0.5;
    const double end_x = steep ? end * w_x / w_y : end, end_y = steep ? end : w_x != 0 ? end * w_y / w_x : 0;
    for (int i = 0; i < 4; i++) {
        const double side = i & 1 ? 0.5 : -0.5, to = i & 2 ? 2 * last - 1 : -1;
        c[i] = e[i >> 1];
        c[i].dx += 0.5 + to * end_x + (steep ? side : 0);
        c[i].dy += 0.5 + to * end_y + (steep ? 0 : side);
    }
    PsxPresentationMaterial m = material(d, op & 2);
    if (shaded && (d->mode & 0x200)) m.flags |= PSX_PRESENTATION_DITHER;
    triangle(d, &m, c, 0, 1, 2, NULL, NULL);
    triangle(d, &m, c, 1, 2, 3, NULL, NULL);
}

static void fill(Draw *d, const uint32_t *w) {
    const int x = w[1] & 0x3F0, y = (w[1] >> 16) & 511;
    const int width = ((w[2] & 0x3FF) + 15) & ~15, height = (w[2] >> 16) & 511;
    Draw all = *d;      /* a fill ignores the clip area, offset and mask */
    all.offset_x = all.offset_y = 0;
    all.clip[0] = all.clip[1] = 0;
    all.clip[2] = 1023;
    all.clip[3] = 511;
    all.mask = 0;
    all.fill = 1;
    Corner c[4];
    memset(c, 0, sizeof c);
    for (int i = 0; i < 4; i++) {
        c[i].x = x + (i & 1 ? width : 0);
        c[i].y = y + (i & 2 ? height : 0);
        c[i].color = w[0] & 0xFFFFFF;
    }
    PsxPresentationMaterial m = material(&all, 0);
    triangle(&all, &m, c, 0, 1, 2, NULL, NULL);
    triangle(&all, &m, c, 1, 2, 3, NULL, NULL);
    d->failed |= all.failed;
}

/* The engine squeezes the pieces it is told about while it draws them, about x 0, the middle of the
 * picture. It leaves lines alone, so those are changed here: the game makes every packet anew. */
static void tag_flat(const Draw *d, const uint32_t *w) {
    const uint32_t op = w[0] >> 24, packet = d->packet | 0x80000000u;
    if (op < 0x40 || op >= 0x60) {
        if (!full_width(w)) gpu_ws_tag_screen_prim(packet - 4, 0);
        return;
    }
    const uint32_t ends[2] = {1, op & 16 ? 3 : 2};
    for (int i = 0; i < 2; i++)
        psx_mod_write_word(packet + 4 * ends[i], (w[ends[i]] & 0xFFFF0000u) | (flat_x(sign11(w[ends[i]])) & 0xFFFF));
}

static void command(Draw *d, const uint32_t *w) {
    const uint32_t op = w[0] >> 24;
    if (d->tag) { if (op >= 0x20 && op < 0x80) tag_flat(d, w); return; }
    if (op == 0x02) fill(d, w);
    else if (op >= 0x20 && op < 0x40) polygon(d, w);
    else if (op >= 0x40 && op < 0x60) {
        if (op & 8) { d->failed = 1; s_why = "polyline"; }
        else line(d, w);
    } else if (op >= 0x60 && op < 0x80) rectangle(d, w);
    else if (op >= 0x80 && op < 0xE0) {
        /* Every list ends with a copy of a strip onto itself, which changes nothing. */
        if (op < 0xA0 && w[1] == w[2]) return;
        d->failed = 1;
        s_stats.copies++;
        s_why = "copy in the list";
    }
    else if (op == 0xE1) d->mode = w[0] & 0x3FFF;
    else if (op == 0xE2) d->window = w[0] & 0xFFFFF;
    else if (op == 0xE3) { d->clip[0] = w[0] & 1023; d->clip[1] = (w[0] >> 10) & 511; }
    else if (op == 0xE4) { d->clip[2] = w[0] & 1023; d->clip[3] = (w[0] >> 10) & 511; }
    else if (op == 0xE5) { d->offset_x = sign11(w[0]); d->offset_y = sign11(w[0] >> 11); }
    else if (op == 0xE6) d->mask = w[0] & 3;
}

static void draw_list(Draw *d, uint32_t address) {
    for (int nodes = 0; nodes < 0x20000 && !d->failed; nodes++) {
        address &= 0x1FFFFCu;
        const uint32_t head = psx_mod_read_word(0x80000000u | address);
        const int words = (int)(head >> 24);
        uint32_t w[256 + 16] = {0};
        for (int i = 0; i < words; i++) w[i] = psx_mod_read_word(0x80000000u | (address + 4 + 4u * (uint32_t)i));
        d->unit = words ? unit_of(s_now, address) : NULL;
        for (int i = 0; i < words && !d->failed;) {
            const int size = gpu_gp0_command_word_count((uint8_t)(w[i] >> 24));
            d->packet = address + 4 + 4u * (uint32_t)i;
            command(d, &w[i]);
            i += size > 0 ? size : 1;
        }
        if (head & 0x800000u) return;
        address = head;
    }
    if (!d->failed) { d->failed = 1; s_why = "endless list"; }
}

static void tag_list(uint32_t list) {
    static Draw d;
    memset(&d, 0, sizeof d);
    d.tag = 1;
    draw_list(&d, list);
}

static void camera_read(Matrix *m) {
    for (int i = 0; i < 9; i++)
        m->r[i] = (int16_t)(psx_mod_read_word(VIEW_MATRIX + 4u * (uint32_t)(i / 2)) >> (i & 1 ? 16 : 0)) / 4096.0;
    for (int i = 0; i < 3; i++) m->t[i] = (int32_t)psx_mod_read_word(VIEW_MATRIX + 20u + 4u * (uint32_t)i);
}

/* Where in the room an object's matrix puts it. The camera's rows may be scaled but are square to each other. */
static void place(const Matrix *camera, const Matrix *m, double out[3]) {
    out[0] = out[1] = out[2] = 0;
    for (int i = 0; i < 3; i++) {
        const double *r = &camera->r[i * 3], size = r[0] * r[0] + r[1] * r[1] + r[2] * r[2];
        for (int k = 0; k < 3 && size > 0; k++) out[k] += r[k] * (m->t[i] - camera->t[i]) / size;
    }
}

/* Half-way between two camera shots, or between two places of one object, is nothing the game
 * ever shows: take those matrices as new, so the newer picture is used as it is. */
static void drop_jumps(void) {
    Picture *p = s_now;
    int all = 0, far = 0;
    for (int i = 0; i < p->verts; i++) {
        const Matrix *m = &p->matrix[p->vert[i].matrix];
        double dx, dy, dz;
        if (m->previous < 0) continue;
        half_back(m, &s_before->matrix[m->previous], p->vert[i].v, &dx, &dy, &dz);
        all++;
        far += fabs(dx) + fabs(dy) > CUT_PIXELS;
    }
    const int cut = far * 2 > all;
    s_stats.cuts += (uint32_t)cut;
    for (int i = 0; i < p->units; i++) {
        const Unit *u = &p->unit[i];
        if (!u->matrices || p->matrix[u->matrix].previous < 0) continue;
        double a[3], b[3];
        place(&p->camera, &p->matrix[u->matrix], a);
        place(&s_before->camera, &s_before->matrix[p->matrix[u->matrix].previous], b);
        const int jump = hypot(hypot(a[0] - b[0], a[1] - b[1]), a[2] - b[2]) > JUMP_UNITS;
        s_stats.jumps += (uint32_t)(jump && !cut);
        for (int j = 0; (cut || jump) && j < u->matrices; j++) p->matrix[u->matrix + j].previous = -1;
    }
}

static void pair_matrices(void) {
    Picture *p = s_now;
    for (int i = 0; s_before && i < p->units; i++) {
        const Unit *u = &p->unit[i], *o = NULL;
        for (int j = 0; j < s_before->units + i && !o; j++)     /* usually the same place in the order */
            for (int k = 0; k < 2 && !o; k++) {
                const int at = k ? i - j : i + j;
                if (at < 0 || at >= s_before->units) continue;
                const Unit *q = &s_before->unit[at];
                if (q->address == u->address && q->coord == u->coord && q->use == u->use) o = q;
            }
        for (int j = 0; o && j < u->matrices && j < o->matrices; j++)
            p->matrix[u->matrix + j].previous = o->matrix + j;
    }
    camera_read(&p->camera);
    if (s_before) drop_jumps();
}

/* ---- drawing, on the thread that owns the renderer -------------------------- */

static uint64_t s_output;                       /* the private picture, 0 = none */
static int s_output_x, s_output_y, s_output_for_y, s_output_age, s_output_served;
static _Atomic int s_compare_result = -1, s_compare_seen;

/* Both pictures at the game's own resolution, side by side in a file (1024x240
 * RGB, the game's on the left), and how many pixels differ by more than two of
 * the PS1's 32 colour steps. */
static int compare_pictures(const Scene *s, uint64_t version) {
    enum { W = 512, H = 240 };
    uint16_t *vram = malloc(1024 * 512 * 2);
    uint8_t *mine = malloc(W * H * 4), *both = malloc(W * H * 6);
    int bad = -1, seen = 0;
    if (vram && mine && both && psx_presentation_gpu_snapshot_read_vram(version, vram) &&
        psx_presentation_gpu_read_rgba(mine, W * H * 4, s->area_x, s->area_y, W, H)) {
        bad = 0;
        for (int i = 0; i < W * H; i++) {
            const uint16_t p = vram[(s->area_y + i / W) * 1024 + s->area_x + i % W];
            int far = 0;
            for (int k = 0; k < 3; k++) {
                const int own = (p >> (5 * k)) & 31;
                far |= abs(own - (mine[i * 4 + k] >> 3)) > 2;
                both[(i / W * 2 * W + i % W) * 3 + k] = (uint8_t)(own << 3);
                both[(i / W * 2 * W + W + i % W) * 3 + k] = mine[i * 4 + k];
            }
            bad += far;
            seen += (p & 0x7FFF) != 0;
        }
        FILE *f = fopen("smooth-compare.rgb", "wb");
        if (f) { fwrite(both, 1, W * H * 6, f); fclose(f); }
    }
    free(vram);
    free(mine);
    free(both);
    atomic_store(&s_compare_seen, seen);
    return bad;
}

/* Draws the picture at a moment between the previous one (0) and this one (1), in the buffer that begins at row y. */
static int draw(Scene *s, uint64_t version, double moment, int y) {
    static PsxPresentationMaterial mat[MAX_TRIS];
    const double back = 2 * (1 - moment);       /* movements are kept as far as half-way */
    const int down = y - s->area_y;
    for (uint32_t i = 0; i < s->tris; i++) {
        const Move *m = s->move[i];
        PsxPresentationTriangle *t = &s->tri[i];
        double z[3], near = 0;                  /* stays 0 unless all three depths are known */
        for (int k = 0; k < 3; k++) {
            t->vertices[k].x = m[k].x + m[k].dx * back;
            t->vertices[k].y = m[k].y + m[k].dy * back + down;
            z[k] = m[k].z > 0 ? fmax(m[k].z + m[k].dz * back, 1) : 0;
            near = z[k] <= 0 || (k && near <= 0) ? 0 : k ? fmin(near, z[k]) : z[k];
        }
        t->flags = near > 0 ? 0 : PSX_PRESENTATION_AFFINE_UV;
        for (int k = 0; k < 3; k++) t->vertices[k].reciprocal_z = near > 0 ? near / z[k] : 0;
    }
    for (uint32_t i = 0; i < s->materials; i++) {
        mat[i] = s->mat[i];
        mat[i].texture_version = version;
        mat[i].clip[1] = (int16_t)(mat[i].clip[1] + down < 0 ? 0 : mat[i].clip[1] + down);
        mat[i].clip[3] = (int16_t)(mat[i].clip[3] + down > 511 ? 511 : mat[i].clip[3] + down);
    }
    if (!psx_presentation_gpu_render(s->tri, s->tris, mat, s->materials)) { s_stats.refused++; return 0; }
    s_stats.rendered++;
    return 1;
}

/* A monitor faster than 60 Hz. The engine then asks for more pictures (more), at the monitor's own
 * moments between two vblanks, and it asks right after a vblank, when the game has not yet drawn the next
 * picture. So everything is shown one vblank later: at the flip the half-way picture, at the repeat the
 * game's own, and between them, and from there to the next, what belongs to that moment. */
static Scene *s_held[2];                        /* finished pictures, the older first */
static Scene *s_between;                        /* the one the next moments belong to, */
static double s_from;                           /* where in it this vblank began, */
static int s_between_y;                         /* and the buffer on the screen: the engine reads them there */
static int s_fast;                              /* vblanks until we no longer believe in such a monitor */

static void let_go(int n) {
    for (; n > 0 && s_held[0]; n--) {
        if (s_between == s_held[0]) s_between = NULL;
        psx_presentation_gpu_release(s_held[0]->version);
        atomic_store(&s_held[0]->busy, 0);
        s_held[0] = s_held[1];
        s_held[1] = NULL;
    }
}

static int provide_late(int x, int y, int w, int h, int repeated, int crop[4]) {
    for (int i = 0; i < 2; i++) if (s_held[i]) s_held[i]->age++;
    while (s_held[0] && s_held[0]->age > 6) let_go(1);
    s_between = NULL;
    s_between_y = y;
    int i = 0;
    while (i < 2 && s_held[i] && s_held[i]->area_y != y) i++;
    if (repeated && i < 2 && s_held[i] && s_held[i]->shown) {           /* its own turn, then on to the next */
        let_go(i + 1);
        if (s_held[0] && s_held[0]->shown_y == y) { s_between = s_held[0]; s_from = 0; }
        return 0;
    }
    if (repeated) for (i = 0; i < 2 && s_held[i] && s_held[i]->shown_y != y;) i++;     /* a third vblank */
    Scene *s = i < 2 ? s_held[i] : NULL;
    if (!s || x != s->area_x || !draw(s, s->version, 0.5, s->area_y)) return 0;
    if (!repeated) { s_between = s; s_from = 0.5; s->shown = 1; }
    crop[0] = s->area_x;
    crop[1] = s->area_y;
    crop[2] = w;
    crop[3] = h;
    s_stats.shown++;
    return 1;
}

/* alpha: 0.5 at the last vblank, 1 at the next */
static uint64_t more(void *user, double alpha) {
    (void)user;
    s_fast = 120;                               /* at 62 Hz it asks only twice a second */
    if (s_mode != 1 || !s_between || !draw(s_between, s_between->version, s_from + alpha - 0.5, s_between_y)) return 0;
    s_stats.extra++;
    return psx_presentation_gpu_output_version();
}

static void render(void *user, uint64_t version) {
    Scene *s = user;
    if (version && s_fast && s_mode == 1 && !s->compare) {
        if (s_held[1]) let_go(1);
        s->version = version;
        s->age = s->shown = 0;
        s_held[s_held[0] != NULL] = s;
        return;
    }
    s_output = 0;
    if (version) {
        if (draw(s, version, 0.5, s->area_y)) {
            if (s->compare) atomic_store(&s_compare_result, compare_pictures(s, version));
            else s_output = psx_presentation_gpu_output_version();
            s_output_x = s->area_x;
            s_output_y = s->area_y;
            s_output_for_y = s->shown_y;
            s_output_age = s_output_served = 0;
        }
        psx_presentation_gpu_release(version);
    }
    atomic_store(&s->busy, 0);
}

/* At each vblank: use the half-way picture where the game repeats the older one.
 * It is over once the newer one is shown, and after a few vblanks in any case, so
 * none is left to appear in a menu or after a picture that could not be built. */
static int provide(void *user, int x, int y, int w, int h, int repeated, int crop[4]) {
    (void)user;
    if (s_fast && --s_fast && s_mode == 1) return provide_late(x, y, w, h, repeated, crop);
    let_go(2);
    if (s_mode != 1 || ++s_output_age > 6 || (s_output_served && y == s_output_y)) s_output = 0;
    if (!repeated || !s_output || x != s_output_x || y != s_output_for_y) return 0;
    /* Also when the card has not finished it: OpenGL keeps the order, and refusing it lost pictures on a busy card. */
    if (!psx_presentation_gpu_output_ready(s_output)) s_stats.not_ready++;
    crop[0] = s_output_x;
    crop[1] = s_output_y;
    crop[2] = w;
    crop[3] = h;
    s_output_served = 1;
    s_stats.shown++;
    return 1;
}

static void finish_picture(void) {
    GpuDrawingEnvironment env;
    Scene *s = NULL;
    for (int i = 0; i < SLOTS && !s; i++)
        if (!atomic_load(&s_scenes[i].busy)) s = &s_scenes[i];
    pair_matrices();
    s_stats.pictures++;
    if (!s || s_now->overflow || !s_sent_count) {
        s_why = !s ? "renderer busy" : s_now->overflow ? "too much geometry" : "no list";
        s_stats.skipped++;
        return;
    }
    gpu_get_drawing_environment(&env);
    const int previous_y = s_previous_area_y;
    s_previous_area_y = (int)env.area.top;
    Draw d;
    memset(&d, 0, sizeof d);
    d.scene = s;
    d.offset_x = env.area.offset_x;
    d.offset_y = env.area.offset_y;
    d.clip[0] = (int)env.area.left;
    d.clip[1] = (int)env.area.top;
    d.clip[2] = (int)env.area.right;
    d.clip[3] = (int)env.area.bottom;
    d.mode = env.mode;
    d.window = env.texture_window;
    s->tris = s->materials = 0;
    s->area_x = (int)env.area.left;
    s->area_y = (int)env.area.top;
    s->shown_y = previous_y;
    s->compare = s_compare;
    for (int i = 0; i < s_sent_count; i++) {
        d.flat = s_sent[i].flat;
        if (s_sent[i].list) draw_list(&d, s_sent[i].list);
        else for (int j = 0; j < 6; j++) command(&d, &s_sent[i].env[j]);
    }
    s_stats.mean_move = s_stats.moved ? d.total_move / (3.0 * s_stats.moved) : 0;
    s_stats.tris = s->tris;
    if (d.failed || (!s_before && !s->compare)) { s_stats.skipped++; return; }
    atomic_store(&s->busy, 1);
    if (!psx_presentation_gpu_snapshot_async(render, s)) {
        atomic_store(&s->busy, 0);
        s_why = "no snapshot";
        s_stats.skipped++;
        return;
    }
    if (s->compare) s_compare = 0;
    s_stats.built++;
}

static void on_frame_begin(struct CPUState *cpu, uint32_t address) {
    (void)cpu;
    if (psx_mod_read_word(address) != FRAME_BEGIN_WORD) return;
    if (s_mode && s_in_frame_end) {
        s_stats.polygons = s_stats.flat2d = s_stats.moved = s_stats.partial = s_stats.ambiguous = s_stats.no_previous = 0;
        finish_picture();
        s_before = s_now;
        s_now = s_now == &s_pictures[0] ? &s_pictures[1] : &s_pictures[0];
    }
    s_in_frame_end = 0;
    picture_reset(s_now);
    GpuWsDebug ws;
    gpu_ws_get_debug(&ws);
    s_squeeze_num = ws.active ? ws.xnum : 1;
    s_squeeze_den = ws.active ? ws.xden : 1;
}

static int outside_gameplay(void) { return psx_mod_read_word(FRAME_END) != FRAME_END_WORD; }

/* ---- the pointer in a wide picture ------------------------------------------- */

/* The game keeps the pointer and all flat pieces in units of the 4:3 picture, so a wide one just has more
 * of them at the sides. What it compares with the pointer has to be in those units too: these functions
 * project places of the room for that, and run without the squeeze. */
static int unsqueezed(struct CPUState *cpu) {
    gte_ws_set_suppress(1);
    func_override_call_original(cpu);
    gte_ws_set_suppress(0);
    return 1;
}

static int pointer_move(struct CPUState *cpu) {
    const uint32_t least = psx_mod_read_word(POINTER_MIN), most = psx_mod_read_word(POINTER_MAX);
    if (!wide() || (int16_t)least != FULL_MIN_X || (int16_t)most != FULL_MAX_X) return 0;
    const int more = 256 * s_squeeze_den / s_squeeze_num - 256;
    psx_mod_write_word(POINTER_MIN, (least & 0xFFFF0000u) | ((uint32_t)(FULL_MIN_X - more) & 0xFFFF));
    psx_mod_write_word(POINTER_MAX, (most & 0xFFFF0000u) | (uint32_t)(FULL_MAX_X + more));
    func_override_call_original(cpu);
    psx_mod_write_word(POINTER_MIN, least);
    psx_mod_write_word(POINTER_MAX, most);
    return 1;
}

/* Glows and puffs of the scene: a projected place with a size round it that the GTE never saw. */
static int effect_corners(struct CPUState *cpu) {
    if (!wide()) return 0;
    const uint32_t corners = cpu->gpr[4];
    func_override_call_original(cpu);
    for (uint32_t at = corners; at < corners + 16; at += 8) {
        const uint32_t a = psx_mod_read_word(at), b = psx_mod_read_word(at + 4);
        const int middle = ((int16_t)a + (int16_t)b) / 2, half = flat_x(((int16_t)b - (int16_t)a) / 2);
        psx_mod_write_word(at, (a & 0xFFFF0000u) | ((uint32_t)(middle - half) & 0xFFFF));
        psx_mod_write_word(at + 4, (b & 0xFFFF0000u) | ((uint32_t)(middle + half) & 0xFFFF));
    }
    return 1;
}

static int effect_size(struct CPUState *cpu) {
    if (!wide()) return 0;
    const uint32_t size = cpu->gpr[4];
    func_override_call_original(cpu);
    const uint32_t wh = psx_mod_read_word(size);
    psx_mod_write_word(size, (wh & 0xFFFF0000u) | ((uint32_t)flat_x((int16_t)wh) & 0xFFFF));
    return 1;
}

/* More of them give the quad itself a fixed size. GsSortPoly(quad, ot, priority), called from these places: */
static int effect_quad(struct CPUState *cpu) {
    static const uint32_t back_at[] = {
        0x800A7988, 0x800A7BF4, 0x800A8080, 0x800A8290, 0x800A88D8, 0x800A89B8, 0x800A8A6C, 0x800A8B20,
        0x800A8BD0, 0x800A8F44, 0x800AA2EC, 0x800AA548, 0x800AA784, 0x800AB69C,
    };
    for (unsigned i = 0; wide() && i < sizeof back_at / sizeof *back_at; i++) {
        if ((cpu->gpr[31] | 0x80000000u) != back_at[i] || outside_gameplay()) continue;
        const int place = (int16_t)cpu->gte_data[14];       /* the last projected point */
        for (uint32_t at = cpu->gpr[4] + 8; at < cpu->gpr[4] + 40; at += 8) {
            const uint32_t xy = psx_mod_read_word(at);
            psx_mod_write_word(at, (xy & 0xFFFF0000u) | ((uint32_t)(place + flat_x((int16_t)xy - place)) & 0xFFFF));
        }
    }
    return 0;
}

/* In the in-game module, but for the last; the words are how each begins. */
static const struct { uint32_t address; PSXModFunctionOverrideFn run; uint32_t words[4]; } k_wide[] = {
    {0x8008361Cu, unsqueezed, {0x27BDFF78, 0xAFB50074, 0x0080A821, 0xAFBF0080}},    /* a room's areas and points to click */
    {0x8008B224u, unsqueezed, {0x27BDFFA0, 0xAFB40050, 0x0080A021, 0xAFB60058}},    /* five areas round a person */
    {0x800A0A88u, unsqueezed, {0x27BDFFB8, 0xAFB30034, 0x00A09821, 0xAFB40038}},    /* an item flies from Alyssa, */
    {0x800A0C70u, unsqueezed, {0x27BDFF68, 0xAFBF0094, 0xAFBE0090, 0xAFB7008C}},    /* or to her, as a flat piece */
    {POINTER_MOVE, pointer_move, {0x27BDFFE0, 0xAFB10014, 0x00808821, 0xAFBF0018}},
    {0x800A4B8Cu, effect_corners, {0x27BDFF48, 0xAFB200A8, 0x00809021, 0xAFBF00B0}},
    {0x800A4D44u, effect_size, {0x27BDFF48, 0xAFB300AC, 0x00809821, 0xAFBF00B0}},
    {0x80021CDCu, effect_quad, {0x27BDFFE8, 0x00804021, 0x3C098007, 0x8D29F110}},
};

/* ---- plugin ------------------------------------------------------------------ */

static void forget(void) {
    s_before = NULL;
    s_in_frame_end = 0;
    s_previous_area_y = -1;
    picture_reset(s_now);
}

void ct2_smooth_enable(int on) {
    s_mode = on != 0;
    forget();
}

static void activate(void) {
    gpu_ws_set_native_scene_predicate(outside_gameplay);
    gte_ws_set_far_threshold(0);
    forget();
    psx_presentation_gpu_set_provider(provide, NULL);
    psx_presentation_gpu_set_display_rate(more);
    psx_presentation_gpu_set_native_display_rate(1);
}

/* Test bench: "smooth" reports, "smooth" with "mode N" switches, and "compare"
 * draws the next picture here and compares it with the game's own (use mode 2). */
static int cmd_smooth(const char *args, char *reply, int cap) {
    int mode;
    if (args && sscanf(args, "mode %d", &mode) == 1 && mode >= 0 && mode <= 2) { s_mode = mode; forget(); }
    else if (args && !strcmp(args, "compare")) { atomic_store(&s_compare_result, -2); s_compare = 1; }
    const Stats *t = &s_stats;
    snprintf(reply, (size_t)cap,
             "{\"ok\":true,\"mode\":%d,\"pictures\":%u,\"built\":%u,\"skipped\":%u,\"why\":\"%s\",\"rendered\":%u,"
             "\"refused\":%u,\"shown\":%u,\"extra\":%u,\"not_ready\":%u,\"cuts\":%u,\"jumps\":%u,\"last\":{\"units\":%d,\"matrices\":%d,\"vertices\":%d,"
             "\"polygons\":%u,\"moved\":%u,\"flat\":%u,\"partial\":%u,\"ambiguous\":%u,\"no_previous\":%u,"
             "\"triangles\":%u,\"mean_move\":%.3f},\"compare\":%d,\"compare_seen\":%d}",
             s_mode, t->pictures, t->built, t->skipped, s_why, t->rendered, t->refused, t->shown, t->extra, t->not_ready, t->cuts, t->jumps,
             s_before ? s_before->units : 0, s_before ? s_before->matrices : 0, s_before ? s_before->verts : 0,
             t->polygons, t->moved, t->flat2d, t->partial, t->ambiguous, t->no_previous, t->tris, t->mean_move,
             atomic_load(&s_compare_result), atomic_load(&s_compare_seen));
    return 1;
}

PSX_MOD_CONSTRUCTOR(ct2_register_smooth) {
    (void)psx_mod_register_activation_plugin(PLUGIN, activate);
    (void)psx_mod_register_savestate_plugin(PLUGIN, forget);
    (void)psx_mod_register_function_entry_plugin(PLUGIN, GS_SORT_UNIT, on_sort_unit);
    (void)psx_mod_register_function_entry_plugin(PLUGIN, DRAW_OTAG, on_draw_list);
    (void)psx_mod_register_function_entry_plugin(PLUGIN, PUT_DRAW_ENV, on_put_draw_env);
    (void)psx_mod_register_function_entry_plugin(PLUGIN, POINTER_DRAW, on_pointer);
    (void)psx_mod_register_function_entry_plugin(PLUGIN, POINTER_DONE, on_pointer);
    (void)psx_mod_register_function_entry_plugin(PLUGIN, FRAME_END, on_frame_end);
    (void)psx_mod_register_function_entry_plugin(PLUGIN, FRAME_BEGIN, on_frame_begin);
    for (unsigned i = 0; i < sizeof k_rtps_sites / sizeof *k_rtps_sites; i++)
        (void)psx_mod_register_instruction_plugin(PLUGIN, k_rtps_sites[i], RTPS, on_rtps);
    for (unsigned i = 0; i < sizeof k_rtpt_sites / sizeof *k_rtpt_sites; i++)
        (void)psx_mod_register_instruction_plugin(PLUGIN, k_rtpt_sites[i], RTPT, on_rtpt);
    for (unsigned i = 0; i < sizeof k_wide / sizeof *k_wide; i++)
        (void)psx_mod_register_function_override(PLUGIN, k_wide[i].address, k_wide[i].run, k_wide[i].words, 4, FO_CREDIT_SELF);
    (void)psx_mod_register_command("smooth", cmd_smooth);
}
