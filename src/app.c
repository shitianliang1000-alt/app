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
#include "ai.h"
#include "transit.h"

#define APP_VERSION "1.0.0"

/* ------------------------------------------------------------------ */
/* 状態                                                                */
/* ------------------------------------------------------------------ */

enum { SCR_HOME, SCR_SEARCH, SCR_RESULTS, SCR_DETAIL, SCR_ORIGIN, SCR_PICK, SCR_SAVED, SCR_SETTINGS, SCR_CREDITS, SCR_ABOUT_AI };
enum { TAB_HOME, TAB_SEARCH, TAB_SAVED, TAB_SETTINGS, TAB_COUNT };

typedef struct {
    int type;
    float scroll, vel, content_h;
    float drag_scroll;            /* 引っぱり始めたときの位置 */
    int region, days, origin;     /* SCR_DETAIL */
    int transport, people;        /* SCR_DETAIL: 移動手段と人数（費用の目安に使う） */
    int depart, back;             /* SCR_DETAIL: 出発・帰宅の時刻（分） */
    uint32_t genres;
    Plan plan;
    int ymd, wday;                /* SCR_DETAIL: 出かける日（20261220 と曜日。0 = 日曜） */
    Ride ride[PLAN_MAX];          /* SCR_DETAIL: 時刻表で見つかった便（その見どころへの移動） */
    unsigned char has_ride[PLAN_MAX];
    int ride_late;                /* 便に合わせたので、帰りがおそくなる分（分） */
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
    int depart, back;             /* 出発・帰宅の時刻（0時からの分） */
    float card_h[4];              /* 条件のカードの高さ（描いて測った値） */
    int slider_grab;              /* つかんでいるつまみ（0 なし、1 予算、2 出発、3 帰宅） */
    float press_scroll;           /* 押したときの画面の位置 */
    float budget_knob;            /* 予算のつまみの位置 0〜1 */
    double budget_t;              /* 予算を変えた時刻（数字が浮く） */
    int fit_key, fit_budget, fit_count;   /* 予算に収まるエリアの数（覚えておく） */
    float budget_y, time_y, plan_y;   /* 試験の自動操作が使う */
    int mood_region[GENRE_COUNT]; /* 気分の札の絵に使うエリア */
    char result_text[512];        /* 一覧の元になった文 */
    float tab_anim;               /* タブの下の丸い札の位置 */
    float budget_shown;           /* 数え上がっていく予算の数字 */
    /* ローカルAI */
    int ai_on;                    /* 設定で使う（パソコンのとき） */
    int ai_status;                /* AI_* */
    double ai_t;                  /* 問い合わせた・答えが来た時刻 */
    char ai_note[SUGGEST_MAX][AI_NOTE_LEN];
    char ai_summary[400], ai_error[256];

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
    SDL_IOprintf(io, "depart=%d\nback=%d\nai=%d\n", A.depart, A.back, A.ai_on);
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
        else if (sscanf(line, "depart=%d", &v) == 1 && v >= 5 * 60 && v <= 22 * 60) A.depart = v;
        else if (sscanf(line, "back=%d", &v) == 1 && v >= 7 * 60 && v <= 24 * 60) A.back = v;
        else if (sscanf(line, "ai=%d", &v) == 1) A.ai_on = v ? 1 : 0;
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

static int days_in_month(int y, int m);
static void trip_date_y(int which, int *year, int *month, int *day, int *wday);

/* ---- 電車・バスの時刻（gtfs/ の時刻の束。入っていなければ距離の目安のまま） ---- */
static void transit_ensure(void) {
    static int tried;
    if (tried) return;
    tried = 1;
    char *list = SDL_LoadFile("gtfs/feeds.txt", NULL);
    if (!list) return;
    int trips = 0;
    for (char *line = list, *next; line && *line; line = next) {
        next = SDL_strchr(line, '\n');
        if (next) *next++ = 0;
        size_t n = SDL_strlen(line);
        while (n && (line[n - 1] == '\r' || line[n - 1] == ' ')) line[--n] = 0;
        if (!n || line[0] == '#') continue;
        char path[160];
        SDL_snprintf(path, sizeof path, "gtfs/%s", line);
        size_t len = 0;
        char *buf = SDL_LoadFile(path, &len);
        if (buf) { trips += transit_load_pack(buf, len); SDL_free(buf); }
    }
    SDL_free(list);
    SDL_Log("時刻表: %d の束・%d 便", transit_feed_count(), trips);
}

/* 回りかたの「バス・電車で」の移動に、時刻表の便をあて、着く時刻をその便に合わせて後ろへずらす */
static void find_rides(Screen *s) {
    SDL_zeroa(s->has_ride);
    s->ride_late = 0;
    transit_ensure();
    if (!transit_feed_count()) return;
    int y, m, d, w;
    trip_date_y(A.trip_day, &y, &m, &d, &w);
    s->ymd = y * 10000 + m * 100 + d;
    s->wday = w;
    const Region *rg = &REGIONS[s->region];
    Plan *p = &s->plan;
    int shift = 0;
    for (int i = 0; i < p->count; i++) {
        PlanStop *ps = &p->stops[i];
        if (i > 0 && p->stops[i - 1].day != ps->day) { p->day_end[p->stops[i - 1].day - 1] += shift; shift = 0; }
        ps->arrive += shift;
        ps->leave += shift;
        if (ps->walk) continue;
        double flat = rg->lat, flng = rg->lng;   /* その日の最初は駅（宿）から */
        if (i > 0 && p->stops[i - 1].day == ps->day) { flat = SPOTS[p->stops[i - 1].spot].lat; flng = SPOTS[p->stops[i - 1].spot].lng; }
        const Spot *sp = &SPOTS[ps->spot];
        /* 2日目以降は、その日の日付で探す */
        int ymd = s->ymd, wd = (w + ps->day - 1) % 7;
        if (ps->day > 1) {
            int yy = y, mm = m, dd = d;
            for (int k = 1; k < ps->day; k++)
                if (++dd > days_in_month(yy, mm)) { dd = 1; if (++mm > 12) { mm = 1; yy++; } }
            ymd = yy * 10000 + mm * 100 + dd;
        }
        int start = ps->arrive - ps->move_min;
        if (!transit_find(flat, flng, sp->lat, sp->lng, ymd, wd, start, &s->ride[i])) continue;
        s->has_ride[i] = 1;
        int na = s->ride[i].arr + s->ride[i].walk_from;
        if (sp->open >= 0 && sp->close > sp->open && na < sp->open * 60) na = sp->open * 60;   /* 開くまで待つ */
        shift += na - ps->arrive;
        ps->move_min = na - start;
        ps->leave = na + (ps->leave - ps->arrive);
        ps->arrive = na;
    }
    if (p->count) {
        int last = p->stops[p->count - 1].day;
        p->day_end[last - 1] += shift;
        if (last == p->days && shift > 0) s->ride_late = shift;
    }
}

static void open_detail(int region, int days, int origin, uint32_t genres) {
    Screen *s = push(SCR_DETAIL);
    s->region = region;
    s->days = days;
    s->origin = origin;
    s->genres = genres;
    s->transport = A.transport;
    s->people = A.people;
    s->depart = A.depart;
    s->back = A.back;
    engine_plan_at(region, days, origin, genres, s->transport, s->depart, s->back, &s->plan);
    find_rides(s);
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
static void trip_date(int which, int *month, int *day, int *wday) { trip_date_y(which, NULL, month, day, wday); }
static void trip_date_y(int which, int *year, int *month, int *day, int *wday) {
    int y = A.year ? A.year : 2026, m = A.month, d = A.day;
    int w = SDL_GetDayOfWeek(y, m, d);
    if (w < 0) w = 0;
    int add = which == 1 ? 1 : which == 2 ? (6 - w + 7) % 7 : which == 3 ? (7 - w) % 7 : 0;
    if (which >= 2 && add < 2) add += 7;   /* 今日・明日と重なるなら、次の週末 */
    for (int i = 0; i < add; i++) {
        if (++d > days_in_month(y, m)) { d = 1; if (++m > 12) { m = 1; y++; } }
    }
    if (year) *year = y;
    if (month) *month = m;
    if (day) *day = d;
    if (wday) *wday = (w + add) % 7;
}

/* text と気分の札 genres と、いまの条件で探して一覧を出す */
static void run_search_with(const char *text, uint32_t genres) {
    blur_field();
    Query q;
    SDL_zero(q);
    SDL_snprintf(q.text, sizeof q.text, "%s", text);
    SDL_snprintf(A.result_text, sizeof A.result_text, "%s", text);
    q.genres = genres | purpose_genres(A.purposes);
    q.days = A.days;
    q.origin = A.origin;
    trip_date(A.trip_day, &q.month, &q.day, NULL);
    q.people = A.people;
    q.budget = A.budget;
    q.transport = A.transport;
    q.mix = A.mix;
    q.depart = A.depart;
    q.back = A.back;
    engine_suggest(&q, &A.result);
    /* パソコンなら、ローカルAIに並べ方と一言を聞く（答えが来るまでは点数の順） */
    SDL_zeroa(A.ai_note);
    A.ai_summary[0] = A.ai_error[0] = 0;
    A.ai_status = AI_IDLE;
    if (A.ai_on && ai_available() && A.result.count > 0) {
        ai_request(text, &A.result);
        A.ai_status = AI_RUNNING;
        A.ai_t = ui.now;
    }
    push(SCR_RESULTS);
}

/* AI の答えが来ていたら、一覧を並べ直す（毎フレーム） */
static void ai_update(void) {
    if (A.ai_status != AI_RUNNING) return;
    AiAnswer ans;
    int st = ai_poll(&ans);
    if (st == AI_DONE) {
        Suggestion items[SUGGEST_MAX];
        char notes[SUGGEST_MAX][AI_NOTE_LEN];
        int n = 0;
        for (int i = 0; i < ans.count && n < A.result.count; i++) {
            items[n] = A.result.items[ans.order[i]];
            SDL_strlcpy(notes[n], ans.notes[ans.order[i]], AI_NOTE_LEN);
            n++;
        }
        if (n == A.result.count) {
            SDL_memcpy(A.result.items, items, sizeof items[0] * (size_t)n);
            SDL_memcpy(A.ai_note, notes, sizeof notes[0] * (size_t)n);
        }
        SDL_strlcpy(A.ai_summary, ans.summary, sizeof A.ai_summary);
        A.ai_status = AI_DONE;
        A.ai_t = ui.now;
        A.dirty = 1;
    } else if (st == AI_FAILED) {
        SDL_strlcpy(A.ai_error, ans.error, sizeof A.ai_error);
        A.ai_status = AI_FAILED;
        A.ai_t = ui.now;
        A.dirty = 1;
    }
}

static void run_search(void) { run_search_with(A.query, A.genres); }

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
    /* 気分の札の絵: その気分で一番に出るエリア（ほかの札と重ならないように） */
    for (int i = 0; i < GENRE_COUNT; i++) {
        Query g = q;
        g.genres = GENRES[i].bit;
        Result tmp;
        engine_suggest(&g, &tmp);
        A.mood_region[i] = tmp.count ? tmp.items[0].region : 0;
        for (int k = 0; k < tmp.count; k++) {
            int dup = 0;
            for (int j = 0; j < i; j++) if (A.mood_region[j] == tmp.items[k].region) dup = 1;
            if (!dup) { A.mood_region[i] = tmp.items[k].region; break; }
        }
    }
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
    return motion_on() && !A.anim && (top()->type == SCR_HOME || top()->type == SCR_SEARCH) &&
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
/* ---- 写真（photos/<名前>.png。入っていなければ絵で描く） ---- */
#define PHOTO_MAX 48
static struct { char key[48]; SDL_Texture *tex; int w, h, missing; } photos[PHOTO_MAX];
static int photo_count;

static SDL_Texture *photo_get(const char *key, int *w, int *h) {
    for (int i = 0; i < photo_count; i++)
        if (SDL_strcmp(photos[i].key, key) == 0) {
            *w = photos[i].w; *h = photos[i].h;
            return photos[i].missing ? NULL : photos[i].tex;
        }
    if (photo_count >= PHOTO_MAX) return NULL;
    int i = photo_count++;
    SDL_snprintf(photos[i].key, sizeof photos[i].key, "%s", key);
    photos[i].missing = 1;
    char path[96];
    SDL_snprintf(path, sizeof path, "photos/%s.png", key);
    SDL_Surface *sf = SDL_LoadPNG(path);
    if (!sf) return NULL;
    photos[i].tex = SDL_CreateTextureFromSurface(A.ren, sf);
    photos[i].w = sf->w; photos[i].h = sf->h;
    SDL_DestroySurface(sf);
    if (!photos[i].tex) return NULL;
    SDL_SetTextureScaleMode(photos[i].tex, SDL_SCALEMODE_LINEAR);
    photos[i].missing = 0;
    *w = photos[i].w; *h = photos[i].h;
    return photos[i].tex;
}

/* GPU を取り直したときは読み直す */
static void photo_reset(void) {
    for (int i = 0; i < photo_count; i++) if (photos[i].tex) SDL_DestroyTexture(photos[i].tex);
    photo_count = 0;
}

/* 写真を、枠いっぱいに切り抜いて貼る（はみ出す分は左右・上下の真ん中で切る） */
static int draw_photo(const char *key, float x, float y, float w, float h) {
    int pw = 0, ph = 0;
    SDL_Texture *t = photo_get(key, &pw, &ph);
    if (!t || pw <= 0 || ph <= 0 || w <= 0 || h <= 0) return 0;
    float ar = w / h, pr = (float)pw / (float)ph;
    SDL_FRect src = {0, 0, (float)pw, (float)ph};
    if (pr > ar) { src.w = (float)ph * ar; src.x = ((float)pw - src.w) / 2; }
    else { src.h = (float)pw / ar; src.y = ((float)ph - src.h) / 2; }
    SDL_FRect dst = {x * ui.scale, y * ui.scale, w * ui.scale, h * ui.scale};
    SDL_RenderTexture(A.ren, t, &src, &dst);
    return 1;
}

static void draw_postcard(float x, float y, float w, float h, int region) {
    if (draw_photo(REGIONS[region].id, x, y, w, h)) return;
    art_draw(x, y, w, h, region, (float)A.amb_t, A.month, A.hour);
}

/* ---- 空のグラデーションと星（ホームとさがすの見出しの板） ---- */

/* 0〜1 のいつも同じ乱数（i 番目の k 個目） */
static float hash01(int i, int k) {
    unsigned h = (unsigned)i * 2654435761u ^ ((unsigned)k + 0x9E3779B9u) * 40503u;
    h ^= h >> 13; h *= 0x5BD1E995u; h ^= h >> 15;
    return (float)(h & 0xFFFFFF) / 16777215.0f;
}

/* 四つの光の筋の星（✦）。細いひし形を二つ重ねる */
static void sparkle(float cx, float cy, float r, Color c) {
    float a[8] = {cx, cy - r, cx + r * 0.2f, cy, cx, cy + r, cx - r * 0.2f, cy};
    float b[8] = {cx - r, cy, cx, cy - r * 0.2f, cx + r, cy, cx, cy + r * 0.2f};
    ui_poly(a, 4, c);
    ui_poly(b, 4, c);
}

typedef struct { Color top, mid, low, glow, ridge1, ridge2; int night; } SkyPal;

/* 時刻で空の色を変える。夜と夕方は星が多く、昼はやわらかい光の粒 */
static SkyPal sky_palette(void) {
    SkyPal p;
    int h = A.hour;
    if (h >= 19 || h < 5) {          /* 夜: 藍から、地平の朱へ */
        p.top = hexc(0x141A3A); p.mid = hexc(0x2E2A5C); p.low = hexc(0x8A4A5A);
        p.glow = hexc(0xE0835A); p.ridge1 = hexc(0x2A2240); p.ridge2 = hexc(0x1A1630); p.night = 1;
    } else if (h >= 16) {            /* 夕方: 紫から茜へ */
        p.top = hexc(0x3B3A78); p.mid = hexc(0x8C5A8C); p.low = hexc(0xE58A5C);
        p.glow = hexc(0xFFC27A); p.ridge1 = hexc(0x5A3A5C); p.ridge2 = hexc(0x3A2640); p.night = 1;
    } else if (h < 8) {              /* 朝: 薄紫から桃色へ */
        p.top = hexc(0x4A5A9A); p.mid = hexc(0x9C8AB8); p.low = hexc(0xF2B79A);
        p.glow = hexc(0xFFE0B0); p.ridge1 = hexc(0x6A5A84); p.ridge2 = hexc(0x4A3E66); p.night = 1;
    } else {                         /* 昼: 青から、あたたかい白へ */
        p.top = hexc(0x2F6FA8); p.mid = hexc(0x6FA3CF); p.low = hexc(0xF0C9A4);
        p.glow = hexc(0xFFF1D6); p.ridge1 = hexc(0x4F6E8A); p.ridge2 = hexc(0x34506A); p.night = 0;
    }
    return p;
}

/* 角の丸い空の板。星がまたたき、ときどき流れ星。下に山の影。
 * drift はスクロールの量（星だけ少しずれて奥行きが出る）。戻り値なし */
static void star_sky(float x, float y, float w, float h, float r, int seed, float drift, int ridges) {
    SkyPal p = sky_palette();
    float t = (float)A.amb_t;
    ui_clip(x, y, w, h);
    ui_vgradient(x, y, w, h * 0.55f, p.top, p.mid);
    ui_vgradient(x, y + h * 0.55f - 0.5f, w, h * 0.45f + 1, p.mid, p.low);
    /* 地平の光と、ゆっくり動くオーロラのような色の帯 */
    ui_glow(x + w * 0.72f, y + h * 0.95f, w * 0.55f, color_alpha(p.glow, 0.55f));
    {
        float sway = motion_on() ? SDL_sinf(t * 0.35f + (float)seed) : 0;
        ui_glow(x + w * (0.25f + 0.08f * sway), y + h * 0.35f, w * 0.42f, color_alpha(hexc(0x8F7BE0), p.night ? 0.20f : 0.10f));
        ui_glow(x + w * (0.6f - 0.06f * sway), y + h * 0.18f, w * 0.36f, color_alpha(hexc(0xE07BA8), p.night ? 0.14f : 0.08f));
    }
    /* 星 */
    int n = p.night ? 46 : 16;
    float sh = ridges ? h * 0.72f : h;
    for (int i = 0; i < n; i++) {
        float sx = x + hash01(i, seed) * w;
        float sy = y + 6 + SDL_fmodf(hash01(i, seed + 1) * sh + drift * 0.15f, sh);
        float ph = hash01(i, seed + 2) * 6.2832f, sp = 0.8f + hash01(i, seed + 3) * 2.2f;
        float tw = motion_on() ? 0.45f + 0.55f * (0.5f + 0.5f * SDL_sinf(t * sp + ph)) : 0.8f;
        float b = p.night ? 1.0f : 0.75f;
        if (i % 11 == 0) {
            float rr = 4 + hash01(i, seed + 4) * 3;
            ui_glow(sx, sy, rr * 3.2f, color_alpha(rgba(255, 244, 220, 255), 0.22f * tw * b));
            sparkle(sx, sy, rr * (0.75f + 0.25f * tw), color_alpha(rgba(255, 250, 238, 255), 0.95f * tw * b));
        } else {
            float rr = 0.7f + hash01(i, seed + 4) * 1.0f;
            ui_circle(sx, sy, rr, color_alpha(rgba(255, 252, 245, 255), (p.night ? 0.9f : 0.55f) * tw));
        }
    }
    /* 流れ星（7秒に一度、0.9秒かけて） */
    if (motion_on() && p.night) {
        float per = 7.0f, ph = SDL_fmodf(t + (float)seed * 1.7f, per) / 0.9f;
        if (ph < 1) {
            float sx = x + w * (0.15f + 0.5f * hash01((int)((t + (float)seed * 1.7f) / per), seed + 9));
            float sy = y + h * 0.12f;
            float hx = sx + w * 0.45f * ph, hy = sy + h * 0.28f * ph;
            for (int k = 0; k < 10; k++) {
                float f0 = (float)k / 10, f1 = (float)(k + 1) / 10;
                float a = (1 - f0) * (ph < 0.8f ? 1 : (1 - ph) / 0.2f);
                ui_line(hx - (hx - sx) * 0.35f * f0, hy - (hy - sy) * 0.35f * f0, hx - (hx - sx) * 0.35f * f1,
                        hy - (hy - sy) * 0.35f * f1, 2.0f * (1 - f0 * 0.6f), color_alpha(rgba(255, 246, 228, 255), 0.85f * a));
            }
            ui_glow(hx, hy, 9, color_alpha(rgba(255, 250, 235, 255), 0.6f));
        }
    }
    /* 月（夜）と、山の向こうの日（昼） */
    if (ridges) {
        if (A.hour >= 19 || A.hour < 5) {
            float mx = x + w * (h < 160 ? 0.92f : 0.80f), my = y + h * (h < 160 ? 0.24f : 0.50f);
            ui_glow(mx, my, 34, color_alpha(hexc(0xFFE9C4), 0.30f));
            ui_circle(mx, my, 9.5f, hexc(0xFFF3DC));
            ui_circle(mx + 2.5f, my - 2, 2.2f, color_alpha(hexc(0xE9D9BC), 0.7f));
        } else if (!p.night) {
            ui_glow(x + w * 0.74f, y + h * 0.66f, 60, color_alpha(hexc(0xFFF4D8), 0.55f));
            ui_circle(x + w * 0.74f, y + h * 0.66f, 13, color_alpha(hexc(0xFFF8E6), 0.9f));
        }
    }
    /* 山の影（二重） */
    if (ridges) {
        float ys[24];
        for (int k = 0; k < 24; k++) {
            float u = (float)k / 23;
            ys[k] = y + h * (0.70f + 0.10f * SDL_sinf(u * 5.1f + (float)seed) + 0.05f * SDL_sinf(u * 13.0f + 1.3f));
        }
        ui_ridge(ys, 24, x, w, y + h, color_alpha(p.ridge1, 0.85f));
        for (int k = 0; k < 24; k++) {
            float u = (float)k / 23;
            ys[k] = y + h * (0.84f + 0.07f * SDL_sinf(u * 7.3f + 2.0f + (float)seed) + 0.03f * SDL_sinf(u * 19.0f));
        }
        ui_ridge(ys, 24, x, w, y + h, p.ridge2);
    }
    ui_clip_end();
    ui_round_mask(x, y, w, h, r, ui.th.bg);
}

/* 色が左から右へ変わる、角の丸い棒（つまみの線） */
static void grad_bar(float x0, float x1, float cy, float th, Color c1, Color c2) {
    if (x1 - x0 < th) return;
    ui_circle(x0 + th / 2, cy, th / 2, c1);
    ui_circle(x1 - th / 2, cy, th / 2, c2);
    ui_hgradient(x0 + th / 2, cy - th / 2, x1 - x0 - th, th, c1, c2);
}

/* ---- 選んだところの「夜空」（札・切り替え・タブ・つまみ） ---- */
static Color sel_c1(void) { return hexc(0x2B2A5E); }   /* 藍 */
static Color sel_c2(void) { return hexc(0xB9532F); }   /* 朱 */

/* 小さな星を、四角の中に散らす（seed ごとに同じ並び。またたく） */
static void tiny_stars(float x, float y, float w, float h, unsigned seed, int n) {
    float t = (float)A.amb_t;
    for (int i = 0; i < n; i++) {
        float sx = x + 4 + hash01(i, (int)seed) * (w - 8), sy = y + 3 + hash01(i, (int)seed + 7) * (h - 6);
        float tw = motion_on() ? 0.35f + 0.65f * (0.5f + 0.5f * SDL_sinf(t * (1.3f + hash01(i, (int)seed + 3) * 2) + (float)i * 2.1f)) : 0.7f;
        if (i == 0) sparkle(sx, sy, 3.2f + tw, color_alpha(rgba(255, 246, 226, 255), 0.85f * tw));
        else ui_circle(sx, sy, 0.7f + hash01(i, (int)seed + 5) * 0.6f, color_alpha(rgba(255, 252, 244, 255), 0.85f * tw));
    }
}

/* 選んだ丸い札（藍から朱へ、星つき）。w, h の角はまるい */
static void night_pill(float x, float y, float w, float h, unsigned seed) {
    ui_glow(x + w / 2, y + h / 2, w * 0.7f, color_alpha(sel_c2(), ui.th.dark ? 0.22f : 0.16f));
    grad_bar(x, x + w, y + h / 2, h, sel_c1(), sel_c2());
    /* 下に、低い山なみの影 */
    tiny_stars(x + h * 0.3f, y, w - h * 0.6f, h * 0.7f, seed, 3 + (int)(w / 30));
}

/* 角の丸い四角の夜空（under は外の色）。小さな山の影つき */
static void night_rect(float x, float y, float w, float h, float r, Color under, unsigned seed) {
    ui_clip(x, y, w, h);
    ui_hgradient(x, y, w, h, sel_c1(), sel_c2());
    ui_vgradient(x, y, w, h * 0.5f, rgba(255, 255, 255, 18), rgba(255, 255, 255, 0));
    tiny_stars(x, y, w, h * 0.65f, seed, 3 + (int)(w / 26));
    float ys[12];
    for (int k = 0; k < 12; k++) {
        float u = (float)k / 11;
        ys[k] = y + h * (0.80f + 0.10f * SDL_sinf(u * 6.0f + (float)(seed % 7)));
    }
    ui_ridge(ys, 12, x, w, y + h, rgba(0x1A, 0x14, 0x30, 90));
    ui_clip_end();
    ui_round_mask(x, y, w, h, r, under);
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
    ui_soft_shadow(sx + 4, y + 5, sw - 8, h - 6, 5, color_alpha(sel_c1(), ui.th.dark ? 0.5f : 0.28f));
    night_rect(sx, y + 2, sw, h - 4, 8.5f, track, fx_id(labels[0], 21));
    int changed = 0;
    for (int i = 0; i < n; i++) {
        float cx = x + 2 + sw * (float)i;
        float near_ = 1 - clamp01(SDL_fabsf(pos - (float)i));
        if (i > 0 && SDL_fabsf(pos - (float)i) > 0.9f && SDL_fabsf(pos - (float)(i - 1)) > 0.9f)
            ui_vhairline(cx, y + 9, h - 18, ui.th.sep);
        text_draw_center(near_ > 0.5f ? FONT_BOLD : FONT_REGULAR, fs(14), cx + sw / 2,
                         y + (h - text_line_height(fs(14))) / 2, near_ > 0.5f ? rgba(255, 255, 255, 255) : ui.th.label2, labels[i]);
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
    /* ボタンの上でまたたく小さな星 */
    {
        static const float sp[4][3] = {{0.08f, 0.32f, 4.5f}, {0.16f, 0.70f, 3.0f}, {0.88f, 0.30f, 3.5f}, {0.94f, 0.68f, 5.0f}};
        for (int i = 0; i < 4; i++) {
            float tt = ambient_active() ? 0.5f + 0.5f * SDL_sinf((float)A.amb_t * (1.6f + 0.4f * (float)i) + (float)i * 1.7f) : 0.6f;
            sparkle(x + w * sp[i][0], y + h * sp[i][1], sp[i][2] * (0.7f + 0.3f * tt), color_alpha(rgba(255, 246, 230, 255), 0.25f + 0.55f * tt));
        }
    }
    ui_icon(ICON_SPARKLE, tx, y + h / 2 - 10, 20, ui.th.on_blue);
    text_draw(FONT_BOLD, fs(16), tx + iw, y + (h - text_line_height(fs(16))) / 2, ui.th.on_blue, label, -1);
    A.cta_x = x; A.cta_y = y; A.cta_w = w; A.cta_h = h;
    return hit_fx(id, x, y, w, h);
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
    for (int i = 0; i < n; i++) {
        float cw = text_width(FONT_BOLD, fs(13), labels[i], -1) + 26;
        if (cx + cw > x + w && cx > x) { cx = x; y += h + 8; }
        if (draw) {
            int on = bits ? ((*bits >> i) & 1) != 0 : (*sel == i);
            unsigned id = fx_id(key, i + 40);
            int p = ui_pressed(cx, y, cw, h);
            if (on) {
                night_pill(cx, y, cw, h, id);
            } else {
                ui_rrect(cx, y, cw, h, h / 2, ui.th.sep);
                ui_rrect(cx + 1, y + 1, cw - 2, h - 2, h / 2 - 1, p ? ui.th.card_press : ui.th.card);
            }
            ripple_draw(id, cx, y, cw, h, h / 2, ui.th.card, on ? rgba(255, 255, 255, 255) : ui.th.blue);
            text_draw_center(FONT_BOLD, fs(13), cx + cw / 2, y + (h - text_line_height(fs(13))) / 2,
                             on ? rgba(255, 255, 255, 255) : ui.th.label2, labels[i]);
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

static const int TRANSPORTS[5] = {TR_ANY, TR_TRANSIT, TR_CAR, TR_LOCAL, TR_AIR};
static const char *const TRANSPORT_LABELS[5] = {"おまかせ", "電車・バス", "車", "普通列車のみ", "飛行機も使う"};

/* こだわりの中身（まわる場所・気分・旅の目的）。draw = 0 なら高さだけ */
static float trip_more(float x, float y, float w, int draw) {
    float cy = y;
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
    static const char *genre_labels[GENRE_COUNT];
    for (int i = 0; i < GENRE_COUNT; i++) genre_labels[i] = GENRES[i].label;
    cy = draw ? form_label(x, cy, w, "気分", "いくつでも") : cy + fs(13) * 1.45f + 8;
    cy = pick_chips(x, cy, w, genre_labels, GENRE_COUNT, NULL, &A.genres, "gen", draw) + 16;
    cy = draw ? form_label(x, cy, w, "旅の目的", "いくつでも") : cy + fs(13) * 1.45f + 8;
    cy = pick_chips(x, cy, w, PURPOSE_LABELS, 5, NULL, &A.purposes, "pu", draw);
    return cy;
}

/* ---- さがす（app1 の「今日の条件を教えてください」の画面） ---- */

/* 白いカード（条件の画面のひとまとまり） */
static void form_card(float x, float y, float w, float h) {
    card_shadow(x, y, w, h, 6, 0.9f);
    /* ふちは上が朱がかり、下へ薄くなる */
    ui_clip(x, y, w, h);
    ui_vgradient(x, y, w, h, color_mix(ui.th.sep, ui.th.blue, ui.th.dark ? 0.35f : 0.28f), ui.th.sep);
    ui_clip_end();
    ui_round_mask(x, y, w, h, 18, ui.th.bg);
    ui_rrect(x + 1, y + 1, w - 2, h - 2, 17, ui.th.card);
}

/* 描いてみて分かった高さを覚える（次のフレームのカードの大きさ） */
static void keep_height(int k, float h) {
    if (SDL_fabsf(h - A.card_h[k]) > 0.5f) { A.card_h[k] = h; fx_keep(0.05); }
}

/* 「¥15,000」のように3けたごとに区切る */
static void yen_full(int yen, char *buf, size_t n) {
    char d[16], o[24];
    int k = 0;
    SDL_snprintf(d, sizeof d, "%d", yen);
    int len = (int)SDL_strlen(d);
    for (int i = 0; i < len && k < 22; i++) {
        if (i && (len - i) % 3 == 0) o[k++] = ',';
        o[k++] = d[i];
    }
    o[k] = 0;
    SDL_snprintf(buf, n, "¥%s", o);
}

static void clock_text(int min, char *buf, size_t n) { SDL_snprintf(buf, n, "%02d:%02d", min / 60, min % 60); }

/* つまみ: 指で横に動かし始めたら、つかむ（縦に動かしたら、いつものように画面が動く） */
static int slider_should_grab(float x, float y, float w, float h) {
    return !A.slider_grab && ui.down && ui.dragging && !A.anim && !ui.blocked && ui.px >= x - 16 &&
           ui.px <= x + w + 16 && ui.py >= y && ui.py <= y + h && ui.py >= ui.hit_min_y && ui.py <= ui.hit_max_y &&
           SDL_fabsf(ui.mx - ui.px) > SDL_fabsf(ui.my - ui.py);
}

static void slider_take(int id) {
    A.slider_grab = id;
    top()->scroll = A.press_scroll;   /* つかむまでに少し動いた分を戻す */
    top()->vel = 0;
}

static void slider_track(float x, float cy, float w, float a, float b) {
    float th = 6;
    ui_rrect(x - 3, cy - th / 2, w + 6, th, th / 2, ui.th.fill);
    float x0 = x + w * a - 3, x1 = x + w * b + 3;
    grad_bar(x0, x1, cy, th, sel_c1(), sel_c2());
}

static void slider_knob(float cx, float cy, int active) {
    float r = active ? 15 : 13;
    ui_soft_shadow(cx - r + 3, cy - r + 4, r * 2 - 6, r * 2 - 4, 6,
                   ui.th.dark ? rgba(0, 0, 0, 160) : rgba(0x3C, 0x2A, 0x16, 50));
    ui_circle(cx, cy, r, ui.th.sep);
    ui_circle(cx, cy, r - 1, ui.th.dark ? hexc(0xF4EEE3) : rgba(255, 255, 255, 255));
    /* つまみの真ん中に、小さな星 */
    float tw = motion_on() ? 0.5f + 0.5f * SDL_sinf((float)A.amb_t * 2.2f + cx * 0.05f) : 0.8f;
    sparkle(cx, cy, (active ? 7.5f : 6.0f) + tw, color_mix(sel_c2(), sel_c1(), 0.25f * tw));
    if (active) ui_glow(cx, cy, r * 2.4f, color_alpha(sel_c2(), 0.20f));
}

/* 出かける日と日程 */
static float when_card(float x, float y, float w) {
    float pad = 18, iw = w - pad * 2;
    form_card(x, y, w, A.card_h[0] > 0 ? A.card_h[0] : 170);
    float cy = y + 16;
    static const char *const wd[7] = {"日", "月", "火", "水", "木", "金", "土"};
    char when[48];
    {
        int m, d, wk;
        trip_date(A.trip_day, &m, &d, &wk);
        SDL_snprintf(when, sizeof when, "%d月%d日（%s）", m, d, wd[wk]);
    }
    cy = form_label(x + pad, cy, iw, "出かける日", when);
    char lb[4][32];
    const char *labels[4];
    for (int i = 0; i < 4; i++) {
        int m, d, wk;
        trip_date(i, &m, &d, &wk);
        if (i < 2) SDL_snprintf(lb[i], sizeof lb[i], "%s", i ? "明日" : "今日");
        else SDL_snprintf(lb[i], sizeof lb[i], "%s曜 %d/%d", wd[wk], m, d);
        labels[i] = lb[i];
    }
    cy = pick_chips(x + pad, cy, iw, labels, 4, &A.trip_day, NULL, "day", 1) + 14;
    ui_hairline(x + pad, cy, iw, ui.th.sep);
    cy += 14;
    cy = form_label(x + pad, cy, iw, "日程", NULL);
    static const char *const day_labels[] = {"日帰り", "1泊2日", "2泊以上"};
    int sel = A.days - 1;
    if (segmented_anim(x + pad, cy, iw, day_labels, 3, &sel, &A.days_thumb, ui.th.fill)) {
        A.days = sel + 1;
        save_prefs();
    }
    cy += 34 + 18;
    keep_height(0, cy - y);
    return cy;
}

#define BUDGET_STOP_N 11
static const int BUDGET_STOPS[BUDGET_STOP_N] = {3000, 5000, 8000, 10000, 15000, 20000, 25000, 30000, 40000, 50000, 0};

static int budget_stop_index(void) {
    if (A.budget <= 0) return BUDGET_STOP_N - 1;
    int best = 0, bd = 1 << 30;
    for (int i = 0; i < BUDGET_STOP_N - 1; i++) {
        int d = SDL_abs(BUDGET_STOPS[i] - A.budget);
        if (d < bd) { bd = d; best = i; }
    }
    return best;
}

/* いまの条件で、予算に収まるエリアの数（条件を変えたときだけ数え直す） */
static int budget_fit_count(void) {
    int key = ((A.origin * 4 + A.days) * 8 + A.people) * 8 + A.transport;
    if (key != A.fit_key || A.budget != A.fit_budget) {
        A.fit_key = key;
        A.fit_budget = A.budget;
        int n = 0;
        for (int r = 0; r < REGION_COUNT; r++) {
            Cost c;
            engine_cost(r, A.origin, A.days, A.people, A.transport, &c);
            if (A.budget <= 0 || c.total <= A.budget) n++;
        }
        A.fit_count = n;
    }
    return A.fit_count;
}

/* 予算（app1 の大きな「¥15,000」とつまみ） */
static float budget_card(float x, float y, float w) {
    float pad = 18;
    form_card(x, y, w, A.card_h[1] > 0 ? A.card_h[1] : 200);
    float cy = y + 16;
    char dl[16], head[64];
    days_label(A.days, dl, sizeof dl);
    SDL_snprintf(head, sizeof head, "予算 ／ ひとり・%s", dl);
    text_draw(FONT_BOLD, fs(12.5f), x + pad, cy, ui.th.label2, head, -1);
    text_draw_right(FONT_REGULAR, fs(11.5f), x + w - pad, cy + 1, ui.th.label2, "交通・宿・食事・入場の合計");
    cy += fs(12.5f) * 1.5f + 2;

    /* 大きな金額。変えた瞬間に少し浮く */
    float bt = motion_on() ? (float)((ui.now - A.budget_t) / 0.26) : 1;
    float lift = bt < 1 ? SDL_sinf(clamp01(bt) * 3.14159f) * 3 : 0;
    float big = text_line_height(fs(34));
    if (bt < 1) fx_keep(0.05);
    if (A.budget > 0) {
        /* 数字は、新しい金額まで数え上がる */
        if (A.budget_shown <= 0 || !motion_on()) A.budget_shown = (float)A.budget;
        float dv = (float)A.budget - A.budget_shown;
        A.budget_shown += dv * (1 - SDL_expf(-A.frame_dt * 12));
        if (SDL_fabsf(dv) < 50) A.budget_shown = (float)A.budget;
        else fx_keep(0.05);
        int shown = (int)SDL_roundf(A.budget_shown / 100) * 100;
        char yen[24];
        yen_full(shown, yen, sizeof yen);
        float ex = text_draw(FONT_BOLD, fs(34), x + pad, cy - lift, ui.th.label, yen, -1);
        text_draw(FONT_BOLD, fs(14), ex + 6, cy + big - text_line_height(fs(14)) - 5, ui.th.label2, "まで", -1);
    } else {
        A.budget_shown = 0;
        text_draw(FONT_BOLD, fs(28), x + pad, cy + (big - text_line_height(fs(28))) / 2 - lift, ui.th.label, "上限なし", -1);
    }
    cy += big + 12;

    /* つまみ */
    float sx = x + pad + 8, sw = w - pad * 2 - 16, scy = cy + 12;
    int idx = budget_stop_index();
    float target = (float)idx / (BUDGET_STOP_N - 1);
    if (slider_should_grab(sx, scy - 22, sw, 44)) slider_take(1);
    int set = -1;
    if (A.slider_grab == 1 && ui.down) {
        A.budget_knob = clamp01((ui.mx - sx) / sw);
        set = (int)SDL_roundf(A.budget_knob * (BUDGET_STOP_N - 1));
        fx_keep(0.1);
    } else {
        if (ui_hit(sx - 16, scy - 22, sw + 32, 44)) set = (int)SDL_roundf(clamp01((ui.tx - sx) / sw) * (BUDGET_STOP_N - 1));
        if (A.budget_knob < 0 || !motion_on()) A.budget_knob = target;
        float d = target - A.budget_knob;
        A.budget_knob += d * (1 - SDL_expf(-A.frame_dt * 18));
        if (SDL_fabsf(d) > 0.002f) fx_keep(0.05);
        else A.budget_knob = target;
    }
    if (set >= 0 && BUDGET_STOPS[set] != A.budget) {
        A.budget = BUDGET_STOPS[set];
        A.budget_t = ui.now;
        save_prefs();
    }
    slider_track(sx, scy, sw, 0, A.budget_knob);
    for (int i = 1; i < BUDGET_STOP_N - 1; i++) {
        float tx = sx + sw * (float)i / (BUDGET_STOP_N - 1);
        if (tx > sx + sw * A.budget_knob + 6) ui_circle(tx, scy, 1.6f, ui.th.label3);
    }
    slider_knob(sx + sw * A.budget_knob, scy, A.slider_grab == 1);
    cy = scy + 20;
    text_draw(FONT_REGULAR, fs(11), sx - 8, cy, ui.th.label2, "¥3,000", -1);
    text_draw_right(FONT_REGULAR, fs(11), sx + sw + 8, cy, ui.th.label2, "¥50,000+");
    cy += fs(11) * 1.5f + 12;

    /* この予算で行ける所（数で示す） */
    ui_hairline(x + pad, cy, w - pad * 2, ui.th.sep);
    cy += 12;
    int fit = budget_fit_count();
    char cnt[48];
    SDL_snprintf(cnt, sizeof cnt, "%d", fit);
    text_draw(FONT_REGULAR, fs(12.5f), x + pad, cy + 2, ui.th.label2, "予算に収まる行き先", -1);
    float rx = x + w - pad;
    char tot[32];
    SDL_snprintf(tot, sizeof tot, " / %d エリア", REGION_COUNT);
    float tw = text_width(FONT_REGULAR, fs(12.5f), tot, -1);
    text_draw_right(FONT_REGULAR, fs(12.5f), rx, cy + 2, ui.th.label2, tot);
    text_draw_right(FONT_BOLD, fs(16), rx - tw, cy - 1, ui.th.blue_text, cnt);
    cy += fs(16) * 1.4f + 6;
    float bw = w - pad * 2, frac = (float)fit / (float)REGION_COUNT;
    ui_rrect(x + pad, cy, bw, 4, 2, ui.th.fill);
    if (frac > 0.01f) ui_rrect(x + pad, cy, bw * frac, 4, 2, color_alpha(ui.th.blue, 0.7f));
    cy += 4 + 16;
    keep_height(1, cy - y);
    return cy;
}

#define T_MIN (5 * 60)
#define T_MAX (24 * 60)
#define T_GAP 120

/* 出発と帰宅（app1 の「出発 07:00 ── 帰宅 21:00」と「使える時間」） */
static float time_card(float x, float y, float w) {
    float pad = 18;
    form_card(x, y, w, A.card_h[2] > 0 ? A.card_h[2] : 190);
    float cy = y + 16;
    int daytrip = A.days == DAYS_DAYTRIP;
    text_draw(FONT_BOLD, fs(12.5f), x + pad, cy, ui.th.label2, daytrip ? "出発" : "1日目の出発", -1);
    text_draw_right(FONT_BOLD, fs(12.5f), x + w - pad, cy, ui.th.label2, daytrip ? "帰宅" : "最終日の帰宅");
    cy += fs(12.5f) * 1.5f + 2;
    char a[16], b[16];
    clock_text(A.depart, a, sizeof a);
    clock_text(A.back, b, sizeof b);
    float lh = text_line_height(fs(30));
    float ax = text_draw(FONT_BOLD, fs(30), x + pad, cy, A.slider_grab == 2 ? ui.th.blue_text : ui.th.label, a, -1);
    float bw = text_width(FONT_BOLD, fs(30), b, -1);
    text_draw_right(FONT_BOLD, fs(30), x + w - pad, cy, A.slider_grab == 3 ? ui.th.blue_text : ui.th.label, b);
    float lx0 = ax + 14, lx1 = x + w - pad - bw - 14, ly = cy + lh / 2;
    if (lx1 - lx0 > 48) {
        for (float dx = lx0; dx < lx1; dx += 7) ui_line(dx, ly, dx + 3.5f < lx1 ? dx + 3.5f : lx1, ly, 1.6f, ui.th.label3);
        float mx = (lx0 + lx1) / 2;
        ui_circle(mx, ly, 14, ui.th.card);
        ui_circle(mx, ly, 13, ui.th.blue_soft);
        ui_icon(ICON_TRAIN, mx - 8, ly - 8, 16, ui.th.blue_text);
    }
    cy += lh + 12;

    /* 二つのつまみ（30分ごと） */
    float sx = x + pad + 8, sw = w - pad * 2 - 16, scy = cy + 12, span = (float)(T_MAX - T_MIN);
    float ta = (float)(A.depart - T_MIN) / span, tb = (float)(A.back - T_MIN) / span;
    if (slider_should_grab(sx, scy - 22, sw, 44))
        slider_take(SDL_fabsf(ui.px - (sx + sw * ta)) <= SDL_fabsf(ui.px - (sx + sw * tb)) ? 2 : 3);
    int which = 0, v = 0;
    if ((A.slider_grab == 2 || A.slider_grab == 3) && ui.down) {
        which = A.slider_grab;
        v = T_MIN + (int)SDL_roundf(clamp01((ui.mx - sx) / sw) * span / 30) * 30;
        fx_keep(0.1);
    } else if (ui_hit(sx - 16, scy - 22, sw + 32, 44)) {
        float t = clamp01((ui.tx - sx) / sw);
        which = SDL_fabsf(t - ta) <= SDL_fabsf(t - tb) ? 2 : 3;
        v = T_MIN + (int)SDL_roundf(t * span / 30) * 30;
    }
    if (which == 2) {
        if (v > A.back - T_GAP) v = A.back - T_GAP;
        if (v != A.depart) { A.depart = v; save_prefs(); }
    } else if (which == 3) {
        if (v < A.depart + T_GAP) v = A.depart + T_GAP;
        if (v != A.back) { A.back = v; save_prefs(); }
    }
    ta = (float)(A.depart - T_MIN) / span;
    tb = (float)(A.back - T_MIN) / span;
    slider_track(sx, scy, sw, ta, tb);
    slider_knob(sx + sw * ta, scy, A.slider_grab == 2);
    slider_knob(sx + sw * tb, scy, A.slider_grab == 3);
    cy = scy + 20;
    static const int marks[4] = {6, 12, 18, 24};
    for (int i = 0; i < 4; i++) {
        char hb[8];
        SDL_snprintf(hb, sizeof hb, "%d時", marks[i]);
        float mx = sx + sw * (float)(marks[i] * 60 - T_MIN) / span;
        text_draw_center(FONT_REGULAR, fs(11), mx, cy, ui.th.label2, hb);
    }
    cy += fs(11) * 1.5f + 12;

    /* 使える時間（app1 の札） */
    int avail = A.back - A.depart;
    char hh[24], pill[128];
    if (avail % 60) SDL_snprintf(hh, sizeof hh, "%d時間%d分", avail / 60, avail % 60);
    else SDL_snprintf(hh, sizeof hh, "%d時間", avail / 60);
    if (daytrip) {
        const char *adv = avail >= 12 * 60 ? "遠くまで日帰りできる" : avail >= 9 * 60 ? "日帰り向き"
                        : avail >= 6 * 60 ? "近場なら日帰り" : "近場をさくっと";
        SDL_snprintf(pill, sizeof pill, "使える時間 %s ・ %s", hh, adv);
    } else {
        SDL_snprintf(pill, sizeof pill, "最終日は %s に帰り着くよう回ります", b);
    }
    float pw = text_width(FONT_BOLD, fs(12.5f), pill, -1) + 44, ph = fs(12.5f) * 1.45f + 14;
    if (pw > w - pad * 2) pw = w - pad * 2;
    ui_rrect(x + pad, cy, pw, ph, ph / 2, ui.th.blue_soft);
    ui_icon(ICON_CLOCK, x + pad + 12, cy + ph / 2 - 7, 14, ui.th.blue_text);
    text_draw(FONT_BOLD, fs(12.5f), x + pad + 32, cy + (ph - text_line_height(fs(12.5f))) / 2, ui.th.blue_text, pill, -1);
    cy += ph + 18;
    keep_height(2, cy - y);
    return cy;
}

/* 一覧の行の押した色（上下の角だけ丸める） */
static void row_press(float x, float y, float w, float h, int first, int last, Color c) {
    float r = 17;
    if (first && last) ui_rrect(x + 1, y + 1, w - 2, h - 2, r, c);
    else if (first) { ui_rrect(x + 1, y + 1, w - 2, h - 1, r, c); ui_rect(x + 1, y + r, w - 2, h - r, c); }
    else if (last) { ui_rrect(x + 1, y, w - 2, h - 1, r, c); ui_rect(x + 1, y, w - 2, r, c); }
    else ui_rect(x + 1, y, w - 2, h, c);
}

/* 出発地・移動手段・人数（app1 の一覧の行） */
static float list_card(float x, float y, float w) {
    float pad = 18, rh = 56;
    form_card(x, y, w, rh * 3);
    static const char *const titles[3] = {"出発地", "移動手段", "人数"};
    static const int icons[3] = {ICON_PIN, ICON_TRAIN, ICON_WALK};
    int ts = 0;
    for (int i = 0; i < 5; i++) if (TRANSPORTS[i] == A.transport) ts = i;
    for (int i = 0; i < 3; i++) {
        float ry = y + rh * (float)i, ty = ry + (rh - text_line_height(fs(15))) / 2;
        unsigned id = fx_id("row", i);
        if (i < 2) {
            if (ui_pressed(x, ry, w, rh)) row_press(x, ry, w, rh, i == 0, 0, ui.th.card_press);
            ripple_draw(id, x, ry, w, rh, i == 0 ? 17 : 0, ui.th.card, ui.th.blue);
        }
        ui_rrect(x + pad - 2, ry + rh / 2 - 15, 30, 30, 9, ui.th.blue_soft);
        ui_icon(icons[i], x + pad + 4, ry + rh / 2 - 9, 18, ui.th.blue_text);
        text_draw(FONT_REGULAR, fs(15), x + pad + 40, ty, ui.th.label, titles[i], -1);
        if (i < 2) {
            const char *val = i == 0 ? ORIGINS[A.origin].name : TRANSPORT_LABELS[ts];
            ui_icon(ICON_CHEVRON_R, x + w - pad - 12, ry + rh / 2 - 7, 14, ui.th.label3);
            text_draw_right(FONT_BOLD, fs(15), x + w - pad - 22, ty, ui.th.label2, val);
            if (hit_fx(id, x, ry, w, rh)) {
                blur_field();
                Screen *s = push(i == 0 ? SCR_ORIGIN : SCR_PICK);
                s->region = 0;
            }
        } else {
            stepper(x + w - pad, ry + rh / 2, &A.people, 1, 6);
        }
        if (i < 2) ui_hairline(x + pad + 40, ry + rh - 1.0f / ui.scale, w - pad - 40, ui.th.sep);
    }
    return y + rh * 3;
}

/* こだわり（まわる場所・気分・旅の目的）。押すと開く */
static float more_card(float x, float y, float w) {
    float pad = 18, iw = w - pad * 2, rh = 56;
    form_card(x, y, w, A.card_h[3] > 0 ? A.card_h[3] : rh);
    float cy = y;
    unsigned id = fx_id("more", 0);
    if (ui_pressed(x, cy, w, rh)) row_press(x, cy, w, rh, 1, !A.more_open && A.more_t < 0.01f, ui.th.card_press);
    ripple_draw(id, x, cy, w, rh, 17, ui.th.bg, ui.th.blue);
    ui_rrect(x + pad - 2, cy + rh / 2 - 15, 30, 30, 9, ui.th.blue_soft);
    ui_icon(ICON_SLIDERS, x + pad + 4, cy + rh / 2 - 9, 18, ui.th.blue_text);
    text_draw(FONT_REGULAR, fs(15), x + pad + 40, cy + (rh - text_line_height(fs(15))) / 2, ui.th.label, "こだわり", -1);
    /* 今の選び方の要約 */
    char sum[160] = "";
    int parts = 0;
    if (A.mix != MIX_BALANCE) { SDL_strlcat(sum, A.mix == MIX_FAMOUS ? "定番中心" : "穴場多め", sizeof sum); parts++; }
    for (int i = 0; i < GENRE_COUNT; i++)
        if (A.genres & GENRES[i].bit) { if (parts++) SDL_strlcat(sum, "・", sizeof sum); SDL_strlcat(sum, GENRES[i].label, sizeof sum); }
    for (int i = 0; i < 5; i++)
        if (A.purposes & (1u << i)) { if (parts++) SDL_strlcat(sum, "・", sizeof sum); SDL_strlcat(sum, PURPOSE_LABELS[i], sizeof sum); }
    const char *act = A.more_open ? "閉じる" : parts ? sum : "まわる場所・気分・目的";
    float aw = w - pad * 2 - 40 - text_width(FONT_REGULAR, fs(15), "こだわり", -1) - 16;
    if (text_width(FONT_REGULAR, fs(13), act, -1) > aw) act = A.more_open ? "閉じる" : "変更";
    text_draw_right(A.more_open ? FONT_BOLD : FONT_REGULAR, fs(13), x + w - pad, cy + (rh - text_line_height(fs(13))) / 2,
                    A.more_open || !parts ? ui.th.blue_text : ui.th.label2, act);
    A.cond_x = x; A.cond_y = cy; A.cond_w = w; A.cond_h = rh;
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
    keep_height(3, cy - y);
    return cy;
}

/* 移動手段を選ぶ画面 */
static float scr_pick(Screen *s, float y) {
    (void)s;
    y = large_title(y, "移動手段", "行き先までの時間と費用を、この乗り物で考えます。");
    for (int i = 0; i < 5; i++) {
        if (list_row(left(), y, inner_w(), 50, TRANSPORT_LABELS[i], NULL, 0, TRANSPORTS[i] == A.transport, i == 0, i == 4)) {
            A.transport = TRANSPORTS[i];
            save_prefs();
            pop();
        }
        y += 50;
    }
    y = footnote(y, "おまかせなら、距離に合わせて電車・新幹線・飛行機から選びます。");
    return y;
}

/* 条件の画面。下に「旅行先をさがす」を浮かべる（draw_screen で描く） */
static float scr_search(Screen *s, float y) {
    float x = left(), w = inner_w();
    y += 4;
    {
        /* 空の板に、見出し（app1 の「TODAY’S TRIP」） */
        float e = reveal(0), d = 10 * (1 - e), hh = 128, hy = y + d;
        card_shadow(x, hy, w, hh, 10, 1.3f);
        star_sky(x, hy, w, hh, 22, 11, s->scroll, 1);
        Color white = rgba(0xFF, 0xFF, 0xFF, 255);
        const char *eb = A.trip_day == 0 ? "TODAY’S TRIP" : A.trip_day == 1 ? "TOMORROW’S TRIP" : "WEEKEND TRIP";
        spaced_text(FONT_BOLD, fs(11.5f), x + 20, hy + 20, color_alpha(hexc(0xFFD9B8), 0.95f), eb, fs(11.5f) * 0.16f);
        float ty = hy + 20 + fs(11.5f) * 1.75f;
        float big = fs(23);
        while (big > 18 && text_width(FONT_BOLD, big, "旅の条件を教えてください", -1) > w - 40) big -= 1;
        text_draw(FONT_BOLD, big, x + 21, ty + 1.5f, rgba(0, 0, 0, 50), "旅の条件を教えてください", -1);
        text_draw(FONT_BOLD, big, x + 20, ty, white, "旅の条件を教えてください", -1);
        reveal_veil(e, x, hy, w, hh);
        y = hy + hh - d + 14;
    }
    {
        float e = reveal(0.06f), d = 12 * (1 - e), y0 = y + d;
        float cy = search_field(x, y0, w) + 10;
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
        cy += 30 + 16;
        reveal_veil(e, x, y0, w, cy - y0);
        y = cy - d;
    }
    for (int k = 0; k < 5; k++) {
        float e = reveal(0.12f + 0.06f * (float)k), d = 16 * (1 - e), y0 = y + d, cy = y0;
        switch (k) {
        case 0: cy = when_card(x, y0, w); break;
        case 1: A.budget_y = y0; cy = budget_card(x, y0, w); break;
        case 2: A.time_y = y0; cy = time_card(x, y0, w); break;
        case 3: cy = list_card(x, y0, w); break;
        case 4: cy = more_card(x, y0, w); break;
        }
        reveal_veil(e, x, y0, w, cy - y0);
        y = cy - d + 12;
    }
    y = footnote(y, "入れた内容は端末の中だけ。通信しないときも、同じように行き先を考えます。");
    return y + 10;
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
    /* 絵はゆっくり左右に流れる（大きさは変えない。絵を描き直さないため） */
    float pan = motion_on() ? SDL_sinf((float)A.amb_t * 0.18f) * 18 : 0;
    ui_clip(cx, cy, cw, ch);
    draw_postcard(cx - 20 + pan, cy - 20 + par, cw + 40, ch + 40, sg->region);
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
static float nearby_row(float y, const Suggestion *sg, int days, int origin, uint32_t genres, int k) {
    const Region *rg = &REGIONS[sg->region];
    float x = left(), w = inner_w(), h = 100, r = 18, th = 78;
    unsigned id = fx_id(rg->id, k);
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
    if (hit_fx(id, x, y, w, h)) open_detail(sg->region, days, origin, genres);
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
    /* ローカルAIの一言（あれば） */
    const char *note = NULL;
    if (!compact && sg >= A.result.items && sg < A.result.items + A.result.count) {
        int k = (int)(sg - A.result.items);
        if (A.ai_note[k][0]) note = A.ai_note[k];
    }

    /* 高さを測る */
    float h = art + 13 + fs(12.5f) * 1.5f + 10;
    h += text_draw_wrapped(FONT_REGULAR, fs(14), 0, 0, tw, fs(14) * 1.6f, ui.th.label, blurb, compact ? 2 : 3, 0);
    if (!compact) h += 6 + text_draw_wrapped(FONT_REGULAR, fs(12), 0, 0, tw, fs(12) * 1.5f, ui.th.label2, names, 1, 0);
    if (note) h += 10 + text_draw_wrapped(FONT_BOLD, fs(13), 0, 0, tw - 22, fs(13) * 1.5f, ui.th.blue_text, note, 2, 0);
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
    if (note) {
        cy += 10;
        sparkle(cx + 7, cy + fs(13) * 0.75f, 6, ui.th.blue_text);
        cy += text_draw_wrapped(FONT_BOLD, fs(13), cx + 22, cy, tw - 22, fs(13) * 1.5f, ui.th.blue_text, note, 2, 1);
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

/* ------------------------------------------------------------------ */
/* 画面: ホーム（app1 の「今週末の提案」。ほかの旅行アプリと同じく、     */
/* 上に探す入口、気分の一覧、大きなおすすめ、近場、季節、保存した旅）      */
/* ------------------------------------------------------------------ */

/* 一つのタブへ移る。focus なら、さがすの入力欄を開く */
static void switch_tab(int tab) {
    blur_field();
    A.tab = tab;
    A.tab_t = ui.now;
    A.anim = 0;
    if (cur_stack()->depth == 1 && (tab == TAB_HOME || tab == TAB_SEARCH)) { A.home_enter = ui.now; fx_keep(1.0); }
}

static void go_search(int focus) {
    A.tabs[TAB_SEARCH].depth = 1;
    switch_tab(TAB_SEARCH);
    if (focus) {
        A.tabs[TAB_SEARCH].s[0].scroll = 0;
        A.tabs[TAB_SEARCH].s[0].vel = 0;
        A.focused = 1;
        SDL_StartTextInput(A.win);
    }
}

/* 小さな行き先のカード（季節の欄の2列） */
static float mini_card(float x, float y, float w, const Suggestion *sg) {
    const Region *rg = &REGIONS[sg->region];
    float art = w * 0.70f, r = 16;
    float h = art + 10 + fs(15) * 1.4f + fs(12) * 1.5f + 12;
    unsigned id = fx_id(rg->id, 6);
    int p = ui_pressed(x, y, w, h);
    card_shadow(x, y, w, h, p ? 2 : 7, 1.0f);
    ui_rrect(x, y, w, h, r, ui.th.sep);
    ui_rrect(x + 1, y + 1, w - 2, h - 2, r - 1, p ? ui.th.card_press : ui.th.card);
    ui_clip(x + 1, y + 1, w - 2, art);
    draw_postcard(x + 1, y + 1, w - 2, art, sg->region);
    ui_clip_end();
    ui_round_mask(x, y, w, h, r, ui.th.bg);
    ripple_draw(id, x, y, w, h, r, ui.th.bg, ui.th.blue);
    float cy = y + art + 10;
    text_draw(FONT_BOLD, fs(15), x + 12, cy, ui.th.label, rg->name, -1);
    cy += fs(15) * 1.4f;
    char tbuf[32], line[64];
    engine_format_minutes(sg->minutes, tbuf, sizeof tbuf);
    SDL_snprintf(line, sizeof line, "%s ・ 片道 %s", rg->pref, tbuf);
    if (text_width(FONT_REGULAR, fs(12), line, -1) > w - 24) SDL_snprintf(line, sizeof line, "片道 %s", tbuf);
    text_draw(FONT_REGULAR, fs(12), x + 12, cy, ui.th.label2, line, -1);
    if (hit_fx(id, x, y, w, h)) open_detail(sg->region, A.days, A.origin, A.genres);
    return y + h;
}

/* 気分の絵の札（3列）。押すと、その気分ですぐに探す */
static float mood_grid(float y) {
    float x = left(), w = inner_w(), gap = 10;
    int cols = 3;
    float tw = (w - gap * (float)(cols - 1)) / (float)cols, th = tw * 0.74f, r = 16;
    Color white = rgba(0xFF, 0xFF, 0xFF, 255);
    for (int i = 0; i < GENRE_COUNT; i++) {
        float tx = x + (tw + gap) * (float)(i % cols), ty = y + (th + gap) * (float)(i / cols);
        float e = reveal(0.16f + 0.035f * (float)i), d = 10 * (1 - e);
        ty += d;
        unsigned id = fx_id(GENRES[i].label, 9);
        int p = ui_pressed(tx, ty, tw, th);
        float sink = p ? 2 : 0;
        card_shadow(tx, ty, tw, th, p ? 2 : 6, 0.9f);
        float cx = tx + sink, cy = ty + sink, cw = tw - 2 * sink, ch = th - 2 * sink;
        ui_clip(cx, cy, cw, ch);
        static const char *const mood_keys[GENRE_COUNT] = {"mood-onsen", "mood-nature", "mood-history", "mood-sea", "mood-city",
                                                           "mood-food", "mood-art", "mood-view", "mood-family"};
        if (!draw_photo(mood_keys[i], cx, cy, cw, ch)) draw_postcard(cx, cy, cw, ch, A.mood_region[i]);
        ui_vgradient(cx, cy + ch * 0.35f, cw, ch * 0.65f, rgba(0x12, 0x18, 0x14, 0), rgba(0x12, 0x18, 0x14, 200));
        ui_clip_end();
        ui_round_mask(cx, cy, cw, ch, r, ui.th.bg);
        ripple_draw(id, cx, cy, cw, ch, r, ui.th.bg, white);
        float ly = cy + ch - 10 - text_line_height(fs(14));
        ui_circle(cx + 15, ly + text_line_height(fs(14)) / 2, 3.5f, color_mix(genre_color(GENRES[i].bit), white, 0.35f));
        text_draw(FONT_BOLD, fs(14), cx + 24, ly, white, GENRES[i].label, -1);
        reveal_veil(e, tx, ty, tw, th);
        A.chip_x[i] = tx; A.chip_y[i] = ty;
        if (hit_fx(id, tx, ty, tw, th)) run_search_with("", GENRES[i].bit);
    }
    int rows = (GENRE_COUNT + cols - 1) / cols;
    return y + (th + gap) * (float)rows - gap;
}

/* 見出しと、右の「すべて見る」（押せる） */
static float caption_link(float y, const char *title, const char *link, int *hit) {
    y += 22;
    text_draw(FONT_BOLD, fs(16), left(), y, ui.th.label, title, -1);
    float lw = text_width(FONT_BOLD, fs(13), link, -1);
    float lx = left() + inner_w() - lw;
    text_draw(FONT_BOLD, fs(13), lx, y + 2, ui.th.blue_text, link, -1);
    *hit = ui_hit(lx - 12, y - 10, lw + 24, fs(16) * 1.5f + 20);
    return y + fs(16) * 1.5f + 8;
}

static float scr_home(Screen *s, float y) {
    float x = left(), w = inner_w();
    char buf[128];
    refresh_featured();
    y += 4;

    /* 空の板（時刻で色が変わり、星がまたたく）。あいさつと問いかけ、右の丸は保存した旅へ */
    {
        float e = reveal(0), d = 10 * (1 - e), hh = 200, hy = y + d;
        static const char *const greet[] = {"おはようございます", "こんにちは", "こんばんは"};
        static const char *const wd[7] = {"日", "月", "火", "水", "木", "金", "土"};
        int gi = A.hour < 11 ? 0 : A.hour < 18 ? 1 : 2, m, dd, wk;
        trip_date(0, &m, &dd, &wk);
        card_shadow(x, hy, w, hh, 14, 1.6f);
        star_sky(x, hy, w, hh, 26, 3, s->scroll, 1);
        Color white = rgba(0xFF, 0xFF, 0xFF, 255);
        SDL_snprintf(buf, sizeof buf, "%s ・ %d月%d日（%s）", greet[gi], m, dd, wd[wk]);
        text_draw(FONT_BOLD, fs(13), x + 20, hy + 22, color_alpha(white, 0.88f), buf, -1);
        const char *ask = (wk == 0 || wk >= 5) ? "週末、どこへ行く？" : "次の休み、どこへ行く？";
        float big = fs(26);
        while (big > 19 && text_width(FONT_BOLD, big, ask, -1) > w - 96) big -= 1;
        float qy = hy + 22 + fs(13) * 1.6f;
        text_draw(FONT_BOLD, big, x + 21, qy + 1.5f, rgba(0, 0, 0, 50), ask, -1);
        text_draw(FONT_BOLD, big, x + 20, qy, white, ask, -1);

        float bs = 42, bx = x + w - bs - 16, by = hy + 18;
        unsigned id = fx_id("home-saved", 0);
        int p = ui_pressed(bx, by, bs, bs);
        ui_circle(bx + bs / 2, by + bs / 2, bs / 2, color_alpha(white, 0.38f));
        ui_circle(bx + bs / 2, by + bs / 2, bs / 2 - 1.2f, color_alpha(white, p ? 0.32f : 0.16f));
        ui_icon(A.saved_count ? ICON_BOOKMARK_FILL : ICON_BOOKMARK, bx + 11, by + 11, 20, white);
        if (A.saved_count) {
            char nb[8];
            SDL_snprintf(nb, sizeof nb, "%d", A.saved_count > 99 ? 99 : A.saved_count);
            float bw2 = text_width(FONT_BOLD, fs(10.5f), nb, -1) + 10, bh = 18;
            if (bw2 < bh) bw2 = bh;
            ui_rrect(bx + bs - bw2 + 5, by - 3, bw2, bh, bh / 2, ui.th.blue);
            text_draw_center(FONT_BOLD, fs(10.5f), bx + bs - bw2 / 2 + 5, by - 3 + (bh - text_line_height(fs(10.5f))) / 2,
                             ui.th.on_blue, nb);
        }
        if (hit_fx(id, bx, by, bs, bs)) switch_tab(TAB_SAVED);
        reveal_veil(e, x, hy, w, hh);
        y = hy + hh - d - 30;   /* 探す入口を板のふちに半分かける */
    }

    /* 探す入口（押すと、さがすの入力欄へ）と、いまの条件（app1 の条件のバー） */
    {
        float e = reveal(0.06f), d = 12 * (1 - e), y0 = y + d;
        float h = 62, r = 31;
        unsigned id = fx_id("home-search", 0);
        int p = ui_pressed(x, y0, w, h);
        card_shadow(x, y0, w, h, p ? 3 : 9, 1.1f);
        ui_rrect(x, y0, w, h, r, ui.th.sep);
        ui_rrect(x + 1, y0 + 1, w - 2, h - 2, r - 1, p ? ui.th.card_press : ui.th.card);
        ripple_draw(id, x, y0, w, h, r, ui.th.bg, ui.th.blue);
        ui_circle(x + 31, y0 + h / 2, 19, ui.th.blue_soft);
        ui_icon(ICON_SEARCH, x + 22, y0 + h / 2 - 9, 18, ui.th.blue_text);
        float ty = y0 + (h - fs(15) * 1.45f - fs(12.5f) * 1.45f) / 2;
        text_draw(FONT_BOLD, fs(15), x + 60, ty, ui.th.label, "行き先やしたいことで探す", -1);
        /* 季節の例が、ゆっくり入れ替わる（書けることの示唆） */
        const char *ex[3];
        int n = season_examples(ex), idx = 0;
        float a = 1;
        if (ambient_active()) {
            float cyc = 3.4f, ph = (float)SDL_fmod(A.amb_t, cyc);
            idx = (int)(A.amb_t / cyc) % n;
            a = ph < 0.35f ? ph / 0.35f : ph > cyc - 0.35f ? (cyc - ph) / 0.35f : 1;
        }
        SDL_snprintf(buf, sizeof buf, "例：%s", ex[idx]);
        text_draw(FONT_REGULAR, fs(12.5f), x + 60, ty + fs(15) * 1.45f + (1 - a) * 3, color_alpha(ui.th.label2, 0.35f + 0.65f * a), buf, -1);
        ui_icon(ICON_CHEVRON_R, x + w - 30, y0 + h / 2 - 7, 14, ui.th.label3);
        if (hit_fx(id, x, y0, w, h)) go_search(1);
        float cy = y0 + h + 10;

        float ch = 42;
        unsigned id2 = fx_id("home-cond", 0);
        int p2 = ui_pressed(x, cy, w, ch);
        ui_rrect(x, cy, w, ch, ch / 2, ui.th.dark ? hexc(0x5A3423) : hexc(0xF1D6C5));
        ui_rrect(x + 1, cy + 1, w - 2, ch - 2, ch / 2 - 1, p2 ? ui.th.card_press : ui.th.blue_soft);
        ripple_draw(id2, x, cy, w, ch, ch / 2, ui.th.bg, ui.th.blue);
        ui_icon(ICON_SLIDERS, x + 15, cy + ch / 2 - 8, 16, ui.th.blue_text);
        char dl[16], yen[24];
        days_label(A.days, dl, sizeof dl);
        if (A.budget > 0) { yen_full(A.budget, yen, sizeof yen); }
        else SDL_snprintf(yen, sizeof yen, "予算おまかせ");
        SDL_snprintf(buf, sizeof buf, "%s ・ %s ・ %s発", yen, dl, ORIGINS[A.origin].name);
        float chw = text_width(FONT_BOLD, fs(12.5f), "変更", -1);
        if (text_width(FONT_BOLD, fs(13), buf, -1) > w - 40 - chw - 24)
            SDL_snprintf(buf, sizeof buf, "%s ・ %s", yen, dl);
        text_draw(FONT_BOLD, fs(13), x + 39, cy + (ch - text_line_height(fs(13))) / 2, ui.th.label, buf, -1);
        text_draw_right(FONT_BOLD, fs(12.5f), x + w - 16, cy + (ch - text_line_height(fs(12.5f))) / 2, ui.th.blue_text, "変更");
        if (hit_fx(id2, x, cy, w, ch)) go_search(0);
        cy += ch;
        reveal_veil(e, x, y0, w, cy - y0);
        y = cy - d;
    }

    /* 気分で探す（絵の札） */
    y = design_caption(y + 2, "気分で探す", "押すとすぐ探します");
    y = mood_grid(y);

    /* 今週末のおすすめ（app1 の大きなカード） */
    char dl[16], note[64];
    days_label(A.days, dl, sizeof dl);
    if (A.featured.count > 0) {
        float e = reveal(0.3f), d = 22 * (1 - e), y0 = y + 6 + d;
        SDL_snprintf(note, sizeof note, "%sから・%s", ORIGINS[A.origin].name, dl);
        float cy = design_caption(y0, "今週末のおすすめ", note);
        cy = featured_card(cy, &A.featured.items[0], s->scroll);
        reveal_veil(e, x, y0, w, cy - y0);
        y = cy - d;
    }

    /* 近場の日帰り（app1 の小さな行） */
    if (A.featured.count > 1) {
        y = design_caption(y + 8, A.days == DAYS_DAYTRIP ? "近場の日帰り" : "ほかの行き先", NULL);
        for (int i = 1; i < A.featured.count && i < 4; i++) {
            const Suggestion *sg = &A.featured.items[i];
            y = nearby_row(y, sg, A.days, A.origin, A.genres, 4) + 12;
        }
        y -= 12;
    }

    /* 季節の行き先（2列） */
    if (A.featured.count > 5) {
        SDL_snprintf(buf, sizeof buf, "%d月に行きたい", A.month);
        y = design_caption(y + 8, buf, "見頃と季節から");
        float gap = 12, cw = (w - gap) / 2;
        for (int i = 4; i + 1 < A.featured.count && i < 8; i += 2) {
            float y1 = mini_card(x, y, cw, &A.featured.items[i]);
            float y2 = mini_card(x + cw + gap, y, cw, &A.featured.items[i + 1]);
            y = (y1 > y2 ? y1 : y2) + gap;
        }
        y -= gap;
    }

    /* 保存した旅（最近の2件） */
    if (A.saved_count > 0) {
        int all = 0;
        y = caption_link(y + 8, "保存した旅", "すべて見る", &all);
        if (all) switch_tab(TAB_SAVED);
        int shown = 0;
        for (int i = 0; i < A.saved_count && shown < 2; i++) {
            int r = region_by_id(A.saved[i].region_id);
            if (r < 0) continue;
            const Origin *o = &ORIGINS[A.saved[i].origin];
            Suggestion sg;
            SDL_zero(sg);
            sg.region = r;
            sg.minutes = engine_travel_minutes(engine_km(o->lat, o->lng, REGIONS[r].lat, REGIONS[r].lng));
            y = nearby_row(y, &sg, A.saved[i].days, A.saved[i].origin, A.saved[i].genres, 8) + 12;
            shown++;
        }
        y -= 12;
    }
    y = footnote(y + 6, "写真はウィキメディア・コモンズから（作者と許諾は設定の「データの出典」に）。写真のない行き先は、その土地と季節・時刻から描いた景色です。移動の時間と費用は、距離から出した目安です。");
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
    if (r->depart > 0 && r->back > 0) {
        char a[16], b[16];
        hhmm(r->depart, a, sizeof a);
        hhmm(r->back, b, sizeof b);
        SDL_snprintf(lb[n], sizeof lb[n], "%s発・%s着", a, b); labels[n] = lb[n]; n++;
    }
    if (r->mix == MIX_FAMOUS) labels[n++] = "定番中心";
    if (r->mix == MIX_HIDDEN) labels[n++] = "穴場多め";
    if (r->genres) { genres_label(r->genres, lb[n], sizeof lb[n]); labels[n] = lb[n]; n++; }
    if (r->parsed.tags & T_AUTUMN) { labels[n++] = "紅葉"; }
    if (r->parsed.tags & T_SAKURA) { labels[n++] = "桜"; }
    if (r->parsed.tags & T_HERITAGE) { labels[n++] = "世界遺産"; }
    if (r->parsed.tags & T_NIGHT) { labels[n++] = "夜景"; }
    if (r->parsed.pref[0] && n < 12) { SDL_snprintf(lb[n], sizeof lb[n], "%s", r->parsed.pref); labels[n] = lb[n]; n++; }

    float pad = 16;
    float text_h = A.result_text[0] ? text_draw_wrapped(FONT_REGULAR, fs(15), 0, 0, w - pad * 2, fs(15) * 1.5f, ui.th.label, A.result_text, 3, 0) + 6 : 0;
    float tags_h = tag_row(0, -10000, w - pad * 2, labels, n, ui.th.fill, ui.th.label);
    float h = pad + fs(13) * 1.45f + 6 + text_h + tags_h + pad;
    ui_rrect(x, y, w, h, 16, ui.th.card);
    float cy = y + pad;
    ui_icon(ICON_SPARKLE, x + pad, cy + 1, 16, ui.th.blue_text);
    text_draw(FONT_BOLD, fs(13), x + pad + 22, cy, ui.th.blue_text, "希望から読み取ったこと", -1);
    cy += fs(13) * 1.45f + 6;
    if (A.result_text[0]) {
        char quoted[600];
        SDL_snprintf(quoted, sizeof quoted, "「%s」", A.result_text);
        cy += text_draw_wrapped(FONT_REGULAR, fs(15), x + pad, cy, w - pad * 2, fs(15) * 1.5f, ui.th.label, quoted, 3, 1) + 6;
    }
    tag_row(x + pad, cy, w - pad * 2, labels, n, ui.th.fill, ui.th.label);
    y += h;

    /* ローカルAI: 考えている間は夜空の帯がゆらぎ、答えが来たら、ひとことを出す */
    if (A.ai_status == AI_RUNNING || (A.ai_status == AI_DONE && A.ai_summary[0])) {
        y += 10;
        Color white = rgba(255, 255, 255, 255);
        const char *msg = A.ai_status == AI_RUNNING ? "ローカルAIが、希望に合う順を考えています" : A.ai_summary;
        float th = A.ai_status == AI_RUNNING ? fs(14) * 1.5f
                 : text_draw_wrapped(FONT_BOLD, fs(14), 0, 0, w - pad * 2 - 26, fs(14) * 1.55f, white, msg, 3, 0);
        float hh = pad + fs(11.5f) * 1.6f + th + pad;
        night_rect(x, y, w, hh, 16, ui.th.bg, 909);
        if (A.ai_status == AI_RUNNING) {
            /* 光の帯が流れる */
            float ph = (float)SDL_fmod(ui.now - A.ai_t, 1.6) / 1.6f;
            ui_clip(x, y, w, hh);
            float bx = x - 80 + (w + 160) * ph;
            ui_hgradient(bx - 60, y, 60, hh, rgba(255, 255, 255, 0), rgba(255, 255, 255, 34));
            ui_hgradient(bx, y, 60, hh, rgba(255, 255, 255, 34), rgba(255, 255, 255, 0));
            ui_clip_end();
            ui_round_mask(x, y, w, hh, 16, ui.th.bg);
            fx_keep(0.1);
        }
        spaced_text(FONT_BOLD, fs(11.5f), x + pad, y + pad, color_alpha(hexc(0xFFD9B8), 0.95f), "LOCAL AI", fs(11.5f) * 0.16f);
        float cy2 = y + pad + fs(11.5f) * 1.6f;
        sparkle(x + pad + 8, cy2 + fs(14) * 0.75f, 7, white);
        if (A.ai_status == AI_RUNNING) {
            char dots[64];
            int nd = 1 + (int)(SDL_fmod(ui.now, 1.2) / 0.4);
            SDL_snprintf(dots, sizeof dots, "%s%s", msg, nd == 1 ? "." : nd == 2 ? ".." : "...");
            text_draw(FONT_BOLD, fs(14), x + pad + 26, cy2, white, dots, -1);
        } else {
            text_draw_wrapped(FONT_BOLD, fs(14), x + pad + 26, cy2, w - pad * 2 - 26, fs(14) * 1.55f, white, msg, 3, 1);
        }
        y += hh;
    } else if (A.ai_status == AI_FAILED) {
        y = footnote(y + 6, "ローカルAIにつながらなかったので、距離と点数の順に並べています。");
    }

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
    A.plan_y = y;
    y = section(y + 8, "回りかた");
    TLItem items[64];
    int n = build_timeline(s, items, 64);
    float tcol = x, dotx = x + 58, cardx = x + 74, cardw = w - 74;
    float prev_dot = -1;
    int any_ride = 0;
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
            if (s->has_ride[it->stop]) {
                /* 時刻表で見つかった便: 「9:10 発 四条京阪前」「9:18 着 清水道」と、系統・行き先・事業者 */
                const Ride *rd = &s->ride[it->stop];
                char a[16], b[16], c[16], l1[160], l2[160], l3[260];
                hhmm(rd->dep % (24 * 60), a, sizeof a);
                hhmm(rd->arr % (24 * 60), b, sizeof b);
                hhmm((rd->arr + rd->walk_from) % (24 * 60), c, sizeof c);
                SDL_snprintf(l1, sizeof l1, "%s 発  %s", a, rd->from);
                SDL_snprintf(l2, sizeof l2, "%s 着  %s", b, rd->to);
                SDL_snprintf(l3, sizeof l3, "%s%s%s%s ・ %s ・ 乗り場まで歩いて%d分、降りて%d分（%sごろ着）", rd->route,
                             rd->headsign[0] ? " " : "", rd->headsign, rd->headsign[0] ? "行" : "", rd->agency, rd->walk_to,
                             rd->walk_from, c);
                float pad = 10, tx = cardx + 34, tw = cardw - 34 - pad, lh1 = fs(14) * 1.45f, lh2 = fs(12) * 1.45f;
                float h1 = text_draw_wrapped(FONT_BOLD, fs(14), 0, 0, tw, lh1, ui.th.blue_text, l1, 2, 0);
                float h2 = text_draw_wrapped(FONT_BOLD, fs(14), 0, 0, tw, lh1, ui.th.blue_text, l2, 2, 0);
                float h3 = text_draw_wrapped(FONT_REGULAR, fs(12), 0, 0, tw, lh2, ui.th.label2, l3, 3, 0);
                float bh = pad + h1 + h2 + 3 + h3 + pad;
                y += 4;
                ui_rrect(cardx, y, cardw, bh, 12, ui.th.blue_soft);
                ui_icon(ICON_TRAIN, cardx + 10, y + pad + 1, 16, ui.th.blue_text);
                float ty = y + pad;
                ty += text_draw_wrapped(FONT_BOLD, fs(14), tx, ty, tw, lh1, ui.th.blue_text, l1, 2, 1);
                ty += text_draw_wrapped(FONT_BOLD, fs(14), tx, ty, tw, lh1, ui.th.blue_text, l2, 2, 1) + 3;
                text_draw_wrapped(FONT_REGULAR, fs(12), tx, ty, tw, lh2, ui.th.label2, l3, 3, 1);
                y += bh + 8;
                any_ride = 1;
                continue;
            }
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
    if (any_ride && s->ride_late > 0) {
        char note[200];
        SDL_snprintf(note, sizeof note, "時刻表の便に合わせたので、帰りは目安より%d分おそくなります。", s->ride_late);
        y = footnote(y + 4, note);
    }
    if (any_ride)
        y = footnote(y + 4,
                     "青い枠の便は、事業者が公開している時刻表（GTFS）から1本で行ける便を選んだものです。"
                     "それ以外の時刻と移動は距離からの目安です。運休や遅れ、開いている時間、料金は出かける前に確かめてください。");
    else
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

    if (ai_available()) {
        y = section(y + 6, "ローカルAI（パソコン）");
        static const char *const ai_labels[] = {"使わない", "使う"};
        float h = 16 + 34 + 12 + fs(13) * 1.5f * 2 + 14;
        ui_rrect(x, y, w, h, 14, ui.th.card);
        if (segmented(x + 16, y + 16, w - 32, ai_labels, 2, &A.ai_on)) save_prefs();
        char info[400];
        SDL_snprintf(info, sizeof info, "%s に、モデル %s で問い合わせます。", ai_endpoint(), ai_model());
        text_draw_wrapped(FONT_REGULAR, fs(13), x + 16, y + 16 + 34 + 12, w - 32, fs(13) * 1.5f, ui.th.label2, info, 2, 1);
        y += h;
        y = footnote(y, "Ollama や llama.cpp のサーバーをパソコンで動かすと、行き先の並べ方と一言を AI が考えます。送るのは希望の文・条件・候補だけで、外のサービスには送りません。");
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
    y = footnote(y, ai_available() ? "ローカルAIのほかは通信をしません。位置情報も使わず、保存した旅は端末の外に出ません。"
                                    : "旅さきは通信をしません。位置情報も使わず、希望の文や保存した旅は端末の外に出ません。");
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
    {
        /* 写真の作者と許諾（photos/CREDITS.txt。写真が入っているときだけ） */
        static char *credits;
        static int tried;
        if (!tried) { tried = 1; credits = SDL_LoadFile("photos/CREDITS.txt", NULL); }
        if (credits) y = text_card(y, "写真", credits);
    }
    transit_ensure();
    if (transit_feed_count()) {
        /* 時刻表（GTFS）の出典。束の F 行から */
        char buf[1600] = "";
        for (int i = 0; i < transit_feed_count(); i++) {
            size_t len = SDL_strlen(buf);
            SDL_snprintf(buf + len, sizeof buf - len, "%s%s", i ? "\n\n" : "", transit_feed_credit(i));
        }
        y = text_card(y, "電車・バスの時刻", buf);
    }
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
    case SCR_SEARCH: return "旅の条件";
    case SCR_PICK: return "移動手段";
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
    if (s->type == SCR_SEARCH) ui.hit_max_y = float_y - 8;
    switch (s->type) {
    case SCR_HOME: y = scr_home(s, y); break;
    case SCR_SEARCH: y = scr_search(s, y); break;
    case SCR_PICK: y = scr_pick(s, y); break;
    case SCR_RESULTS: y = scr_results(s, y); break;
    case SCR_DETAIL: y = scr_detail(s, y); break;
    case SCR_ORIGIN: y = scr_origin(s, y); break;
    case SCR_SAVED: y = scr_saved(s, y); break;
    case SCR_SETTINGS: y = scr_settings(s, y); break;
    case SCR_CREDITS: y = scr_credits(s, y); break;
    case SCR_ABOUT_AI: y = scr_about_ai(s, y); break;
    }
    s->content_h = y - y0 + 28;
    /* さがす: 「旅行先をさがす」はいつもタブの上に浮かべる（app1 と同じ） */
    if (s->type == SCR_SEARCH) {
        s->content_h += 54 + 12;
        ui.hit_min_y = float_y - 8;
        ui.hit_max_y = tabbar_top();
        ui_vgradient(x0, float_y - 30, ui.w, 30, color_alpha(ui.th.bg, 0), ui.th.bg);
        ui_rect(x0, float_y - 1, ui.w, tabbar_top() - float_y + 1, ui.th.bg);
        if (hero_button(left(), float_y, inner_w(), "旅行先をさがす", ui.th.bg)) run_search();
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
    } else if (s->type != SCR_HOME && s->type != SCR_SEARCH) {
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
    static const char *const names[TAB_COUNT] = {"ホーム", "さがす", "保存した旅", "設定"};
    static const int icons[TAB_COUNT] = {ICON_HOME, ICON_SEARCH, ICON_BOOKMARK, ICON_SETTINGS};
    float tw = (ui.w - ui.safe_left - ui.safe_right) / TAB_COUNT;
    /* 選んだタブの下の丸い札が、すべって移る */
    {
        float target = (float)A.tab;
        if (!motion_on() || A.tab_anim < 0) A.tab_anim = target;
        float d = target - A.tab_anim;
        A.tab_anim += d * (1 - SDL_expf(-A.frame_dt * 14));
        if (SDL_fabsf(d) > 0.003f) fx_keep(0.05);
        else A.tab_anim = target;
        float cx = ui.safe_left + tw * (A.tab_anim + 0.5f), pw = 56, ph = 28, py = y + 3;
        night_pill(cx - pw / 2, py, pw, ph, 77);
    }
    for (int i = 0; i < TAB_COUNT; i++) {
        float x = ui.safe_left + tw * (float)i;
        int on = i == A.tab;
        Color c = on ? rgba(255, 255, 255, 255) : ui.th.label3;
        int icon = icons[i];
        if (icon == ICON_BOOKMARK && on) icon = ICON_BOOKMARK_FILL;
        if (icon == ICON_HOME && on) icon = ICON_HOME_FILL;
        /* 選んだ瞬間に、アイコンが小さく跳ねる */
        float bt = on && motion_on() ? (float)((ui.now - A.tab_t) / 0.32) : 1;
        float lift = bt < 1 ? SDL_sinf(clamp01(bt) * 3.14159f) * 4 : 0;
        ui_icon(icon, x + tw / 2 - 11, y + 6 - lift, 22, c);
        text_draw_center(on ? FONT_BOLD : FONT_REGULAR, 10.5f, x + tw / 2, y + 33, on ? ui.th.blue_text : ui.th.label3, names[i]);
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
                if ((i == TAB_HOME || i == TAB_SEARCH) && cur_stack()->depth == 1) { A.home_enter = ui.now; fx_keep(1.0); }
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
    if (A.slider_grab) { s->vel = 0; return; }   /* つまみを動かしている間は、画面を動かさない */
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
           ui.now < A.fx_until || ambient_active() || art_busy() || A.ai_status == AI_RUNNING;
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
    case 0: shot_next = ui.now + 1.4; break;   /* 登場の動きが終わるまで */
    case 1: save_shot("01-home"); break;
    case 2: fake_scroll(330); break;
    case 3: save_shot("02-home-mood"); fake_scroll(560); break;
    case 4: save_shot("03-home-nearby"); fake_scroll(560); break;
    case 5: save_shot("04-home-season"); top()->scroll = 0; break;
    case 6: top()->scroll = A.chip_y[0] - 380; break;
    case 7: fake_tap(A.chip_x[0] + 30, A.chip_y[0] + 30); shot_next = ui.now + 0.14;   /* 「温泉」の札 */ break;
    case 8: save_shot("05-mood-push"); break;
    case 9: save_shot("06-mood-results"); break;
    case 10: pop(); break;
    case 11: go_search(0); break;
    case 12: save_shot("07-search"); break;
    case 13: fake_tap(A.field_x + 60, A.field_y + 20); break;   /* 入力欄 */
    case 14: SDL_snprintf(A.query, sizeof A.query, "紅葉がきれいな温泉に行きたい"); break;
    case 15: save_shot("08-typing"); break;
    case 16: blur_field(); top()->scroll += A.budget_y - 150; break;
    case 17: {   /* 予算のつまみを指で右へ動かす（つかむ・動かす） */
        float sx = left() + 18 + 8, scy = A.budget_y + 16 + fs(12.5f) * 1.5f + 2 + text_line_height(fs(34)) + 12 + 12;
        ui.down = 1; ui.dragging = 0;
        ui.px = ui.mx = sx + 10; ui.py = ui.my = scy;
        A.press_scroll = top()->scroll; top()->drag_scroll = top()->scroll;
        shot_next = ui.now + 0.1;
        break;
    }
    case 18: ui.dragging = 1; ui.mx = ui.px + (inner_w() - 52) * 0.42f; ui.my = ui.py + 2; shot_next = ui.now + 0.25; break;
    case 19: save_shot("09-budget-drag"); break;
    case 20: ui.down = 0; ui.dragging = 0; A.slider_grab = 0; break;
    case 21: top()->scroll += A.time_y - A.budget_y; A.depart = 8 * 60; A.back = 18 * 60 + 30; break;
    case 22: save_shot("10-time"); break;
    case 23: top()->scroll += A.cond_y - 230; break;
    case 24: fake_tap(A.cond_x + A.cond_w - 30, A.cond_y + 20); shot_next = ui.now + 0.18;   /* こだわりを開く */ break;
    case 25: save_shot("11-more-opening"); break;
    case 26: top()->scroll = max_scroll(top()); break;
    case 27: save_shot("12-more-open"); fake_tap(A.cond_x + A.cond_w - 30, A.cond_y + 20); top()->scroll = 0; A.people = 2; break;
    case 28: fake_tap(A.cta_x + A.cta_w * 0.7f, A.cta_y + 20); shot_next = ui.now + 0.14;   /* 旅行先をさがす */ break;
    case 29: save_shot("13-push"); break;
    case 30: save_shot("14-results"); break;
    case 31: shot_next = ui.now + 2.2; break;   /* ローカルAIの答えを待つ */
    case 32: save_shot("14b-results-ai"); break;
    case 33: open_detail(A.result.items[0].region, A.result.days, A.result.origin, A.result.genres); break;
    case 34: save_shot("15-detail"); top()->scroll += A.plan_y - content_top() - 8; break;
    case 35: save_shot("15b-detail-plan"); top()->scroll += 640; break;
    case 36: save_shot("15c-detail-plan2"); top()->scroll = 0; break;
    case 37: toggle_saved(top()); switch_tab(TAB_SAVED); break;
    case 38: save_shot("16-saved"); break;
    case 39: switch_tab(TAB_SETTINGS); break;
    case 40: save_shot("17-settings"); break;
    case 41: switch_tab(TAB_SEARCH); pop(); pop(); push(SCR_PICK); break;
    case 42: save_shot("18-pick"); break;
    case 43: pop(); switch_tab(TAB_HOME); break;
    case 44: top()->scroll = max_scroll(top()); break;
    case 45: save_shot("19-home-saved"); top()->scroll = 0; break;
    case 46: switch_tab(TAB_SETTINGS); push(SCR_CREDITS); break;
    case 47: top()->scroll = max_scroll(top()); break;
    case 48: save_shot("20-credits"); break;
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
    A.depart = 7 * 60;
    A.back = 21 * 60;
    A.featured_key = -1;
    A.fit_key = -1;
    A.budget_knob = -1;
    A.tab_anim = -1;
    A.ai_on = 1;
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

    ai_init();
    ui_init(A.win, A.ren);
    if (!text_init(A.ren, "fonts/NotoSansJP-Regular.ttf", "fonts/NotoSansJP-Bold.ttf")) {
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "旅さき", "書体（fonts/）が見つかりません。", A.win);
        return SDL_APP_FAILURE;
    }
    ui_update_metrics();
    apply_theme();

    for (int t = 0; t < TAB_COUNT; t++) {
        A.tabs[t].depth = 1;
        A.tabs[t].s[0].type = t == TAB_HOME ? SCR_HOME : t == TAB_SEARCH ? SCR_SEARCH : t == TAB_SAVED ? SCR_SAVED : SCR_SETTINGS;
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
        photo_reset();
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
        A.press_scroll = top()->scroll;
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
                !(top()->type == SCR_SEARCH && ui.px >= A.field_x && ui.px < A.field_x + A.field_w &&
                  ui.py >= A.field_y && ui.py < A.field_y + A.field_h))
                blur_field();
        } else {
            double since = (double)SDL_GetTicksNS() / 1e9 - A.last_move_t;
            top()->vel = since < 0.08 && !A.slider_grab ? -A.vel_y : 0;
            if (top()->vel > 4000) top()->vel = 4000;
            if (top()->vel < -4000) top()->vel = -4000;
        }
        ui.down = 0;
        ui.dragging = 0;
        A.slider_grab = 0;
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
            else if (A.tab != TAB_HOME) A.tab = TAB_HOME;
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
    ai_update();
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
    ai_quit();
    art_reset();
    photo_reset();
    text_quit();
}
