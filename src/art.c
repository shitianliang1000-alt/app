/* 旅さき C 版 — 行き先カードの絵（ベクターの風景画）
 *
 * しくみ
 *  1. エリアのスポットの種類（城・寺院・神社・灯台・温泉・湖・島…）から、
 *     地形（山・海・湖・街）と名所（五重塔・鳥居・天守・灯台・旅館…）を決める。
 *  2. 今の季節（桜・青葉・紅葉・雪）と時間帯（朝・昼・夕方・夜）で色を決める。
 *  3. 輪郭はベジェ曲線を細かい折れ線にして、耳刈り（ear clipping）で三角形に分けて塗る。
 *     山の稜線は 1 本ずつ傾きを見て、日の当たる面を明るく、陰の面を暗くする。
 *  4. 画面の 2〜4 倍の画用紙に描いてから半分ずつ縮める（2×2 の平均）。
 *     これで SVG のようになめらかなふちになる。出来た絵は覚えておいて、次からは貼るだけ。
 *  5. 波のきらめき・湯けむり・鳥・星・灯台の光は、毎フレーム上に重ねて動かす。
 */
#include <SDL3/SDL.h>
#include <math.h>
#include <string.h>

#include "art.h"
#include "engine.h"

/* ------------------------------------------------------------------ */
/* 乱数・ノイズ                                                         */
/* ------------------------------------------------------------------ */

static float h1(unsigned n) {
    n = (n << 13) ^ n;
    n = n * (n * n * 15731u + 789221u) + 1376312589u;
    return 1.0f - (float)(n & 0x7fffffffu) / 1073741824.0f; /* -1 .. 1 */
}
static float u01(unsigned n) { return h1(n) * 0.5f + 0.5f; }

static float vnoise(float x, unsigned seed) {
    float fl = floorf(x);
    int i = (int)fl;
    float f = x - fl, u = f * f * (3 - 2 * f);
    float a = h1((unsigned)i * 7919u + seed * 131u), b = h1((unsigned)(i + 1) * 7919u + seed * 131u);
    return a + (b - a) * u;
}

static float fbm(float x, unsigned seed) {
    return vnoise(x, seed) * 0.55f + vnoise(x * 2.07f, seed + 7) * 0.27f + vnoise(x * 4.33f, seed + 13) * 0.12f +
           vnoise(x * 8.9f, seed + 29) * 0.06f;
}

static float clampf(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
static float fractf(float v) { return v - floorf(v); }

/* ------------------------------------------------------------------ */
/* 色                                                                   */
/* ------------------------------------------------------------------ */

static Color hx(unsigned v) { return rgba((Uint8)(v >> 16), (Uint8)(v >> 8), (Uint8)v, 255); }
static Color mixc(Color a, Color b, float t) { return color_mix(a, b, clampf(t, 0, 1)); }
static Color alphac(Color c, float a) { return color_alpha(c, clampf(a, 0, 1)); }
static SDL_FColor fcol(Color c) {
    SDL_FColor f = {c.r / 255.0f, c.g / 255.0f, c.b / 255.0f, c.a / 255.0f};
    return f;
}

/* ------------------------------------------------------------------ */
/* 線と面（ui.scale を画用紙の倍率にして描く）                          */
/* ------------------------------------------------------------------ */

#define PX(v) ((v) * ui.scale)

enum { PMAX = 1200 };
static float PB[PMAX * 2];
static int PBN;

static void p_line(float x, float y) {
    if (PBN > 0 && fabsf(PB[PBN * 2 - 2] - x) < 1e-3f && fabsf(PB[PBN * 2 - 1] - y) < 1e-3f) return;
    if (PBN >= PMAX) return;
    PB[PBN * 2] = x;
    PB[PBN * 2 + 1] = y;
    PBN++;
}
static void p_move(float x, float y) { PBN = 0; p_line(x, y); }

static int seg_count(float len) {
    int n = (int)(PX(len) / 5.0f);
    return n < 4 ? 4 : n > 28 ? 28 : n;
}

/* 二次ベジェ */
static void p_quad(float cx, float cy, float x, float y) {
    if (PBN == 0) { p_line(x, y); return; }
    float x0 = PB[PBN * 2 - 2], y0 = PB[PBN * 2 - 1];
    int n = seg_count(fabsf(cx - x0) + fabsf(cy - y0) + fabsf(x - cx) + fabsf(y - cy));
    for (int k = 1; k <= n; k++) {
        float t = (float)k / n, m = 1 - t;
        p_line(m * m * x0 + 2 * m * t * cx + t * t * x, m * m * y0 + 2 * m * t * cy + t * t * y);
    }
}

/* 三次ベジェ */
static void p_cubic(float c1x, float c1y, float c2x, float c2y, float x, float y) {
    if (PBN == 0) { p_line(x, y); return; }
    float x0 = PB[PBN * 2 - 2], y0 = PB[PBN * 2 - 1];
    int n = seg_count(fabsf(c1x - x0) + fabsf(c1y - y0) + fabsf(c2x - c1x) + fabsf(c2y - c1y) + fabsf(x - c2x) +
                      fabsf(y - c2y));
    for (int k = 1; k <= n; k++) {
        float t = (float)k / n, m = 1 - t;
        float a = m * m * m, b = 3 * m * m * t, c = 3 * m * t * t, d = t * t * t;
        p_line(a * x0 + b * c1x + c * c2x + d * x, a * y0 + b * c1y + c * c2y + d * y);
    }
}

/* 円弧（a0 から a1 へ、ラジアン） */
static void p_arc(float cx, float cy, float r, float a0, float a1) {
    int n = seg_count(fabsf(a1 - a0) * r);
    for (int k = 0; k <= n; k++) {
        float a = a0 + (a1 - a0) * (float)k / n;
        p_line(cx + cosf(a) * r, cy + sinf(a) * r);
    }
}

/* 耳刈りで三角形に分ける（単純な多角形ならどんな形でも）。戻り値は添字の数 */
static int TRI[PMAX * 3];
static int VV[PMAX];

static float poly_area(const float *p, int n) {
    float a = 0;
    for (int i = 0, j = n - 1; i < n; j = i++) a += p[j * 2] * p[i * 2 + 1] - p[i * 2] * p[j * 2 + 1];
    return a * 0.5f;
}

static int in_tri(float ax, float ay, float bx, float by, float cx, float cy, float px, float py) {
    float c1 = (cx - bx) * (py - by) - (cy - by) * (px - bx);
    float c2 = (bx - ax) * (py - ay) - (by - ay) * (px - ax);
    float c3 = (ax - cx) * (py - cy) - (ay - cy) * (px - cx);
    return c1 >= 0 && c2 >= 0 && c3 >= 0;
}

static int snip(const float *p, int u, int v, int w, int n) {
    float ax = p[VV[u] * 2], ay = p[VV[u] * 2 + 1], bx = p[VV[v] * 2], by = p[VV[v] * 2 + 1];
    float cx = p[VV[w] * 2], cy = p[VV[w] * 2 + 1];
    if ((bx - ax) * (cy - ay) - (by - ay) * (cx - ax) < 1e-7f) return 0;
    for (int k = 0; k < n; k++) {
        if (k == u || k == v || k == w) continue;
        if (in_tri(ax, ay, bx, by, cx, cy, p[VV[k] * 2], p[VV[k] * 2 + 1])) return 0;
    }
    return 1;
}

static int triangulate(const float *p, int n) {
    if (n < 3) return 0;
    if (poly_area(p, n) > 0)
        for (int i = 0; i < n; i++) VV[i] = i;
    else
        for (int i = 0; i < n; i++) VV[i] = n - 1 - i;
    int nv = n, count = 2 * nv, m = 0;
    for (int v = nv - 1; nv > 2;) {
        if (count-- <= 0) break; /* 形が崩れている: 描ける分だけ */
        int u = v;
        if (nv <= u) u = 0;
        v = u + 1;
        if (nv <= v) v = 0;
        int w = v + 1;
        if (nv <= w) w = 0;
        if (snip(p, u, v, w, nv)) {
            TRI[m++] = VV[u];
            TRI[m++] = VV[v];
            TRI[m++] = VV[w];
            for (int s = v, t = v + 1; t < nv; s++, t++) VV[s] = VV[t];
            nv--;
            count = 2 * nv;
        }
    }
    return m;
}

/* 今の輪郭を、点 (ax, ay) → (bx, by) の向きのグラデーションで塗る */
static SDL_Vertex VB[PMAX];
static void fill_lin(Color c0, Color c1, float ax, float ay, float bx, float by) {
    int n = PBN;
    if (n > 2 && fabsf(PB[0] - PB[n * 2 - 2]) < 1e-3f && fabsf(PB[1] - PB[n * 2 - 1]) < 1e-3f) n--;
    if (n < 3) return;
    float dx = bx - ax, dy = by - ay, dd = dx * dx + dy * dy;
    for (int i = 0; i < n; i++) {
        float t = dd > 0 ? ((PB[i * 2] - ax) * dx + (PB[i * 2 + 1] - ay) * dy) / dd : 0;
        VB[i] = (SDL_Vertex){{PX(PB[i * 2]), PX(PB[i * 2 + 1])}, fcol(mixc(c0, c1, t)), {0, 0}};
    }
    int m = triangulate(PB, n);
    if (m) SDL_RenderGeometry(ui.r, NULL, VB, n, TRI, m);
}

static void fill(Color c) { fill_lin(c, c, 0, 0, 0, 1); }

/* 上下のグラデーション（輪郭の高さいっぱい） */
static void fill_v(Color top, Color bot) {
    float y0 = 1e9f, y1 = -1e9f;
    for (int i = 0; i < PBN; i++) {
        float y = PB[i * 2 + 1];
        if (y < y0) y0 = y;
        if (y > y1) y1 = y;
    }
    fill_lin(top, bot, 0, y0, 0, y1);
}

/* 帯: 上の線 yt[i] から下の線 yb[i] まで（x は等間隔）。上の色は 1 本ずつ */
enum { BMAX = 200 };
static void band(const float *yt, const float *yb, int n, float x0, float w, const Color *ct, Color ctop, Color cb) {
    SDL_Vertex v[BMAX * 2];
    int idx[(BMAX - 1) * 6];
    if (n > BMAX) n = BMAX;
    SDL_FColor fb = fcol(cb);
    for (int i = 0; i < n; i++) {
        float x = x0 + w * (float)i / (float)(n - 1);
        v[i * 2] = (SDL_Vertex){{PX(x), PX(yt[i])}, fcol(ct ? ct[i] : ctop), {0, 0}};
        v[i * 2 + 1] = (SDL_Vertex){{PX(x), PX(yb[i])}, fb, {0, 0}};
    }
    for (int i = 0; i < n - 1; i++) {
        int a = i * 2, *p = &idx[i * 6];
        p[0] = a; p[1] = a + 1; p[2] = a + 2; p[3] = a + 1; p[4] = a + 3; p[5] = a + 2;
    }
    SDL_RenderGeometry(ui.r, NULL, v, n * 2, idx, (n - 1) * 6);
}

/* 4 点の面 */
static void quad4(float x0, float y0, float x1, float y1, float x2, float y2, float x3, float y3, Color c) {
    p_move(x0, y0); p_line(x1, y1); p_line(x2, y2); p_line(x3, y3);
    fill(c);
}

/* 楕円（ui_circle は丸だけなので） */
static void ellipse(float cx, float cy, float rx, float ry, Color c) {
    p_move(cx + rx, cy);
    int n = seg_count((rx + ry) * 3.2f);
    for (int k = 1; k < n; k++) {
        float a = 6.2831853f * (float)k / n;
        p_line(cx + cosf(a) * rx, cy + sinf(a) * ry);
    }
    fill(c);
}

/* ------------------------------------------------------------------ */
/* 場面                                                                 */
/* ------------------------------------------------------------------ */

enum { SEASON_SPRING, SEASON_SUMMER, SEASON_AUTUMN, SEASON_WINTER };
enum { PHASE_MORNING, PHASE_DAY, PHASE_DUSK, PHASE_NIGHT };
enum { TER_MOUNT, TER_SEA, TER_LAKE, TER_CITY };
enum { LM_NONE, LM_PAGODA, LM_TORII, LM_CASTLE, LM_LIGHTHOUSE, LM_RYOKAN, LM_TEMPLE, LM_FALLS, LM_WHEEL,
       LM_TOWER, LM_MACHIYA };

typedef struct {
    Color sky0, sky1, haze, glow;          /* 空の上・地平・もや・日の光 */
    Color far, mid, near, ink;             /* 奥から手前へ */
    Color water0, water1;
    Color leaf_l, leaf_m, leaf_s, trunk;   /* 木（明・中・陰） */
    Color snow, snow_s;
    Color accent, accent_s;                /* 朱（鳥居・塔） */
    Color wall, wall_s;                    /* しっくい */
    Color roof, roof_l;                    /* 瓦 */
    Color wood, wood_s;
    Color window;                          /* 灯り・障子 */
    Color grass, grass_s;                  /* 草地 */
    Color sun;
} Pal;

typedef struct {
    float hz;            /* 水平線（0..1、水がなければ -1） */
    float glint_x;       /* きらめきの列（0..1） */
    int steam_n;
    float steam[3][3];   /* x, y（0..1）, 幅 */
    int birds, stars, night;
    int beam;
    float beam_x, beam_y;
    unsigned seed;
} Anchors;

typedef struct {
    float w, h;
    unsigned seed;
    int detail;          /* 0 = 小さな四角、1 = 中、2 = 大きなカード */
    int season, phase, month;
    int terrain, lm, lm2, fuji, island, onsen, snowy, town;
    float sunx, suny;
    float dir;           /* 光の来る向き: +1 = 右から、-1 = 左から */
    Pal p;
    Anchors *an;
} Scene;

static int season_of(int month) {
    if (month == 12 || month <= 2) return SEASON_WINTER;
    if (month <= 4) return SEASON_SPRING;
    if (month <= 9) return SEASON_SUMMER;
    return SEASON_AUTUMN;
}

static int phase_of(int hour, int month) {
    int winter = (month == 12 || month <= 2);
    int night_from = winter ? 18 : 19, dusk_from = winter ? 16 : 17;
    if (hour >= night_from || hour < 5) return PHASE_NIGHT;
    if (hour >= dusk_from) return PHASE_DUSK;
    if (hour < 8) return PHASE_MORNING;
    return PHASE_DAY;
}

static int has(const char *s, const char *sub) { return s && SDL_strstr(s, sub) != NULL; }

/* スポットの種類から、地形と名所を決める */
static void analyze(Scene *sc, int region) {
    const Region *rg = &REGIONS[region];
    int sea = 0, lake = 0, city = 0, mount = 0, onsen = 0, ski = 0;
    sc->lm = sc->lm2 = LM_NONE;
    sc->island = 0;
    for (int pass = 2; pass >= 0; pass--) {
        for (int i = rg->first; i < rg->first + rg->count; i++) {
            const Spot *sp = &SPOTS[i];
            if (sp->fame != pass) continue;
            const char *c = sp->category;
            int lm = LM_NONE;
            if (!SDL_strcmp(c, "島") || !SDL_strcmp(c, "海岸") || !SDL_strcmp(c, "海水浴場") || !SDL_strcmp(c, "水族館"))
                sea += 2;
            if (!SDL_strcmp(c, "島")) sc->island = 1;
            if (!SDL_strcmp(c, "岬") || !SDL_strcmp(c, "灯台")) { sea += 2; lm = LM_LIGHTHOUSE; }
            if (!SDL_strcmp(c, "湖") || !SDL_strcmp(c, "ダム")) lake += 2;
            if (!SDL_strcmp(c, "商業施設") || !SDL_strcmp(c, "市場") || !SDL_strcmp(c, "商店街")) city += 1;
            if (!SDL_strcmp(c, "山") || !SDL_strcmp(c, "渓谷") || !SDL_strcmp(c, "峠") || !SDL_strcmp(c, "登山") ||
                !SDL_strcmp(c, "国立公園") || !SDL_strcmp(c, "国定公園"))
                mount += 1;
            if (!SDL_strcmp(c, "スキー場")) { mount += 1; ski = 1; }
            if (!SDL_strcmp(c, "温泉")) { onsen = 1; lm = LM_RYOKAN; }
            if (!SDL_strcmp(c, "城")) lm = LM_CASTLE;
            if (!SDL_strcmp(c, "寺院")) lm = (pass == 2 || has(sp->name, "塔")) ? LM_PAGODA : LM_TEMPLE;
            if (has(sp->name, "五重塔") || has(sp->name, "三重塔")) lm = LM_PAGODA;
            if (!SDL_strcmp(c, "神社")) lm = LM_TORII;
            if (!SDL_strcmp(c, "滝")) lm = LM_FALLS;
            if (!SDL_strcmp(c, "遊園地")) lm = LM_WHEEL;
            if (!SDL_strcmp(c, "展望台") && has(sp->name, "タワー")) lm = LM_TOWER;
            if (has(sp->name, "キャンドル") || has(sp->name, "灯台")) lm = LM_LIGHTHOUSE;
            if (has(sp->name, "タワー") && SDL_strcmp(c, "山")) lm = LM_TOWER;
            if (!SDL_strcmp(c, "町並み") || !SDL_strcmp(c, "商店街")) lm = LM_MACHIYA;
            if (lm != LM_NONE) {
                if (sc->lm == LM_NONE) sc->lm = lm;
                else if (sc->lm2 == LM_NONE && lm != sc->lm && (lm == LM_TORII || lm == LM_PAGODA || lm == LM_MACHIYA))
                    sc->lm2 = lm;
            }
        }
    }
    uint32_t g = rg->genres;
    if (g & G_ONSEN) onsen = 1;
    if ((g & G_CITY) && city == 0) city = 1;
    if ((g & G_SEA) || sea >= 3) sc->terrain = TER_SEA;
    else if (lake >= 2 && lake > mount) sc->terrain = TER_LAKE;
    else if ((g & G_CITY) && city >= mount &&
             (sc->lm == LM_NONE || sc->lm == LM_TOWER || sc->lm == LM_WHEEL)) sc->terrain = TER_CITY;
    else sc->terrain = TER_MOUNT;
    if (sc->terrain == TER_SEA && has(rg->name, "島")) sc->island = 1;
    if (sc->terrain != TER_SEA) sc->island = 0;
    sc->onsen = onsen;
    sc->town = (g & G_CITY) != 0 && sc->terrain == TER_MOUNT;
    sc->snowy = ski;
    /* 富士山が見える辺り（山梨・静岡の自然と湖、箱根） */
    sc->fuji = sc->terrain != TER_CITY &&
               ((has(rg->pref, "山梨") && (lake || (g & G_NATURE))) ||
                (has(rg->pref, "静岡") && (lake || (g & G_VIEW))) || has(rg->name, "箱根") || has(rg->name, "富士"));
    /* 海辺の塔は灯台にそろえる。都市の旅館・滝は似合わないので外す */
    if (sc->terrain == TER_CITY && (sc->lm == LM_FALLS || sc->lm == LM_RYOKAN)) sc->lm = LM_TOWER;
    if ((sc->terrain == TER_SEA || sc->terrain == TER_LAKE) && sc->lm == LM_FALLS) sc->lm = sc->terrain == TER_SEA ? LM_LIGHTHOUSE : LM_NONE;
    if (sc->lm2 == sc->lm) sc->lm2 = LM_NONE;
}

/* app1 の 4 つの色合い: [空の上, 空の下, 奥の山, 手前] */
static const unsigned TONES[4][4] = {
    {0xCBD6CF, 0x9DB4AC, 0x7E9B95, 0x5E7B76}, /* 青緑（箱根） */
    {0xF0CFA8, 0xE0A585, 0xB98468, 0x8C6650}, /* 夕焼け（熱海） */
    {0xDDE7F0, 0xAAC1D8, 0x86A3C2, 0x5F7C9B}, /* 空色（河口湖） */
    {0xDBE2D0, 0xAEC09B, 0x8CA57E, 0x667F5C}, /* 若葉（鎌倉） */
};

static void palette(Scene *sc, int region) {
    const Region *rg = &REGIONS[region];
    uint32_t g = rg->genres;
    int k = sc->terrain == TER_SEA ? 2 : sc->terrain == TER_LAKE ? 2 : (g & G_ONSEN) ? 0 :
            sc->terrain == TER_CITY ? 1 : (g & G_NATURE) ? 3 : (int)(u01(sc->seed) * 4) % 4;
    Color t0 = hx(TONES[k][0]), t1 = hx(TONES[k][1]), t2 = hx(TONES[k][2]), t3 = hx(TONES[k][3]);
    Color cream = hx(0xFFF8EE), ink0 = hx(0x241F18);
    Pal *p = &sc->p;
    p->sky0 = mixc(t1, t2, 0.22f);
    p->sky1 = mixc(t0, cream, 0.55f);
    p->haze = p->sky1;
    p->glow = hx(0xFFF7E6);
    p->far = mixc(t1, p->sky1, 0.30f);
    p->mid = mixc(t2, t1, 0.25f);
    p->near = t3;
    p->ink = mixc(t3, ink0, 0.5f);
    p->water0 = mixc(p->sky1, t1, 0.45f);
    p->water1 = mixc(t2, t3, 0.6f);
    p->snow = hx(0xF8F7F2);
    p->snow_s = mixc(p->snow, mixc(p->sky0, hx(0x8FA3C0), 0.5f), 0.5f);
    p->accent = hx(0xC9472F);
    p->accent_s = hx(0x9A3324);
    p->wall = hx(0xF4F0E6);
    p->wall_s = hx(0xD6D0C3);
    p->roof = hx(0x3F4753);
    p->roof_l = hx(0x5E6876);
    p->wood = hx(0x7C5B43);
    p->wood_s = hx(0x5A4232);
    p->window = hx(0xF2E3C2);
    p->trunk = hx(0x5B4636);
    p->sun = hx(0xFFF3DA);
    switch (sc->season) {
    case SEASON_SPRING:
        p->leaf_l = hx(0xF7D3DC); p->leaf_m = hx(0xEDB4C3); p->leaf_s = hx(0xC98A9C);
        break;
    case SEASON_SUMMER:
        p->leaf_l = hx(0x9DBE83); p->leaf_m = hx(0x76A063); p->leaf_s = hx(0x527A4A);
        break;
    case SEASON_AUTUMN:
        p->leaf_l = hx(0xF0B356); p->leaf_m = hx(0xDE7A3E); p->leaf_s = hx(0xA9442F);
        break;
    default:
        p->leaf_l = hx(0x8FA493); p->leaf_m = hx(0x6C8474); p->leaf_s = hx(0x4C6255);
        break;
    }
    static const unsigned GR[4][2] = {{0x9CB884, 0x6F8F5E}, {0x86AB6E, 0x5C8350}, {0xB9A86A, 0x8A7A4E}, {0xDDE2DA, 0xA8B4AA}};
    p->grass = mixc(hx(GR[sc->season][0]), t3, 0.15f);
    p->grass_s = mixc(hx(GR[sc->season][1]), t3, 0.2f);
    /* 木の色を景色の色合いに少しなじませる */
    p->leaf_l = mixc(p->leaf_l, t2, 0.12f);
    p->leaf_m = mixc(p->leaf_m, t3, 0.15f);
    p->leaf_s = mixc(p->leaf_s, t3, 0.2f);

    switch (sc->phase) {
    case PHASE_MORNING:
        p->sky0 = mixc(p->sky0, hx(0xE9C9C2), 0.35f);
        p->sky1 = mixc(p->sky1, hx(0xFFEBD3), 0.55f);
        p->haze = mixc(p->haze, hx(0xFBE7D6), 0.5f);
        p->glow = hx(0xFFE2C0);
        p->far = mixc(p->far, p->haze, 0.15f);
        p->sun = hx(0xFFE8C4);
        break;
    case PHASE_DUSK: {
        p->sky0 = mixc(hx(0x6F6595), p->sky0, 0.25f);
        p->sky1 = mixc(hx(0xF2AE7E), p->sky1, 0.2f);
        p->haze = mixc(hx(0xE9A37F), p->haze, 0.3f);
        p->glow = hx(0xFFD49A);
        Color dusk = hx(0x584A66);
        p->far = mixc(mixc(p->far, hx(0xA88496), 0.55f), p->haze, 0.15f);
        p->mid = mixc(p->mid, dusk, 0.45f);
        p->near = mixc(p->near, dusk, 0.55f);
        p->ink = mixc(p->ink, hx(0x2C2433), 0.5f);
        p->water0 = mixc(hx(0xE7A07E), p->water0, 0.3f);
        p->water1 = mixc(p->water1, dusk, 0.6f);
        p->leaf_l = mixc(p->leaf_l, dusk, 0.3f); p->leaf_m = mixc(p->leaf_m, dusk, 0.4f);
        p->leaf_s = mixc(p->leaf_s, dusk, 0.5f);
        p->grass = mixc(p->grass, dusk, 0.4f); p->grass_s = mixc(p->grass_s, dusk, 0.5f);
        p->wall = mixc(p->wall, hx(0xF3C9A6), 0.35f); p->wall_s = mixc(p->wall_s, dusk, 0.35f);
        p->window = hx(0xFFD58C);
        p->sun = hx(0xFBD9A0);
        break;
    }
    case PHASE_NIGHT: {
        Color nt = hx(0x1B2440);
        p->sky0 = mixc(hx(0x141C33), t2, 0.08f);
        p->sky1 = mixc(hx(0x34436A), t1, 0.1f);
        p->haze = hx(0x3A4A70);
        p->glow = hx(0xCFD9F2);
        p->far = hx(0x2E3B5E);
        p->mid = hx(0x243052);
        p->near = hx(0x1A2340);
        p->ink = hx(0x111727);
        p->water0 = hx(0x2E3E63);
        p->water1 = hx(0x121A2E);
        p->leaf_l = mixc(p->leaf_l, nt, 0.65f); p->leaf_m = mixc(p->leaf_m, nt, 0.72f);
        p->leaf_s = mixc(p->leaf_s, nt, 0.8f);
        p->grass = mixc(p->grass, nt, 0.7f); p->grass_s = mixc(p->grass_s, nt, 0.78f);
        p->snow = mixc(p->snow, hx(0x8696BC), 0.45f); p->snow_s = mixc(p->snow_s, nt, 0.55f);
        p->accent = mixc(p->accent, nt, 0.45f); p->accent_s = mixc(p->accent_s, nt, 0.55f);
        p->wall = mixc(p->wall, nt, 0.5f); p->wall_s = mixc(p->wall_s, nt, 0.62f);
        p->roof = mixc(p->roof, nt, 0.5f); p->roof_l = mixc(p->roof_l, nt, 0.45f);
        p->wood = mixc(p->wood, nt, 0.55f); p->wood_s = mixc(p->wood_s, nt, 0.65f);
        p->trunk = mixc(p->trunk, nt, 0.6f);
        p->window = hx(0xFFCF7A);
        p->sun = hx(0xF3EEDC);
        break;
    }
    default: break;
    }
}

/* ------------------------------------------------------------------ */
/* 空                                                                   */
/* ------------------------------------------------------------------ */

static void cloud(Scene *sc, float cx, float cy, float s, unsigned seed) {
    const Pal *p = &sc->p;
    float t = clampf(cy / (sc->h * 0.6f), 0, 1);
    Color base = mixc(p->sky0, p->sky1, t);
    Color hi = sc->phase == PHASE_NIGHT ? mixc(base, hx(0x6A7AA3), 0.6f) : mixc(base, hx(0xFFFFFF), 0.78f);
    Color lo = sc->phase == PHASE_DUSK ? mixc(base, hx(0xE7A98F), 0.6f)
             : sc->phase == PHASE_NIGHT ? mixc(base, hx(0x4A5A82), 0.5f)
                                        : mixc(base, mixc(hx(0xFFFFFF), p->sky0, 0.35f), 0.6f);
    if (sc->season == SEASON_SUMMER && sc->phase == PHASE_DAY) s *= 1.25f;
    /* もくもく: 平らな底に丸を重ね、影を先に、光の側を後に */
    int n = 5 + (int)(u01(seed) * 3);
    float wspan = s * 2.6f;
    for (int pass = 0; pass < 2; pass++) {
        for (int i = 0; i < n; i++) {
            float u = (float)i / (n - 1);
            float bx = cx - wspan / 2 + wspan * u;
            float r = s * (0.38f + 0.42f * sinf(u * 3.14159f)) * (0.85f + 0.3f * u01(seed + 3u + (unsigned)i));
            float by = cy - r * 0.55f;
            if (pass == 0) ui_circle(bx, by + r * 0.12f, r, lo);
            else ui_circle(bx - sc->dir * r * 0.12f * -1, by - r * 0.08f, r * 0.86f, hi);
        }
    }
    /* 平らな底 */
    ui_rrect(cx - wspan / 2 - s * 0.2f, cy - s * 0.32f, wspan + s * 0.4f, s * 0.38f, s * 0.19f, lo);
    ui_rrect(cx - wspan / 2 - s * 0.05f, cy - s * 0.42f, wspan + s * 0.1f, s * 0.3f, s * 0.15f, hi);
}

/* 細長い雲（夕方・冬） */
static void streak(Scene *sc, float cx, float cy, float len, float th) {
    const Pal *p = &sc->p;
    float t = clampf(cy / (sc->h * 0.6f), 0, 1);
    Color base = mixc(p->sky0, p->sky1, t);
    Color c = sc->phase == PHASE_DUSK ? mixc(base, hx(0xF7C3A0), 0.7f)
            : sc->phase == PHASE_NIGHT ? mixc(base, hx(0x56658E), 0.5f)
                                       : mixc(base, hx(0xFFFFFF), 0.6f);
    /* 両はしの細い、たなびく雲（上はふくらみ、下はほぼ平ら） */
    p_move(cx - len / 2, cy);
    p_cubic(cx - len * 0.3f, cy - th * 1.1f, cx + len * 0.15f, cy - th * 1.3f, cx + len / 2, cy - th * 0.1f);
    p_cubic(cx + len * 0.2f, cy + th * 0.45f, cx - len * 0.2f, cy + th * 0.4f, cx - len / 2, cy);
    fill_v(mixc(c, hx(0xFFFFFF), 0.25f), c);
    p_move(cx - len * 0.28f, cy - th * 0.35f);
    p_cubic(cx - len * 0.1f, cy - th * 1.05f, cx + len * 0.12f, cy - th * 1.0f, cx + len * 0.26f, cy - th * 0.45f);
    p_cubic(cx + len * 0.05f, cy - th * 0.2f, cx - len * 0.12f, cy - th * 0.2f, cx - len * 0.28f, cy - th * 0.35f);
    fill(mixc(c, hx(0xFFFFFF), sc->phase == PHASE_NIGHT ? 0.08f : 0.4f));
}

static void sky(Scene *sc) {
    const Pal *p = &sc->p;
    float w = sc->w, h = sc->h;
    ui_vgradient(0, 0, w, h * 0.72f, p->sky0, p->sky1);
    ui_rect(0, h * 0.72f, w, h * 0.28f + 1, p->sky1);
    /* 日の光（app1 の radial-gradient の位置） */
    float big = sc->w > sc->h ? sc->w : sc->h;
    if (sc->phase == PHASE_NIGHT) {
        ui_glow(sc->sunx, sc->suny, big * 0.42f, alphac(p->glow, 0.16f));
        /* 月: 丸から少しずらした空の色の丸を重ねて三日月にする */
        float r = big * 0.045f;
        ui_glow(sc->sunx, sc->suny, r * 4, alphac(p->sun, 0.22f));
        /* 三日月: 外の円のうち、ずらした円の外にある部分だけを一つの輪郭にする */
        {
            enum { M = 96 };
            float ox = sc->sunx + r * 0.45f, oy = sc->suny - r * 0.25f, ir = r * 0.86f;
            int start = 0;
            for (int i = 0; i < M; i++) {
                float a = 6.2831853f * (float)i / M;
                float x = sc->sunx + cosf(a) * r, y = sc->suny + sinf(a) * r;
                if ((x - ox) * (x - ox) + (y - oy) * (y - oy) < ir * ir) { start = i; break; }
            }
            PBN = 0;
            int began = 0;
            for (int k = 1; k <= M; k++) {
                int i = (start + k) % M;
                float a = 6.2831853f * (float)i / M;
                float x = sc->sunx + cosf(a) * r, y = sc->suny + sinf(a) * r;
                if ((x - ox) * (x - ox) + (y - oy) * (y - oy) >= ir * ir) { p_line(x, y); began = 1; }
                else if (began) break;
            }
            /* 内側の弧を逆回りで戻る */
            float a_end = atan2f(PB[PBN * 2 - 1] - oy, PB[PBN * 2 - 2] - ox);
            float a_beg = atan2f(PB[1] - oy, PB[0] - ox);
            float da = a_beg - a_end;
            while (da > 0) da -= 6.2831853f;
            for (int k = 1; k < 40; k++) {
                float a = a_end + da * (float)k / 40;
                p_line(ox + cosf(a) * ir, oy + sinf(a) * ir);
            }
            fill(p->sun);
        }
    } else {
        float k = sc->phase == PHASE_DAY ? 0.55f : 0.75f;
        ui_glow(sc->sunx, sc->suny, big * 0.75f, alphac(p->glow, 0.38f * k + 0.1f));
        ui_glow(sc->sunx, sc->suny, big * 0.32f, alphac(p->glow, 0.5f * k + 0.1f));
        if (sc->phase != PHASE_DAY) {
            float r = big * 0.05f;
            ui_circle(sc->sunx, sc->suny, r * 1.5f, alphac(p->sun, 0.35f));
            ui_circle(sc->sunx, sc->suny, r, p->sun);
        }
    }
    /* 雲 */
    int n = sc->detail == 0 ? 1 : sc->detail == 1 ? 2 : 3;
    for (int i = 0; i < n; i++) {
        unsigned s2 = sc->seed + 101u * (unsigned)(i + 1);
        float cx = w * (0.12f + 0.76f * ((float)i + u01(s2)) / (float)n);
        float cy = h * (0.12f + 0.16f * u01(s2 + 1));
        float s = h * (0.07f + 0.04f * u01(s2 + 2)) * (sc->detail == 0 ? 1.4f : 1.0f);
        if (sc->phase == PHASE_DUSK || sc->season == SEASON_WINTER || (i % 2 && sc->phase != PHASE_DAY))
            streak(sc, cx, cy, s * 4.2f, s * 0.42f);
        else
            cloud(sc, cx, cy + s * 0.5f, s, s2);
    }
}

/* ------------------------------------------------------------------ */
/* 山                                                                   */
/* ------------------------------------------------------------------ */

static int ridge_n(Scene *sc) { return sc->detail == 0 ? 48 : sc->detail == 1 ? 110 : 180; }

/* 稜線の高さを作る。sharp が大きいほど尖る（ridged noise） */
static void make_ridge(Scene *sc, float *ys, int n, float base, float amp, float freq, unsigned seed, float sharp) {
    for (int i = 0; i < n; i++) {
        float u = (float)i / (n - 1);
        float a = fbm(u * freq, seed) * 0.5f + 0.5f;
        float r = 1 - fabsf(vnoise(u * freq * 0.8f + 3.7f, seed + 5));
        r = r * r;
        float v = a * (1 - sharp) + r * sharp;
        ys[i] = base - amp * v;
    }
    (void)sc;
}

/* 富士山の形をかぶせる（c は中心 0..1、hw は半分の幅 0..1） */
static void add_fuji(float *ys, int n, float base, float amp, float c, float hw, unsigned seed) {
    for (int i = 0; i < n; i++) {
        float u = (float)i / (n - 1);
        float d = fabsf(u - c);
        float f = d < 0.028f ? 1.0f : powf(clampf(1 - (d - 0.028f) / hw, 0, 1), 1.7f);
        f *= 1 + 0.012f * vnoise(u * 60, seed);
        float y = base - amp * f;
        if (y < ys[i]) ys[i] = y;
    }
}

/* 稜線の帯を塗る。傾きで日の当たる面と陰の面を分ける */
static void paint_range(Scene *sc, const float *ys, int n, Color col, Color foot, float strength) {
    const Pal *p = &sc->p;
    Color ct[BMAX], lit = mixc(col, mixc(p->glow, p->sky1, 0.4f), 0.55f), shd = mixc(col, p->ink, 0.42f);
    float yb[BMAX];
    float dx = sc->w / (float)(n - 1);
    for (int i = 0; i < n; i++) {
        int a = i > 0 ? i - 1 : 0, b = i < n - 1 ? i + 1 : n - 1;
        float slope = (ys[b] - ys[a]) / (dx * (float)(b - a));
        float l = clampf(slope * sc->dir * 1.4f, -1, 1) * strength;
        ct[i] = l > 0 ? mixc(col, lit, l) : mixc(col, shd, -l * 0.8f);
        yb[i] = sc->h + 2;
    }
    band(ys, yb, n, 0, sc->w, ct, col, foot);
}

/* 雪: 稜線から snowline までを白く（谷に沿って筋を下ろす） */
static void paint_snow(Scene *sc, const float *ys, int n, float snowline, float amp, unsigned seed) {
    const Pal *p = &sc->p;
    float yb[BMAX];
    Color ct[BMAX];
    float dx = sc->w / (float)(n - 1);
    for (int i = 0; i < n; i++) {
        float u = (float)i / (n - 1);
        float streaks = vnoise(u * 38, seed + 3);
        streaks = streaks > 0 ? streaks * streaks : 0;
        float line = snowline + amp * (0.05f * vnoise(u * 11, seed) + 0.16f * streaks);
        yb[i] = ys[i] < line ? line : ys[i];
        int a = i > 0 ? i - 1 : 0, b = i < n - 1 ? i + 1 : n - 1;
        float slope = (ys[b] - ys[a]) / (dx * (float)(b - a));
        float l = clampf(slope * sc->dir * 1.6f, -1, 1);
        ct[i] = l > -0.05f ? p->snow : mixc(p->snow, p->snow_s, -l * 1.2f + 0.2f);
    }
    /* 下のふちは、とけかけの色 */
    Color edge = mixc(p->snow_s, p->snow, 0.3f);
    band(ys, yb, n, 0, sc->w, ct, p->snow, edge);
}

/* もや（層と層の間） */
static void mist(Scene *sc, float y, float hgt, float a) {
    ui_vgradient(0, y - hgt, sc->w, hgt, alphac(sc->p.haze, 0), alphac(sc->p.haze, a));
    ui_vgradient(0, y, sc->w, hgt * 0.5f, alphac(sc->p.haze, a), alphac(sc->p.haze, 0));
}

/* ------------------------------------------------------------------ */
/* 木                                                                   */
/* ------------------------------------------------------------------ */

static void conifer(Scene *sc, float x, float by, float hgt, float shade) {
    const Pal *p = &sc->p;
    Color shd = mixc(sc->season == SEASON_AUTUMN ? hx(0x47624F) : p->leaf_s, p->ink, 0.2f + shade);
    Color lit = mixc(sc->season == SEASON_AUTUMN ? hx(0x6B8A6E) : p->leaf_m, p->ink, shade);
    if (sc->season == SEASON_SPRING || sc->season == SEASON_AUTUMN) {
        shd = mixc(hx(0x3F5A49), p->near, 0.3f + shade);
        lit = mixc(hx(0x5F806A), p->near, 0.2f + shade);
        if (sc->phase == PHASE_NIGHT) { shd = mixc(shd, p->ink, 0.7f); lit = mixc(lit, p->ink, 0.65f); }
    }
    ui_line(x, by, x, by - hgt * 0.25f, hgt * 0.07f, mixc(p->trunk, p->ink, shade));
    for (int k = 2; k >= 0; k--) {
        float top = by - hgt + (float)k * hgt * 0.26f, th = hgt * 0.46f, bot = top + th;
        float hw = hgt * (0.15f + 0.07f * (float)k);
        p_move(x, top);
        p_quad(x + hw * 0.3f, top + th * 0.62f, x + hw, bot);
        p_quad(x, bot - th * 0.14f, x - hw, bot);
        p_quad(x - hw * 0.3f, top + th * 0.62f, x, top);
        fill(shd);
        float d = sc->dir;
        p_move(x, top);
        p_quad(x + d * hw * 0.3f, top + th * 0.62f, x + d * hw, bot);
        p_quad(x + d * hw * 0.45f, bot - th * 0.1f, x + d * hw * 0.05f, bot - th * 0.12f);
        fill(lit);
        if (sc->season == SEASON_WINTER) {
            p_move(x, top + th * 0.02f);
            p_quad(x + hw * 0.4f, top + th * 0.5f, x + hw * 0.62f, top + th * 0.62f);
            p_quad(x + hw * 0.1f, top + th * 0.42f, x, top + th * 0.48f);
            p_quad(x - hw * 0.1f, top + th * 0.42f, x - hw * 0.62f, top + th * 0.62f);
            p_quad(x - hw * 0.4f, top + th * 0.5f, x, top + th * 0.02f);
            fill(mixc(p->snow, p->snow_s, d > 0 ? 0.1f : 0.4f));
        }
    }
}

/* 丸い木（季節で桜・青葉・紅葉・冬木立） */
static void round_tree(Scene *sc, float x, float by, float hgt, float shade, unsigned seed) {
    const Pal *p = &sc->p;
    Color tr = mixc(p->trunk, p->ink, shade);
    float R = hgt * 0.36f, cy = by - hgt * 0.62f;
    if (sc->season == SEASON_WINTER) {
        /* 冬は葉の落ちた枝 */
        ui_line(x, by, x, cy - R * 0.4f, hgt * 0.06f, tr);
        for (int i = 0; i < 6; i++) {
            float a = -1.57f + (u01(seed + (unsigned)i) - 0.5f) * 2.2f;
            float y0 = by - hgt * (0.3f + 0.08f * (float)i);
            float l = R * (0.6f + 0.5f * u01(seed + 10u + (unsigned)i));
            ui_line(x, y0, x + cosf(a) * l, y0 + sinf(a) * l, hgt * 0.025f, tr);
        }
        /* 細い枝先のかすみ */
        Color tw = alphac(mixc(tr, p->sky1, 0.45f), 0.35f);
        ui_circle(x - R * 0.3f, cy - R * 0.1f, R * 0.5f, tw);
        ui_circle(x + R * 0.32f, cy - R * 0.2f, R * 0.45f, tw);
        ui_circle(x, cy - R * 0.45f, R * 0.4f, tw);
        return;
    }
    ui_line(x, by, x, cy, hgt * 0.07f, tr);
    ui_line(x, cy + R * 0.3f, x + R * 0.5f, cy - R * 0.1f, hgt * 0.035f, tr);
    ui_line(x, cy + R * 0.4f, x - R * 0.45f, cy, hgt * 0.035f, tr);
    Color cs = mixc(p->leaf_s, p->ink, shade), cm = mixc(p->leaf_m, p->ink, shade), cl = mixc(p->leaf_l, p->ink, shade);
    if (sc->season == SEASON_AUTUMN && u01(seed + 77) > 0.6f) {
        cs = mixc(hx(0xB9873A), p->ink, shade); cm = mixc(hx(0xE0AE4A), p->ink, shade);
        cl = mixc(hx(0xF4D27A), p->ink, shade);
    }
    for (int i = 0; i < 6; i++) {
        float a = (float)i / 6 * 6.283f + u01(seed + (unsigned)i);
        ui_circle(x + cosf(a) * R * 0.55f, cy + sinf(a) * R * 0.42f + R * 0.1f, R * (0.48f + 0.12f * u01(seed + 20u + (unsigned)i)), cs);
    }
    float d = sc->dir;
    for (int i = 0; i < 4; i++) {
        float a = (float)i / 4 * 6.283f + 0.5f;
        ui_circle(x + d * R * 0.16f + cosf(a) * R * 0.38f, cy - R * 0.14f + sinf(a) * R * 0.28f, R * 0.42f, cm);
    }
    ui_circle(x + d * R * 0.34f, cy - R * 0.32f, R * 0.32f, cl);
    ui_circle(x + d * R * 0.05f, cy - R * 0.48f, R * 0.24f, cl);
    if (sc->season == SEASON_SPRING && sc->detail >= 1) {
        /* 花びらの点 */
        for (int i = 0; i < 8; i++) {
            float a = u01(seed + 40u + (unsigned)i) * 6.283f, rr = R * 0.9f * u01(seed + 50u + (unsigned)i);
            ui_circle(x + cosf(a) * rr, cy + sinf(a) * rr * 0.8f, R * 0.06f, mixc(hx(0xFFFFFF), cl, 0.3f));
        }
    }
}


/* 松（海辺・庭）: 曲がった幹と、平たい葉の段 */
static void pine(Scene *sc, float x, float by, float H, float lean, unsigned seed) {
    const Pal *p = &sc->p;
    Color tr = mixc(hx(0x6B4E3A), p->ink, sc->phase == PHASE_NIGHT ? 0.6f : 0.1f);
    Color dk = hx(0x2F4A3A), md = hx(0x48684F), lt = hx(0x6E8F6A);
    if (sc->phase == PHASE_DUSK) { dk = mixc(dk, hx(0x2C2433), 0.4f); md = mixc(md, hx(0x584A66), 0.4f); lt = mixc(lt, hx(0xC98F7A), 0.3f); }
    if (sc->phase == PHASE_NIGHT) { dk = mixc(dk, p->ink, 0.6f); md = mixc(md, p->ink, 0.6f); lt = mixc(lt, p->ink, 0.55f); }
    /* 幹: 二次曲線にそって太さを細らせた帯 */
    float c1x = x + lean * H * 0.35f, c1y = by - H * 0.45f, ex = x + lean * H * 0.5f, ey = by - H * 0.88f;
    enum { N = 14 };
    float lx[N], ly[N], rx[N], ry[N];
    for (int i = 0; i < N; i++) {
        float t = (float)i / (N - 1), m = 1 - t;
        float px = m * m * x + 2 * m * t * c1x + t * t * ex, py = m * m * by + 2 * m * t * c1y + t * t * ey;
        float dx = 2 * m * (c1x - x) + 2 * t * (ex - c1x), dy = 2 * m * (c1y - by) + 2 * t * (ey - c1y);
        float l = sqrtf(dx * dx + dy * dy);
        float wdt = H * (0.05f - 0.035f * t);
        float nx = -dy / l * wdt, ny = dx / l * wdt;
        lx[i] = px + nx; ly[i] = py + ny; rx[i] = px - nx; ry[i] = py - ny;
    }
    p_move(lx[0], ly[0]);
    for (int i = 1; i < N; i++) p_line(lx[i], ly[i]);
    for (int i = N - 1; i >= 0; i--) p_line(rx[i], ry[i]);
    fill_lin(tr, mixc(tr, p->ink, 0.35f), x - H * 0.05f, 0, x + H * 0.05f, 0);
    /* 枝と葉の段 */
    static const float ts[4] = {0.42f, 0.6f, 0.78f, 1.0f};
    for (int k = 0; k < 4; k++) {
        float t = ts[k], m = 1 - t;
        float px = m * m * x + 2 * m * t * c1x + t * t * ex, py = m * m * by + 2 * m * t * c1y + t * t * ey;
        float side = (k % 2) ? 1.0f : -1.0f;
        if (k == 3) side = lean;
        float reach = H * (0.3f - 0.05f * (float)k) * (0.8f + 0.4f * u01(seed + (unsigned)k));
        float bx = px + side * reach, byy = py - H * 0.03f;
        if (k < 3) ui_line(px, py, bx, byy + H * 0.02f, H * 0.018f, tr);
        float rx2 = H * (0.2f - 0.025f * (float)k), ry2 = H * 0.065f;
        ellipse(bx, byy + ry2 * 0.25f, rx2 * 1.05f, ry2 * 1.1f, dk);
        ellipse(bx + sc->dir * rx2 * 0.08f, byy - ry2 * 0.12f, rx2 * 0.92f, ry2 * 0.8f, md);
        ellipse(bx + sc->dir * rx2 * 0.22f, byy - ry2 * 0.35f, rx2 * 0.55f, ry2 * 0.45f, lt);
        if (sc->season == SEASON_WINTER)
            ellipse(bx, byy - ry2 * 0.55f, rx2 * 0.7f, ry2 * 0.3f, mixc(p->snow, p->snow_s, 0.2f));
    }
}

/* 手前の丘と木立 */
static void hill_with_trees(Scene *sc, float base, float amp, unsigned seed, Color col, int trees, float avoid_x,
                            float avoid_w, float *out_ys) {
    int n = ridge_n(sc);
    float ys[BMAX];
    make_ridge(sc, ys, n, base, amp, 2.2f, seed, 0.15f);
    Color foot = mixc(col, sc->p.ink, 0.25f);
    paint_range(sc, ys, n, col, foot, 0.5f);
    if (out_ys) memcpy(out_ys, ys, sizeof(float) * (size_t)n);
    for (int i = 0; i < trees; i++) {
        float u = (i + 0.5f + (u01(seed + 300u + (unsigned)i) - 0.5f) * 0.8f) / (float)trees;
        float x = u * sc->w;
        if (avoid_w > 0 && fabsf(x - avoid_x) < avoid_w) continue;
        int k = (int)(u * (n - 1));
        float by = ys[k] + amp * 0.18f;
        float th = sc->h * (0.12f + 0.08f * u01(seed + 400u + (unsigned)i)) * (sc->detail == 0 ? 1.4f : 1.0f);
        if ((sc->season == SEASON_SPRING || sc->season == SEASON_AUTUMN) && u01(seed + 500u + (unsigned)i) > 0.35f)
            round_tree(sc, x, by, th * 1.05f, 0.05f, seed + 600u + (unsigned)i);
        else if (sc->season == SEASON_SUMMER && u01(seed + 500u + (unsigned)i) > 0.55f)
            round_tree(sc, x, by, th, 0.05f, seed + 600u + (unsigned)i);
        else
            conifer(sc, x, by, th, 0.05f);
    }
}

static float ridge_at(const float *ys, int n, float w, float x) {
    float f = clampf(x / w, 0, 1) * (float)(n - 1);
    int i = (int)f;
    if (i >= n - 1) return ys[n - 1];
    float t = f - (float)i;
    return ys[i] * (1 - t) + ys[i + 1] * t;
}

/* ------------------------------------------------------------------ */
/* 名所                                                                 */
/* ------------------------------------------------------------------ */

/* 日本の反った屋根（正面から）。半分ずつ、日の当たる側を明るく */
static void jroof(Scene *sc, float cx, float ytop, float wt, float we, float rh, Color dark, Color light) {
    float lift = rh * 0.38f;
    for (int side = -1; side <= 1; side += 2) {
        float s = (float)side;
        p_move(cx, ytop);
        p_line(cx + s * wt / 2, ytop);
        p_quad(cx + s * we * 0.30f, ytop + rh * 0.95f, cx + s * we / 2, ytop + rh - lift);
        p_line(cx + s * (we / 2 - rh * 0.14f), ytop + rh - lift + rh * 0.30f);
        p_quad(cx + s * we * 0.30f, ytop + rh * 1.22f, cx + s * wt * 0.25f, ytop + rh * 1.16f);
        p_line(cx, ytop + rh * 1.16f);
        Color c = (s == sc->dir) ? light : dark;
        fill_lin(mixc(c, dark, 0.2f), c, cx, ytop, cx + s * we / 2, ytop + rh);
    }
    /* 軒先のふち（細い明るい線） */
    Color edge = mixc(light, sc->p.sky1, 0.35f);
    ui_line(cx - wt / 2, ytop, cx + wt / 2, ytop, rh * 0.07f, edge);
}

/* 左右で明暗を分けた四角 */
static void split_rect(Scene *sc, float x, float y, float w, float h, Color lit, Color shd) {
    if (sc->dir > 0) { ui_rect(x, y, w / 2, h, shd); ui_rect(x + w / 2, y, w / 2, h, lit); }
    else { ui_rect(x, y, w / 2, h, lit); ui_rect(x + w / 2, y, w / 2, h, shd); }
}

static void pagoda(Scene *sc, float cx, float by, float H) {
    const Pal *p = &sc->p;
    float spire = H * 0.2f, th = H * 0.8f / 5.0f;
    Color body = mixc(p->accent, p->wood, 0.35f), body_s = mixc(p->accent_s, p->wood_s, 0.4f);
    /* 石の基壇 */
    split_rect(sc, cx - H * 0.2f, by - th * 0.25f, H * 0.4f, th * 0.25f, mixc(p->wall_s, p->wall, 0.4f), mixc(p->wall_s, p->ink, 0.25f));
    float y = by - th * 0.25f;
    float top_ridge = y;
    for (int i = 0; i < 5; i++) {
        float bw = H * (0.18f - 0.02f * (float)i), bh = th * 0.5f;
        split_rect(sc, cx - bw / 2, y - bh, bw, bh, body, body_s);
        /* 柱の間の暗い窓 */
        ui_rect(cx - bw * 0.12f, y - bh * 0.78f, bw * 0.24f, bh * 0.62f, mixc(p->ink, body_s, 0.3f));
        float rh = th * 0.42f, ytop = y - bh - rh * 0.72f;
        jroof(sc, cx, ytop, bw * 0.5f, bw * 2.45f, rh, p->roof, p->roof_l);
        y = ytop;
        top_ridge = ytop;
    }
    /* 相輪: 九つの輪と宝珠 */
    Color metal = mixc(hx(0xB59A5A), p->ink, sc->phase == PHASE_NIGHT ? 0.55f : 0.15f);
    ui_line(cx, top_ridge, cx, top_ridge - spire, H * 0.018f, metal);
    for (int k = 0; k < 9; k++) {
        float yy = top_ridge - spire * (0.18f + 0.07f * (float)k);
        ui_line(cx - H * 0.022f, yy, cx + H * 0.022f, yy, H * 0.008f, metal);
    }
    ui_circle(cx, top_ridge - spire - H * 0.012f, H * 0.016f, metal);
}

static void torii(Scene *sc, float cx, float by, float H, int in_water) {
    const Pal *p = &sc->p;
    float W = H * 1.05f;
    Color red = p->accent, red_s = p->accent_s, black = mixc(p->ink, p->roof, 0.4f);
    Color lp = sc->dir < 0 ? red : red_s, rp = sc->dir < 0 ? red_s : red;
    /* 柱（少し内に傾く） */
    float pw = H * 0.075f;
    quad4(cx - W * 0.31f - pw / 2, by, cx - W * 0.31f + pw / 2, by, cx - W * 0.28f + pw / 2, by - H * 0.82f,
          cx - W * 0.28f - pw / 2, by - H * 0.82f, lp);
    quad4(cx + W * 0.31f - pw / 2, by, cx + W * 0.31f + pw / 2, by, cx + W * 0.28f + pw / 2, by - H * 0.82f,
          cx + W * 0.28f - pw / 2, by - H * 0.82f, rp);
    /* 根巻き */
    ui_rect(cx - W * 0.31f - pw * 0.65f, by - H * 0.07f, pw * 1.3f, H * 0.07f, black);
    ui_rect(cx + W * 0.31f - pw * 0.65f, by - H * 0.07f, pw * 1.3f, H * 0.07f, black);
    /* 貫 */
    ui_rect(cx - W * 0.42f, by - H * 0.64f, W * 0.84f, H * 0.055f, red);
    ui_rect(cx - W * 0.42f, by - H * 0.64f + H * 0.04f, W * 0.84f, H * 0.015f, red_s);
    /* 額束 */
    ui_rect(cx - H * 0.035f, by - H * 0.8f, H * 0.07f, H * 0.16f, red_s);
    /* 島木（朱）と笠木（黒、両端が反る） */
    p_move(cx - W * 0.48f, by - H * 0.84f);
    p_quad(cx, by - H * 0.78f, cx + W * 0.48f, by - H * 0.84f);
    p_line(cx + W * 0.47f, by - H * 0.78f);
    p_quad(cx, by - H * 0.72f, cx - W * 0.47f, by - H * 0.78f);
    fill(red);
    p_move(cx - W * 0.56f, by - H * 0.97f);
    p_quad(cx, by - H * 0.86f, cx + W * 0.56f, by - H * 0.97f);
    p_line(cx + W * 0.53f, by - H * 0.89f);
    p_quad(cx, by - H * 0.79f, cx - W * 0.53f, by - H * 0.89f);
    fill_lin(mixc(black, p->roof_l, 0.5f), black, cx, by - H, cx, by - H * 0.8f);
    if (in_water) {
        /* 水に映る朱 */
        Color rr = alphac(mixc(red, p->water0, 0.45f), 0.55f);
        for (int k = 0; k < 7; k++) {
            float yy = by + H * 0.04f + (float)k * H * 0.06f, ww = W * (0.08f - 0.006f * (float)k);
            ui_rect(cx - W * 0.31f - ww / 2, yy, ww, H * 0.035f, rr);
            ui_rect(cx + W * 0.31f - ww / 2, yy, ww, H * 0.035f, rr);
        }
        ui_line(cx - W * 0.42f, by + H * 0.06f, cx + W * 0.42f, by + H * 0.06f, H * 0.012f, alphac(hx(0xFFFFFF), 0.5f));
    }
}

static void castle(Scene *sc, float cx, float by, float H) {
    const Pal *p = &sc->p;
    float hb = H * 0.26f, bw = H * 1.0f, tw = H * 0.72f;
    Color stone = mixc(hx(0xA9A296), p->near, 0.25f), stone_s = mixc(stone, p->ink, 0.35f);
    if (sc->phase == PHASE_NIGHT) { stone = mixc(stone, p->ink, 0.6f); stone_s = mixc(stone_s, p->ink, 0.6f); }
    /* 石垣（そりのある斜面） */
    p_move(cx - bw / 2, by);
    p_quad(cx - tw / 2 - (bw - tw) * 0.08f, by - hb * 0.3f, cx - tw / 2, by - hb);
    p_line(cx + tw / 2, by - hb);
    p_quad(cx + tw / 2 + (bw - tw) * 0.08f, by - hb * 0.3f, cx + bw / 2, by);
    fill_lin(sc->dir < 0 ? stone : stone_s, sc->dir < 0 ? stone_s : stone, cx - bw / 2, 0, cx + bw / 2, 0);
    for (int k = 1; k < 5; k++) {
        float yy = by - hb * (float)k / 5, ww = tw + (bw - tw) * (1 - (float)k / 5) * 0.9f;
        ui_line(cx - ww / 2, yy, cx + ww / 2, yy, H * 0.004f, alphac(p->ink, 0.25f));
    }
    float y = by - hb;
    for (int i = 0; i < 3; i++) {
        float ww = tw * (0.86f - 0.2f * (float)i), wh = H * (0.15f - 0.02f * (float)i);
        split_rect(sc, cx - ww / 2, y - wh, ww, wh, p->wall, p->wall_s);
        /* 窓 */
        int nw = 4 - i;
        for (int k = 0; k < nw; k++) {
            float wx = cx - ww * 0.36f + ww * 0.72f * ((float)k + 0.5f) / (float)nw;
            Color win = sc->phase == PHASE_NIGHT ? p->window : mixc(p->ink, p->roof, 0.4f);
            ui_rect(wx - ww * 0.04f, y - wh * 0.62f, ww * 0.08f, wh * 0.3f, win);
        }
        float rh = H * 0.085f, ytop = y - wh - rh * 0.8f;
        jroof(sc, cx, ytop, ww * 0.6f, ww * 1.32f, rh, p->roof, p->roof_l);
        if (i == 0) {
            /* 千鳥破風: 白い三角の妻 */
            float g = ww * 0.2f, gy = ytop + rh * 0.2f;
            p_move(cx - g, gy + rh * 0.05f);
            p_quad(cx - g * 0.4f, gy - rh * 0.4f, cx, gy - rh * 0.85f);
            p_quad(cx + g * 0.4f, gy - rh * 0.4f, cx + g, gy + rh * 0.05f);
            fill(p->roof);
            p_move(cx - g * 0.72f, gy + rh * 0.02f);
            p_line(cx, gy - rh * 0.58f);
            p_line(cx + g * 0.72f, gy + rh * 0.02f);
            fill(sc->dir > 0 ? p->wall : p->wall_s);
        }
        y = ytop + rh * 0.2f;
    }
    /* 金の鯱 */
    Color gold = mixc(hx(0xD9B25A), p->ink, sc->phase == PHASE_NIGHT ? 0.45f : 0.0f);
    float rw = tw * 0.46f * 0.6f;
    ui_circle(cx - rw / 2, y - H * 0.012f, H * 0.018f, gold);
    ui_circle(cx + rw / 2, y - H * 0.012f, H * 0.018f, gold);
}

static void lighthouse(Scene *sc, float cx, float by, float H) {
    const Pal *p = &sc->p;
    float tb = H * 0.11f, tt = H * 0.07f, top = by - H * 0.74f;
    Color lit = p->wall, shd = p->wall_s;
    /* 塔 */
    p_move(cx - tb, by); p_line(cx, by); p_line(cx, top); p_line(cx - tt, top);
    fill(sc->dir < 0 ? lit : shd);
    p_move(cx, by); p_line(cx + tb, by); p_line(cx + tt, top); p_line(cx, top);
    fill(sc->dir < 0 ? shd : lit);
    /* 窓 */
    for (int k = 0; k < 3; k++) {
        float yy = by - H * (0.18f + 0.18f * (float)k);
        ui_rect(cx - H * 0.012f, yy, H * 0.024f, H * 0.04f, mixc(p->ink, p->roof, 0.4f));
    }
    /* 回廊・灯室・屋根 */
    ui_rect(cx - tt * 1.35f, top - H * 0.025f, tt * 2.7f, H * 0.03f, mixc(p->roof, p->ink, 0.2f));
    float gy = top - H * 0.025f;
    Color glass = sc->phase == PHASE_NIGHT || sc->phase == PHASE_DUSK ? hx(0xFFE29A) : mixc(p->sky1, p->roof, 0.35f);
    if (sc->phase == PHASE_NIGHT || sc->phase == PHASE_DUSK) ui_glow(cx, gy - H * 0.05f, H * 0.18f, alphac(hx(0xFFE29A), 0.55f));
    ui_rect(cx - tt * 0.8f, gy - H * 0.085f, tt * 1.6f, H * 0.085f, glass);
    ui_line(cx - tt * 0.8f, gy - H * 0.045f, cx + tt * 0.8f, gy - H * 0.045f, H * 0.006f, alphac(p->ink, 0.5f));
    p_move(cx - tt * 1.0f, gy - H * 0.085f);
    p_arc(cx, gy - H * 0.085f, tt * 1.0f, 3.14159f, 6.28318f);
    fill(p->roof);
    ui_line(cx, gy - H * 0.085f - tt, cx, gy - H * 0.085f - tt - H * 0.04f, H * 0.008f, p->roof);
    /* 小屋 */
    float hx0 = cx + sc->dir * -1 * H * 0.12f;
    split_rect(sc, hx0 - H * 0.1f, by - H * 0.1f, H * 0.2f, H * 0.1f, lit, shd);
    quad4(hx0 - H * 0.12f, by - H * 0.1f, hx0 + H * 0.12f, by - H * 0.1f, hx0 + H * 0.08f, by - H * 0.15f,
          hx0 - H * 0.08f, by - H * 0.15f, p->accent_s);
    if (sc->an) {
        sc->an->beam = sc->phase == PHASE_NIGHT || sc->phase == PHASE_DUSK;
        sc->an->beam_x = cx / sc->w;
        sc->an->beam_y = (gy - H * 0.045f) / sc->h;
    }
}

static void ryokan(Scene *sc, float cx, float by, float H) {
    const Pal *p = &sc->p;
    float W = H * 1.7f;
    float h1v = H * 0.3f, h2 = H * 0.24f;
    Color glow = sc->phase == PHASE_NIGHT || sc->phase == PHASE_DUSK ? p->window : mixc(p->window, p->wood, 0.15f);
    /* 1 階 */
    split_rect(sc, cx - W * 0.46f, by - h1v, W * 0.92f, h1v, p->wood, p->wood_s);
    int nwin = 6;
    for (int k = 0; k < nwin; k++) {
        float wx = cx - W * 0.4f + W * 0.8f * ((float)k + 0.5f) / (float)nwin;
        ui_rect(wx - W * 0.045f, by - h1v * 0.78f, W * 0.09f, h1v * 0.5f, glow);
        ui_line(wx, by - h1v * 0.78f, wx, by - h1v * 0.28f, H * 0.006f, alphac(p->wood_s, 0.6f));
    }
    /* 入口ののれんと提灯 */
    ui_rect(cx - W * 0.05f, by - h1v * 0.7f, W * 0.1f, h1v * 0.7f, mixc(p->ink, p->wood_s, 0.3f));
    ui_rect(cx - W * 0.06f, by - h1v * 0.72f, W * 0.12f, h1v * 0.24f, mixc(hx(0x2F4A6B), p->ink, sc->phase == PHASE_NIGHT ? 0.5f : 0));
    for (int s = -1; s <= 1; s += 2) {
        float lx = cx + (float)s * W * 0.1f, ly = by - h1v * 0.62f;
        if (sc->phase >= PHASE_DUSK) ui_glow(lx, ly, H * 0.09f, alphac(hx(0xFFB060), 0.6f));
        ui_rrect(lx - H * 0.022f, ly - H * 0.032f, H * 0.044f, H * 0.064f, H * 0.02f, hx(0xE0643E));
    }
    float rh1 = H * 0.13f;
    jroof(sc, cx, by - h1v - rh1 * 0.85f, W * 0.8f, W * 1.06f, rh1, p->roof, p->roof_l);
    /* 2 階 */
    float y2 = by - h1v - rh1 * 0.6f;
    split_rect(sc, cx - W * 0.34f, y2 - h2, W * 0.68f, h2, p->wood, p->wood_s);
    for (int k = 0; k < 5; k++) {
        float wx = cx - W * 0.28f + W * 0.56f * ((float)k + 0.5f) / 5.0f;
        ui_rect(wx - W * 0.04f, y2 - h2 * 0.78f, W * 0.08f, h2 * 0.5f, glow);
    }
    ui_line(cx - W * 0.36f, y2 - h2 * 0.2f, cx + W * 0.36f, y2 - h2 * 0.2f, H * 0.012f, mixc(p->wood_s, p->ink, 0.3f));
    float rh2 = H * 0.16f;
    jroof(sc, cx, y2 - h2 - rh2 * 0.85f, W * 0.34f, W * 0.86f, rh2, p->roof, p->roof_l);
    if (sc->phase >= PHASE_DUSK) ui_glow(cx, by - h1v * 0.5f, W * 0.5f, alphac(p->window, 0.18f));
    if (sc->an && sc->an->steam_n < 3) {
        Anchors *a = sc->an;
        a->steam[a->steam_n][0] = (cx - W * 0.38f) / sc->w;
        a->steam[a->steam_n][1] = (y2 - h2) / sc->h;
        a->steam[a->steam_n][2] = H * 0.12f;
        a->steam_n++;
        if (a->steam_n < 3) {
            a->steam[a->steam_n][0] = (cx + W * 0.42f) / sc->w;
            a->steam[a->steam_n][1] = (by - h1v) / sc->h;
            a->steam[a->steam_n][2] = H * 0.1f;
            a->steam_n++;
        }
    }
}

static void temple(Scene *sc, float cx, float by, float H) {
    const Pal *p = &sc->p;
    float W = H * 1.4f, hb = H * 0.3f;
    split_rect(sc, cx - W * 0.42f, by - H * 0.05f, W * 0.84f, H * 0.05f, mixc(p->wall_s, p->wall, 0.3f), mixc(p->wall_s, p->ink, 0.3f));
    float y = by - H * 0.05f;
    split_rect(sc, cx - W * 0.34f, y - hb, W * 0.68f, hb, mixc(p->wood, p->accent, 0.25f), p->wood_s);
    for (int k = 0; k <= 6; k++) {
        float xx = cx - W * 0.34f + W * 0.68f * (float)k / 6;
        ui_line(xx, y, xx, y - hb, H * 0.018f, mixc(p->accent_s, p->ink, 0.25f));
    }
    ui_rect(cx - W * 0.1f, y - hb * 0.75f, W * 0.2f, hb * 0.75f, mixc(p->ink, p->wood_s, 0.2f));
    if (sc->phase >= PHASE_DUSK) ui_rect(cx - W * 0.08f, y - hb * 0.65f, W * 0.16f, hb * 0.55f, alphac(p->window, 0.55f));
    float rh = H * 0.42f;
    jroof(sc, cx, y - hb - rh * 0.9f, W * 0.36f, W * 1.2f, rh, p->roof, p->roof_l);
    /* 棟の鴟尾 */
    float ry = y - hb - rh * 0.9f;
    ui_circle(cx - W * 0.18f, ry - H * 0.01f, H * 0.03f, p->roof);
    ui_circle(cx + W * 0.18f, ry - H * 0.01f, H * 0.03f, p->roof);
}

static void falls(Scene *sc, float cx, float by, float H) {
    const Pal *p = &sc->p;
    float W = H * 1.1f, top = by - H;
    Color rock = mixc(p->near, p->ink, 0.35f), rock_l = mixc(p->near, p->glow, 0.15f);
    /* 岩山（左右のかたまり。上は丸く、木が並ぶ） */
    for (int side = -1; side <= 1; side += 2) {
        float fs2 = (float)side;
        float ox = cx + fs2 * W * 0.075f;
        p_move(ox, by);
        p_cubic(ox + fs2 * W * 0.01f, by - H * 0.35f, ox - fs2 * W * 0.01f, top + H * 0.25f, ox, top);
        p_cubic(ox + fs2 * W * 0.12f, top - H * 0.16f, ox + fs2 * W * 0.4f, top - H * 0.12f, ox + fs2 * W * 0.55f, top + H * 0.12f);
        p_cubic(ox + fs2 * W * 0.68f, top + H * 0.35f, ox + fs2 * W * 0.8f, by - H * 0.2f, ox + fs2 * W * 0.95f, by);
        Color c = (fs2 == sc->dir) ? rock_l : rock;
        fill_lin(c, mixc(c, p->ink, 0.35f), cx, top - H * 0.15f, cx, by);
        /* 岩の筋 */
        for (int k = 0; k < 5; k++) {
            float x0 = ox + fs2 * W * (0.06f + 0.1f * (float)k);
            float t0 = top + H * (0.05f + 0.06f * fabsf((float)k - 1.5f));
            float len = (by - t0) * (0.4f + 0.4f * u01(sc->seed + 950u + (unsigned)(k + side * 7)));
            p_move(x0 - W * 0.012f, t0);
            p_quad(x0, t0 + len * 0.6f, x0 + W * 0.008f, t0 + len);
            p_quad(x0 + W * 0.01f, t0 + len * 0.4f, x0 + W * 0.02f, t0);
            fill(alphac(mixc(rock, p->ink, 0.5f), 0.5f));
        }
        /* 上の木 */
        for (int k = 0; k < 4; k++) {
            float tx = ox + fs2 * W * (0.08f + 0.12f * (float)k);
            float ty = top - H * 0.1f * sinf(clampf((float)k / 3.0f, 0, 1) * 2.6f) + H * 0.04f;
            conifer(sc, tx, ty, H * 0.16f, 0.1f);
        }
    }
    /* 落ちる水 */
    Color white = sc->phase == PHASE_NIGHT ? hx(0x9DAACB) : hx(0xFFFFFF);
    p_move(cx - W * 0.08f, top);
    p_line(cx + W * 0.08f, top);
    p_line(cx + W * 0.07f, by);
    p_line(cx - W * 0.07f, by);
    fill_v(white, mixc(white, p->water0, 0.35f));
    for (int k = 0; k < 6; k++) {
        float xx = cx - W * 0.06f + W * 0.12f * u01(sc->seed + 900u + (unsigned)k);
        ui_line(xx, top + H * 0.05f, xx, by - H * 0.05f, H * 0.008f, alphac(mixc(white, p->water0, 0.5f), 0.6f));
    }
    /* 滝つぼ */
    ellipse(cx, by, W * 0.42f, H * 0.06f, mixc(p->water0, p->water1, 0.3f));
    ui_glow(cx, by - H * 0.05f, W * 0.35f, alphac(white, 0.65f));
}

static void wheel(Scene *sc, float cx, float by, float H) {
    const Pal *p = &sc->p;
    float R = H * 0.44f, cy = by - H * 0.53f;
    Color frame = sc->phase == PHASE_NIGHT ? hx(0x7D8BB5) : mixc(p->wall, p->roof, 0.15f);
    Color frame_s = mixc(frame, p->ink, 0.3f);
    ui_line(cx, cy, cx - R * 0.55f, by, H * 0.03f, frame_s);
    ui_line(cx, cy, cx + R * 0.55f, by, H * 0.03f, frame_s);
    for (int k = 0; k < 16; k++) {
        float a = (float)k / 16 * 6.2832f;
        ui_line(cx, cy, cx + cosf(a) * R, cy + sinf(a) * R, H * 0.006f, frame_s);
    }
    ui_ring(cx, cy, R, H * 0.018f, frame);
    ui_ring(cx, cy, R * 0.9f, H * 0.008f, frame_s);
    static const unsigned cab[4] = {0xE0643E, 0x5F8FB8, 0xE8B84A, 0x7FAE7B};
    for (int k = 0; k < 16; k++) {
        float a = (float)k / 16 * 6.2832f + 0.2f;
        Color c = mixc(hx(cab[k % 4]), p->ink, sc->phase == PHASE_NIGHT ? 0.3f : 0.05f);
        if (sc->phase == PHASE_NIGHT) ui_glow(cx + cosf(a) * R, cy + sinf(a) * R + H * 0.02f, H * 0.05f, alphac(c, 0.6f));
        ui_rrect(cx + cosf(a) * R - H * 0.022f, cy + sinf(a) * R, H * 0.044f, H * 0.05f, H * 0.012f, c);
    }
    ui_circle(cx, cy, H * 0.03f, frame_s);
}

static void tower(Scene *sc, float cx, float by, float H) {
    const Pal *p = &sc->p;
    Color red = mixc(hx(0xE0663F), p->ink, sc->phase == PHASE_NIGHT ? 0.2f : 0.0f), white = p->wall;
    if (sc->phase == PHASE_NIGHT) { red = hx(0xF28A4C); white = hx(0xFFD9A8); }
    /* 脚から先までの外形（両側がそる） */
    p_move(cx - H * 0.2f, by);
    p_quad(cx - H * 0.06f, by - H * 0.38f, cx - H * 0.035f, by - H * 0.86f);
    p_line(cx, by - H);
    p_line(cx + H * 0.035f, by - H * 0.86f);
    p_quad(cx + H * 0.06f, by - H * 0.38f, cx + H * 0.2f, by);
    p_line(cx + H * 0.11f, by);
    p_quad(cx, by - H * 0.2f, cx - H * 0.11f, by);
    fill_lin(sc->dir < 0 ? red : mixc(red, p->ink, 0.3f), sc->dir < 0 ? mixc(red, p->ink, 0.3f) : red,
             cx - H * 0.2f, 0, cx + H * 0.2f, 0);
    /* 白い帯 */
    for (int k = 0; k < 3; k++) {
        float yy = by - H * (0.52f + 0.13f * (float)k);
        float hw = H * (0.05f - 0.01f * (float)k);
        ui_rect(cx - hw, yy, hw * 2, H * 0.035f, white);
    }
    /* 展望台 */
    ui_rect(cx - H * 0.07f, by - H * 0.46f, H * 0.14f, H * 0.05f, white);
    ui_rect(cx - H * 0.07f, by - H * 0.44f, H * 0.14f, H * 0.012f, sc->phase == PHASE_NIGHT ? hx(0xFFE6A8) : mixc(p->sky1, p->roof, 0.4f));
    ui_rect(cx - H * 0.035f, by - H * 0.75f, H * 0.07f, H * 0.03f, white);
    /* 格子 */
    for (int k = 0; k < 6; k++) {
        float y0 = by - H * 0.06f * (float)k, y1 = y0 - H * 0.06f;
        float w0 = H * (0.2f - 0.024f * (float)k), w1 = H * (0.2f - 0.024f * (float)(k + 1));
        ui_line(cx - w0 * 0.85f, y0, cx + w1 * 0.5f, y1, H * 0.004f, alphac(white, 0.5f));
        ui_line(cx + w0 * 0.85f, y0, cx - w1 * 0.5f, y1, H * 0.004f, alphac(white, 0.5f));
    }
    if (sc->phase == PHASE_NIGHT) ui_circle(cx, by - H, H * 0.012f, hx(0xFF5A4A));
}

/* 町家の並び（手前いっぱい） */
static void machiya(Scene *sc, float base, float H) {
    const Pal *p = &sc->p;
    float x = -H * 0.1f;
    int i = 0;
    while (x < sc->w) {
        float ww = H * (0.6f + 0.25f * u01(sc->seed + 700u + (unsigned)i));
        float wh = H * (0.34f + 0.12f * u01(sc->seed + 720u + (unsigned)i));
        float two = u01(sc->seed + 740u + (unsigned)i) > 0.45f ? 1.0f : 0.0f;
        Color wl = mixc(p->wood, p->wall, 0.15f * (float)(i % 2)), ws = p->wood_s;
        float top = base - wh;
        split_rect(sc, x, top, ww, wh, wl, ws);
        /* 格子 */
        for (int k = 1; k < 9; k++) {
            float xx = x + ww * 0.08f + ww * 0.84f * (float)k / 9;
            ui_line(xx, base - wh * 0.5f, xx, base - wh * 0.08f, H * 0.008f, alphac(mixc(ws, p->ink, 0.3f), 0.8f));
        }
        Color win = sc->phase >= PHASE_DUSK ? p->window : mixc(p->window, p->wood, 0.35f);
        ui_rect(x + ww * 0.1f, base - wh * 0.48f, ww * 0.8f, wh * 0.36f, alphac(win, sc->phase >= PHASE_DUSK ? 0.85f : 0.35f));
        /* 庇（瓦の帯） */
        float ey = top + wh * 0.42f;
        quad4(x - H * 0.03f, ey + H * 0.04f, x + ww + H * 0.03f, ey + H * 0.04f, x + ww, ey - H * 0.05f, x, ey - H * 0.05f, p->roof);
        ui_line(x - H * 0.03f, ey + H * 0.04f, x + ww + H * 0.03f, ey + H * 0.04f, H * 0.01f, p->roof_l);
        if (two > 0) {
            ui_rect(x + ww * 0.12f, top + wh * 0.08f, ww * 0.76f, wh * 0.18f, alphac(mixc(ws, p->ink, 0.4f), 0.9f));
            for (int k = 1; k < 7; k++) {
                float xx = x + ww * 0.12f + ww * 0.76f * (float)k / 7;
                ui_line(xx, top + wh * 0.08f, xx, top + wh * 0.26f, H * 0.006f, alphac(wl, 0.8f));
            }
        }
        /* 屋根 */
        quad4(x - H * 0.04f, top + H * 0.02f, x + ww + H * 0.04f, top + H * 0.02f, x + ww - H * 0.02f, top - H * 0.08f,
              x + H * 0.02f, top - H * 0.08f, mixc(p->roof, p->roof_l, 0.3f));
        for (int k = 0; k < 3; k++)
            ui_line(x, top - H * 0.06f + (float)k * H * 0.03f, x + ww, top - H * 0.06f + (float)k * H * 0.03f, H * 0.005f, alphac(p->ink, 0.35f));
        /* 提灯 */
        if (i % 2 == 0) {
            float lx = x + ww * 0.85f, ly = ey + H * 0.1f;
            if (sc->phase >= PHASE_DUSK) ui_glow(lx, ly, H * 0.1f, alphac(hx(0xFFB060), 0.7f));
            ui_rrect(lx - H * 0.025f, ly - H * 0.035f, H * 0.05f, H * 0.07f, H * 0.022f, hx(0xD9573A));
        }
        x += ww;
        i++;
    }
}

/* 街並み（ビル） */
static void skyline(Scene *sc, float base, float hmax, unsigned seed, Color col, int lit_windows) {
    const Pal *p = &sc->p;
    float x = -4;
    int i = 0;
    while (x < sc->w) {
        float bw = sc->h * (0.07f + 0.07f * u01(seed + (unsigned)i));
        float bh = hmax * (0.35f + 0.65f * u01(seed + 50u + (unsigned)i));
        Color c = mixc(col, p->haze, 0.12f * (float)(i % 3));
        float d = sc->dir;
        ui_rect(x, base - bh, bw, bh + 2, c);
        ui_rect(d > 0 ? x + bw * 0.7f : x, base - bh, bw * 0.3f, bh + 2, mixc(c, d > 0 ? p->glow : p->ink, 0.15f));
        float cw = sc->h * 0.012f;
        int cols = (int)(bw / (cw * 2.4f)), rows = (int)(bh / (cw * 2.6f));
        for (int r = 1; r < rows; r++)
            for (int k = 0; k < cols; k++) {
                float on = u01(seed + (unsigned)(i * 131 + r * 17 + k));
                Color wc = lit_windows ? (on > 0.55f ? p->window : alphac(p->window, 0.12f))
                                       : alphac(mixc(p->sky1, hx(0xFFFFFF), 0.4f), on > 0.5f ? 0.35f : 0.15f);
                ui_rect(x + cw * 0.8f + (float)k * cw * 2.4f, base - bh + (float)r * cw * 2.6f, cw, cw * 1.3f, wc);
            }
        x += bw + sc->h * 0.006f;
        i++;
    }
}

static void sailboat(Scene *sc, float x, float y, float s) {
    const Pal *p = &sc->p;
    Color sail = sc->phase == PHASE_NIGHT ? hx(0x8C9AC0) : hx(0xFFFDF6);
    quad4(x - s * 0.5f, y, x + s * 0.5f, y, x + s * 0.38f, y + s * 0.16f, x - s * 0.36f, y + s * 0.16f, mixc(p->ink, p->roof, 0.4f));
    p_move(x - s * 0.02f, y - s * 0.02f);
    p_line(x - s * 0.02f, y - s * 0.95f);
    p_quad(x - s * 0.3f, y - s * 0.4f, x - s * 0.42f, y - s * 0.04f);
    fill(sail);
    p_move(x + s * 0.03f, y - s * 0.03f);
    p_line(x + s * 0.03f, y - s * 0.8f);
    p_quad(x + s * 0.22f, y - s * 0.3f, x + s * 0.35f, y - s * 0.05f);
    fill(mixc(sail, p->sky0, 0.3f));
    ui_line(x - s * 0.4f, y + s * 0.2f, x + s * 0.4f, y + s * 0.2f, s * 0.03f, alphac(mixc(p->water0, hx(0xFFFFFF), 0.5f), 0.6f));
}


/* 低い家並み（街のある谷）: 白い壁と瓦屋根の小さな家を奥から手前へ */
static void rooftops(Scene *sc, float base, float H, unsigned seed) {
    const Pal *p = &sc->p;
    for (int row = 0; row < 3; row++) {
        float y0 = base + (float)row * H * 0.22f, s = H * (0.55f + 0.25f * (float)row);
        float fade = 0.45f - 0.18f * (float)row;
        float x = -s * u01(seed + (unsigned)row);
        int i = 0;
        while (x < sc->w) {
            unsigned q = seed + (unsigned)(row * 97 + i);
            float hw = s * (0.55f + 0.5f * u01(q)), hh = s * (0.32f + 0.18f * u01(q + 1));
            Color wall = mixc(u01(q + 2) > 0.3f ? p->wall : mixc(p->wood, p->wall, 0.4f), p->haze, fade);
            Color wall_s = mixc(p->wall_s, p->haze, fade);
            Color rf = mixc(u01(q + 3) > 0.25f ? p->roof : hx(0x8E5A45), p->haze, fade);
            float by = y0 + s * 0.15f * u01(q + 4);
            split_rect(sc, x, by - hh, hw, hh + s, wall, wall_s);
            if (sc->phase >= PHASE_DUSK && u01(q + 5) > 0.4f)
                ui_rect(x + hw * 0.3f, by - hh * 0.6f, hw * 0.18f, hh * 0.25f, p->window);
            else
                ui_rect(x + hw * 0.3f, by - hh * 0.6f, hw * 0.18f, hh * 0.25f, alphac(p->ink, 0.25f));
            quad4(x - s * 0.06f, by - hh, x + hw + s * 0.06f, by - hh, x + hw * 0.78f, by - hh - s * 0.2f,
                  x + hw * 0.22f, by - hh - s * 0.2f, rf);
            ui_line(x - s * 0.06f, by - hh, x + hw + s * 0.06f, by - hh, s * 0.03f, mixc(rf, p->sky1, 0.25f));
            x += hw + s * (0.04f + 0.2f * u01(q + 6));
            i++;
        }
    }
}

/* 名所を置く */
static void landmark(Scene *sc, int lm, float cx, float by, float H, int in_water) {
    switch (lm) {
    case LM_PAGODA: pagoda(sc, cx, by, H * 1.15f); break;
    case LM_TORII: torii(sc, cx, by, H * 0.72f, in_water); break;
    case LM_CASTLE: castle(sc, cx, by, H * 0.92f); break;
    case LM_LIGHTHOUSE: lighthouse(sc, cx, by, H * 1.05f); break;
    case LM_RYOKAN: ryokan(sc, cx, by, H * 0.72f); break;
    case LM_TEMPLE: temple(sc, cx, by, H * 0.62f); break;
    case LM_FALLS: falls(sc, cx, by, H * 0.95f); break;
    case LM_WHEEL: wheel(sc, cx, by, H); break;
    case LM_TOWER: tower(sc, cx, by, H * 1.15f); break;
    default: break;
    }
}

/* ------------------------------------------------------------------ */
/* 地形ごとの絵                                                         */
/* ------------------------------------------------------------------ */

static float lm_x(Scene *sc) {
    /* 文字が左下に乗るので、名所は右寄りに */
    if (sc->detail == 0) return sc->w * 0.58f;
    return sc->w * (0.66f + 0.1f * u01(sc->seed + 17));
}

static void far_range_c(Scene *sc, float base, float amp, unsigned seed, int with_fuji, float *out, int *on, Color col) {
    int n = ridge_n(sc);
    float ys[BMAX];
    make_ridge(sc, ys, n, base, amp * 0.55f, 2.6f, seed, 0.45f);
    float fc = 0.25f + 0.2f * u01(sc->seed + 61);
    if (with_fuji) add_fuji(ys, n, base, amp * 1.25f, fc, 0.36f, seed);
    paint_range(sc, ys, n, col, mixc(col, sc->p.haze, 0.55f), 0.55f);
    float snowline = -1;
    if (with_fuji) snowline = base - amp * 1.25f * (sc->season == SEASON_SUMMER ? 0.86f : sc->season == SEASON_WINTER ? 0.45f : 0.62f);
    else if (sc->season == SEASON_WINTER || sc->snowy) snowline = base - amp * 0.4f;
    if (snowline > 0) paint_snow(sc, ys, n, snowline, amp, seed + 2);
    if (out) memcpy(out, ys, sizeof(float) * (size_t)n);
    if (on) *on = n;
}

static void far_range(Scene *sc, float base, float amp, unsigned seed, int with_fuji, float *out, int *on) {
    far_range_c(sc, base, amp, seed, with_fuji, out, on, sc->p.far);
}

static void scene_mount(Scene *sc) {
    float w = sc->w, h = sc->h;
    far_range(sc, h * 0.62f, h * 0.42f, sc->seed + 1, sc->fuji, NULL, NULL);
    mist(sc, h * 0.62f, h * 0.12f, 0.55f);
    /* 中の山 */
    int n = ridge_n(sc);
    float ys[BMAX];
    make_ridge(sc, ys, n, h * 0.8f, h * 0.3f, 3.2f, sc->seed + 5, 0.3f);
    paint_range(sc, ys, n, sc->p.mid, mixc(sc->p.mid, sc->p.haze, 0.45f), 0.7f);
    if ((sc->season == SEASON_WINTER || sc->snowy) && !sc->fuji) paint_snow(sc, ys, n, h * 0.6f, h * 0.3f, sc->seed + 9);
    /* 中の山の木立（遠くの小さな杉） */
    if (sc->detail >= 1) {
        for (int i = 0; i < 14; i++) {
            float x = w * u01(sc->seed + 800u + (unsigned)i);
            float by = ridge_at(ys, n, w, x) + h * 0.06f + h * 0.05f * u01(sc->seed + 820u + (unsigned)i);
            conifer(sc, x, by, h * 0.06f, 0.25f);
        }
    }
    mist(sc, h * 0.8f, h * 0.08f, 0.35f);
    float lx = lm_x(sc);
    float fg[BMAX];
    int big = sc->lm == LM_CASTLE || sc->lm == LM_PAGODA || sc->lm == LM_TEMPLE || sc->lm == LM_RYOKAN;
    float H = h * (sc->detail == 0 ? 0.55f : 0.5f);
    if (sc->lm == LM_MACHIYA) {
        hill_with_trees(sc, h * 0.92f, h * 0.06f, sc->seed + 30, sc->p.near, 0, 0, 0, fg);
        if (sc->lm2 == LM_PAGODA) pagoda(sc, w * 0.72f, h * 0.78f, h * 0.55f);
        machiya(sc, h * 1.0f, h * 0.55f);
        return;
    }
    if (sc->lm == LM_FALLS) {
        falls(sc, lx, h * 0.92f, h * 0.5f);
        hill_with_trees(sc, h * 1.02f, h * 0.08f, sc->seed + 30, sc->p.near, sc->detail == 0 ? 2 : 7, lx, h * 0.25f, fg);
        return;
    }
    if (sc->town && sc->detail >= 1) rooftops(sc, h * 0.8f, h * 0.12f, sc->seed + 33);
    /* 手前の丘: 名所の足もとを平らにするため、まず丘を塗ってから置く */
    hill_with_trees(sc, h * 0.95f, h * 0.1f, sc->seed + 30, mixc(mixc(sc->p.near, sc->p.mid, 0.25f), sc->p.grass, 0.25f), 0, 0, 0, fg);
    float by = ridge_at(fg, n, w, lx) + h * 0.03f;
    if (sc->lm2 == LM_TORII && sc->detail >= 1) torii(sc, w * 0.4f, by + h * 0.02f, h * 0.18f, 0);
    if (sc->lm != LM_NONE) landmark(sc, sc->lm, lx, by, H, 0);
    /* 一番手前の木立（名所の両わき） */
    int trees = sc->detail == 0 ? 3 : sc->detail == 1 ? 6 : 9;
    float ys2[BMAX];
    make_ridge(sc, ys2, n, h * 1.04f, h * 0.06f, 2.0f, sc->seed + 44, 0.1f);
    Color nc = mixc(sc->p.near, sc->p.grass_s, 0.35f);
    paint_range(sc, ys2, n, nc, mixc(nc, sc->p.ink, 0.3f), 0.4f);
    for (int i = 0; i < trees; i++) {
        float x = w * ((float)i + 0.5f + (u01(sc->seed + 850u + (unsigned)i) - 0.5f) * 0.6f) / (float)trees;
        if (sc->lm != LM_NONE && fabsf(x - lx) < H * (big ? 0.55f : 0.35f)) continue;
        float tby = ridge_at(ys2, n, w, x) + h * 0.03f;
        float th = h * (0.16f + 0.1f * u01(sc->seed + 870u + (unsigned)i));
        if (sc->season == SEASON_SPRING || sc->season == SEASON_AUTUMN || (sc->season == SEASON_SUMMER && i % 2))
            round_tree(sc, x, tby, th, 0.0f, sc->seed + 880u + (unsigned)i);
        else
            conifer(sc, x, tby, th * 1.15f, 0.0f);
    }
    if (sc->onsen && sc->an && sc->an->steam_n == 0) {
        sc->an->steam[0][0] = (lx - H * 0.4f) / w; sc->an->steam[0][1] = 0.86f; sc->an->steam[0][2] = h * 0.05f;
        sc->an->steam[1][0] = (lx + H * 0.3f) / w; sc->an->steam[1][1] = 0.9f; sc->an->steam[1][2] = h * 0.045f;
        sc->an->steam_n = 2;
    }
}

/* 水面（さざなみと映り込み） */
static void water(Scene *sc, float hz, float gx) {
    const Pal *p = &sc->p;
    float w = sc->w, h = sc->h;
    ui_vgradient(0, hz, w, h - hz + 1, p->water0, p->water1);
    /* 日の映る道 */
    Color g = sc->phase == PHASE_NIGHT ? alphac(p->sun, 0.35f) : alphac(p->glow, 0.55f);
    int lines = sc->detail == 0 ? 6 : 14;
    for (int i = 0; i < lines; i++) {
        float t = (float)(i + 1) / (float)(lines + 1);
        float y = hz + (h - hz) * t * t + 1;
        float len = w * (0.04f + 0.12f * t) * (0.7f + 0.6f * u01(sc->seed + 1000u + (unsigned)i));
        float ox = (u01(sc->seed + 1020u + (unsigned)i) - 0.5f) * w * 0.06f;
        ui_line(gx - len / 2 + ox, y, gx + len / 2 + ox, y, (h - hz) * 0.012f + 0.5f, g);
    }
    /* さざなみ（明るい細線） */
    int rl = sc->detail == 0 ? 6 : 22;
    for (int i = 0; i < rl; i++) {
        float t = u01(sc->seed + 1100u + (unsigned)i);
        float y = hz + (h - hz) * t * t + 2;
        float x = w * u01(sc->seed + 1120u + (unsigned)i);
        float len = w * (0.03f + 0.08f * t);
        ui_line(x, y, x + len, y, 0.6f + t, alphac(mixc(p->water0, hx(0xFFFFFF), 0.5f), 0.25f + 0.2f * t));
    }
    if (sc->an) { sc->an->hz = hz / h; sc->an->glint_x = gx / w; }
}

/* 稜線を水面に映す */
static void reflect(Scene *sc, const float *ys, int n, float hz, Color col) {
    float yt[BMAX], yb[BMAX];
    for (int i = 0; i < n; i++) {
        float d = hz - ys[i];
        if (d < 0) d = 0;
        yt[i] = hz;
        yb[i] = hz + d * 0.75f;
    }
    Color c = mixc(col, sc->p.water0, 0.5f);
    band(yt, yb, n, 0, sc->w, NULL, c, mixc(c, sc->p.water0, 0.6f));
    /* 映り込みを横に切るさざなみ */
    for (int i = 0; i < 10; i++) {
        float y = hz + 2 + (float)i * sc->h * 0.022f;
        ui_line(0, y, sc->w, y, sc->h * 0.004f, alphac(sc->p.water0, 0.55f));
    }
}

static void scene_sea(Scene *sc) {
    float w = sc->w, h = sc->h;
    float hz = h * 0.58f;
    int n = ridge_n(sc);
    float ys[BMAX];
    /* 水平線の向こうの山（あれば富士） */
    make_ridge(sc, ys, n, hz, h * 0.1f, 2.2f, sc->seed + 3, 0.3f);
    if (sc->fuji) add_fuji(ys, n, hz, h * 0.3f, 0.22f, 0.3f, sc->seed);
    paint_range(sc, ys, n, mixc(sc->p.far, sc->p.haze, 0.35f), sc->p.haze, 0.35f);
    if (sc->fuji) paint_snow(sc, ys, n, hz - h * 0.3f * 0.55f, h * 0.3f, sc->seed + 4);
    float lx = lm_x(sc);
    float H = h * (sc->detail == 0 ? 0.5f : 0.42f);
    water(sc, hz, sc->sunx);
    if (sc->island) {
        /* 島: 両はしが水に沈む */
        float iw = w * (sc->detail == 0 ? 0.7f : 0.5f), ix = lx - iw * 0.5f;
        float iy[BMAX];
        int m = n;
        for (int i = 0; i < m; i++) {
            float u = (float)i / (m - 1), env = sinf(u * 3.14159f);
            iy[i] = hz + 1 - h * 0.17f * powf(env, 0.6f) * (0.7f + 0.3f * fbm(u * 3, sc->seed + 5));
        }
        /* 映り込み */
        {
            float yt[BMAX], yb[BMAX];
            for (int i = 0; i < m; i++) { yt[i] = hz; yb[i] = hz + (hz - iy[i]) * 0.7f; }
            Color c = mixc(sc->p.mid, sc->p.water0, 0.55f);
            band(yt, yb, m, ix, iw, NULL, c, mixc(c, sc->p.water0, 0.5f));
        }
        float yb2[BMAX];
        Color ct[BMAX];
        for (int i = 0; i < m; i++) {
            yb2[i] = hz + 1;
            int a = i > 0 ? i - 1 : 0, b = i < m - 1 ? i + 1 : m - 1;
            float sl = (iy[b] - iy[a]) / (iw / (float)(m - 1) * (float)(b - a));
            float l = clampf(sl * sc->dir * 1.5f, -1, 1);
            ct[i] = l > 0 ? mixc(sc->p.mid, sc->p.grass, l * 0.5f) : mixc(sc->p.mid, sc->p.ink, -l * 0.3f);
        }
        band(iy, yb2, m, ix, iw, ct, sc->p.mid, mixc(sc->p.mid, sc->p.ink, 0.2f));
        /* 島の木 */
        for (int i = 0; i < (sc->detail == 0 ? 3 : 9); i++) {
            float u = 0.12f + 0.76f * u01(sc->seed + 1300u + (unsigned)i);
            float x = ix + iw * u;
            if (fabsf(x - lx) < H * 0.18f) continue;
            float by = ridge_at(iy, m, iw, x - ix) + h * 0.02f;
            if (sc->season == SEASON_WINTER) conifer(sc, x, by, h * 0.07f, 0.15f);
            else round_tree(sc, x, by, h * 0.06f, 0.15f, sc->seed + 1320u + (unsigned)i);
        }
        float top = ridge_at(iy, m, iw, lx - ix);
        /* 橋 */
        if (sc->detail >= 1) {
            Color br = mixc(sc->p.wall_s, sc->p.ink, 0.2f);
            ui_line(-2, hz + h * 0.05f, ix + iw * 0.12f, hz + h * 0.005f, h * 0.008f, br);
            for (int k = 0; k < 8; k++) {
                float t = (float)k / 8;
                float bx = -2 + (ix + iw * 0.12f + 2) * t, byy = hz + h * 0.05f + (h * 0.005f - h * 0.05f) * t;
                ui_line(bx, byy, bx, byy + h * 0.02f * (1 - t * 0.6f), h * 0.004f, br);
            }
        }
        int lm = sc->lm == LM_NONE ? LM_LIGHTHOUSE : sc->lm;
        if (lm == LM_TORII) torii(sc, lx - h * 0.25f, hz + h * 0.14f, H * 0.75f, 1);   /* 島の前の海に立つ */
        else landmark(sc, lm, lx, top + h * 0.02f, H * (lm == LM_RYOKAN ? 0.62f : lm == LM_LIGHTHOUSE ? 0.6f : 0.72f), 0);
    } else if (sc->lm == LM_TORII) {
        torii(sc, lx, hz + h * 0.16f, H * 0.95f, 1);
    } else {
        /* 岬: 右から張り出す崖。崖のすそは水ぎわの曲線で切る */
        float cw = w * 0.46f, cx0 = w - cw;
        float cy[BMAX];
        int m = n / 2 > 8 ? n / 2 : 8;
        for (int i = 0; i < m; i++) {
            float u = (float)i / (m - 1);
            float e = 1 - powf(1 - clampf(u * 1.6f, 0, 1), 2.2f);
            cy[i] = hz + h * 0.01f - h * 0.21f * e * (0.88f + 0.12f * fbm(u * 5, sc->seed + 8));
        }
        Color rock = mixc(mixc(sc->p.near, hx(0x8C7B66), 0.45f), sc->p.haze, 0.1f);
        if (sc->phase == PHASE_NIGHT) rock = mixc(rock, sc->p.ink, 0.6f);
        Color rock_l = mixc(rock, sc->p.glow, 0.3f), rock_s = mixc(rock, sc->p.ink, 0.45f);
        /* 輪郭: 上の稜線 → 右下 → 水ぎわ（左下へ戻る曲線） */
        p_move(cx0, cy[0]);
        for (int i = 1; i < m; i++) p_line(cx0 + cw * (float)i / (m - 1), cy[i]);
        p_line(w + 2, h + 2);
        p_line(cx0 + cw * 0.4f, h + 2);
        p_cubic(cx0 + cw * 0.22f, h * 0.86f, cx0 + cw * 0.06f, hz + h * 0.08f, cx0, cy[0]);
        fill_lin(rock_l, rock_s, cx0, hz - h * 0.2f, cx0 + cw * 0.5f, h);
        /* 崖の面: 陰の筋（下へ細る三角） */
        for (int k = 0; k < 7; k++) {
            float u = 0.08f + 0.85f * (float)k / 7 + 0.05f * u01(sc->seed + 1440u + (unsigned)k);
            float x0 = cx0 + cw * u, t0 = ridge_at(cy, m, cw, x0 - cx0) + h * 0.02f;
            float len = (h - t0) * (0.4f + 0.5f * u01(sc->seed + 1460u + (unsigned)k));
            float ww = cw * 0.035f;
            p_move(x0 - ww, t0);
            p_quad(x0 - ww * 0.2f, t0 + len * 0.6f, x0 + ww * 0.6f, t0 + len);
            p_quad(x0 + ww * 0.6f, t0 + len * 0.4f, x0 + ww, t0);
            fill(alphac(rock_s, 0.55f));
        }
        /* 崖の上の草 */
        float gy[BMAX], gb[BMAX];
        for (int i = 0; i < m; i++) { gy[i] = cy[i] - h * 0.012f; gb[i] = cy[i] + h * (0.02f + 0.015f * u01(sc->seed + 1480u + (unsigned)i)); }
        band(gy, gb, m, cx0, cw, NULL, sc->p.grass, sc->p.grass_s);
        /* 崖の上の木 */
        for (int k = 0; k < (sc->detail == 0 ? 1 : 3); k++) {
            float x0 = cx0 + cw * (0.18f + 0.2f * (float)k);
            pine(sc, x0, ridge_at(cy, m, cw, x0 - cx0) + h * 0.01f, h * 0.2f, k % 2 ? 1.0f : -1.0f, sc->seed + 1490u + (unsigned)k);
        }
        float bx = cx0 + cw * 0.78f;
        float top = ridge_at(cy, m, cw, bx - cx0);
        int lm = sc->lm == LM_NONE ? LM_LIGHTHOUSE : sc->lm;
        landmark(sc, lm, bx, top + h * 0.01f, H * (lm == LM_LIGHTHOUSE ? 0.95f : 0.7f), 0);
        /* 寄せる波の白い線 */
        for (int k = 0; k < 4; k++) {
            float yy = h * (0.84f + 0.04f * (float)k);
            float fx = cx0 + cw * (0.06f + 0.11f * (float)k);
            ui_line(fx - w * 0.08f, yy + h * 0.01f, fx, yy - h * 0.005f, h * 0.006f, alphac(hx(0xFFFFFF), 0.55f));
        }
    }
    /* 帆船 */
    if (sc->detail >= 1) {
        float bx = w * (0.18f + 0.2f * u01(sc->seed + 1400u));
        if (fabsf(bx - lx) > w * 0.2f) sailboat(sc, bx, hz + h * 0.1f, h * 0.09f);
    }
    /* 手前の浜（左下） */
    if (sc->detail >= 1) {
        Color sand = sc->phase == PHASE_NIGHT ? hx(0x4D5470) : sc->phase == PHASE_DUSK ? hx(0xD9A98A) : hx(0xE9DCC0);
        p_move(-2, h * 0.86f);
        p_cubic(w * 0.18f, h * 0.84f, w * 0.34f, h * 0.92f, w * 0.48f, h + 2);
        p_line(-2, h + 2);
        fill_v(sand, mixc(sand, sc->p.near, 0.25f));
        /* 泡の線 */
        p_move(-2, h * 0.86f);
        Color foam = alphac(hx(0xFFFFFF), sc->phase == PHASE_NIGHT ? 0.35f : 0.8f);
        float px0 = -2, py0 = h * 0.86f;
        for (int k = 1; k <= 20; k++) {
            float t = (float)k / 20, m = 1 - t;
            float xx = m * m * m * -2 + 3 * m * m * t * w * 0.18f + 3 * m * t * t * w * 0.34f + t * t * t * w * 0.48f;
            float yy = m * m * m * h * 0.86f + 3 * m * m * t * h * 0.84f + 3 * m * t * t * h * 0.92f + t * t * t * (h + 2);
            ui_line(px0, py0 - h * 0.012f, xx, yy - h * 0.012f, h * 0.008f, foam);
            px0 = xx; py0 = yy;
        }
        /* 松（大きなカードは左下に文字が乗るので置かない） */
        if (sc->detail == 1) pine(sc, w * 0.05f, h * 0.95f, h * 0.42f, 1.0f, sc->seed + 1500u);
    }
}

static void scene_lake(Scene *sc) {
    float w = sc->w, h = sc->h, hz = h * 0.64f;
    float ys[BMAX], ys2[BMAX];
    int n = 0;
    /* 奥の高い山（富士なら富士） */
    far_range_c(sc, hz - h * 0.04f, h * 0.62f, sc->seed + 1, sc->fuji, ys, &n, mixc(sc->p.far, sc->p.mid, 0.7f));
    mist(sc, hz - h * 0.05f, h * 0.1f, 0.35f);
    /* 湖をかこむ森の山 */
    make_ridge(sc, ys2, n, hz + 1, h * 0.14f, 3.0f, sc->seed + 71, 0.2f);
    for (int i = 0; i < n; i++) {
        float u = (float)i / (n - 1);
        ys2[i] += h * 0.08f * (0.5f - 0.5f * cosf(u * 6.283f + 1.2f));   /* 真ん中を低く、湖が奥へ開く */
        if (ys2[i] > hz) ys2[i] = hz;
    }
    Color forest = mixc(mixc(sc->p.mid, sc->p.leaf_s, 0.35f), sc->p.haze, 0.1f);
    paint_range(sc, ys2, n, forest, mixc(forest, sc->p.haze, 0.3f), 0.6f);
    if (sc->detail >= 1) {
        for (int i = 0; i < 26; i++) {
            float x = w * u01(sc->seed + 1650u + (unsigned)i);
            float top = ridge_at(ys2, n, w, x);
            if (top > hz - h * 0.02f) continue;
            float by = top + (hz - top) * (0.3f + 0.6f * u01(sc->seed + 1680u + (unsigned)i));
            conifer(sc, x, by, h * 0.05f, 0.3f);
        }
    }
    water(sc, hz, sc->sunx);
    /* 映り込み（奥の山と森） */
    reflect(sc, ys, n, hz, sc->p.far);
    reflect(sc, ys2, n, hz, forest);
    float lx = lm_x(sc);
    if (sc->lm == LM_TORII) torii(sc, lx, hz + h * 0.14f, h * 0.32f, 1);
    else if (sc->lm == LM_PAGODA) pagoda(sc, lx, hz + h * 0.01f, h * 0.38f);
    else if (sc->lm == LM_RYOKAN || sc->lm == LM_TEMPLE || sc->lm == LM_CASTLE)
        landmark(sc, sc->lm, lx, hz + h * 0.01f, h * 0.3f, 0);
    if (sc->detail >= 1) sailboat(sc, w * (0.3f + 0.15f * u01(sc->seed + 1690u)), hz + h * 0.12f, h * 0.07f);
    /* 手前の岸と木（中くらいのカードだけ。大きなカードは左下に文字が乗る） */
    if (sc->detail == 1) {
        p_move(-2, h * 0.88f);
        p_cubic(w * 0.15f, h * 0.86f, w * 0.25f, h * 0.95f, w * 0.32f, h + 2);
        p_line(-2, h + 2);
        fill_v(mixc(sc->p.near, sc->p.grass_s, 0.3f), sc->p.ink);
        conifer(sc, w * 0.06f, h * 0.95f, h * 0.36f, 0.05f);
        round_tree(sc, w * 0.17f, h * 0.97f, h * 0.24f, 0.05f, sc->seed + 1600u);
    }
    if (sc->onsen && sc->an) {
        sc->an->steam[0][0] = (lx - h * 0.2f) / w; sc->an->steam[0][1] = (hz - h * 0.03f) / h; sc->an->steam[0][2] = h * 0.05f;
        sc->an->steam_n = 1;
    }
}

static void scene_city(Scene *sc) {
    float w = sc->w, h = sc->h;
    int n = ridge_n(sc);
    float ys[BMAX];
    make_ridge(sc, ys, n, h * 0.6f, h * 0.16f, 2.0f, sc->seed + 2, 0.2f);
    paint_range(sc, ys, n, sc->p.far, sc->p.haze, 0.4f);
    mist(sc, h * 0.62f, h * 0.1f, 0.5f);
    int night = sc->phase == PHASE_NIGHT;
    skyline(sc, h * 0.8f, h * 0.38f, sc->seed + 9, mixc(sc->p.far, sc->p.mid, 0.6f), night);
    float lx = lm_x(sc);
    if (sc->lm == LM_TOWER || sc->lm == LM_WHEEL) landmark(sc, sc->lm, lx, h * 0.84f, h * 0.62f, 0);
    skyline(sc, h * 0.92f, h * 0.3f, sc->seed + 31, mixc(sc->p.mid, sc->p.near, 0.6f), night || sc->phase == PHASE_DUSK);
    if (sc->lm != LM_TOWER && sc->lm != LM_WHEEL && sc->lm != LM_NONE) landmark(sc, sc->lm, lx, h * 0.98f, h * 0.45f, 0);
    /* 並木 */
    ui_rect(0, h * 0.96f, w, h * 0.05f, sc->p.ink);
    int trees = sc->detail == 0 ? 3 : 8;
    for (int i = 0; i < trees; i++) {
        float x = w * ((float)i + 0.3f) / (float)trees;
        if (fabsf(x - lx) < h * 0.15f) continue;
        round_tree(sc, x, h * 0.99f, h * 0.17f, 0.15f, sc->seed + 1700u + (unsigned)i);
    }
}

/* ------------------------------------------------------------------ */
/* 一枚を描く                                                           */
/* ------------------------------------------------------------------ */

static void setup(Scene *sc, int region, float w, float h, int month, int hour) {
    memset(sc, 0, sizeof *sc);
    sc->w = w;
    sc->h = h;
    sc->seed = (unsigned)region * 977u + 3u;
    sc->detail = w * h > 30000 ? 2 : w * h > 9000 ? 1 : 0;
    sc->month = month;
    sc->season = season_of(month);
    sc->phase = phase_of(hour, month);
    analyze(sc, region);
    palette(sc, region);
    float r = u01(sc->seed + 11);
    switch (sc->phase) {
    case PHASE_MORNING: sc->sunx = w * (0.18f + 0.12f * r); sc->suny = h * 0.3f; break;
    case PHASE_DUSK: sc->sunx = w * (0.2f + 0.15f * r); sc->suny = h * 0.42f; break;
    case PHASE_NIGHT: sc->sunx = w * (0.2f + 0.2f * r); sc->suny = h * 0.18f; break;
    default: sc->sunx = w * (0.62f + 0.2f * r); sc->suny = h * 0.12f; break;
    }
    /* 岬（右の崖）や名所が右にあるときは、日を左に置いて水面のきらめきが隠れないようにする */
    if (sc->terrain == TER_SEA && sc->sunx > w * 0.5f) sc->sunx = w * (0.22f + 0.14f * r);
    sc->dir = sc->sunx > w * 0.5f ? 1.0f : -1.0f;
}

static void paint(Scene *sc) {
    sky(sc);
    switch (sc->terrain) {
    case TER_SEA: scene_sea(sc); break;
    case TER_LAKE: scene_lake(sc); break;
    case TER_CITY: scene_city(sc); break;
    default: scene_mount(sc); break;
    }
    /* 全体にうっすら日の光をかぶせ、空気の厚みを出す */
    if (sc->phase != PHASE_NIGHT)
        ui_glow(sc->sunx, sc->suny, (sc->w > sc->h ? sc->w : sc->h) * 0.9f, alphac(sc->p.glow, 0.12f));
    /* 四すみを少しだけ沈める */
    ui_vgradient(0, sc->h * 0.75f, sc->w, sc->h * 0.25f + 1, alphac(sc->p.ink, 0), alphac(sc->p.ink, 0.18f));
}

/* ------------------------------------------------------------------ */
/* 覚えておく絵                                                         */
/* ------------------------------------------------------------------ */

enum { CACHE_N = 32, BUILD_PER_FRAME = 2 };
typedef struct {
    int used, region, wpx, hpx, variant;
    SDL_Texture *tex;     /* NULL = まだ描いていない */
    Uint64 last;
    double fade_from;     /* 0 = すぐ出す */
    Anchors an;
} Entry;

static Entry cache[CACHE_N];
static Uint64 frame_no;
static int budget = BUILD_PER_FRAME;
static int busy;

void art_frame(void) {
    frame_no++;
    budget = BUILD_PER_FRAME;
    busy = 0;
}

int art_busy(void) { return busy; }

void art_reset(void) {
    for (int i = 0; i < CACHE_N; i++) {
        if (cache[i].tex) SDL_DestroyTexture(cache[i].tex);
        memset(&cache[i], 0, sizeof cache[i]);
    }
}

static Entry *find_or_add(int region, int wpx, int hpx, int variant) {
    Entry *lru = NULL;
    for (int i = 0; i < CACHE_N; i++) {
        Entry *e = &cache[i];
        if (e->used && e->region == region && e->wpx == wpx && e->hpx == hpx && e->variant == variant) return e;
        if (!e->used) { if (!lru || lru->used) lru = e; }
        else if (!lru || (lru->used && e->last < lru->last)) lru = e;
    }
    if (lru->tex) SDL_DestroyTexture(lru->tex);
    memset(lru, 0, sizeof *lru);
    lru->used = 1;
    lru->region = region;
    lru->wpx = wpx;
    lru->hpx = hpx;
    lru->variant = variant;
    return lru;
}

static SDL_Texture *make_target(int w, int h) {
    SDL_Texture *t = SDL_CreateTexture(ui.r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, w, h);
    if (t) SDL_SetTextureBlendMode(t, SDL_BLENDMODE_NONE);
    return t;
}

/* 大きく描いて、半分ずつ縮める（2×2 の平均でふちがなめらかになる） */
static SDL_Texture *bake(Entry *e, float w, float h, int month, int hour) {
    float s0 = ui.scale;
    int k = s0 >= 1.5f ? 2 : 4;
    int W = e->wpx * k, H = e->hpx * k;
    SDL_Texture *big = make_target(W, H);
    if (!big) return NULL;
    SDL_Texture *prev = SDL_GetRenderTarget(ui.r);
    int depth = ui_clip_save();
    SDL_SetRenderTarget(ui.r, big);
    SDL_SetRenderClipRect(ui.r, NULL);
    SDL_SetRenderDrawColor(ui.r, 0, 0, 0, 255);
    SDL_RenderClear(ui.r);
    ui.scale = (float)W / w;   /* 画用紙の倍率（端数の画素もぴったり埋まるように） */
    Scene sc;
    setup(&sc, e->region, w, h, month, hour);
    memset(&e->an, 0, sizeof e->an);
    e->an.hz = -1;
    e->an.seed = sc.seed;
    e->an.night = sc.phase == PHASE_NIGHT;
    e->an.stars = sc.phase == PHASE_NIGHT;
    e->an.birds = (sc.phase == PHASE_DAY || sc.phase == PHASE_MORNING) && sc.detail >= 1;
    sc.an = &e->an;
    paint(&sc);
    ui.scale = s0;
    while (k > 1) {
        W /= 2; H /= 2; k /= 2;
        if (k == 1) { W = e->wpx; H = e->hpx; }
        SDL_Texture *half = make_target(W, H);
        if (!half) break;
        SDL_SetTextureScaleMode(big, SDL_SCALEMODE_LINEAR);
        SDL_SetRenderTarget(ui.r, half);
        SDL_RenderTexture(ui.r, big, NULL, NULL);
        SDL_DestroyTexture(big);
        big = half;
    }
    SDL_SetRenderTarget(ui.r, prev);
    ui_clip_restore(depth);   /* 画面側の切り抜きの四角は SDL が覚えている */
    SDL_SetTextureScaleMode(big, SDL_SCALEMODE_LINEAR);
    SDL_SetTextureBlendMode(big, SDL_BLENDMODE_BLEND);
    return big;
}

/* 動くものを重ねる */
static void overlay(const Entry *e, float x, float y, float w, float h, float t) {
    const Anchors *a = &e->an;
    float big = w > h ? w : h;
    if (a->hz > 0) {
        float hz = y + h * a->hz, gx = x + w * a->glint_x;
        for (int i = 0; i < 9; i++) {
            float tt = (float)(i + 1) / 10.0f;
            float yy = hz + (y + h - hz) * tt * tt + 2;
            float tw = 0.5f + 0.5f * sinf(t * 1.7f + (float)i * 1.9f);
            float len = big * (0.02f + 0.05f * tt) * tw;
            float ox = sinf(t * 0.5f + (float)i) * big * 0.02f;
            ui_line(gx - len / 2 + ox, yy, gx + len / 2 + ox, yy, 1.1f,
                    rgba(0xFF, 0xF8, 0xE8, (Uint8)(40 + 150 * tw * (a->night ? 0.6f : 1.0f))));
        }
    }
    for (int i = 0; i < a->steam_n; i++) {
        float sx = x + w * a->steam[i][0], sy = y + h * a->steam[i][1], sw = a->steam[i][2];
        for (int k = 0; k < 5; k++) {
            float ph = fractf((float)k / 5.0f + t * 0.07f + (float)i * 0.3f);
            float px = sx + sinf(ph * 5 + (float)k + (float)i) * sw * 0.4f;
            float py = sy - ph * sw * 3.2f;
            ui_glow(px, py, sw * (0.35f + ph * 0.9f), rgba(0xFF, 0xFF, 0xFF, (Uint8)(120 * (1 - ph) * (a->night ? 0.5f : 1.0f))));
        }
    }
    if (a->birds) {
        for (int j = 0; j < 3; j++) {
            float bx = x + (fractf(0.15f + t * 0.008f + (float)j * 0.09f) * 1.3f - 0.15f) * w;
            float by = y + h * (0.2f + 0.05f * (float)j) + sinf(t * 0.7f + (float)j) * 3;
            float s = big * 0.012f * (1 - 0.15f * (float)j), flap = sinf(t * 6 + (float)j * 2) * 0.45f;
            Color c = rgba(0x3C, 0x3A, 0x40, 150);
            ui_line(bx - s, by - s * (0.4f + flap), bx, by, 1.0f, c);
            ui_line(bx, by, bx + s, by - s * (0.4f + flap), 1.0f, c);
        }
    }
    if (a->stars) {
        int n = big > 200 ? 22 : 8;
        for (int i = 0; i < n; i++) {
            float sx = x + w * u01(a->seed + 2000u + (unsigned)i), sy = y + h * 0.45f * u01(a->seed + 2100u + (unsigned)i);
            float tw = 0.55f + 0.45f * sinf(t * (1.3f + 0.4f * u01(a->seed + 2200u + (unsigned)i)) + (float)i);
            ui_circle(sx, sy, 0.6f + 0.6f * u01(a->seed + 2300u + (unsigned)i), rgba(0xF4, 0xF1, 0xE6, (Uint8)(80 + 150 * tw)));
        }
    }
    if (a->beam) {
        float bx = x + w * a->beam_x, by = y + h * a->beam_y;
        float ang = 3.14159f + sinf(t * 0.5f) * 0.9f, len = big * 0.7f, spread = 0.09f;
        float pts[6] = {bx, by, bx + cosf(ang - spread) * len, by + sinf(ang - spread) * len * 0.35f,
                        bx + cosf(ang + spread) * len, by + sinf(ang + spread) * len * 0.35f};
        ui_poly(pts, 3, rgba(0xFF, 0xE6, 0xA8, 34));
        ui_glow(bx, by, big * 0.05f, rgba(0xFF, 0xEC, 0xB8, 200));
    }
}

void art_draw(float x, float y, float w, float h, int region, float t, int month, int hour) {
    if (w <= 2 || h <= 2) return;
    int season = season_of(month), phase = phase_of(hour, month);
    int variant = season * 4 + phase;
    int wpx = (int)ceilf(w * ui.scale), hpx = (int)ceilf(h * ui.scale);
    Entry *e = find_or_add(region, wpx, hpx, variant);
    e->last = frame_no;
    if (!e->tex) {
        if (budget > 0) {
            budget--;
            /* 前のフレームで待たせていたら、ふわっと出す */
            int waited = e->fade_from < 0;
            e->tex = bake(e, w, h, month, hour);
            e->fade_from = waited ? ui.now : 0;
        } else {
            e->fade_from = -1;
        }
    }
    float X = SDL_roundf(x * ui.scale), Y = SDL_roundf(y * ui.scale);
    float fade = 1;
    if (!e->tex || e->fade_from > 0) {
        /* まだのあいだは、同じ色合いの空と地面だけ */
        Scene sc;
        setup(&sc, region, w, h, month, hour);
        ui_vgradient(x, y, w, h * 0.6f, sc.p.sky0, sc.p.sky1);
        ui_vgradient(x, y + h * 0.6f, w, h * 0.4f + 1, sc.p.mid, sc.p.near);
        busy = 1;
        if (!e->tex) return;
        fade = (float)((ui.now - e->fade_from) / 0.35);
        if (fade >= 1) { fade = 1; e->fade_from = 0; }
    }
    SDL_FRect dst = {X, Y, (float)e->wpx, (float)e->hpx};
    if (ui.th.dark) SDL_SetTextureColorMod(e->tex, 205, 200, 196);
    else SDL_SetTextureColorMod(e->tex, 255, 255, 255);
    SDL_SetTextureAlphaMod(e->tex, (Uint8)(255 * fade));
    SDL_RenderTexture(ui.r, e->tex, NULL, &dst);
    overlay(e, x, y, w, h, t);
}

int art_kind(int region) {
    Scene sc;
    setup(&sc, region, 300, 150, 12, 10);
    return sc.terrain * 16 + sc.lm;
}
