/* 旅さき（C 版）— 画面と動き
 *
 * SDL3 の「main callbacks」（SDL_AppInit / SDL_AppEvent / SDL_AppIterate /
 * SDL_AppQuit）で書いています。iPhone・Android・パソコンで同じコードが動きます。
 *
 * 画面は3つのタブ（さがす・保存した旅・設定）。各タブが画面を積み重ねて持ち、
 * 右からすべり込む iPhone の動きで行き来します。 */
#define SDL_MAIN_USE_CALLBACKS 1
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "engine.h"
#include "text.h"
#include "ui.h"
#include "art.h"

#define APP_VERSION "1.0.0"

/* ------------------------------------------------------------------ */
/* 状態                                                                */
/* ------------------------------------------------------------------ */

enum { SCR_HOME, SCR_RESULTS, SCR_DETAIL, SCR_ORIGIN, SCR_SAVED, SCR_SETTINGS, SCR_CREDITS, SCR_ABOUT_AI };
enum { TAB_SEARCH, TAB_SAVED, TAB_SETTINGS, TAB_COUNT };

typedef struct {
    int type;
    float scroll, vel, content_h;
    float drag_scroll;            /* 引っぱり始めたときの位置 */
    int region, days, origin;     /* SCR_DETAIL */
    int transport, people;        /* SCR_DETAIL: 移動手段と人数（費用の目安に使う） */
    uint32_t genres;
    Plan plan;
} Screen;

#define STACK_MAX 8
typedef struct { Screen s[STACK_MAX]; int depth; } Stack;

#define SAVED_MAX 60

/* 押した所から広がる波紋 */
typedef struct { unsigned id; double t0; float lx, ly; } Ripple;
#define RIPPLE_MAX 6
typedef struct {
    char region_id[48];
    int days, origin;
    uint32_t genres;
    char date[16];
} SavedTrip;

static struct {
    SDL_Window *win;
    SDL_Renderer *ren;
    Stack tabs[TAB_COUNT];
    int tab;

    /* 画面の切り替え */
    int anim;                     /* 0 なし、1 進む、-1 戻る */
    double anim_start;
    Screen anim_from;             /* 戻るとき、消えていく画面 */

    /* さがす */
    char query[512];
    char composing[128];          /* 変換中の文字 */
    int focused;
    float field_x, field_y, field_w, field_h;   /* 入力欄の場所（いまの画面） */
    uint32_t genres;
    int days, origin;
    Result result;
    Result featured;              /* ホームの「この時期のおすすめ」 */
    int featured_key;
    int month, day, year;
    /* 旅の条件（前のウェブ版と同じ項目） */
    int trip_day;                 /* 0 今日、1 明日、2 今度の土曜、3 今度の日曜 */
    int people;                   /* 1〜6（6 = 6人以上） */
    int budget;                   /* ひとりの予算（円）。0 = おまかせ */
    int transport;                /* TR_* */
    int mix;                      /* MIX_* */
    uint32_t purposes;            /* 旅の目的（PU_*） */
    float mix_thumb;
    int more_open;                /* こだわりを開いている */
    float more_t, more_h, form_h;
    float cta_inline_y;           /* ホームのボタンの位置（画面の上から） */
    int float_cta;                /* ボタンが画面の下に隠れているので、下に浮かべている */

    /* 設定 */
    int theme_mode;               /* 0 端末に合わせる、1 明るい、2 暗い */
    int text_large;
    int reduce_motion;            /* 1 = 動きをへらす */

    /* 動き */
    int hour;                     /* いまの時（景色の太陽の位置） */
    double last_input;            /* 最後に触った時刻 */
    double amb_t;                 /* 景色の時計（動いている間だけ進む） */
    float frame_dt;
    double fx_until;              /* この時刻までは描き続ける */
    double home_enter;            /* ホームが出てきた時刻（登場の動き） */
    Ripple ripples[RIPPLE_MAX];
    float days_thumb;             /* 日程の札のつまみの位置 */
    uint32_t chip_anim_bit;       /* 色が満ちていく気分の札 */
    double chip_anim_t;
    float chip_anim_lx, chip_anim_ly;
    double tab_t;                 /* タブを選んだ時刻（アイコンが跳ねる） */
    int cond_open;                /* 条件のバーを開いている */
    float cond_t;                 /* 開き具合 0〜1 */
    /* 試験の自動操作が押す場所 */
    float chip_x[GENRE_COUNT], chip_y[GENRE_COUNT];
    float cta_x, cta_y, cta_w, cta_h;
    float cond_x, cond_y, cond_w, cond_h;

    SavedTrip saved[SAVED_MAX];
    int saved_count;

    /* 指の速さ */
    float vel_y;
    double last_move_t;
    float last_move_y;

    double last_frame;
    int frames;
    int dirty;
    char pref_path[512];
} A;

/* ------------------------------------------------------------------ */
/* 保存（端末の中だけ）                                                 */
/* ------------------------------------------------------------------ */

static void prefs_file(char *out, size_t n) { SDL_snprintf(out, n, "%sprefs.txt", A.pref_path); }

static void save_prefs(void) {
    char path[600];
    prefs_file(path, sizeof path);
    SDL_IOStream *io = SDL_IOFromFile(path, "w");
    if (!io) return;
    SDL_IOprintf(io, "theme=%d\ntext=%d\nmotion=%d\norigin=%d\ndays=%d\ngenres=%u\n", A.theme_mode, A.text_large,
                 A.reduce_motion, A.origin, A.days, (unsigned)A.genres);
    SDL_IOprintf(io, "people=%d\nbudget=%d\ntransport=%d\nmix=%d\npurposes=%u\n", A.people, A.budget, A.transport,
                 A.mix, (unsigned)A.purposes);
    for (int i = 0; i < A.saved_count; i++) {
        SavedTrip *t = &A.saved[i];
        SDL_IOprintf(io, "saved=%s\t%d\t%d\t%u\t%s\n", t->region_id, t->days, t->origin, (unsigned)t->genres, t->date);
    }
    SDL_CloseIO(io);
}

static void load_prefs(void) {
    char path[600];
    prefs_file(path, sizeof path);
    size_t size = 0;
    char *data = SDL_LoadFile(path, &size);
    if (!data) return;
    char *save = NULL;
    for (char *line = SDL_strtok_r(data, "\n", &save); line; line = SDL_strtok_r(NULL, "\n", &save)) {
        unsigned u;
        int v;
        if (sscanf(line, "theme=%d", &v) == 1) A.theme_mode = v;
        else if (sscanf(line, "text=%d", &v) == 1) A.text_large = v;
        else if (sscanf(line, "motion=%d", &v) == 1) A.reduce_motion = v ? 1 : 0;
        else if (sscanf(line, "origin=%d", &v) == 1 && v >= 0 && v < ORIGIN_COUNT) A.origin = v;
        else if (sscanf(line, "days=%d", &v) == 1 && v >= 1 && v <= 3) A.days = v;
        else if (sscanf(line, "genres=%u", &u) == 1) A.genres = u;
        else if (sscanf(line, "people=%d", &v) == 1 && v >= 1 && v <= 6) A.people = v;
        else if (sscanf(line, "budget=%d", &v) == 1 && v >= 0 && v <= 200000) A.budget = v;
        else if (sscanf(line, "transport=%d", &v) == 1 && v >= 0 && v < TR_COUNT) A.transport = v;
        else if (sscanf(line, "mix=%d", &v) == 1 && v >= 0 && v <= 2) A.mix = v;
        else if (sscanf(line, "purposes=%u", &u) == 1) A.purposes = u;
        else if (SDL_strncmp(line, "saved=", 6) == 0 && A.saved_count < SAVED_MAX) {
            SavedTrip t;
            SDL_zero(t);
            if (sscanf(line + 6, "%47[^\t]\t%d\t%d\t%u\t%15s", t.region_id, &t.days, &t.origin, &u, t.date) >= 4) {
                t.genres = u;
                A.saved[A.saved_count++] = t;
            }
        }
    }
    SDL_free(data);
}

static int region_by_id(const char *id) {
    for (int i = 0; i < REGION_COUNT; i++) if (SDL_strcmp(REGIONS[i].id, id) == 0) return i;
    return -1;
}

static int saved_index(int region, int days, int origin) {
    for (int i = 0; i < A.saved_count; i++)
        if (SDL_strcmp(A.saved[i].region_id, REGIONS[region].id) == 0 && A.saved[i].days == days &&
            A.saved[i].origin == origin)
            return i;
    return -1;
}

static void toggle_saved(const Screen *s) {
    int i = saved_index(s->region, s->days, s->origin);
    if (i >= 0) {
        SDL_memmove(&A.saved[i], &A.saved[i + 1], sizeof A.saved[0] * (size_t)(A.saved_count - i - 1));
        A.saved_count--;
    } else {
        if (A.saved_count >= SAVED_MAX) A.saved_count = SAVED_MAX - 1;
        SDL_memmove(&A.saved[1], &A.saved[0], sizeof A.saved[0] * (size_t)A.saved_count);
        SavedTrip *t = &A.saved[0];
        SDL_zerop(t);
        SDL_snprintf(t->region_id, sizeof t->region_id, "%s", REGIONS[s->region].id);
        t->days = s->days;
        t->origin = s->origin;
        t->genres = s->genres;
        SDL_snprintf(t->date, sizeof t->date, "%d/%d", A.month, A.day);
        A.saved_count++;
    }
    save_prefs();
}

/* ------------------------------------------------------------------ */
/* 画面の積み重ね                                                       */
/* ------------------------------------------------------------------ */

#define ANIM_SEC 0.34

static Stack *cur_stack(void) { return &A.tabs[A.tab]; }
static Screen *top(void) { Stack *st = cur_stack(); return &st->s[st->depth - 1]; }

static Screen *push(int type) {
    Stack *st = cur_stack();
    if (st->depth >= STACK_MAX) return top();
    Screen *s = &st->s[st->depth++];
    SDL_zerop(s);
    s->type = type;
    A.anim = 1;
    A.anim_start = ui.now;
    return s;
}

static void pop(void) {
    Stack *st = cur_stack();
    if (st->depth <= 1) return;
    A.anim_from = st->s[st->depth - 1];
    st->depth--;
    A.anim = -1;
    A.anim_start = ui.now;
}

static void open_detail(int region, int days, int origin, uint32_t genres) {
    Screen *s = push(SCR_DETAIL);
    s->region = region;
    s->days = days;
    s->origin = origin;
    s->genres = genres;
    s->transport = A.transport;
    s->people = A.people;
    engine_plan_by(region, days, origin, genres, s->transport, &s->plan);
}

static void blur_field(void) {
    if (A.focused) {
        A.focused = 0;
        A.composing[0] = 0;
        SDL_StopTextInput(A.win);
    }
}

/* 旅の目的（前のウェブ版の「旅の目的」） */
enum { PU_DATE = 1 << 0, PU_RELAX = 1 << 1, PU_ACTIVE = 1 << 2, PU_KIDS = 1 << 3, PU_LEARN = 1 << 4 };
static const char *const PURPOSE_LABELS[5] = {"デート", "のんびり", "アクティブに動く", "子どもと", "学び"};

static uint32_t purpose_genres(uint32_t pu) {
    uint32_t g = 0;
    if (pu & PU_DATE) g |= G_VIEW;
    if (pu & PU_RELAX) g |= G_ONSEN;
    if (pu & PU_ACTIVE) g |= G_NATURE;
    if (pu & PU_KIDS) g |= G_FAMILY;
    if (pu & PU_LEARN) g |= G_HISTORY;
    return g;
}

static int days_in_month(int y, int m) {
    static const int dm[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (m == 2 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0)) return 29;
    return dm[(m - 1) % 12];
}

/* 出かける日: 0 今日、1 明日、2 今度の土曜、3 今度の日曜（今日・明日と重なるときは次の週） */
static void trip_date(int which, int *month, int *day, int *wday) {
    int y = A.year ? A.year : 2026, m = A.month, d = A.day;
    int w = SDL_GetDayOfWeek(y, m, d);
    if (w < 0) w = 0;
    int add = which == 1 ? 1 : which == 2 ? (6 - w + 7) % 7 : which == 3 ? (7 - w) % 7 : 0;
    if (which >= 2 && add < 2) add += 7;   /* 今日・明日と重なるなら、次の週末 */
    for (int i = 0; i < add; i++) {
        if (++d > days_in_month(y, m)) { d = 1; if (++m > 12) { m = 1; y++; } }
    }
    if (month) *month = m;
    if (day) *day = d;
    if (wday) *wday = (w + add) % 7;
}

static void run_search(void) {
    blur_field();
    Query q;
    SDL_zero(q);
    SDL_snprintf(q.text, sizeof q.text, "%s", A.query);
    q.genres = A.genres | purpose_genres(A.purposes);
    q.days = A.days;
    q.origin = A.origin;
    trip_date(A.trip_day, &q.month, &q.day, NULL);
    q.people = A.people;
    q.budget = A.budget;
    q.transport = A.transport;
    q.mix = A.mix;
    engine_suggest(&q, &A.result);
    push(SCR_RESULTS);
}

static void refresh_featured(void) {
    int key = A.origin * 10 + A.days;
    if (key == A.featured_key) return;
    A.featured_key = key;
    Query q;
    SDL_zero(q);
    q.days = A.days;
    q.origin = A.origin;
    q.month = A.month;
    q.day = A.day;
    engine_suggest(&q, &A.featured);
}

/* ----------------------------------------------------------------------
 * 配色: 初代の「iPhone App 1」（生成りの地・白いカード・テラコッタ）。
 * 文字はどの地の上でも 4.5:1 以上（ボタンの白い字も）になるよう、
 * app1 の色を少しだけ濃くしています。名前（blue など）は元のまま。
 * ---------------------------------------------------------------------- */
static void app1_theme(void) {
    Theme *t = &ui.th;
    if (!t->dark) {
        t->bg         = rgba(0xFA, 0xF8, 0xF4, 255); /* 生成り */
        t->card       = rgba(0xFF, 0xFF, 0xFF, 255);
        t->card_press = rgba(0xF4, 0xEE, 0xE3, 255);
        t->fill       = rgba(0xF4, 0xEE, 0xE3, 255);
        t->label      = rgba(0x24, 0x1F, 0x18, 255); /* 地で 15.4:1 */
        t->label2     = rgba(0x6B, 0x62, 0x56, 255); /* 5.7:1 */
        t->label3     = rgba(0x77, 0x6B, 0x5C, 255); /* 4.9:1 */
        t->sep        = rgba(0xEC, 0xE4, 0xD7, 255);
        t->blue       = rgba(0xBD, 0x56, 0x34, 255); /* テラコッタ（白い字 4.6:1） */
        t->blue_text  = rgba(0xB0, 0x4E, 0x2D, 255); /* 地で 5.0:1 */
        t->blue_soft  = rgba(0xFB, 0xEC, 0xE2, 255);
        t->on_blue    = rgba(0xFF, 0xFF, 0xFF, 255);
        t->green      = rgba(0x5E, 0x7B, 0x5C, 255);
        t->orange     = rgba(0xB7, 0x79, 0x3F, 255);
        t->purple     = rgba(0x7A, 0x5C, 0x8E, 255);
        t->red        = rgba(0xB3, 0x26, 0x1E, 255);
        t->bar        = rgba(0xFA, 0xF8, 0xF4, 255);
    } else {
        t->bg         = rgba(0x15, 0x12, 0x0E, 255);
        t->card       = rgba(0x21, 0x1C, 0x17, 255);
        t->card_press = rgba(0x2E, 0x27, 0x20, 255);
        t->fill       = rgba(0x2A, 0x24, 0x1D, 255);
        t->label      = rgba(0xF3, 0xED, 0xE4, 255);
        t->label2     = rgba(0xC2, 0xB6, 0xA4, 255);
        t->label3     = rgba(0xA2, 0x95, 0x7F, 255);
        t->sep        = rgba(0x3A, 0x32, 0x29, 255);
        t->blue       = rgba(0xBD, 0x56, 0x34, 255);
        t->blue_text  = rgba(0xF0, 0xA0, 0x7E, 255);
        t->blue_soft  = rgba(0x3A, 0x22, 0x19, 255);
        t->on_blue    = rgba(0xFF, 0xFF, 0xFF, 255);
        t->green      = rgba(0x8F, 0xC0, 0xA0, 255);
        t->orange     = rgba(0xE2, 0xA1, 0x5A, 255);
        t->purple     = rgba(0xC3, 0xA6, 0xE0, 255);
        t->red        = rgba(0xF1, 0x7A, 0x6E, 255);
        t->bar        = rgba(0x15, 0x12, 0x0E, 255);
    }
}

static void apply_theme(void) {
    int dark = A.theme_mode == 2 || (A.theme_mode == 0 && SDL_GetSystemTheme() == SDL_SYSTEM_THEME_DARK);
    const char *force = SDL_getenv("TABISAKI_DARK");
    if (force) dark = SDL_atoi(force);
    ui_set_theme(dark);
    ui.text_zoom = A.text_large ? 1.15f : 1.0f;
    app1_theme();
}

/* ------------------------------------------------------------------ */
/* 共通の部品                                                           */
/* ------------------------------------------------------------------ */

static float OX;                  /* 画面の左端（切り替えの動きでずらす） */
#define M 16.0f                   /* 左右の余白 */
#define NAV_H 44.0f
#define TAB_H 49.0f

static float left(void) { return OX + M + ui.safe_left; }
static float inner_w(void) { return ui.w - 2 * M - ui.safe_left - ui.safe_right; }
static float content_top(void) { return ui.safe_top + NAV_H; }
static float tabbar_top(void) { return ui.h - TAB_H - ui.safe_bottom; }

static Color pressed_card(int p) { return p ? ui.th.card_press : ui.th.card; }

/* 大きな見出し（iPhone の Large Title） */
static float large_title(float y, const char *title, const char *sub) {
    text_draw(FONT_BOLD, 32, left(), y, ui.th.label, title, -1);
    y += 46;
    if (sub && *sub) {
        float h = text_draw_wrapped(FONT_REGULAR, fs(15), left(), y, inner_w(), fs(15) * 1.5f, ui.th.label2, sub, 3, 1);
        y += h;
    }
    return y + 10;
}

/* 小さな見出し（カードの上） */
static float section(float y, const char *title) {
    y += 18;
    text_draw(FONT_BOLD, fs(13), left() + 4, y, ui.th.label2, title, -1);
    return y + fs(13) * 1.45f + 6;
}

/* 注意書き（カードの下） */
static float footnote(float y, const char *text) {
    y += 8;
    float h = text_draw_wrapped(FONT_REGULAR, fs(13), left() + 4, y, inner_w() - 8, fs(13) * 1.55f, ui.th.label2, text, 0, 1);
    return y + h + 4;
}

/* 一覧の1行。戻り値: 押した */
static int list_row(float x, float y, float w, float h, const char *title, const char *value, int chevron,
                    int checked, int first, int last) {
    int p = ui_pressed(x, y, w, h);
    float r = 12;
    Color bg = pressed_card(p);
    if (first && last) ui_rrect(x, y, w, h, r, bg);
    else if (first) { ui_rrect(x, y, w, h, r, bg); ui_rect(x, y + h - r, w, r, bg); }
    else if (last) { ui_rrect(x, y, w, h, r, bg); ui_rect(x, y, w, r, bg); }
    else ui_rect(x, y, w, h, bg);
    float ty = y + (h - text_line_height(fs(17))) / 2;
    text_draw(FONT_REGULAR, fs(17), x + 16, ty, ui.th.label, title, -1);
    float rx = x + w - 16;
    if (chevron) { ui_icon(ICON_CHEVRON_R, rx - 12, y + h / 2 - 7, 14, ui.th.label3); rx -= 22; }
    if (checked) { ui_icon(ICON_CHECK, rx - 18, y + h / 2 - 9, 18, ui.th.blue_text); rx -= 26; }
    if (value) text_draw_right(FONT_REGULAR, fs(17), rx, ty, ui.th.label2, value);
    if (!last) ui_hairline(x + 16, y + h - 1.0f / ui.scale, w - 16, ui.th.sep);
    return ui_hit(x, y, w, h);
}

/* 白いボタン（2番目の操作） */
static int secondary_button(float x, float y, float w, const char *label, int icon, int active) {
    float h = 50;
    int p = ui_pressed(x, y, w, h);
    ui_rrect(x, y, w, h, 14, active ? ui.th.blue_soft : pressed_card(p));
    float tw = text_width(FONT_BOLD, fs(17), label, -1);
    float iw = icon >= 0 ? 26 : 0;
    float tx = x + (w - tw - iw) / 2;
    if (icon >= 0) ui_icon(icon, tx, y + h / 2 - 10, 20, ui.th.blue_text);
    text_draw(FONT_BOLD, fs(17), tx + iw, y + (h - text_line_height(fs(17))) / 2, ui.th.blue_text, label, -1);
    return ui_hit(x, y, w, h);
}

/* 小さな札（理由など。押せない） */
static float tag(float x, float y, const char *label, Color bg, Color fg) {
    float w = text_width(FONT_BOLD, fs(12), label, -1) + 18;
    float h = fs(12) * 1.45f + 8;
    ui_rrect(x, y, w, h, h / 2, bg);
    text_draw(FONT_BOLD, fs(12), x + 9, y + 4, fg, label, -1);
    return w;
}

static float tag_row(float x, float y, float max_w, const char *const *labels, int n, Color bg, Color fg) {
    float cx = x, h = fs(12) * 1.45f + 8;
    float rows = 1;
    for (int i = 0; i < n; i++) {
        float w = text_width(FONT_BOLD, fs(12), labels[i], -1) + 18;
        if (cx + w > x + max_w && cx > x) { cx = x; y += h + 6; rows++; }
        cx += tag(cx, y, labels[i], bg, fg) + 6;
    }
    return rows * h + (rows - 1) * 6;
}

static void days_label(int days, char *buf, size_t n) {
    SDL_snprintf(buf, n, "%s", days == 1 ? "日帰り" : days == 2 ? "1泊2日" : "2泊3日");
}

static void genres_label(uint32_t g, char *buf, size_t n) {
    buf[0] = 0;
    for (int i = 0; i < GENRE_COUNT; i++)
        if (g & GENRES[i].bit) {
            if (buf[0]) SDL_strlcat(buf, "・", n);
            SDL_strlcat(buf, GENRES[i].label, n);
        }
}

static void spot_names(const Region *rg, char *buf, size_t n, int max) {
    buf[0] = 0;
    for (int k = 0; k < rg->count && k < max; k++) {
        if (buf[0]) SDL_strlcat(buf, "、", n);
        SDL_strlcat(buf, SPOTS[rg->first + k].name, n);
    }
}

static void hhmm(int min, char *buf, size_t n) { SDL_snprintf(buf, n, "%d:%02d", min / 60, min % 60); }

/* ------------------------------------------------------------------ */
/* 動きの部品（波紋・登場・景色の時計）                                  */
/* ------------------------------------------------------------------ */

#define AMBIENT_IDLE 14.0         /* 触らずにこの秒数たったら、景色の動きを止める（電池のため） */
#define RIPPLE_SEC 0.55
#define REVEAL_SEC 0.55

static int motion_on(void) { return !A.reduce_motion; }
static float clamp01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
static float ease3(float t) { t = clamp01(t); return 1 - (1 - t) * (1 - t) * (1 - t); }
static float smooth(float t) { t = clamp01(t); return t * t * (3 - 2 * t); }

/* この秒数のあいだは、画面を描き続ける */
static void fx_keep(double sec) {
    double u = ui.now + sec;
    if (u > A.fx_until) A.fx_until = u;
}

/* ホームが見えていて、少し前に触った → 景色を動かす */
static int ambient_active(void) {
    return motion_on() && A.tab == TAB_SEARCH && !A.anim && top()->type == SCR_HOME &&
           ui.now - A.last_input < AMBIENT_IDLE;
}

static unsigned fx_id(const char *s, int k) {
    unsigned h = 2166136261u ^ (unsigned)k;
    while (*s) { h ^= (unsigned char)*s++; h *= 16777619u; }
    return h ? h : 1;
}

/* 押した所から広がる波紋。lx, ly は部品の左上からの位置 */
static void ripple_start(unsigned id, float lx, float ly) {
    if (!motion_on()) return;
    int slot = 0;
    for (int i = 1; i < RIPPLE_MAX; i++)
        if (A.ripples[i].t0 < A.ripples[slot].t0) slot = i;
    A.ripples[slot].id = id;
    A.ripples[slot].t0 = ui.now;
    A.ripples[slot].lx = lx;
    A.ripples[slot].ly = ly;
    fx_keep(RIPPLE_SEC);
}

/* 部品の地を描いたあと・文字の前に呼ぶ。角は under（部品の下の色）で丸く切り抜く */
static void ripple_draw(unsigned id, float x, float y, float w, float h, float r, Color under, Color tint) {
    for (int i = 0; i < RIPPLE_MAX; i++) {
        Ripple *rp = &A.ripples[i];
        if (rp->id != id) continue;
        float t = (float)((ui.now - rp->t0) / RIPPLE_SEC);
        if (t < 0 || t >= 1) continue;
        float maxr = SDL_sqrtf(w * w + h * h);
        ui_clip(x, y, w, h);
        ui_circle(x + rp->lx, y + rp->ly, 8 + maxr * ease3(t), color_alpha(tint, 0.20f * (1 - t)));
        ui_clip_end();
        ui_round_mask(x, y, w, h, r, under);
    }
}

/* 押したか（押したら波紋も出す） */
static int hit_fx(unsigned id, float x, float y, float w, float h) {
    if (!ui_hit(x, y, w, h)) return 0;
    ripple_start(id, ui.tx - x, ui.ty - y);
    return 1;
}

/* 登場の動き: 0（まだ）→ 1（出そろった）。delay は秒 */
static float reveal(float delay) {
    if (!motion_on()) return 1;
    return ease3((float)((ui.now - A.home_enter - delay) / REVEAL_SEC));
}

/* 登場の途中なら、描いた範囲に地の色を薄くかぶせる（ふわっと出る） */
static void reveal_veil(float e, float x, float y, float w, float h) {
    if (e >= 1) return;
    ui_rect(x - 12, y - 12, w + 24, h + 24, color_alpha(ui.th.bg, 1 - e));
}

/* ------------------------------------------------------------------ */
/* カードの絵（おすすめの写真の代わりに、C で描く小さな風景）              */
/* ------------------------------------------------------------------ */

static Color hexc(unsigned v) { return rgba((Uint8)(v >> 16), (Uint8)(v >> 8), (Uint8)v, 255); }

/* カードの影（app1 と同じ、茶色を帯びた薄い影）。lift は浮かせる高さ */
static void card_shadow(float x, float y, float w, float h, float lift, float k) {
    Color c = ui.th.dark ? rgba(0, 0, 0, (Uint8)(140 * k)) : rgba(0x3C, 0x2A, 0x16, (Uint8)(26 * k));
    ui_soft_shadow(x + 4, y + lift, w - 8, h - lift * 0.5f, 6 + lift * 1.6f, c);
}

/* エリアの絵。app1 の写真の色合い（青緑・夕焼け・空色・若葉）を、気分から選んで描く。
 * 海なら波、温泉なら湯けむり、歴史なら塔、街なら街並み、それ以外は山と木立。 */
static void draw_postcard(float x, float y, float w, float h, int region) {
    art_draw(x, y, w, h, region, (float)A.amb_t, A.month, A.hour);
}

/* 字の間を空けて書く（app1 の地名「箱 根」の組み方） */
static float spaced_text(int font, float size, float x, float y, Color c, const char *s, float gap) {
    while (*s) {
        int len;
        utf8_next(s, &len);
        x = text_draw(font, size, x, y, c, s, len) + gap;
        s += len;
    }
    return x - gap;
}

static float spaced_width(int font, float size, const char *s, float gap) {
    float w = 0;
    int n = 0;
    while (*s) {
        int len;
        utf8_next(s, &len);
        w += text_width(font, size, s, len);
        s += len;
        n++;
    }
    return w + gap * (float)(n > 0 ? n - 1 : 0);
}

/* ------------------------------------------------------------------ */
/* 画面: さがす（ホーム）。初代の「iPhone App 1」の見た目にそろえる        */
/* ------------------------------------------------------------------ */

/* 気分の札の目印の色（app1 の札の点） */
static Color genre_color(uint32_t bit) {
    switch (bit) {
    case G_ONSEN: return ui.th.blue;
    case G_NATURE: return ui.th.green;
    case G_HISTORY: return ui.th.purple;
    case G_SEA: return ui.th.dark ? hexc(0x86A3C2) : hexc(0x5F7C9B);
    case G_FOOD: return ui.th.orange;
    case G_ART: return ui.th.purple;
    case G_VIEW: return ui.th.green;
    case G_FAMILY: return ui.th.orange;
    default: return ui.th.label3;
    }
}

/* 季節の入力の例 */
static int season_examples(const char **out) {
    int m = A.month;
    if (m == 12 || m <= 2) { out[0] = "雪見の露天風呂"; out[1] = "冬の夜景と港町"; out[2] = "温泉でのんびり"; }
    else if (m <= 5) { out[0] = "桜と城下町"; out[1] = "花畑を歩く"; out[2] = "温泉でのんびり"; }
    else if (m <= 8) { out[0] = "海と古い町並み"; out[1] = "涼しい高原へ"; out[2] = "子どもと水族館"; }
    else { out[0] = "紅葉と寺社"; out[1] = "秋の味覚めぐり"; out[2] = "温泉でのんびり"; }
    return 3;
}

/* 入力欄（白い地にうすいふち）。変換の候補の位置・押せる範囲は前と同じ扱い。
 * 何も書いていないときは、季節の例の文が1文字ずつ打たれていく（書けることの示唆）。 */
static float search_field(float x, float y, float w) {
    float h = 56, r = 15;
    int p = ui_pressed(x, y, w, h);
    if (A.focused) {
        float br = motion_on() ? 0.55f + 0.45f * SDL_sinf((float)ui.now * 3.2f) : 1;
        ui_glow(x + w / 2, y + h / 2, w * 0.6f, color_alpha(ui.th.blue, 0.10f * br));
        ui_rrect(x - 1.5f, y - 1.5f, w + 3, h + 3, r + 1.5f, ui.th.blue_text);
        ui_rrect(x, y, w, h, r, ui.th.card);
    } else {
        card_shadow(x, y, w, h, 3, 0.7f);
        ui_rrect(x, y, w, h, r, ui.th.sep);
        ui_rrect(x + 1, y + 1, w - 2, h - 2, r - 1, p ? ui.th.card_press : ui.th.card);
    }
    ui_icon(ICON_SEARCH, x + 14, y + h / 2 - 9, 18, A.focused ? ui.th.blue_text : ui.th.label3);
    float tx = x + 42, ty = y + (h - text_line_height(fs(16))) / 2;
    float maxw = w - 42 - 40;
    if (!A.query[0] && !A.composing[0]) {
        const char *ex[3];
        int n = season_examples(ex);
        char ph[160];
        if (!A.focused && ambient_active()) {
            float cyc = 3.6f;
            int idx = (int)(A.amb_t / cyc) % n;
            float ph_t = (float)SDL_fmod(A.amb_t, cyc);
            int want = (int)(ph_t / 0.09f), chars = 0;
            char *o = ph + SDL_snprintf(ph, sizeof ph, "例：");
            for (const char *s = ex[idx]; *s && chars < want; chars++) {
                int len;
                utf8_next(s, &len);
                SDL_memcpy(o, s, (size_t)len);
                o += len;
                s += len;
            }
            *o = 0;
            float ex_end = text_draw(FONT_REGULAR, fs(16), tx, ty, ui.th.label3, ph, -1);
            if (fmod(ui.now, 0.8) < 0.45) ui_rect(ex_end + 1, ty + 4, 1.5f, text_line_height(fs(16)) - 8, ui.th.label3);
        } else {
            SDL_snprintf(ph, sizeof ph, "例：%s", ex[0]);
            text_draw(FONT_REGULAR, fs(16), tx, ty, ui.th.label3, ph, -1);
        }
    } else {
        /* はみ出すときは後ろを見せる */
        char shown[700];
        SDL_snprintf(shown, sizeof shown, "%s%s", A.query, A.composing);
        const char *s = shown;
        while (text_width(FONT_REGULAR, fs(16), s, -1) > maxw && *s) {
            int len;
            utf8_next(s, &len);
            s += len;
        }
        float ex = text_draw(FONT_REGULAR, fs(16), tx, ty, ui.th.label, s, -1);
        if (A.composing[0]) {
            float cw = text_width(FONT_REGULAR, fs(16), A.composing, -1);
            ui_rect(ex - cw, ty + text_line_height(fs(16)) - 3, cw, 1.5f, ui.th.label);
        }
        if (A.focused && fmod(ui.now, 1.0) < 0.55)
            ui_rect(ex + 1, ty + 3, 2, text_line_height(fs(16)) - 6, ui.th.blue_text);
        if (A.query[0]) {
            ui_circle(x + w - 22, y + h / 2, 9, ui.th.label3);
            ui_icon(ICON_CLOSE, x + w - 28, y + h / 2 - 6, 12, ui.th.card);
            if (ui_hit(x + w - 42, y, 42, h)) { A.query[0] = 0; A.composing[0] = 0; }
        }
    }
    if (A.focused && !A.query[0] && fmod(ui.now, 1.0) < 0.55)
        ui_rect(tx, ty + 3, 2, text_line_height(fs(16)) - 6, ui.th.blue_text);
    if (ui_hit(x, y, w - (A.query[0] ? 42 : 0), h) && !A.focused) {
        A.focused = 1;
        SDL_StartTextInput(A.win);
    }
    A.field_x = x; A.field_y = y; A.field_w = w; A.field_h = h;
    if (A.focused) {
        /* 変換の候補を入力欄の下に出す（ウィンドウの座標で渡す） */
        int pw = 0, ph = 0, ww = 0, wh = 0;
        SDL_GetWindowSizeInPixels(A.win, &pw, &ph);
        SDL_GetWindowSize(A.win, &ww, &wh);
        float k = pw > 0 ? ui.scale * (float)ww / (float)pw : 1.0f;
        SDL_Rect area = {(int)(x * k), (int)(y * k), (int)(w * k), (int)(h * k)};
        SDL_SetTextInputArea(A.win, &area, 0);
    }
    return y + h;
}

/* 切り替えの札。つまみが、選んだ所へすべって動く（anim は位置を覚える場所） */
static int segmented_anim(float x, float y, float w, const char *const *labels, int n, int *sel, float *anim, Color track) {
    float h = 34;
    ui_rrect(x, y, w, h, 10, track);
    float sw = (w - 4) / (float)n;
    float target = (float)*sel;
    if (anim) {
        if (!motion_on() || *anim < 0) *anim = target;
        float d = target - *anim;
        *anim += d * (1 - SDL_expf(-A.frame_dt * 16));
        if (SDL_fabsf(d) > 0.004f) fx_keep(0.05);
        else *anim = target;
    }
    float pos = anim ? *anim : target;
    float sx = x + 2 + sw * pos;
    ui_rrect(sx - 0.5f, y + 1.5f, sw + 1, h - 3, 9, rgba(0x3C, 0x2A, 0x16, ui.th.dark ? 0 : 22));
    ui_rrect(sx, y + 2, sw, h - 4, 8.5f, ui.th.dark ? hexc(0x3A3229) : ui.th.card);
    int changed = 0;
    for (int i = 0; i < n; i++) {
        float cx = x + 2 + sw * (float)i;
        float near_ = 1 - clamp01(SDL_fabsf(pos - (float)i));
        if (i > 0 && SDL_fabsf(pos - (float)i) > 0.9f && SDL_fabsf(pos - (float)(i - 1)) > 0.9f)
            ui_vhairline(cx, y + 9, h - 18, ui.th.sep);
        text_draw_center(near_ > 0.5f ? FONT_BOLD : FONT_REGULAR, fs(14), cx + sw / 2,
                         y + (h - text_line_height(fs(14))) / 2, near_ > 0.5f ? ui.th.label : ui.th.label2, labels[i]);
        if (ui_hit(cx, y - 4, sw, h + 8) && *sel != i) { *sel = i; changed = 1; }
    }
    return changed;
}

static int segmented(float x, float y, float w, const char *const *labels, int n, int *sel) {
    return segmented_anim(x, y, w, labels, n, sel, NULL, ui.th.fill);
}

/* 主な操作のボタン（app1 のテラコッタ）。押すと沈み、押した所から波紋。ときどき光がすべる */
static int hero_button(float x, float y, float w, const char *label, Color under) {
    float h = 54, r = 17;
    unsigned id = fx_id(label, 7);
    int p = ui_pressed(x, y, w, h);
    Color c1 = ui.th.blue, c2 = color_mix(ui.th.blue, rgba(0x80, 0x30, 0x18, 255), 0.25f);
    if (p) { c1 = color_mix(c1, rgba(0, 0, 0, 255), 0.15f); c2 = color_mix(c2, rgba(0, 0, 0, 255), 0.15f); }
    float sink = p ? 1.5f : 0;
    /* app1 のボタンの下の、色のついた影 */
    if (!p) ui_soft_shadow(x + 18, y + 12, w - 36, h - 10, 11, color_alpha(ui.th.blue, ui.th.dark ? 0.45f : 0.30f));
    ui_rrect(x + sink, y + sink, w - 2 * sink, h - 2 * sink, r, c1);
    ui_clip(x + sink, y + sink, w - 2 * sink, h - 2 * sink);
    ui_hgradient(x, y, w, h, c1, c2);
    ui_vgradient(x, y, w, h * 0.5f, rgba(255, 255, 255, 22), rgba(255, 255, 255, 0));
    if (ambient_active()) {
        float cyc = 4.2f, ph = (float)SDL_fmod(A.amb_t + 1.0, cyc) / 1.1f;
        if (ph < 1) {
            float bx = x - 60 + (w + 120) * smooth(ph), sk = 24;
            float band[8] = {bx, y, bx + 34, y, bx + 34 - sk, y + h, bx - sk, y + h};
            ui_poly(band, 4, rgba(255, 255, 255, 30));
        }
    }
    ui_clip_end();
    ui_round_mask(x + sink, y + sink, w - 2 * sink, h - 2 * sink, r, under);
    ripple_draw(id, x, y, w, h, r, under, rgba(255, 255, 255, 255));
    float tw = text_width(FONT_BOLD, fs(16), label, -1), iw = 26;
    float tx = x + (w - tw - iw) / 2;
    ui_icon(ICON_SPARKLE, tx, y + h / 2 - 10, 20, ui.th.on_blue);
    text_draw(FONT_BOLD, fs(16), tx + iw, y + (h - text_line_height(fs(16))) / 2, ui.th.on_blue, label, -1);
    A.cta_x = x; A.cta_y = y; A.cta_w = w; A.cta_h = h;
    return hit_fx(id, x, y, w, h);
}

/* 気分の札（app1 の「気分で探す」）。選ぶと、押した所から色が満ちていく */
static float genre_chips(float y) {
    float x = left(), cx = x, maxw = inner_w();
    float h = fs(13.5f) * 1.45f + 18;
    Color on_bg = ui.th.blue_soft, on_line = ui.th.dark ? hexc(0x5A3423) : hexc(0xF1D6C5);
    for (int i = 0; i < GENRE_COUNT; i++) {
        uint32_t bit = GENRES[i].bit;
        int on = (A.genres & bit) != 0;
        float w = text_width(FONT_BOLD, fs(13.5f), GENRES[i].label, -1) + 46;
        if (cx + w > x + maxw && cx > x) { cx = x; y += h + 9; }
        int p = ui_pressed(cx, y, w, h);
        float t = A.chip_anim_bit == bit ? (float)((ui.now - A.chip_anim_t) / 0.42) : 1;
        float e = ease3(t);
        Color off_bg = p ? ui.th.card_press : ui.th.card;
        /* ふちと地 */
        Color line = on ? on_line : ui.th.sep, bg = on ? on_bg : off_bg;
        if (t < 1) {
            Color from_l = on ? ui.th.sep : on_line, from_b = on ? off_bg : on_bg;
            ui_rrect(cx, y, w, h, h / 2, from_l);
            ui_rrect(cx + 1, y + 1, w - 2, h - 2, h / 2 - 1, from_b);
            ui_clip(cx, y, w, h);
            ui_circle(cx + A.chip_anim_lx, y + A.chip_anim_ly, 4 + (w + h) * e, line);
            ui_clip_end();
            ui_clip(cx + 1, y + 1, w - 2, h - 2);
            ui_circle(cx + A.chip_anim_lx, y + A.chip_anim_ly, 3 + (w + h) * e, bg);
            ui_clip_end();
            ui_round_mask(cx, y, w, h, h / 2, ui.th.bg);
        } else {
            ui_rrect(cx, y, w, h, h / 2, line);
            ui_rrect(cx + 1, y + 1, w - 2, h - 2, h / 2 - 1, bg);
        }
        int show_on = t < 1 ? (e > 0.3f ? on : !on) : on;
        Color fg = show_on ? ui.th.blue_text : ui.th.label2;
        float ix = cx + 17, iy = y + h / 2;
        if (show_on) {
            float pop = t < 1 ? 1 + 0.5f * SDL_sinf(clamp01((e - 0.3f) / 0.7f) * 3.14159f) : 1;
            ui_circle(ix, iy, 4 * pop, ui.th.blue);
        } else {
            ui_circle(ix, iy, 4, genre_color(bit));
        }
        text_draw(FONT_BOLD, fs(13.5f), cx + 29, y + (h - text_line_height(fs(13.5f))) / 2, fg, GENRES[i].label, -1);
        A.chip_x[i] = cx; A.chip_y[i] = y;
        if (ui_hit(cx, y, w, h)) {
            A.genres ^= bit;
            save_prefs();
            if (motion_on()) {
                A.chip_anim_bit = bit;
                A.chip_anim_t = ui.now;
                A.chip_anim_lx = ui.tx - cx;
                A.chip_anim_ly = ui.ty - y;
                fx_keep(0.45);
            }
        }
        cx += w + 8;
    }
    return y + h;
}

/* 見出し（左に題、右にただし書き）。app1 と同じ太字 16 */
static float design_caption(float y, const char *title, const char *note) {
    y += 22;
    text_draw(FONT_BOLD, fs(16), left(), y, ui.th.label, title, -1);
    if (note && *note) text_draw_right(FONT_REGULAR, fs(12), left() + inner_w(), y + 3, ui.th.label2, note);
    return y + fs(16) * 1.5f + 8;
}

/* 条件のバー（app1 の「¥15,000 ・ 日帰り ・ 東京発 ／ 変更」）。
 * 押すと下に日程と出発地がなめらかに開く。 */
/* ---- 旅の条件（前のウェブ版と同じく、出発地・日・日程・人数・予算・移動・まわる場所・目的） ---- */

/* 選ぶ札（app1 の札。選んだものは朱の点と薄い朱の地）。multi なら *bits を切り替え、
 * そうでなければ *sel を選ぶ。draw = 0 なら高さを測るだけ。戻り値は札の下の y */
static float pick_chips(float x, float y, float w, const char *const *labels, int n, int *sel, uint32_t *bits,
                        const char *key, int draw) {
    float h = fs(13) * 1.45f + 14, cx = x;
    Color on_bg = ui.th.blue_soft, on_line = ui.th.dark ? hexc(0x5A3423) : hexc(0xF1D6C5);
    for (int i = 0; i < n; i++) {
        float cw = text_width(FONT_BOLD, fs(13), labels[i], -1) + 26;
        if (cx + cw > x + w && cx > x) { cx = x; y += h + 8; }
        if (draw) {
            int on = bits ? ((*bits >> i) & 1) != 0 : (*sel == i);
            unsigned id = fx_id(key, i + 40);
            int p = ui_pressed(cx, y, cw, h);
            ui_rrect(cx, y, cw, h, h / 2, on ? on_line : ui.th.sep);
            ui_rrect(cx + 1, y + 1, cw - 2, h - 2, h / 2 - 1, on ? on_bg : p ? ui.th.card_press : ui.th.card);
            ripple_draw(id, cx, y, cw, h, h / 2, ui.th.card, ui.th.blue);
            text_draw_center(FONT_BOLD, fs(13), cx + cw / 2, y + (h - text_line_height(fs(13))) / 2,
                             on ? ui.th.blue_text : ui.th.label2, labels[i]);
            /* 押せる範囲は上下に 6pt ずつ広げる（札が小さいので） */
            if (hit_fx(id, cx, y - 6, cw, h + 12)) {
                if (bits) *bits ^= 1u << i;
                else *sel = i;
                save_prefs();
            }
        }
        cx += cw + 8;
    }
    return y + h;
}

/* 人数の −・＋ */
static void stepper(float rx, float cy, int *v, int lo, int hi) {
    float b = 34, gap = 64;
    char buf[16];
    SDL_snprintf(buf, sizeof buf, *v >= hi ? "%d人以上" : "%d人", *v);
    float x1 = rx - b * 2 - gap, x2 = rx - b;
    for (int k = 0; k < 2; k++) {
        float bx = k ? x2 : x1;
        int enabled = k ? *v < hi : *v > lo;
        unsigned id = fx_id("step", k);
        int p = enabled && ui_pressed(bx - 5, cy - b / 2 - 5, b + 10, b + 10);
        ui_circle(bx + b / 2, cy, b / 2, enabled ? (ui.th.dark ? hexc(0x5A3423) : hexc(0xF1D6C5)) : ui.th.sep);
        ui_circle(bx + b / 2, cy, b / 2 - 1, p ? ui.th.card_press : enabled ? ui.th.blue_soft : ui.th.fill);
        Color c = enabled ? ui.th.blue_text : ui.th.label3;
        ui_line(bx + b / 2 - 6, cy, bx + b / 2 + 6, cy, 2, c);
        if (k) ui_line(bx + b / 2, cy - 6, bx + b / 2, cy + 6, 2, c);
        /* 押せる範囲は 44pt 四方 */
        if (enabled && hit_fx(id, bx - 5, cy - 22, b + 10, 44)) { *v += k ? 1 : -1; save_prefs(); }
    }
    text_draw_center(FONT_BOLD, fs(16), x1 + b + gap / 2, cy - text_line_height(fs(16)) / 2, ui.th.label, buf);
}

/* 行の見出し（左に題、右に小さなただし書き） */
static float form_label(float x, float y, float w, const char *title, const char *note) {
    text_draw(FONT_BOLD, fs(13), x, y, ui.th.label, title, -1);
    if (note) text_draw_right(FONT_REGULAR, fs(11.5f), x + w, y + fs(13) * 0.12f, ui.th.label2, note);
    return y + fs(13) * 1.45f + 8;
}

static const int BUDGETS[5] = {0, 10000, 20000, 30000, 50000};
static const char *const BUDGET_LABELS[5] = {"おまかせ", "1万円まで", "2万円まで", "3万円まで", "5万円まで"};
static const int TRANSPORTS[5] = {TR_ANY, TR_TRANSIT, TR_CAR, TR_LOCAL, TR_AIR};
static const char *const TRANSPORT_LABELS[5] = {"おまかせ", "電車・バス", "車", "普通列車のみ", "飛行機も使う"};

/* こだわりの中身。draw = 0 なら高さだけ */
static float trip_more(float x, float y, float w, int draw) {
    float cy = y;
    cy = draw ? form_label(x, cy, w, "おもな移動手段", NULL) : cy + fs(13) * 1.45f + 8;
    int ts = 0;
    for (int i = 0; i < 5; i++) if (TRANSPORTS[i] == A.transport) ts = i;
    int ts0 = ts;
    cy = pick_chips(x, cy, w, TRANSPORT_LABELS, 5, &ts, NULL, "tr", draw) + 16;
    if (ts != ts0) A.transport = TRANSPORTS[ts];
    cy = draw ? form_label(x, cy, w, "まわる場所", NULL) : cy + fs(13) * 1.45f + 8;
    if (draw) {
        static const char *const mix_labels[3] = {"定番中心", "バランス", "穴場多め"};
        int ms = A.mix == MIX_FAMOUS ? 0 : A.mix == MIX_HIDDEN ? 2 : 1;
        if (segmented_anim(x, cy, w, mix_labels, 3, &ms, &A.mix_thumb, ui.th.fill)) {
            A.mix = ms == 0 ? MIX_FAMOUS : ms == 2 ? MIX_HIDDEN : MIX_BALANCE;
            save_prefs();
        }
    }
    cy += 34 + 16;
    cy = draw ? form_label(x, cy, w, "旅の目的", "いくつでも") : cy + fs(13) * 1.45f + 8;
    cy = pick_chips(x, cy, w, PURPOSE_LABELS, 5, NULL, &A.purposes, "pu", draw);
    return cy;
}

static float trip_form(float x, float y, float w) {
    float r = 18, pad = 16, iw = w - pad * 2;
    float h = A.form_h > 0 ? A.form_h : 520;
    card_shadow(x, y, w, h, 6, 0.9f);
    ui_rrect(x, y, w, h, r, ui.th.sep);
    ui_rrect(x + 1, y + 1, w - 2, h - 2, r - 1, ui.th.card);
    float cy = y;
    A.cond_x = x; A.cond_y = y; A.cond_w = w;

    /* 出発地（押すと駅の一覧） */
    {
        float rh = 54;
        unsigned id = fx_id("from", 0);
        int p = ui_pressed(x, cy, w, rh);
        if (p) { ui_rrect(x + 1, cy + 1, w - 2, rh - 1, r - 1, ui.th.card_press); ui_rect(x + 1, cy + r, w - 2, rh - r, ui.th.card_press); }
        ripple_draw(id, x, cy, w, rh, r, ui.th.card, ui.th.blue);
        ui_icon(ICON_PIN, x + pad, cy + rh / 2 - 9, 18, ui.th.blue_text);
        text_draw(FONT_BOLD, fs(13), x + pad + 26, cy + (rh - text_line_height(fs(13))) / 2, ui.th.label, "出発地", -1);
        ui_icon(ICON_CHEVRON_R, x + w - pad - 12, cy + rh / 2 - 7, 14, ui.th.label3);
        char from[64];
        SDL_snprintf(from, sizeof from, "%s", ORIGINS[A.origin].name);
        text_draw_right(FONT_BOLD, fs(16), x + w - pad - 22, cy + (rh - text_line_height(fs(16))) / 2, ui.th.label, from);
        if (hit_fx(id, x, cy, w, rh)) { blur_field(); push(SCR_ORIGIN); }
        cy += rh;
        ui_hairline(x + pad, cy, iw, ui.th.sep);
    }

    /* 出かける日 */
    {
        cy += 14;
        char when[48];
        {
            int m, d, wk;
            static const char *const wd2[7] = {"日", "月", "火", "水", "木", "金", "土"};
            trip_date(A.trip_day, &m, &d, &wk);
            SDL_snprintf(when, sizeof when, "%d月%d日（%s）", m, d, wd2[wk]);
        }
        cy = form_label(x + pad, cy, iw, "出かける日", when);
        char lb[4][32];
        const char *labels[4];
        static const char *const wd[7] = {"日", "月", "火", "水", "木", "金", "土"};
        for (int i = 0; i < 4; i++) {
            int m, d, wk;
            trip_date(i, &m, &d, &wk);
            if (i < 2) SDL_snprintf(lb[i], sizeof lb[i], "%s", i ? "明日" : "今日");
            else SDL_snprintf(lb[i], sizeof lb[i], "%s曜 %d/%d", wd[wk], m, d);
            labels[i] = lb[i];
        }
        cy = pick_chips(x + pad, cy, iw, labels, 4, &A.trip_day, NULL, "day", 1) + 14;
        ui_hairline(x + pad, cy, iw, ui.th.sep);
    }

    /* 日程 */
    {
        cy += 14;
        cy = form_label(x + pad, cy, iw, "日程", NULL);
        static const char *const day_labels[] = {"日帰り", "1泊2日", "2泊以上"};
        int sel = A.days - 1;
        if (segmented_anim(x + pad, cy, iw, day_labels, 3, &sel, &A.days_thumb, ui.th.fill)) {
            A.days = sel + 1;
            save_prefs();
        }
        cy += 34 + 14;
        ui_hairline(x + pad, cy, iw, ui.th.sep);
    }

    /* 人数 */
    {
        float rh = 58;
        text_draw(FONT_BOLD, fs(13), x + pad, cy + (rh - text_line_height(fs(13))) / 2, ui.th.label, "人数", -1);
        stepper(x + w - pad, cy + rh / 2, &A.people, 1, 6);
        cy += rh;
        ui_hairline(x + pad, cy, iw, ui.th.sep);
    }

    /* 予算（ひとり） */
    {
        cy += 14;
        cy = form_label(x + pad, cy, iw, "予算のめやす（ひとり）", "交通・宿・食事・入場の合計");
        int bs = 0;
        for (int i = 0; i < 5; i++) if (BUDGETS[i] == A.budget) bs = i;
        int bs0 = bs;
        cy = pick_chips(x + pad, cy, iw, BUDGET_LABELS, 5, &bs, NULL, "bud", 1) + 14;
        if (bs != bs0) A.budget = BUDGETS[bs];
        ui_hairline(x + pad, cy, iw, ui.th.sep);
    }

    /* こだわり（移動手段・まわる場所・旅の目的）。押すと開く */
    {
        float rh = 54;
        unsigned id = fx_id("more", 0);
        int p = ui_pressed(x, cy, w, rh);
        if (p) ui_rect(x + 1, cy, w - 2, rh, ui.th.card_press);
        ripple_draw(id, x, cy, w, rh, 0, ui.th.card, ui.th.blue);
        float ix = x + pad + 2, iy = cy + rh / 2;
        ui_line(ix, iy - 5, ix + 13, iy - 5, 1.7f, ui.th.blue);
        ui_line(ix + 2.5f, iy, ix + 10.5f, iy, 1.7f, ui.th.blue);
        ui_line(ix + 4.5f, iy + 5, ix + 8.5f, iy + 5, 1.7f, ui.th.blue);
        text_draw(FONT_BOLD, fs(13), x + pad + 26, cy + (rh - text_line_height(fs(13))) / 2, ui.th.label, "こだわり", -1);
        /* 今の選び方の要約 */
        char sum[128] = "";
        int ts = 0;
        for (int i = 0; i < 5; i++) if (TRANSPORTS[i] == A.transport) ts = i;
        int parts = 0;
        if (A.transport != TR_ANY) { SDL_strlcat(sum, TRANSPORT_LABELS[ts], sizeof sum); parts++; }
        if (A.mix != MIX_BALANCE) { if (parts++) SDL_strlcat(sum, "・", sizeof sum); SDL_strlcat(sum, A.mix == MIX_FAMOUS ? "定番中心" : "穴場多め", sizeof sum); }
        for (int i = 0; i < 5; i++)
            if (A.purposes & (1u << i)) { if (parts++) SDL_strlcat(sum, "・", sizeof sum); SDL_strlcat(sum, PURPOSE_LABELS[i], sizeof sum); }
        const char *act = A.more_open ? "閉じる" : parts ? sum : "移動・まわる場所・目的";
        float aw = w - pad * 2 - 26 - text_width(FONT_BOLD, fs(13), "こだわり", -1) - 20;
        if (text_width(FONT_REGULAR, fs(13), act, -1) > aw) act = A.more_open ? "閉じる" : "変更";
        text_draw_right(A.more_open ? FONT_BOLD : FONT_REGULAR, fs(13), x + w - pad, cy + (rh - text_line_height(fs(13))) / 2,
                        A.more_open || !parts ? ui.th.blue_text : ui.th.label2, act);
        A.cond_y = cy; A.cond_h = rh;
        if (hit_fx(id, x, cy, w, rh)) { A.more_open = !A.more_open; fx_keep(0.4); }
        cy += rh;

        float target = A.more_open ? 1.0f : 0.0f;
        if (!motion_on()) A.more_t = target;
        float dd = target - A.more_t;
        A.more_t += dd * (1 - SDL_expf(-A.frame_dt * 14));
        if (SDL_fabsf(dd) > 0.003f) fx_keep(0.05);
        else A.more_t = target;
        float e = smooth(A.more_t);
        float inner = trip_more(x + pad, 0, iw, 0) + 18;
        float panel = (inner + 1) * e;
        if (e > 0.01f) {
            ui_clip(x, cy, w, panel);
            float py = cy - (1 - e) * 24;
            ui_hairline(x + pad, py, iw, ui.th.sep);
            trip_more(x + pad, py + 14, iw, 1);
            ui_clip_end();
        }
        cy += panel;
    }
    cy += 2;
    float nh = cy - y;
    if (SDL_fabsf(nh - A.form_h) > 0.5f) { A.form_h = nh; fx_keep(0.05); }
    return cy;
}

/* 大きなおすすめのカード（app1 の「今週末のおすすめ」）。絵の上に地名と片道の時間。
 * スクロールすると絵だけ少し遅れて動く（奥行き）。 */
static float featured_card(float y, const Suggestion *sg, float scroll) {
    const Region *rg = &REGIONS[sg->region];
    float x = left(), w = inner_w(), h = 280, r = 24;
    unsigned id = fx_id(rg->id, 3);
    int p = ui_pressed(x, y, w, h);
    float sink = p ? 2 : 0;
    card_shadow(x, y, w, h, p ? 4 : 14, 1.4f);
    float cx = x + sink, cy = y + sink, cw = w - 2 * sink, ch = h - 2 * sink;
    float par = scroll > 0 ? (scroll < 300 ? scroll : 300) * 0.12f : 0;
    ui_clip(cx, cy, cw, ch);
    draw_postcard(cx, cy - 20 + par, cw, ch + 40, sg->region);
    /* 下を暗くして白い字を読めるように（app1 と同じ重ね方） */
    ui_vgradient(cx, cy, cw, ch * 0.38f, rgba(0x14, 0x1E, 0x1C, 30), rgba(0x14, 0x1E, 0x1C, 0));
    ui_vgradient(cx, cy + ch * 0.38f, cw, ch * 0.62f, rgba(0x12, 0x18, 0x14, 0), rgba(0x12, 0x18, 0x14, 205));
    ui_clip_end();
    ui_round_mask(cx, cy, cw, ch, r, ui.th.bg);
    ripple_draw(id, cx, cy, cw, ch, r, ui.th.bg, rgba(255, 255, 255, 255));

    /* 右上: 片道の時間の札 */
    char tbuf[32];
    engine_format_minutes(sg->minutes, tbuf, sizeof tbuf);
    {
        float pw = text_width(FONT_BOLD, fs(12), tbuf, -1) + 38, ph = 28;
        float bx = cx + cw - 14 - pw, by = cy + 14;
        ui_rrect(bx, by, pw, ph, ph / 2, rgba(0xFF, 0xFF, 0xFF, 240));
        ui_icon(ICON_TRAIN, bx + 10, by + 6, 16, hexc(0xB04E2D));
        text_draw(FONT_BOLD, fs(12), bx + 29, by + (ph - text_line_height(fs(12))) / 2, hexc(0x241F18), tbuf, -1);
    }
    /* 左下: 県・気分、地名（字の間を空けて）、行き方 */
    const Origin *o = &ORIGINS[A.origin];
    double km = engine_km(o->lat, o->lng, rg->lat, rg->lng);
    char g1[96], meta[128];
    g1[0] = 0;
    for (int i = 0; i < GENRE_COUNT; i++)
        if (rg->genres & GENRES[i].bit) { SDL_snprintf(g1, sizeof g1, "%s", GENRES[i].label); break; }
    SDL_snprintf(meta, sizeof meta, "%s%s%s", rg->pref, g1[0] ? " · " : "", g1);
    Color white = rgba(0xFF, 0xFF, 0xFF, 255);
    float ty = cy + ch - 18 - fs(12.5f) * 1.5f - 10 - fs(32) * 1.25f - fs(12) * 1.5f;
    text_draw(FONT_BOLD, fs(12), cx + 18, ty, color_alpha(white, 0.92f), meta, -1);
    ty += fs(12) * 1.5f;
    float gap = fs(32) * 0.18f;
    if (spaced_width(FONT_BOLD, fs(32), rg->name, gap) > cw - 36) gap = 0;
    spaced_text(FONT_BOLD, fs(32), cx + 18 + 1, ty + 2, rgba(0, 0, 0, 60), rg->name, gap);
    spaced_text(FONT_BOLD, fs(32), cx + 18, ty, white, rg->name, gap);
    ty += fs(32) * 1.25f + 10;
    char how[96];
    SDL_snprintf(how, sizeof how, "%sから%s", o->name, engine_travel_mode(km));
    text_draw(FONT_REGULAR, fs(12.5f), cx + 18, ty, color_alpha(white, 0.95f), how, -1);
    if (hit_fx(id, x, y, w, h)) open_detail(sg->region, A.days, A.origin, A.genres);
    return y + h;
}

/* 小さな行き先の行（app1 の「近場の日帰り」）: 左に絵、右に県・名前・片道 */
static float nearby_row(float y, const Suggestion *sg) {
    const Region *rg = &REGIONS[sg->region];
    float x = left(), w = inner_w(), h = 100, r = 18, th = 78;
    unsigned id = fx_id(rg->id, 4);
    int p = ui_pressed(x, y, w, h);
    card_shadow(x, y, w, h, p ? 2 : 6, 0.9f);
    ui_rrect(x, y, w, h, r, ui.th.sep);
    ui_rrect(x + 1, y + 1, w - 2, h - 2, r - 1, p ? ui.th.card_press : ui.th.card);
    ripple_draw(id, x, y, w, h, r, ui.th.bg, ui.th.blue);
    float px = x + 11, py = y + (h - th) / 2;
    draw_postcard(px, py, th, th, sg->region);
    ui_round_mask(px, py, th, th, 14, p ? ui.th.card_press : ui.th.card);

    char g1[64] = "", meta[96], tbuf[32], line[96];
    for (int i = 0; i < GENRE_COUNT; i++)
        if (rg->genres & GENRES[i].bit) { SDL_snprintf(g1, sizeof g1, "%s", GENRES[i].label); break; }
    SDL_snprintf(meta, sizeof meta, "%s%s%s", rg->pref, g1[0] ? " · " : "", g1);
    engine_format_minutes(sg->minutes, tbuf, sizeof tbuf);
    SDL_snprintf(line, sizeof line, "片道 %s", tbuf);
    float tx = px + th + 13, ty = y + (h - (fs(11) * 1.5f + fs(17) * 1.4f + fs(12) * 1.5f)) / 2;
    text_draw(FONT_BOLD, fs(11), tx, ty, ui.th.label2, meta, -1);
    ty += fs(11) * 1.5f;
    text_draw(FONT_BOLD, fs(17), tx, ty, ui.th.label, rg->name, -1);
    ty += fs(17) * 1.4f;
    ui_icon(ICON_CLOCK, tx, ty + 1, 13, ui.th.blue_text);
    text_draw(FONT_REGULAR, fs(12), tx + 17, ty, ui.th.label2, line, -1);
    ui_icon(ICON_CHEVRON_R, x + w - 26, y + h / 2 - 7, 14, ui.th.label3);
    if (hit_fx(id, x, y, w, h)) open_detail(sg->region, A.days, A.origin, A.genres);
    return y + h;
}

/* エリアのカード（おすすめの一覧）。app1 の一覧と同じく、上に絵と地名、下に片道と理由。 */
static float region_card(float y, const Suggestion *sg, int rank, int compact) {
    const Region *rg = &REGIONS[sg->region];
    const Origin *o = &ORIGINS[(compact || !A.result.count) ? A.origin : A.result.origin];
    float x = left(), w = inner_w(), pad = 16, art = 150, r = 22;
    float tw = w - pad * 2;
    char tbuf[32], names[256], g1[64] = "", meta[96];
    engine_format_minutes(sg->minutes, tbuf, sizeof tbuf);
    double km = engine_km(o->lat, o->lng, rg->lat, rg->lng);
    int tr = compact || !A.result.count ? TR_ANY : A.result.transport;
    spot_names(rg, names, sizeof names, 3);
    for (int i = 0; i < GENRE_COUNT; i++)
        if (rg->genres & GENRES[i].bit) { SDL_snprintf(g1, sizeof g1, "%s", GENRES[i].label); break; }
    SDL_snprintf(meta, sizeof meta, "%s%s%s", rg->pref, g1[0] ? " · " : "", g1);
    const char *blurb = rg->tagline[0] ? rg->tagline : SPOTS[rg->first].desc;

    /* 高さを測る */
    float h = art + 13 + fs(12.5f) * 1.5f + 10;
    h += text_draw_wrapped(FONT_REGULAR, fs(14), 0, 0, tw, fs(14) * 1.6f, ui.th.label, blurb, compact ? 2 : 3, 0);
    if (!compact) h += 6 + text_draw_wrapped(FONT_REGULAR, fs(12), 0, 0, tw, fs(12) * 1.5f, ui.th.label2, names, 1, 0);
    if (sg->reason_count) h += 12 + fs(12) * 1.45f + 8;
    h += 14;

    unsigned id = fx_id(rg->id, 5);
    int p = ui_pressed(x, y, w, h);
    card_shadow(x, y, w, h, p ? 3 : 10, 1.2f);
    ui_rrect(x, y, w, h, r, ui.th.sep);
    ui_rrect(x + 1, y + 1, w - 2, h - 2, r - 1, p ? ui.th.card_press : ui.th.card);
    ui_clip(x + 1, y + 1, w - 2, art);
    draw_postcard(x + 1, y + 1, w - 2, art, sg->region);
    ui_vgradient(x, y + art * 0.5f, w, art * 0.5f + 1, rgba(0x12, 0x18, 0x14, 0), rgba(0x12, 0x18, 0x14, 150));
    ui_clip_end();
    ui_round_mask(x, y, w, h, r, ui.th.bg);
    ripple_draw(id, x, y, w, h, r, ui.th.bg, ui.th.blue);

    Color white = rgba(0xFF, 0xFF, 0xFF, 255);
    if (rank > 0) {
        char num[8];
        SDL_snprintf(num, sizeof num, "%d", rank);
        float pw = text_width(FONT_BOLD, fs(13), num, -1) + 22, ph = 26;
        ui_rrect(x + w - 12 - pw, y + 12, pw, ph, ph / 2, rgba(0xFF, 0xFF, 0xFF, 240));
        text_draw_center(FONT_BOLD, fs(13), x + w - 12 - pw / 2, y + 12 + (ph - text_line_height(fs(13))) / 2, hexc(0xB04E2D), num);
    }
    float ny = y + art - 12 - fs(24) * 1.25f;
    text_draw(FONT_BOLD, fs(11), x + 14, ny - fs(11) * 1.5f, color_alpha(white, 0.92f), meta, -1);
    float gap = fs(24) * 0.12f;
    if (spaced_width(FONT_BOLD, fs(24), rg->name, gap) > w - 28) gap = 0;
    spaced_text(FONT_BOLD, fs(24), x + 14, ny, white, rg->name, gap);

    float cy = y + art + 13, cx = x + pad;
    ui_icon(ICON_CLOCK, cx, cy + 1, 14, ui.th.blue_text);
    char how[96];
    SDL_snprintf(how, sizeof how, "片道 %s ・ %sから%s", tbuf, o->name, engine_travel_mode_by(km, tr));
    text_draw(FONT_REGULAR, fs(12.5f), cx + 19, cy, ui.th.label2, how, -1);
    if (sg->cost > 0) {
        /* 費用の目安（右寄せ。朱の太字） */
        char yen[24], cost[48];
        engine_format_yen(sg->cost, yen, sizeof yen);
        SDL_snprintf(cost, sizeof cost, "ひとり約%s", yen);
        float cw = text_width(FONT_BOLD, fs(13), cost, -1);
        if (cx + 19 + text_width(FONT_REGULAR, fs(12.5f), how, -1) + 12 + cw < x + w - pad)
            text_draw_right(FONT_BOLD, fs(13), x + w - pad, cy - 1, ui.th.blue_text, cost);
    }
    cy += fs(12.5f) * 1.5f + 10;
    cy += text_draw_wrapped(FONT_REGULAR, fs(14), cx, cy, tw, fs(14) * 1.6f, ui.th.label, blurb, compact ? 2 : 3, 1);
    if (!compact) {
        cy += 6;
        cy += text_draw_wrapped(FONT_REGULAR, fs(12), cx, cy, tw, fs(12) * 1.5f, ui.th.label2, names, 1, 1);
    }
    if (sg->reason_count) {
        cy += 12;
        float tx = cx;
        for (int i = 0; i < sg->reason_count; i++) {
            float tw2 = text_width(FONT_BOLD, fs(12), sg->reasons[i], -1) + 18;
            if (tx + tw2 > x + w - pad) break; /* 入る分だけ（元と同じ扱い） */
            tx += tag(tx, cy, sg->reasons[i], ui.th.fill, ui.th.label2) + 6;
        }
    }
    if (hit_fx(id, x, y, w, h))
        open_detail(sg->region, compact ? A.days : A.result.days,
                    compact ? A.origin : A.result.origin, compact ? A.genres : A.result.genres);
    return y + h;
}

static float scr_home(Screen *s, float y) {
    float x = left(), w = inner_w();
    char buf[96];
    refresh_featured();
    y += 4;

    /* あいさつと問いかけ（app1 の「こんにちは」「週末、どこへ行く？」） */
    {
        float e = reveal(0), d = 10 * (1 - e);
        static const char *const greet[] = {"おはようございます", "こんにちは", "こんばんは"};
        int gi = A.hour < 11 ? 0 : A.hour < 18 ? 1 : 2;
        SDL_snprintf(buf, sizeof buf, "%s ・ %d月の旅", greet[gi], A.month);
        text_draw(FONT_BOLD, fs(13), x, y + d, color_alpha(ui.th.label2, e), buf, -1);
        text_draw(FONT_BOLD, fs(26), x, y + fs(13) * 1.6f + d, color_alpha(ui.th.label, e), "どこへ行く？", -1);
        y += fs(13) * 1.6f + fs(26) * 1.45f + 14;
    }

    /* 入力・条件・ボタン */
    {
        float e = reveal(0.08f), d = 14 * (1 - e), y0 = y + d;
        float cy = search_field(x, y0, w);
        cy += 10;
        const char *ex[3];
        int n = season_examples(ex);
        float exx = x;
        for (int i = 0; i < n; i++) {
            float ew = text_width(FONT_BOLD, fs(12), ex[i], -1) + 24, eh = 30;
            if (exx + ew > x + w) break;
            unsigned id = fx_id(ex[i], 1);
            int p = ui_pressed(exx, cy, ew, eh);
            ui_rrect(exx, cy, ew, eh, eh / 2, ui.th.sep);
            ui_rrect(exx + 1, cy + 1, ew - 2, eh - 2, eh / 2 - 1, p ? ui.th.card_press : ui.th.fill);
            ripple_draw(id, exx, cy, ew, eh, eh / 2, ui.th.bg, ui.th.blue);
            text_draw_center(FONT_BOLD, fs(12), exx + ew / 2, cy + (eh - text_line_height(fs(12))) / 2, ui.th.label2, ex[i]);
            if (hit_fx(id, exx, cy, ew, eh)) {
                SDL_snprintf(A.query, sizeof A.query, "%s", ex[i]);
                A.composing[0] = 0;
                A.focused = 1;
                SDL_StartTextInput(A.win);
            }
            exx += ew + 8;
        }
        cy += 30 + 14;
        cy = trip_form(x, cy, w);
        cy += 18;
        if (hero_button(x, cy, w, "行き先を提案してもらう", ui.th.bg)) run_search();
        A.cta_inline_y = cy;
        cy += 54;
        reveal_veil(e, x, y0, w, cy - y0);
        y = cy - d;
    }

    /* 今月のおすすめ: 1つめは大きなカード、続きは小さな行 */
    char dl[16], note[64];
    days_label(A.days, dl, sizeof dl);
    SDL_snprintf(buf, sizeof buf, "%d月のおすすめ", A.month);
    SDL_snprintf(note, sizeof note, "%sから・%s", ORIGINS[A.origin].name, dl);
    if (A.featured.count > 0) {
        float e = reveal(0.18f), d = 22 * (1 - e), y0 = y + 6 + d;
        float cy = design_caption(y0, buf, note);
        cy = featured_card(cy, &A.featured.items[0], s->scroll);
        reveal_veil(e, x, y0, w, cy - y0);
        y = cy - d;
    }

    /* 気分で探す */
    {
        float e = reveal(0.26f), d = 16 * (1 - e), y0 = y + 6 + d;
        float cy = design_caption(y0, "気分で探す", "いくつでも選べます");
        cy = genre_chips(cy);
        reveal_veil(e, x, y0, w, cy - y0);
        y = cy - d;
    }

    /* 続きのおすすめ */
    if (A.featured.count > 1) {
        y = design_caption(y + 8, A.days == DAYS_DAYTRIP ? "近場の日帰り" : "ほかの行き先", NULL);
        for (int i = 1; i < A.featured.count && i < 4; i++) {
            float e = reveal(0.32f + 0.06f * (float)i), d = 18 * (1 - e), y0 = y + d;
            float cy = nearby_row(y0, &A.featured.items[i]);
            reveal_veil(e, x, y0, w, cy - y0);
            y = cy - d + 12;
        }
    }
    y = footnote(y, "入れた内容は端末の中だけ。通信しないときも、同じように行き先を考えます。");
    return y + 10;
}

/* ------------------------------------------------------------------ */
/* 画面: おすすめの一覧                                                 */
/* ------------------------------------------------------------------ */

static float scr_results(Screen *s, float y) {
    (void)s;
    Result *r = &A.result;
    y = large_title(y, "おすすめの行き先", NULL);

    /* 読み取ったこと */
    float x = left(), w = inner_w();
    const char *labels[12];
    char lb[12][64];
    int n = 0;
    SDL_snprintf(lb[n], sizeof lb[n], "%sから", ORIGINS[r->origin].name); labels[n] = lb[n]; n++;
    days_label(r->days, lb[n], sizeof lb[n]); labels[n] = lb[n]; n++;
    SDL_snprintf(lb[n], sizeof lb[n], r->people >= 6 ? "%d人以上" : "%d人", r->people); labels[n] = lb[n]; n++;
    if (r->budget > 0) {
        char yen[24];
        engine_format_yen(r->budget, yen, sizeof yen);
        SDL_snprintf(lb[n], sizeof lb[n], "ひとり%sまで", yen); labels[n] = lb[n]; n++;
    }
    for (int i = 1; i < 5; i++) if (TRANSPORTS[i] == r->transport) labels[n++] = TRANSPORT_LABELS[i];
    if (r->mix == MIX_FAMOUS) labels[n++] = "定番中心";
    if (r->mix == MIX_HIDDEN) labels[n++] = "穴場多め";
    if (r->genres) { genres_label(r->genres, lb[n], sizeof lb[n]); labels[n] = lb[n]; n++; }
    if (r->parsed.tags & T_AUTUMN) { labels[n++] = "紅葉"; }
    if (r->parsed.tags & T_SAKURA) { labels[n++] = "桜"; }
    if (r->parsed.tags & T_HERITAGE) { labels[n++] = "世界遺産"; }
    if (r->parsed.tags & T_NIGHT) { labels[n++] = "夜景"; }
    if (r->parsed.pref[0] && n < 12) { SDL_snprintf(lb[n], sizeof lb[n], "%s", r->parsed.pref); labels[n] = lb[n]; n++; }

    float pad = 16;
    float text_h = A.query[0] ? text_draw_wrapped(FONT_REGULAR, fs(15), 0, 0, w - pad * 2, fs(15) * 1.5f, ui.th.label, A.query, 3, 0) + 6 : 0;
    float tags_h = tag_row(0, -10000, w - pad * 2, labels, n, ui.th.fill, ui.th.label);
    float h = pad + fs(13) * 1.45f + 6 + text_h + tags_h + pad;
    ui_rrect(x, y, w, h, 16, ui.th.card);
    float cy = y + pad;
    ui_icon(ICON_SPARKLE, x + pad, cy + 1, 16, ui.th.blue_text);
    text_draw(FONT_BOLD, fs(13), x + pad + 22, cy, ui.th.blue_text, "希望から読み取ったこと", -1);
    cy += fs(13) * 1.45f + 6;
    if (A.query[0]) {
        char quoted[600];
        SDL_snprintf(quoted, sizeof quoted, "「%s」", A.query);
        cy += text_draw_wrapped(FONT_REGULAR, fs(15), x + pad, cy, w - pad * 2, fs(15) * 1.5f, ui.th.label, quoted, 3, 1) + 6;
    }
    tag_row(x + pad, cy, w - pad * 2, labels, n, ui.th.fill, ui.th.label);
    y += h;

    if (r->count == 0) {
        y = footnote(y + 8, "合う行き先が見つかりませんでした。気分の札を減らすか、県の名前を外してみてください。");
        return y;
    }
    char head[64];
    SDL_snprintf(head, sizeof head, "合いそうな順に %d か所", r->count);
    y = section(y + 6, head);
    for (int i = 0; i < r->count; i++) {
        y = region_card(y, &r->items[i], i + 1, 0);
        y += 12;
    }
    y = footnote(y, "移動の時間は距離から出した目安です。出かける前に、時刻表や乗り換えの案内で確かめてください。");
    return y;
}

/* ------------------------------------------------------------------ */
/* 画面: エリアと回りかた                                               */
/* ------------------------------------------------------------------ */

enum { TL_DEPART, TL_ARRIVE, TL_SPOT, TL_MOVE, TL_LUNCH, TL_STAY, TL_LEAVE, TL_HOME, TL_DAY };
typedef struct { int kind, time, stop; char text[160]; } TLItem;

static int build_timeline(const Screen *s, TLItem *it, int max) {
    const Plan *p = &s->plan;
    const Region *rg = &REGIONS[s->region];
    const Origin *o = &ORIGINS[s->origin];
    int n = 0;
    char t[32];
    double km = engine_km(o->lat, o->lng, rg->lat, rg->lng);
#define ADD(k, tm, st, ...) do { if (n < max) { it[n].kind = (k); it[n].time = (tm); it[n].stop = (st); SDL_snprintf(it[n].text, sizeof it[n].text, __VA_ARGS__); n++; } } while (0)
    for (int d = 1; d <= p->days; d++) {
        if (p->days > 1) ADD(TL_DAY, 0, -1, "%d日目", d);
        if (d == 1) {
            engine_format_minutes(p->travel_min, t, sizeof t);
            ADD(TL_DEPART, p->day_start[0] - p->travel_min, -1, "%sを出発（%s %s）", o->name, engine_travel_mode_by(km, s->transport), t);
            ADD(TL_ARRIVE, p->day_start[0], -1, "%sに着く", rg->station);
        } else {
            ADD(TL_ARRIVE, p->day_start[d - 1], -1, "宿を出る");
        }
        for (int i = 0; i < p->count; i++) {
            const PlanStop *ps = &p->stops[i];
            if (ps->day != d) continue;
            engine_format_minutes(ps->move_min, t, sizeof t);
            ADD(TL_MOVE, 0, i, "%s %s", ps->walk ? "歩いて" : "バス・電車で", t);
            ADD(TL_SPOT, ps->arrive, i, "%s", SPOTS[ps->spot].name);
            if (ps->lunch_after) ADD(TL_LUNCH, ps->leave, -1, "お昼ごはん（50分）");
        }
        if (d < p->days) {
            ADD(TL_STAY, p->day_end[d - 1], -1, "%s周辺に泊まる", rg->name);
        } else {
            ADD(TL_LEAVE, p->day_end[d - 1], -1, "%sを出る", rg->station);
            ADD(TL_HOME, p->day_end[d - 1] + p->travel_min, -1, "%sに帰り着く", o->name);
        }
    }
#undef ADD
    return n;
}

static float spot_card_height(const Spot *sp, float w, char *meta, size_t mn) {
    char fee[32] = "", hours[32] = "";
    if (sp->fee == 0) SDL_snprintf(fee, sizeof fee, " ・ 無料");
    else if (sp->fee > 0) SDL_snprintf(fee, sizeof fee, " ・ %d円", sp->fee);
    if (sp->open == 0 && sp->close == 24) SDL_snprintf(hours, sizeof hours, " ・ いつでも");
    else if (sp->open >= 0 && sp->close > sp->open) SDL_snprintf(hours, sizeof hours, " ・ %d〜%d時", sp->open, sp->close);
    SDL_snprintf(meta, mn, "%s ・ %d分%s%s", sp->category, sp->dwell, fee, hours);
    float h = 14 + fs(17) * 1.4f + fs(13) * 1.45f + 6;
    h += text_draw_wrapped(FONT_REGULAR, fs(15), 0, 0, w - 28, fs(15) * 1.5f, ui.th.label, sp->desc, 3, 0);
    return h + 14;
}

static float scr_detail(Screen *s, float y) {
    const Region *rg = &REGIONS[s->region];
    char sub[160];
    SDL_snprintf(sub, sizeof sub, "%s ・ 玄関口は%s", rg->pref, rg->station);
    y = large_title(y, rg->name, sub);
    float x = left(), w = inner_w();

    /* 紹介 */
    const char *intro = rg->desc[0] ? rg->desc : NULL;
    if (rg->tagline[0] || intro) {
        float pad = 16, h = pad;
        if (rg->tagline[0]) h += fs(17) * 1.45f + 4;
        if (intro) h += text_draw_wrapped(FONT_REGULAR, fs(15), 0, 0, w - 2 * pad, fs(15) * 1.6f, ui.th.label, intro, 0, 0);
        h += pad;
        ui_rrect(x, y, w, h, 16, ui.th.card);
        float cy = y + pad;
        if (rg->tagline[0]) { text_draw(FONT_BOLD, fs(17), x + pad, cy, ui.th.label, rg->tagline, -1); cy += fs(17) * 1.45f + 4; }
        if (intro) text_draw_wrapped(FONT_REGULAR, fs(15), x + pad, cy, w - 2 * pad, fs(15) * 1.6f, ui.th.label, intro, 0, 1);
        y += h + 12;
    }

    /* 数字の欄 */
    {
        float h = 74;
        ui_rrect(x, y, w, h, 16, ui.th.card);
        char a[32], b[32], c[32];
        engine_format_minutes(s->plan.travel_min, a, sizeof a);
        SDL_snprintf(b, sizeof b, "%dか所", s->plan.count);
        days_label(s->days, c, sizeof c);
        const char *heads[3] = {"片道の目安", "回る所", "日程"};
        const char *vals[3] = {a, b, c};
        float cw = w / 3;
        for (int i = 0; i < 3; i++) {
            float cx = x + cw * (float)i + cw / 2;
            text_draw_center(FONT_REGULAR, fs(12), cx, y + 14, ui.th.label2, heads[i]);
            text_draw_center(FONT_BOLD, fs(19), cx, y + 14 + fs(12) * 1.45f + 2, ui.th.label, vals[i]);
            if (i) ui_vhairline(x + cw * (float)i, y + 16, h - 32, ui.th.sep);
        }
        y += h;
    }

    /* 費用の目安（ひとり）。前のウェブ版の「予算のめやす」に合わせて、内訳も見せる */
    {
        Cost c;
        engine_cost(s->region, s->origin, s->days, s->people, s->transport, &c);
        float pad = 16, rowh = fs(14) * 1.5f + 6;
        float h = pad + fs(13) * 1.45f + 8 + fs(24) * 1.3f + 10 + rowh * 4 + 6 + fs(11.5f) * 1.5f * 2 + pad;
        y += 12;
        ui_rrect(x, y, w, h, 16, ui.th.card);
        float cy = y + pad;
        char yen[24], head[64];
        SDL_snprintf(head, sizeof head, "費用の目安（ひとり・%d人で行くとき）", s->people);
        text_draw(FONT_BOLD, fs(13), x + pad, cy, ui.th.label2, head, -1);
        cy += fs(13) * 1.45f + 8;
        engine_format_yen(c.total, yen, sizeof yen);
        char big[32];
        SDL_snprintf(big, sizeof big, "約%s", yen);
        text_draw(FONT_BOLD, fs(24), x + pad, cy, ui.th.blue_text, big, -1);
        if (A.budget > 0) {
            char bud[24], note[48];
            engine_format_yen(A.budget, bud, sizeof bud);
            int ok = c.total <= A.budget;
            SDL_snprintf(note, sizeof note, ok ? "予算（%s）に収まる" : "予算（%s）をこえる", bud);
            tag(x + w - pad - text_width(FONT_BOLD, fs(12), note, -1) - 18, cy + (fs(24) * 1.3f - fs(12) * 1.45f - 8) / 2, note,
                ok ? ui.th.fill : ui.th.blue_soft, ok ? (ui.th.dark ? ui.th.green : hexc(0x4A6449)) : ui.th.blue_text);
        }
        cy += fs(24) * 1.3f + 10;
        const char *names[4] = {"交通（往復）", "宿", "食事", "入場料"};
        int vals[4] = {c.travel, c.stay, c.food, c.entry};
        for (int i = 0; i < 4; i++) {
            text_draw(FONT_REGULAR, fs(14), x + pad, cy, ui.th.label, names[i], -1);
            if (vals[i] > 0) engine_format_yen(vals[i], yen, sizeof yen);
            else SDL_snprintf(yen, sizeof yen, "なし");
            text_draw_right(FONT_REGULAR, fs(14), x + w - pad, cy, ui.th.label2, yen);
            cy += rowh;
            if (i < 3) ui_hairline(x + pad, cy - 4, w - pad * 2, ui.th.sep);
        }
        cy += 6;
        text_draw_wrapped(FONT_REGULAR, fs(11.5f), x + pad, cy, w - pad * 2, fs(11.5f) * 1.5f, ui.th.label2,
                          "距離と日数からのおおよその額です。実際の運賃や宿代は、予約のときに確かめてください。", 2, 1);
        y += h;
    }

    /* 保存 */
    int saved = saved_index(s->region, s->days, s->origin) >= 0;
    y += 12;
    if (secondary_button(x, y, w, saved ? "保存しました" : "この旅を保存", saved ? ICON_BOOKMARK_FILL : ICON_BOOKMARK, saved))
        toggle_saved(s);
    y += 50;

    /* 回りかた */
    y = section(y + 8, "回りかた");
    TLItem items[64];
    int n = build_timeline(s, items, 64);
    float tcol = x, dotx = x + 58, cardx = x + 74, cardw = w - 74;
    float prev_dot = -1;
    for (int i = 0; i < n; i++) {
        TLItem *it = &items[i];
        char tm[16];
        if (it->kind == TL_DAY) {
            y += i ? 14 : 0;
            text_draw(FONT_BOLD, fs(20), x, y, ui.th.label, it->text, -1);
            y += fs(20) * 1.45f + 8;
            prev_dot = -1;
            continue;
        }
        if (it->kind == TL_MOVE) {
            float h = fs(13) * 1.45f + 12;
            ui_icon(s->plan.stops[it->stop].walk ? ICON_WALK : ICON_TRAIN, cardx + 2, y + 6, 15, ui.th.label3);
            text_draw(FONT_REGULAR, fs(13), cardx + 24, y + 6, ui.th.label2, it->text, -1);
            y += h;
            continue;
        }
        float h, doty;
        Color dot = ui.th.label3;
        if (it->kind == TL_SPOT) {
            const PlanStop *ps = &s->plan.stops[it->stop];
            const Spot *sp = &SPOTS[ps->spot];
            char meta[128];
            h = spot_card_height(sp, cardw, meta, sizeof meta);
            doty = y + 14 + fs(17) * 0.7f;
            dot = ui.th.blue_text;
            if (prev_dot >= 0) ui_rect(dotx - 1, prev_dot, 2, doty - prev_dot, ui.th.sep);
            ui_rrect(cardx, y, cardw, h, 14, ui.th.card);
            float cy = y + 14;
            text_draw(FONT_BOLD, fs(17), cardx + 14, cy, ui.th.label, sp->name, -1);
            cy += fs(17) * 1.4f;
            text_draw(FONT_REGULAR, fs(13), cardx + 14, cy, ui.th.label2, meta, -1);
            cy += fs(13) * 1.45f + 6;
            text_draw_wrapped(FONT_REGULAR, fs(15), cardx + 14, cy, cardw - 28, fs(15) * 1.5f, ui.th.label, sp->desc, 3, 1);
            const char *lab = NULL;
            if (engine_in_season(sp, A.month, A.day, &lab)) {
                char b[48];
                SDL_snprintf(b, sizeof b, "%sの見頃", lab);
                float tw = text_width(FONT_BOLD, fs(12), b, -1) + 18;
                tag(cardx + cardw - tw - 12, y + 12, b, ui.th.blue_soft, ui.th.blue_text);
            }
            hhmm(it->time, tm, sizeof tm);
            text_draw(FONT_BOLD, fs(15), tcol, doty - text_line_height(fs(15)) / 2, ui.th.label, tm, -1);
            ui_circle(dotx, doty, 6, dot);
            ui_circle(dotx, doty, 2.5f, ui.th.bg);
        } else {
            h = fs(15) * 1.45f + 14;
            doty = y + h / 2;
            if (it->kind == TL_LUNCH) dot = ui.th.orange;
            if (it->kind == TL_STAY) dot = ui.th.purple;
            if (it->kind == TL_DEPART || it->kind == TL_HOME) dot = ui.th.green;
            if (prev_dot >= 0) ui_rect(dotx - 1, prev_dot, 2, doty - prev_dot, ui.th.sep);
            hhmm(it->time, tm, sizeof tm);
            text_draw(FONT_BOLD, fs(15), tcol, doty - text_line_height(fs(15)) / 2, ui.th.label2, tm, -1);
            ui_circle(dotx, doty, 5, dot);
            text_draw(it->kind == TL_STAY ? FONT_BOLD : FONT_REGULAR, fs(15), cardx + 2,
                      doty - text_line_height(fs(15)) / 2, ui.th.label, it->text, -1);
        }
        prev_dot = doty;
        y += h + 6;
    }
    y = footnote(y + 4,
                 "時刻と移動は、距離から出した目安です。電車・バスの時刻、開いている時間、料金は出かける前に確かめてください。");
    return y;
}

/* ------------------------------------------------------------------ */
/* 画面: 出発地・保存した旅・設定                                       */
/* ------------------------------------------------------------------ */

static float scr_origin(Screen *s, float y) {
    (void)s;
    y = large_title(y, "出発地", "行き先までの時間を、この街から考えます。");
    for (int i = 0; i < ORIGIN_COUNT; i++) {
        if (list_row(left(), y, inner_w(), 50, ORIGINS[i].name, NULL, 0, i == A.origin, i == 0, i == ORIGIN_COUNT - 1)) {
            A.origin = i;
            save_prefs();
            pop();
        }
        y += 50;
    }
    return y;
}

static float scr_saved(Screen *s, float y) {
    (void)s;
    y = large_title(y, "保存した旅", NULL);
    if (A.saved_count == 0) {
        float x = left(), w = inner_w(), h = 220;
        ui_rrect(x, y, w, h, 16, ui.th.card);
        ui_circle(x + w / 2, y + 62, 30, ui.th.blue_soft);
        ui_icon(ICON_BOOKMARK, x + w / 2 - 15, y + 47, 30, ui.th.blue_text);
        text_draw_center(FONT_BOLD, fs(17), x + w / 2, y + 110, ui.th.label, "保存した旅はまだありません");
        text_draw_wrapped(FONT_REGULAR, fs(15), x + 24, y + 142, w - 48, fs(15) * 1.5f, ui.th.label2,
                          "行き先を開いて「この旅を保存」を押すと、ここに並びます。圏外でも見られます。", 0, 1);
        return y + h;
    }
    for (int i = 0; i < A.saved_count; i++) {
        SavedTrip *t = &A.saved[i];
        int r = region_by_id(t->region_id);
        if (r < 0) continue;
        const Region *rg = &REGIONS[r];
        float x = left(), w = inner_w(), h = 16 + fs(17) * 1.45f + fs(14) * 1.45f + 16;
        int p = ui_pressed(x, y, w, h);
        int first = i == 0, last = i == A.saved_count - 1;
        Color bg = pressed_card(p);
        if (first && last) ui_rrect(x, y, w, h, 14, bg);
        else if (first) { ui_rrect(x, y, w, h, 14, bg); ui_rect(x, y + h - 14, w, 14, bg); }
        else if (last) { ui_rrect(x, y, w, h, 14, bg); ui_rect(x, y, w, 14, bg); }
        else ui_rect(x, y, w, h, bg);
        ui_rrect(x + 14, y + h / 2 - 18, 36, 36, 9, ui.th.blue_soft);
        ui_icon(ICON_PIN, x + 22, y + h / 2 - 10, 20, ui.th.blue_text);
        text_draw(FONT_BOLD, fs(17), x + 62, y + 16, ui.th.label, rg->name, -1);
        char line[160], dl[16];
        days_label(t->days, dl, sizeof dl);
        SDL_snprintf(line, sizeof line, "%s ・ %sから%s ・ %sに保存", rg->pref, ORIGINS[t->origin].name, dl, t->date);
        text_draw(FONT_REGULAR, fs(14), x + 62, y + 16 + fs(17) * 1.45f, ui.th.label2, line, -1);
        ui_icon(ICON_CHEVRON_R, x + w - 28, y + h / 2 - 7, 14, ui.th.label3);
        if (!last) ui_hairline(x + 62, y + h - 1.0f / ui.scale, w - 62, ui.th.sep);
        if (ui_hit(x, y, w, h)) open_detail(r, t->days, t->origin, t->genres);
        y += h;
    }
    y = footnote(y, "保存した旅は、この端末の中にだけ残ります。");
    return y;
}

static float scr_settings(Screen *s, float y) {
    (void)s;
    y = large_title(y, "設定", NULL);
    float x = left(), w = inner_w();

    y = section(y, "表示");
    {
        float h = 16 + (fs(15) * 1.45f + 8 + 34 + 16) * 3;
        ui_rrect(x, y, w, h, 14, ui.th.card);
        float cy = y + 16;
        text_draw(FONT_REGULAR, fs(15), x + 16, cy, ui.th.label, "配色", -1);
        cy += fs(15) * 1.45f + 8;
        static const char *const th[] = {"端末に合わせる", "明るい", "暗い"};
        if (segmented(x + 16, cy, w - 32, th, 3, &A.theme_mode)) { apply_theme(); save_prefs(); }
        cy += 34 + 16;
        text_draw(FONT_REGULAR, fs(15), x + 16, cy, ui.th.label, "文字の大きさ", -1);
        cy += fs(15) * 1.45f + 8;
        static const char *const ts[] = {"ふつう", "大きめ"};
        if (segmented(x + 16, cy, w - 32, ts, 2, &A.text_large)) { apply_theme(); save_prefs(); }
        cy += 34 + 16;
        text_draw(FONT_REGULAR, fs(15), x + 16, cy, ui.th.label, "動き", -1);
        cy += fs(15) * 1.45f + 8;
        static const char *const mo[] = {"あり", "へらす"};
        if (segmented(x + 16, cy, w - 32, mo, 2, &A.reduce_motion)) save_prefs();
        y += h;
    }

    y = section(y + 6, "旅の初期設定");
    if (list_row(x, y, w, 50, "出発する街", ORIGINS[A.origin].name, 1, 0, 1, 1)) push(SCR_ORIGIN);
    y += 50;

    y = section(y + 6, "このアプリについて");
    char data[64];
    SDL_snprintf(data, sizeof data, "%dエリア・%dか所", REGION_COUNT, SPOT_COUNT);
    list_row(x, y, w, 50, "収録", data, 0, 0, 1, 0);
    y += 50;
    if (list_row(x, y, w, 50, "行き先の選びかた", NULL, 1, 0, 0, 0)) push(SCR_ABOUT_AI);
    y += 50;
    if (list_row(x, y, w, 50, "データの出典", NULL, 1, 0, 0, 0)) push(SCR_CREDITS);
    y += 50;
    list_row(x, y, w, 50, "版", APP_VERSION, 0, 0, 0, 1);
    y += 50;
    y = footnote(y, "旅さきは通信をしません。位置情報も使わず、希望の文や保存した旅は端末の外に出ません。");
    return y;
}

static float text_card(float y, const char *title, const char *body) {
    float x = left(), w = inner_w(), pad = 16;
    float h = pad + (title ? fs(17) * 1.45f + 4 : 0) +
              text_draw_wrapped(FONT_REGULAR, fs(15), 0, 0, w - 2 * pad, fs(15) * 1.6f, ui.th.label, body, 0, 0) + pad;
    ui_rrect(x, y, w, h, 14, ui.th.card);
    float cy = y + pad;
    if (title) { text_draw(FONT_BOLD, fs(17), x + pad, cy, ui.th.label, title, -1); cy += fs(17) * 1.45f + 4; }
    text_draw_wrapped(FONT_REGULAR, fs(15), x + pad, cy, w - 2 * pad, fs(15) * 1.6f, ui.th.label, body, 0, 1);
    return y + h + 12;
}

static float scr_about_ai(Screen *s, float y) {
    (void)s;
    y = large_title(y, "行き先の選びかた", NULL);
    y = text_card(y, "1. 希望を読む",
                  "書いた文から、気分（温泉・歴史・海など）、季節のもの（紅葉・桜・夜景）、日程（日帰り・1泊）、出発地（「大阪から」）、"
                  "行きたい県や場所の名前を読み取ります。札で選んだ気分も足します。");
    y = text_card(y, "2. エリアに点数をつける",
                  "収録したエリアごとに、気分に合う見どころの数、名所の多さ、いまの季節に見頃のもの、出発地からの時間が日程に合うかを足し合わせます。"
                  "同じ県ばかりにならないように並べ替えます。");
    y = text_card(y, "3. 回りかたを組む",
                  "玄関口の駅から近い順に、好みに合う所を選び、滞在の目安・開いている時間・お昼をはさんで1日に入る分だけ並べます。");
    y = text_card(y, "端末の中だけで動きます",
                  "大きな言語モデルは使っていません。通信をしないので、圏外でも同じ答えが出ます。"
                  "移動の時間は距離からの目安なので、出かける前に時刻表で確かめてください。");
    return y;
}

static float scr_credits(Screen *s, float y) {
    (void)s;
    y = large_title(y, "データの出典", NULL);
    y = text_card(y, "スポットの説明文",
                  "ウィキペディア日本語版の記事をもとに、旅さきで短く書き直したものです。"
                  "© ウィキペディアの執筆者（CC BY-SA 4.0）。");
    y = text_card(y, "スポットの名前・位置・分類",
                  "Wikidata（CC0 1.0）、ウィキペディア、自治体のオープンデータ、旅さきプロジェクトで集めて確かめたもの。"
                  "OpenStreetMap 由来の項目は © OpenStreetMap contributors（ODbL 1.0）。");
    y = text_card(y, "書体",
                  "Noto Sans JP（SIL Open Font License 1.1）。");
    y = text_card(y, "部品",
                  "SDL 3（zlib License）、stb_truetype（パブリックドメイン / MIT）。");
    y = footnote(y, "収録はリポジトリの kb/ から app-c/tools/gen_data.py で作っています。位置を Yahoo! のサービスで求めたスポットは入れていません。");
    return y;
}

/* ------------------------------------------------------------------ */
/* 画面を描く                                                           */
/* ------------------------------------------------------------------ */

static const char *screen_title(const Screen *s) {
    switch (s->type) {
    case SCR_HOME: return "旅さき";
    case SCR_RESULTS: return "おすすめの行き先";
    case SCR_DETAIL: return REGIONS[s->region].name;
    case SCR_ORIGIN: return "出発地";
    case SCR_SAVED: return "保存した旅";
    case SCR_SETTINGS: return "設定";
    case SCR_CREDITS: return "データの出典";
    case SCR_ABOUT_AI: return "行き先の選びかた";
    }
    return "";
}

static void draw_screen(Screen *s, float x0, int depth) {
    OX = x0;
    /* 地 */
    ui_rect(x0, 0, ui.w, ui.h, ui.th.bg);
    float y0 = content_top() - s->scroll;
    float y = y0;
    ui.hit_min_y = content_top();
    ui.hit_max_y = tabbar_top();
    /* 浮かべたボタンの下は、うしろの画面を押せないようにする */
    float float_y = tabbar_top() - 54 - 12;
    if (s->type == SCR_HOME && A.float_cta) ui.hit_max_y = float_y - 8;
    switch (s->type) {
    case SCR_HOME: y = scr_home(s, y); break;
    case SCR_RESULTS: y = scr_results(s, y); break;
    case SCR_DETAIL: y = scr_detail(s, y); break;
    case SCR_ORIGIN: y = scr_origin(s, y); break;
    case SCR_SAVED: y = scr_saved(s, y); break;
    case SCR_SETTINGS: y = scr_settings(s, y); break;
    case SCR_CREDITS: y = scr_credits(s, y); break;
    case SCR_ABOUT_AI: y = scr_about_ai(s, y); break;
    }
    s->content_h = y - y0 + 28;
    if (s->type == SCR_HOME) s->content_h += 54 + 12;   /* 浮かべたボタンの分 */

    /* 条件の欄が長くて「行き先を提案してもらう」が画面の下に隠れたら、タブの上に浮かべる */
    if (s->type == SCR_HOME) {
        A.float_cta = A.cta_inline_y + 54 > float_y + 2;
        if (A.float_cta) {
            ui.hit_min_y = float_y - 8;
            ui.hit_max_y = tabbar_top();
            ui_vgradient(x0, float_y - 26, ui.w, 26, color_alpha(ui.th.bg, 0), ui.th.bg);
            ui_rect(x0, float_y, ui.w, tabbar_top() - float_y, ui.th.bg);
            if (hero_button(left(), float_y, inner_w(), "行き先を提案してもらう", ui.th.bg)) run_search();
        }
    }

    /* 上のバー: 大きな見出しが隠れたら、小さな見出しを出す */
    ui.hit_min_y = 0;
    ui.hit_max_y = content_top();
    float fade = (s->scroll - 24) / 24;
    if (fade < 0) fade = 0;
    if (fade > 1) fade = 1;
    float bar_h = content_top();
    if (fade > 0) {
        ui_rect(x0, 0, ui.w, bar_h, color_alpha(ui.th.bar, fade));
        ui_hairline(x0, bar_h - 1.0f / ui.scale, ui.w, color_alpha(ui.th.sep, fade));
        text_draw_center(FONT_BOLD, fs(17), x0 + ui.w / 2, ui.safe_top + (NAV_H - text_line_height(fs(17))) / 2,
                         color_alpha(ui.th.label, fade), screen_title(s));
    } else if (s->type != SCR_HOME) {
        ui_rect(x0, 0, ui.w, bar_h, ui.th.bg);
    }
    if (depth > 1) {
        float bx = x0 + 8 + ui.safe_left, by = ui.safe_top;
        int p = ui_pressed(bx, by, 96, NAV_H);
        Color c = p ? color_alpha(ui.th.blue_text, 0.5f) : ui.th.blue_text;
        ui_icon(ICON_CHEVRON_L, bx, by + NAV_H / 2 - 11, 22, c);
        text_draw(FONT_REGULAR, fs(17), bx + 22, by + (NAV_H - text_line_height(fs(17))) / 2, c, "戻る", -1);
        if (ui_hit(bx, by, 96, NAV_H)) { blur_field(); pop(); }
    }
    ui.hit_min_y = content_top();
    ui.hit_max_y = tabbar_top();
}

/* 下のタブ（アイコンと名前は元のまま。色は app1 のテラコッタ） */
static void draw_tabbar(void) {
    float y = tabbar_top();
    ui.hit_min_y = y;
    ui.hit_max_y = ui.h;
    ui_rect(0, y, ui.w, ui.h - y, ui.th.bar);
    ui_hairline(0, y, ui.w, ui.th.sep);
    static const char *const names[TAB_COUNT] = {"さがす", "保存した旅", "設定"};
    static const int icons[TAB_COUNT] = {ICON_SEARCH, ICON_BOOKMARK, ICON_SETTINGS};
    float tw = (ui.w - ui.safe_left - ui.safe_right) / TAB_COUNT;
    for (int i = 0; i < TAB_COUNT; i++) {
        float x = ui.safe_left + tw * (float)i;
        int on = i == A.tab;
        Color c = on ? ui.th.blue_text : ui.th.label3;
        int icon = icons[i];
        if (icon == ICON_BOOKMARK && on) icon = ICON_BOOKMARK_FILL;
        /* 選んだ瞬間に、アイコンが小さく跳ねる */
        float bt = on && motion_on() ? (float)((ui.now - A.tab_t) / 0.32) : 1;
        float lift = bt < 1 ? SDL_sinf(clamp01(bt) * 3.14159f) * 4 : 0;
        ui_icon(icon, x + tw / 2 - 13, y + 5 - lift, 26, c);
        text_draw_center(on ? FONT_BOLD : FONT_REGULAR, 10.5f, x + tw / 2, y + 31, c, names[i]);
        if (ui_hit(x, y, tw, TAB_H)) {
            blur_field();
            A.tab_t = ui.now;
            fx_keep(0.35);
            if (A.tab == i) {
                /* 同じタブをもう一度: 一番上に戻る */
                Stack *st = cur_stack();
                if (st->depth > 1) { A.anim_from = st->s[st->depth - 1]; st->depth = 1; A.anim = -1; A.anim_start = ui.now; }
                else st->s[0].vel = 0, st->s[0].scroll = 0;
            } else {
                A.tab = i;
                A.anim = 0;
                if (i == TAB_SEARCH && cur_stack()->depth == 1) { A.home_enter = ui.now; fx_keep(1.0); }
            }
        }
    }
}

static float ease_out(float t) { return 1 - powf(1 - t, 3); }

static void draw_frame(void) {
    Stack *st = cur_stack();
    float t = 1;
    if (A.anim) {
        t = (float)((ui.now - A.anim_start) / ANIM_SEC);
        if (t >= 1) { t = 1; A.anim = 0; }
    }
    ui.blocked = A.anim != 0;
    float e = ease_out(t);
    if (A.anim == 1 && st->depth >= 2) {
        /* 進む: 下の画面は少し左へ、新しい画面が右から */
        int tap = ui.tap; ui.tap = 0;
        draw_screen(&st->s[st->depth - 2], -ui.w * 0.3f * e, st->depth - 1);
        ui_rect(0, 0, ui.w, ui.h, rgba(0, 0, 0, (Uint8)(e * (ui.th.dark ? 90 : 40))));
        ui.tap = tap;
        float x = ui.w * (1 - e);
        ui_rect(x - 10, 0, 10, ui.h, rgba(0, 0, 0, (Uint8)(18 * e)));
        draw_screen(&st->s[st->depth - 1], x, st->depth);
    } else if (A.anim == -1) {
        draw_screen(&st->s[st->depth - 1], -ui.w * 0.3f * (1 - e), st->depth);
        ui_rect(0, 0, ui.w, ui.h, rgba(0, 0, 0, (Uint8)((1 - e) * (ui.th.dark ? 90 : 40))));
        float x = ui.w * e;
        ui_rect(x - 10, 0, 10, ui.h, rgba(0, 0, 0, (Uint8)(18 * (1 - e))));
        draw_screen(&A.anim_from, x, st->depth + 1);
    } else {
        draw_screen(top(), 0, st->depth);
    }
    ui.blocked = 0;
    draw_tabbar();
    ui.tap = 0;
}

/* ------------------------------------------------------------------ */
/* 指の動き（引っぱって動かす・はじく）                                 */
/* ------------------------------------------------------------------ */

static float max_scroll(const Screen *s) {
    float visible = tabbar_top() - content_top();
    float m = s->content_h - visible;
    return m > 0 ? m : 0;
}

static void update_scroll(float dt) {
    Screen *s = top();
    float mx = max_scroll(s);
    if (ui.down && ui.dragging && !A.anim) {
        float target = s->drag_scroll - (ui.my - ui.py);
        /* 端を超えたら重くする */
        if (target < 0) target = target / 3;
        else if (target > mx) target = mx + (target - mx) / 3;
        s->scroll = target;
        s->vel = 0;
        return;
    }
    if (s->vel != 0) {
        s->scroll += s->vel * dt;
        s->vel *= powf(0.135f, dt);         /* はじいたあと、だんだん止まる */
        if (fabsf(s->vel) < 8) s->vel = 0;
        if (s->scroll < 0 || s->scroll > mx) s->vel *= powf(0.0001f, dt);
    }
    if (s->vel == 0 || s->scroll < -80 || s->scroll > mx + 80) {
        if (s->scroll < 0) s->scroll += (0 - s->scroll) * (1 - powf(0.0005f, dt));
        if (s->scroll > mx) s->scroll += (mx - s->scroll) * (1 - powf(0.0005f, dt));
        if (fabsf(s->scroll) < 0.3f) s->scroll = 0;
        if (s->scroll > mx && s->scroll - mx < 0.3f) s->scroll = mx;
    }
}

static int is_animating(void) {
    Screen *s = top();
    float mx = max_scroll(s);
    return A.anim || s->vel != 0 || s->scroll < 0 || s->scroll > mx + 0.01f || ui.down || A.focused ||
           ui.now < A.fx_until || ambient_active() || art_busy();
}

/* ------------------------------------------------------------------ */
/* 試験用の自動操作（TABISAKI_SHOTS=出力先 のときだけ）                  */
/* ------------------------------------------------------------------ */

#ifdef TABISAKI_SHOTS
static const char *shots_dir;
static int shot_step;
static double shot_next;

static void save_shot(const char *name) {
    SDL_Surface *sf = SDL_RenderReadPixels(A.ren, NULL);
    if (!sf) return;
    char path[600];
    SDL_snprintf(path, sizeof path, "%s/%s.bmp", shots_dir, name);
    SDL_SaveBMP(sf, path);
    SDL_DestroySurface(sf);
    SDL_Log("撮った: %s", path);
}

/* 本物の入力と同じ道を通すため、SDL のイベントとして押して離す */
static void fake_tap(float x, float y) {
    SDL_Event e;
    SDL_zero(e);
    e.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    e.button.button = SDL_BUTTON_LEFT;
    e.button.windowID = SDL_GetWindowID(A.win);
    e.button.x = x * ui.scale;
    e.button.y = y * ui.scale;
    SDL_PushEvent(&e);
    e.type = SDL_EVENT_MOUSE_BUTTON_UP;
    SDL_PushEvent(&e);
}

static void fake_scroll(float dy) { top()->scroll += dy; }

/* 戻り値: 0 = 続ける、1 = 終わり */
/* 絵の見本帳（TABISAKI_ARTSHEET=1）: いろいろなエリアの絵を並べて撮る */
static int art_sheet_page = -1;
static int art_sheet_regions[64], art_sheet_count;

static void art_sheet_pick(void) {
    int seen[256] = {0};
    for (int i = 0; i < REGION_COUNT && art_sheet_count < 64; i++) {
        int k = art_kind(i) & 255;
        if (seen[k]++) continue;
        art_sheet_regions[art_sheet_count++] = i;
    }
}

static void art_sheet_draw(void) {
    ui_rect(0, 0, ui.w, ui.h, ui.th.bg);
    float y = ui.safe_top + 4;
    for (int k = 0; k < 4; k++) {
        int idx = art_sheet_page * 4 + k;
        if (idx >= art_sheet_count) break;
        int rg = art_sheet_regions[idx];
        draw_postcard(16, y, ui.w - 32, 150, rg);
        char buf[96];
        SDL_snprintf(buf, sizeof buf, "%s（%s）%02x", REGIONS[rg].name, REGIONS[rg].pref, art_kind(rg));
        text_draw(FONT_BOLD, 13, 24, y + 150 - 24, rgba(255, 255, 255, 255), buf, -1);
        draw_postcard(16 + (float)k * 86, ui.h - ui.safe_bottom - 96, 78, 78, rg);
        y += 162;
    }
}

static int shots_tick(void) {
    if (ui.now < shot_next) return 0;
    if (SDL_getenv("TABISAKI_ARTSHEET")) {
        shot_next = ui.now + 2.0;
        if (art_sheet_page < 0) { art_sheet_pick(); art_sheet_page = 0; return 0; }
        char name[32];
        SDL_snprintf(name, sizeof name, "art-%02d", art_sheet_page);
        save_shot(name);
        art_sheet_page++;
        return art_sheet_page * 4 >= art_sheet_count;
    }
    shot_next = ui.now + 0.6;
    switch (shot_step++) {
    case 0: break;
    case 1: save_shot("01-home"); break;
    case 2: fake_tap(A.field_x + 60, A.field_y + 20);                 /* 入力欄 */ break;
    case 3: SDL_snprintf(A.query, sizeof A.query, "紅葉がきれいな温泉に1泊したい"); break;
    case 4: save_shot("02-typing"); break;
    case 5: top()->scroll += A.cond_y - 330; break;   /* こだわりの行が見える所まで */
    case 6: fake_tap(A.cond_x + A.cond_w - 30, A.cond_y + 20); shot_next = ui.now + 0.18;   /* こだわりを開く */ break;
    case 7: save_shot("03-cond-opening"); break;
    case 8: save_shot("04-cond-open"); break;
    case 9: fake_tap(A.cond_x + A.cond_w - 30, A.cond_y + 20); top()->scroll = 0; break;
    case 10: top()->scroll += A.chip_y[0] - 430; break;   /* 気分の札が見える所まで */
    case 11: fake_tap(A.chip_x[0] + 12, A.chip_y[0] + 12); shot_next = ui.now + 0.16;   /* 「温泉」 */ break;
    case 12: save_shot("05-chip-filling"); break;
    case 13: fake_tap(A.chip_x[1] + 12, A.chip_y[1] + 12);   /* 「自然」 */ break;
    case 14: save_shot("06-home-scrolled"); fake_scroll(420); break;
    case 15: save_shot("07-home-nearby"); break;
    case 16: top()->scroll = 0; A.people = 2; A.budget = 30000; break;
    case 17: fake_tap(A.cta_x + A.cta_w * 0.7f, A.cta_y + 20); shot_next = ui.now + 0.14;   /* 行き先を提案してもらう */ break;
    case 18: save_shot("08-push"); break;
    case 19: save_shot("09-results"); break;
    case 20: fake_scroll(420); break;
    case 21: save_shot("10-results-scrolled"); break;
    case 22: open_detail(A.result.items[0].region, A.result.days, A.result.origin, A.result.genres); break;
    case 23: save_shot("11-detail"); break;
    case 24: toggle_saved(top()); A.tab = TAB_SAVED; A.tab_t = ui.now; break;
    case 25: save_shot("12-saved"); break;
    case 26: A.tab = TAB_SETTINGS; break;
    case 27: save_shot("13-settings"); break;
    default: return 1;
    }
    return 0;
}
#endif

/* ------------------------------------------------------------------ */
/* SDL の入口                                                           */
/* ------------------------------------------------------------------ */

SDL_AppResult SDL_AppInit(void **appstate, int argc, char **argv) {
    (void)appstate; (void)argc; (void)argv;
    SDL_SetAppMetadata("旅さき", APP_VERSION, "jp.tabisaki.app.c");
    SDL_SetHint(SDL_HINT_ORIENTATIONS, "Portrait PortraitUpsideDown");
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        SDL_Log("SDL_Init: %s", SDL_GetError());
        return SDL_APP_FAILURE;
    }
    /* 携帯ではウィンドウが画面いっぱいになります。全画面（SDL_WINDOW_FULLSCREEN）に
     * しないのは、時刻や電池の表示（ステータスバー）を残すためです。 */
    SDL_WindowFlags flags = SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_RESIZABLE;
    int ww = 390, wh = 844;
    const char *sz = SDL_getenv("TABISAKI_SIZE");     /* 例 "390x844"（pt） */
    if (sz) sscanf(sz, "%dx%d", &ww, &wh);
    const char *sc = SDL_getenv("TABISAKI_SCALE");
    if (sc) { ww = (int)(ww * SDL_atof(sc)); wh = (int)(wh * SDL_atof(sc)); }
    if (!SDL_CreateWindowAndRenderer("旅さき", ww, wh, flags, &A.win, &A.ren)) {
        SDL_Log("ウィンドウを作れません: %s", SDL_GetError());
        return SDL_APP_FAILURE;
    }
    SDL_SetRenderVSync(A.ren, 1);

    char *pp = SDL_GetPrefPath("tabisaki", "tabisaki-c");
    if (pp) { SDL_snprintf(A.pref_path, sizeof A.pref_path, "%s", pp); SDL_free(pp); }
    A.days = DAYS_DAYTRIP;
    A.origin = 2;
    A.people = 1;
    A.featured_key = -1;
    load_prefs();

    SDL_Time now;
    SDL_DateTime dt;
    SDL_GetCurrentTime(&now);
    SDL_TimeToDateTime(now, &dt, true);
    A.month = dt.month;
    A.year = dt.year;
    A.day = dt.day;
    A.hour = dt.hour;
    const char *fake_hour = SDL_getenv("TABISAKI_HOUR");   /* 試験用 "16" */
    if (fake_hour) A.hour = SDL_atoi(fake_hour);
    const char *fake_date = SDL_getenv("TABISAKI_DATE");   /* 試験用 "11-20" */
    if (fake_date) sscanf(fake_date, "%d-%d", &A.month, &A.day);

    ui_init(A.win, A.ren);
    if (!text_init(A.ren, "fonts/NotoSansJP-Regular.ttf", "fonts/NotoSansJP-Bold.ttf")) {
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "旅さき", "書体（fonts/）が見つかりません。", A.win);
        return SDL_APP_FAILURE;
    }
    ui_update_metrics();
    apply_theme();

    for (int t = 0; t < TAB_COUNT; t++) {
        A.tabs[t].depth = 1;
        A.tabs[t].s[0].type = t == TAB_SEARCH ? SCR_HOME : t == TAB_SAVED ? SCR_SAVED : SCR_SETTINGS;
    }
    A.last_frame = (double)SDL_GetTicksNS() / 1e9;
    A.days_thumb = -1;
    A.mix_thumb = -1;
    A.last_input = A.home_enter = ui.now = A.last_frame;
    A.fx_until = A.home_enter + 1.2;
#ifdef TABISAKI_SHOTS
    shots_dir = SDL_getenv("TABISAKI_SHOTS");
#endif
    return SDL_APP_CONTINUE;
}

static void delete_last_char(void) {
    int n = (int)SDL_strlen(A.query);
    if (n > 0) A.query[n - utf8_prev_len(A.query, n)] = 0;
}

SDL_AppResult SDL_AppEvent(void *appstate, SDL_Event *ev) {
    (void)appstate;
    SDL_ConvertEventToRenderCoordinates(A.ren, ev);
    if (ev->type == SDL_EVENT_MOUSE_BUTTON_DOWN || ev->type == SDL_EVENT_MOUSE_MOTION || ev->type == SDL_EVENT_MOUSE_WHEEL ||
        ev->type == SDL_EVENT_KEY_DOWN || ev->type == SDL_EVENT_TEXT_INPUT || ev->type == SDL_EVENT_TEXT_EDITING ||
        ev->type == SDL_EVENT_WILL_ENTER_FOREGROUND || ev->type == SDL_EVENT_DID_ENTER_FOREGROUND)
        A.last_input = (double)SDL_GetTicksNS() / 1e9;
    switch (ev->type) {
    case SDL_EVENT_QUIT:
        save_prefs();
        return SDL_APP_SUCCESS;
    case SDL_EVENT_WILL_ENTER_BACKGROUND:
    case SDL_EVENT_TERMINATING:
        save_prefs();
        break;
    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
    case SDL_EVENT_WINDOW_RESIZED:
    case SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED:
    case SDL_EVENT_WINDOW_SAFE_AREA_CHANGED:
        ui_update_metrics();
        break;
    case SDL_EVENT_RENDER_TARGETS_RESET:
    case SDL_EVENT_RENDER_DEVICE_RESET:
        art_reset();   /* 覚えていた絵は消えているので描き直す */
        break;
    case SDL_EVENT_SYSTEM_THEME_CHANGED:
        apply_theme();
        break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
        if (ev->button.button != SDL_BUTTON_LEFT) break;
        ui.down = 1;
        ui.dragging = 0;
        ui.px = ui.mx = ev->button.x / ui.scale;
        ui.py = ui.my = ev->button.y / ui.scale;
        top()->drag_scroll = top()->scroll;
        top()->vel = 0;
        A.vel_y = 0;
        A.last_move_t = ui.now;
        A.last_move_y = ui.my;
        break;
    case SDL_EVENT_MOUSE_MOTION:
        ui.mx = ev->motion.x / ui.scale;
        ui.my = ev->motion.y / ui.scale;
        if (ui.down) {
            if (!ui.dragging && fabsf(ui.my - ui.py) + fabsf(ui.mx - ui.px) > 8) {
                ui.dragging = 1;
                /* 動かし始めの 8pt で跳ねないように */
                top()->drag_scroll = top()->scroll + (ui.my - ui.py);
            }
            double t = (double)SDL_GetTicksNS() / 1e9;
            double dtm = t - A.last_move_t;
            if (dtm > 0.004) {
                float v = (float)((ui.my - A.last_move_y) / dtm);
                A.vel_y = A.vel_y * 0.3f + v * 0.7f;
                A.last_move_t = t;
                A.last_move_y = ui.my;
            }
        }
        break;
    case SDL_EVENT_MOUSE_BUTTON_UP:
        if (ev->button.button != SDL_BUTTON_LEFT) break;
        ui.mx = ev->button.x / ui.scale;
        ui.my = ev->button.y / ui.scale;
        if (!ui.dragging) {
            ui.tap = 1;
            ui.tx = ui.px;
            ui.ty = ui.py;
            /* 入力欄の外を押したら、キーボードを閉じる（入力欄は描くときに開き直す） */
            if (A.focused && ui.py > content_top() &&
                !(top()->type == SCR_HOME && ui.px >= A.field_x && ui.px < A.field_x + A.field_w &&
                  ui.py >= A.field_y && ui.py < A.field_y + A.field_h))
                blur_field();
        } else {
            double since = (double)SDL_GetTicksNS() / 1e9 - A.last_move_t;
            top()->vel = since < 0.08 ? -A.vel_y : 0;
            if (top()->vel > 4000) top()->vel = 4000;
            if (top()->vel < -4000) top()->vel = -4000;
        }
        ui.down = 0;
        ui.dragging = 0;
        break;
    case SDL_EVENT_MOUSE_WHEEL:
        top()->scroll -= ev->wheel.y * 48;
        {
            float mx = max_scroll(top());
            if (top()->scroll < 0) top()->scroll = 0;
            if (top()->scroll > mx) top()->scroll = mx;
        }
        break;
    case SDL_EVENT_TEXT_INPUT:
        if (A.focused && SDL_strlen(A.query) + SDL_strlen(ev->text.text) < sizeof A.query - 1) {
            SDL_strlcat(A.query, ev->text.text, sizeof A.query);
            A.composing[0] = 0;
        }
        break;
    case SDL_EVENT_TEXT_EDITING:
        if (A.focused) SDL_snprintf(A.composing, sizeof A.composing, "%s", ev->edit.text ? ev->edit.text : "");
        break;
    case SDL_EVENT_KEY_DOWN:
        if (ev->key.key == SDLK_AC_BACK || ev->key.key == SDLK_ESCAPE) {
            if (A.focused) blur_field();
            else if (cur_stack()->depth > 1) pop();
            else if (A.tab != TAB_SEARCH) A.tab = TAB_SEARCH;
            else if (ev->key.key == SDLK_AC_BACK) return SDL_APP_SUCCESS;
        } else if (A.focused && !A.composing[0]) {
            if (ev->key.key == SDLK_BACKSPACE) delete_last_char();
            else if (ev->key.key == SDLK_RETURN || ev->key.key == SDLK_KP_ENTER) run_search();
        }
        break;
    default:
        break;
    }
    A.dirty = 1;
    return SDL_APP_CONTINUE;
}

SDL_AppResult SDL_AppIterate(void *appstate) {
    (void)appstate;
    double now = (double)SDL_GetTicksNS() / 1e9;
    float dt = (float)(now - A.last_frame);
    if (dt > 0.05f) dt = 0.05f;
    A.last_frame = now;
    ui.now = now;
    A.frame_dt = dt;
    if (ambient_active()) A.amb_t += dt;
    art_frame();

#ifdef TABISAKI_SHOTS
    if (shots_dir && shots_tick()) return SDL_APP_SUCCESS;
#endif
    update_scroll(dt);
    SDL_SetRenderDrawColor(A.ren, ui.th.bg.r, ui.th.bg.g, ui.th.bg.b, 255);
    SDL_RenderClear(A.ren);
    draw_frame();
#ifdef TABISAKI_SHOTS
    if (art_sheet_page >= 0) art_sheet_draw();
#endif
    SDL_RenderPresent(A.ren);
    A.frames++;
    A.dirty = 0;
    /* 動きが無いときは、次の入力まで眠る（電池のため） */
#ifdef TABISAKI_SHOTS
    if (shots_dir) return SDL_APP_CONTINUE;
#endif
    SDL_SetHint(SDL_HINT_MAIN_CALLBACK_RATE, is_animating() ? "0" : "waitevent");
    return SDL_APP_CONTINUE;
}

void SDL_AppQuit(void *appstate, SDL_AppResult result) {
    (void)appstate; (void)result;
    save_prefs();
    art_reset();
    text_quit();
}
