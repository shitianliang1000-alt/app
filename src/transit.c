/* 電車・バスの時刻（transit.h の説明を参照） */
#include "transit.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NEAR_M 600.0      /* 見どころからこの距離までの乗り場を使う */
#define WALK_M_PER_MIN 75.0
#define CAND_MAX 4

typedef struct { char name[64]; double lat, lng; } Stop;
typedef struct { char name[64]; } Route;
typedef struct { char name[64]; } Head;
typedef struct {
    char mask[8];         /* 月〜日の 7 文字（'1' = 走る） */
    int start, end;       /* 20261201 の形 */
    int *add, nadd, *del, ndel;
} Service;
typedef struct { int route, service, head, first, count; } Trip;
typedef struct { int stop, min; } StopTime;

typedef struct {
    char name[64], agency[64], license[64], url[160];
    char credit[400], source[160];
    Stop *stops; int nstops;
    Route *routes; int nroutes;
    Head *heads; int nheads;
    Service *services; int nservices;
    Trip *trips; int ntrips;
    StopTime *times; int ntimes;
} Feed;

static Feed *FEEDS;
static int NFEEDS;

/* ---------------------------------------------------------------- */

static void *grow(void *p, int n, int *cap, size_t size) {
    if (n < *cap) return p;
    int nc = *cap ? *cap * 2 : 64;
    void *q = realloc(p, (size_t)nc * size);
    if (!q) return NULL;
    *cap = nc;
    return q;
}

/* タブで区切った次の欄を buf に。行の終わりなら空 */
static const char *field(const char *p, const char *end, char *buf, size_t n) {
    size_t k = 0;
    while (p < end && *p != '\t' && *p != '\n' && *p != '\r') {
        if (k + 1 < n) buf[k++] = *p;
        p++;
    }
    buf[k] = 0;
    if (p < end && *p == '\t') p++;
    return p;
}

static int *parse_dates(const char *s, int *count) {
    int n = 0, cap = 0, *a = NULL;
    while (*s) {
        while (*s == ',' || *s == ' ') s++;
        if (!*s) break;
        int v = atoi(s);
        if (v > 0) {
            int *b = grow(a, n, &cap, sizeof *a);
            if (!b) break;
            a = b;
            a[n++] = v;
        }
        while (*s && *s != ',') s++;
    }
    *count = n;
    return a;
}

static void feed_free(Feed *f) {
    for (int i = 0; i < f->nservices; i++) { free(f->services[i].add); free(f->services[i].del); }
    free(f->stops); free(f->routes); free(f->heads); free(f->services); free(f->trips); free(f->times);
    memset(f, 0, sizeof *f);
}

void transit_clear(void) {
    for (int i = 0; i < NFEEDS; i++) feed_free(&FEEDS[i]);
    free(FEEDS);
    FEEDS = NULL;
    NFEEDS = 0;
}

int transit_load_pack(const char *text, size_t len) {
    const char *p = text, *end = text + len;
    Feed *f = NULL;
    int cs = 0, cr = 0, ch = 0, cv = 0, ct = 0, cm = 0, loaded = 0;
    char kind[4], a[200], b[200], c[200], d[4096], e[4096];
    /* T 行の便の並びは長いので別に読む */
    while (p < end) {
        const char *eol = memchr(p, '\n', (size_t)(end - p));
        if (!eol) eol = end;
        if (p == eol || *p == '#') { p = eol + 1; continue; }
        const char *q = field(p, eol, kind, sizeof kind);
        if (kind[0] == 'F') {
            Feed *nf = realloc(FEEDS, (size_t)(NFEEDS + 1) * sizeof *FEEDS);
            if (!nf) break;
            FEEDS = nf;
            f = &FEEDS[NFEEDS++];
            memset(f, 0, sizeof *f);
            cs = cr = ch = cv = ct = cm = 0;
            q = field(q, eol, f->name, sizeof f->name);
            q = field(q, eol, f->agency, sizeof f->agency);
            q = field(q, eol, f->license, sizeof f->license);
            q = field(q, eol, f->url, sizeof f->url);
            snprintf(f->source, sizeof f->source, "GTFS（%s・%s）", f->agency, f->license);
            snprintf(f->credit, sizeof f->credit, "%s — %s（%s） %s", f->name, f->agency, f->license, f->url);
        } else if (!f) {
            /* F より前の行は読まない */
        } else if (kind[0] == 'S') {
            Stop *s = grow(f->stops, f->nstops, &cs, sizeof *s);
            if (!s) break;
            f->stops = s;
            Stop *st = &f->stops[f->nstops++];
            q = field(q, eol, st->name, sizeof st->name);
            q = field(q, eol, a, sizeof a); st->lat = atof(a);
            q = field(q, eol, a, sizeof a); st->lng = atof(a);
        } else if (kind[0] == 'R') {
            Route *r = grow(f->routes, f->nroutes, &cr, sizeof *r);
            if (!r) break;
            f->routes = r;
            Route *rt = &f->routes[f->nroutes++];
            q = field(q, eol, a, sizeof a);
            q = field(q, eol, b, sizeof b);
            snprintf(rt->name, sizeof rt->name, "%.63s", a[0] ? a : b);
        } else if (kind[0] == 'H') {
            Head *h = grow(f->heads, f->nheads, &ch, sizeof *h);
            if (!h) break;
            f->heads = h;
            field(q, eol, f->heads[f->nheads++].name, sizeof f->heads[0].name);
        } else if (kind[0] == 'C') {
            Service *s = grow(f->services, f->nservices, &cv, sizeof *s);
            if (!s) break;
            f->services = s;
            Service *sv = &f->services[f->nservices++];
            memset(sv, 0, sizeof *sv);
            q = field(q, eol, a, sizeof a); snprintf(sv->mask, sizeof sv->mask, "%.7s", a);
            q = field(q, eol, b, sizeof b); sv->start = atoi(b);
            q = field(q, eol, c, sizeof c); sv->end = atoi(c);
            q = field(q, eol, d, sizeof d); sv->add = parse_dates(d, &sv->nadd);
            q = field(q, eol, e, sizeof e); sv->del = parse_dates(e, &sv->ndel);
        } else if (kind[0] == 'T') {
            Trip *t = grow(f->trips, f->ntrips, &ct, sizeof *t);
            if (!t) break;
            f->trips = t;
            Trip tr = {0, 0, -1, f->ntimes, 0};
            q = field(q, eol, a, sizeof a); tr.route = atoi(a);
            q = field(q, eol, b, sizeof b); tr.service = atoi(b);
            q = field(q, eol, c, sizeof c); tr.head = c[0] ? atoi(c) : -1;
            if (tr.head >= f->nheads) tr.head = -1;
            if (tr.route < 0 || tr.route >= f->nroutes || tr.service < 0 || tr.service >= f->nservices) { p = eol + 1; continue; }
            /* 残りは「乗り場,分;乗り場,分;…」 */
            while (q < eol) {
                char *nx;
                long st = strtol(q, &nx, 10);
                if (nx == q || *nx != ',') break;
                long mn = strtol(nx + 1, &nx, 10);
                StopTime *m = grow(f->times, f->ntimes, &cm, sizeof *m);
                if (!m) break;
                f->times = m;
                if (st >= 0 && st < f->nstops) {
                    f->times[f->ntimes].stop = (int)st;
                    f->times[f->ntimes].min = (int)mn;
                    f->ntimes++;
                    tr.count++;
                }
                q = nx;
                if (q < eol && *q == ';') q++;
                else break;
            }
            if (tr.count >= 2) { f->trips[f->ntrips++] = tr; loaded++; }
            else f->ntimes = tr.first;
        }
        p = eol + 1;
    }
    return loaded;
}

int transit_feed_count(void) { return NFEEDS; }
const char *transit_feed_credit(int i) { return i >= 0 && i < NFEEDS ? FEEDS[i].credit : ""; }

/* ---------------------------------------------------------------- */

static int has_date(const int *a, int n, int ymd) {
    for (int i = 0; i < n; i++) if (a[i] == ymd) return 1;
    return 0;
}

int transit_service_active(int feed, int service, int ymd, int wday) {
    if (feed < 0 || feed >= NFEEDS) return 0;
    const Feed *f = &FEEDS[feed];
    if (service < 0 || service >= f->nservices) return 0;
    const Service *s = &f->services[service];
    if (has_date(s->del, s->ndel, ymd)) return 0;
    if (has_date(s->add, s->nadd, ymd)) return 1;
    if (ymd < s->start || ymd > s->end) return 0;
    int col = (wday + 6) % 7;     /* 0 = 月曜 */
    return s->mask[col] == '1';
}

static double meters(double lat1, double lng1, double lat2, double lng2) {
    const double r = 6371000.0, k = 3.14159265358979 / 180.0;
    double x = (lng2 - lng1) * k * cos((lat1 + lat2) * 0.5 * k), y = (lat2 - lat1) * k;
    return sqrt(x * x + y * y) * r;
}

typedef struct { int stop, walk; } Cand;

/* (lat,lng) に近い乗り場を近い順に max まで */
static int nearby(const Feed *f, double lat, double lng, Cand *out, int max) {
    int n = 0;
    for (int i = 0; i < f->nstops; i++) {
        double m = meters(lat, lng, f->stops[i].lat, f->stops[i].lng);
        if (m > NEAR_M) continue;
        int w = (int)ceil(m * 1.25 / WALK_M_PER_MIN);   /* 道は直線より長い */
        if (w < 1) w = 1;
        int k;
        if (n < max) k = n++;
        else if (w >= out[max - 1].walk) continue;
        else k = max - 1;
        out[k].stop = i; out[k].walk = w;
        while (k > 0 && out[k - 1].walk > out[k].walk) { Cand t = out[k]; out[k] = out[k - 1]; out[k - 1] = t; k--; }
    }
    return n;
}

static int cand_walk(const Cand *c, int n, int stop) {
    for (int i = 0; i < n; i++) if (c[i].stop == stop) return c[i].walk;
    return -1;
}

typedef struct { int (*find)(double, double, double, double, int, int, int, Ride *); } Provider;

static int gtfs_find(double flat, double flng, double tlat, double tlng, int ymd, int wday, int after, Ride *out) {
    int best_arr = 1 << 30, found = 0;
    for (int fi = 0; fi < NFEEDS; fi++) {
        const Feed *f = &FEEDS[fi];
        Cand from[CAND_MAX], to[CAND_MAX];
        int nf = nearby(f, flat, flng, from, CAND_MAX), nt = nearby(f, tlat, tlng, to, CAND_MAX);
        if (!nf || !nt) continue;
        for (int ti = 0; ti < f->ntrips; ti++) {
            const Trip *t = &f->trips[ti];
            const StopTime *st = &f->times[t->first];
            /* 先に安い判定: この便が両方の乗り場を通るか */
            int bi = -1, bw = 0;
            for (int k = 0; k < t->count; k++) {
                int w = cand_walk(from, nf, st[k].stop);
                if (w >= 0 && st[k].min >= after + w) { bi = k; bw = w; break; }
            }
            if (bi < 0) continue;
            for (int k = bi + 1; k < t->count; k++) {
                int w = cand_walk(to, nt, st[k].stop);
                if (w < 0) continue;
                int arr = st[k].min + w;
                if (arr < best_arr && transit_service_active(fi, t->service, ymd, wday)) {
                    best_arr = arr;
                    found = 1;
                    snprintf(out->route, sizeof out->route, "%s", f->routes[t->route].name);
                    snprintf(out->headsign, sizeof out->headsign, "%s", t->head >= 0 ? f->heads[t->head].name : "");
                    snprintf(out->agency, sizeof out->agency, "%s", f->agency);
                    snprintf(out->from, sizeof out->from, "%s", f->stops[st[bi].stop].name);
                    snprintf(out->to, sizeof out->to, "%s", f->stops[st[k].stop].name);
                    out->walk_to = bw;
                    out->walk_from = w;
                    out->dep = st[bi].min;
                    out->arr = st[k].min;
                    out->source = f->source;
                }
                break;   /* 同じ便ならいちばん手前で降りる */
            }
        }
    }
    return found;
}

/* 時刻の出どころ。ODPT などを足すときはここに並べる（先にあるものほど優先） */
static const Provider PROVIDERS[] = {
    {gtfs_find},
};

int transit_find(double flat, double flng, double tlat, double tlng, int ymd, int wday, int after, Ride *out) {
    memset(out, 0, sizeof *out);
    for (size_t i = 0; i < sizeof PROVIDERS / sizeof PROVIDERS[0]; i++)
        if (PROVIDERS[i].find(flat, flng, tlat, tlng, ymd, wday, after, out)) return 1;
    return 0;
}
