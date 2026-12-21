/* ローカルAIへの問い合わせ（ai.h の説明を参照） */
#include "ai.h"
#include <SDL3/SDL.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#if defined(__APPLE__)
#include <TargetConditionals.h>
#endif
#if defined(_WIN32) || defined(__ANDROID__) || (defined(__APPLE__) && TARGET_OS_IPHONE)
#define AI_NET 0
#else
#define AI_NET 1
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <netdb.h>
#include <unistd.h>
#endif

/* ---------------------------------------------------------------- */
/* 小さな JSON の読み手（答えの形が少しくずれていても読めるように）     */
/* ---------------------------------------------------------------- */

static const char *jws(const char *p) {
    while (p && (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t')) p++;
    return p;
}

static void put_utf8(char **o, char *end, unsigned cp) {
    char b[4];
    int n;
    if (cp < 0x80) { b[0] = (char)cp; n = 1; }
    else if (cp < 0x800) { b[0] = (char)(0xC0 | (cp >> 6)); b[1] = (char)(0x80 | (cp & 0x3F)); n = 2; }
    else if (cp < 0x10000) { b[0] = (char)(0xE0 | (cp >> 12)); b[1] = (char)(0x80 | ((cp >> 6) & 0x3F)); b[2] = (char)(0x80 | (cp & 0x3F)); n = 3; }
    else { b[0] = (char)(0xF0 | (cp >> 18)); b[1] = (char)(0x80 | ((cp >> 12) & 0x3F)); b[2] = (char)(0x80 | ((cp >> 6) & 0x3F)); b[3] = (char)(0x80 | (cp & 0x3F)); n = 4; }
    if (*o + n >= end) return;
    memcpy(*o, b, (size_t)n);
    *o += n;
}

static unsigned hex4(const char *p) {
    unsigned v = 0;
    for (int i = 0; i < 4; i++) {
        char c = p[i];
        v <<= 4;
        if (c >= '0' && c <= '9') v |= (unsigned)(c - '0');
        else if (c >= 'a' && c <= 'f') v |= (unsigned)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') v |= (unsigned)(c - 'A' + 10);
        else return 0xFFFFFFFFu;
    }
    return v;
}

/* p は '"'。out に中身（UTF-8）を写し、閉じた '"' の次を返す。out は NULL でもよい */
static const char *jstr(const char *p, char *out, int n) {
    char *o = out, *end = out ? out + n - 1 : NULL;
    if (!p || *p != '"') return NULL;
    p++;
    while (*p && *p != '"') {
        if (*p == '\\') {
            p++;
            char c = *p;
            if (!c) return NULL;
            if (c == 'u') {
                unsigned cp = hex4(p + 1);
                if (cp == 0xFFFFFFFFu) return NULL;
                p += 4;
                if (cp >= 0xD800 && cp < 0xDC00 && p[1] == '\\' && p[2] == 'u') {
                    unsigned lo = hex4(p + 3);
                    if (lo >= 0xDC00 && lo < 0xE000) { cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00); p += 6; }
                }
                if (o) put_utf8(&o, end, cp);
            } else if (o && o < end) {
                *o++ = c == 'n' ? '\n' : c == 't' ? '\t' : c == 'r' ? '\r' : c == 'b' ? '\b' : c == 'f' ? '\f' : c;
            }
            p++;
        } else {
            if (o && o < end) *o++ = *p;
            p++;
        }
    }
    if (o) *o = 0;
    return *p == '"' ? p + 1 : NULL;
}

/* 値を一つ飛ばす */
static const char *jskip(const char *p) {
    p = jws(p);
    if (!p || !*p) return NULL;
    if (*p == '"') return jstr(p, NULL, 0);
    if (*p == '{' || *p == '[') {
        char open = *p, close = open == '{' ? '}' : ']';
        p = jws(p + 1);
        if (*p == close) return p + 1;
        for (;;) {
            if (open == '{') {
                p = jstr(jws(p), NULL, 0);
                p = jws(p);
                if (!p || *p != ':') return NULL;
                p++;
            }
            p = jws(jskip(p));
            if (!p) return NULL;
            if (*p == ',') { p++; continue; }
            if (*p == close) return p + 1;
            return NULL;
        }
    }
    while (*p && *p != ',' && *p != '}' && *p != ']' && *p != ' ' && *p != '\n' && *p != '\r' && *p != '\t') p++;
    return p;
}

/* obj（'{'）の中の key の値の先頭を返す */
static const char *jget(const char *obj, const char *key) {
    const char *p = jws(obj);
    if (!p || *p != '{') return NULL;
    p = jws(p + 1);
    char k[96];
    while (p && *p == '"') {
        p = jstr(p, k, sizeof k);
        p = jws(p);
        if (!p || *p != ':') return NULL;
        p = jws(p + 1);
        if (strcmp(k, key) == 0) return p;
        p = jws(jskip(p));
        if (p && *p == ',') p = jws(p + 1);
    }
    return NULL;
}

/* arr（'['）の i 番目の値の先頭 */
static const char *jat(const char *arr, int i) {
    const char *p = jws(arr);
    if (!p || *p != '[') return NULL;
    p = jws(p + 1);
    for (int k = 0; p && *p && *p != ']'; k++) {
        if (k == i) return p;
        p = jws(jskip(p));
        if (p && *p == ',') p = jws(p + 1);
    }
    return NULL;
}

int ai_extract_message(const char *body, char *out, int n) {
    const char *b = strchr(body, '{');
    if (!b) return 0;
    const char *ch = jget(b, "choices");
    const char *msg = NULL;
    if (ch) { const char *c0 = jat(ch, 0); if (c0) msg = jget(c0, "message"); }
    if (!msg) msg = jget(b, "message");      /* Ollama の /api/chat の形 */
    if (!msg) return 0;
    const char *c = jget(msg, "content");
    if (!c || *c != '"') return 0;
    return jstr(c, out, n) != NULL;
}

static int item_by_id(const Result *r, const char *id) {
    for (int i = 0; i < r->count; i++)
        if (strcmp(REGIONS[r->items[i].region].id, id) == 0) return i;
    /* 名前で答えてきたときも受ける */
    for (int i = 0; i < r->count; i++)
        if (strcmp(REGIONS[r->items[i].region].name, id) == 0) return i;
    return -1;
}

int ai_parse_content(const char *content, const Result *r, AiAnswer *out) {
    memset(out, 0, sizeof *out);
    const char *b = strchr(content, '{');
    if (!b) { snprintf(out->error, sizeof out->error, "答えに JSON がありませんでした"); return 0; }
    int used[SUGGEST_MAX] = {0};
    const char *ord = jget(b, "order");
    if (ord) {
        char id[64];
        for (int i = 0; i < 32; i++) {
            const char *v = jat(ord, i);
            if (!v) break;
            if (*v != '"' || !jstr(v, id, sizeof id)) continue;
            int k = item_by_id(r, id);
            if (k >= 0 && !used[k]) { used[k] = 1; out->order[out->count++] = k; }
        }
    }
    /* 答えに無かった候補は、元の順で後ろに足す */
    for (int k = 0; k < r->count; k++) if (!used[k]) out->order[out->count++] = k;
    const char *notes = jget(b, "notes");
    if (notes && *notes == '{') {
        for (int k = 0; k < r->count; k++) {
            const char *v = jget(notes, REGIONS[r->items[k].region].id);
            if (!v) v = jget(notes, REGIONS[r->items[k].region].name);
            if (v && *v == '"') jstr(v, out->notes[k], AI_NOTE_LEN);
        }
    }
    const char *sm = jget(b, "summary");
    if (sm && *sm == '"') jstr(sm, out->summary, sizeof out->summary);
    return 1;
}

/* ---------------------------------------------------------------- */
/* 問い合わせ                                                        */
/* ---------------------------------------------------------------- */

static struct {
    int state;
    int gen;                 /* 何回目の問い合わせか（古い答えは捨てる） */
    SDL_Mutex *mu;
    AiAnswer ans;
    char url[256], model[96];
} S;

typedef struct { int gen; char *body; Result r; } Job;

void ai_init(void) {
    const char *u = SDL_getenv("TABISAKI_AI_URL");
    const char *m = SDL_getenv("TABISAKI_AI_MODEL");
    snprintf(S.url, sizeof S.url, "%s", u && *u ? u : "http://127.0.0.1:11434/v1/chat/completions");
    snprintf(S.model, sizeof S.model, "%s", m && *m ? m : "qwen2.5:7b");
    S.mu = SDL_CreateMutex();
    S.state = AI_NET && !(u && strcmp(u, "off") == 0) ? AI_IDLE : AI_OFF;
}

int ai_available(void) { return S.state != AI_OFF; }
const char *ai_endpoint(void) { return S.url; }
const char *ai_model(void) { return S.model; }

#if AI_NET
/* 文字列を JSON の文字列として足す */
static void jcat(char *buf, size_t n, const char *s) {
    size_t len = strlen(buf);
    if (len + 2 >= n) return;
    buf[len++] = '"';
    for (; *s && len + 8 < n; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == '"' || c == '\\') { buf[len++] = '\\'; buf[len++] = (char)c; }
        else if (c == '\n') { buf[len++] = '\\'; buf[len++] = 'n'; }
        else if (c < 0x20) len += (size_t)snprintf(buf + len, n - len, "\\u%04x", c);
        else buf[len++] = (char)c;
    }
    buf[len++] = '"';
    buf[len] = 0;
}

static void build_prompt(const char *text, const Result *r, char *buf, size_t n) {
    static const char *const tr[] = {"おまかせ", "電車・バス", "車", "普通列車のみ", "飛行機も使う"};
    char yen[32];
    size_t len = 0;
    len += (size_t)snprintf(buf + len, n - len, "希望: %s\n", text && *text ? text : "（文はなし。条件と気分から選ぶ）");
    len += (size_t)snprintf(buf + len, n - len, "出発地: %s / 日程: %s / 人数: %d人\n", ORIGINS[r->origin].name,
                            r->days == 1 ? "日帰り" : r->days == 2 ? "1泊2日" : "2泊以上", r->people);
    if (r->budget > 0) { engine_format_yen(r->budget, yen, sizeof yen); len += (size_t)snprintf(buf + len, n - len, "予算: ひとり%sまで\n", yen); }
    if (r->transport > 0 && r->transport < TR_COUNT) len += (size_t)snprintf(buf + len, n - len, "移動: %s\n", tr[r->transport]);
    if (r->depart > 0 && r->back > 0)
        len += (size_t)snprintf(buf + len, n - len, "出発 %d:%02d・帰宅 %d:%02d\n", r->depart / 60, r->depart % 60, r->back / 60, r->back % 60);
    len += (size_t)snprintf(buf + len, n - len, "\n候補（id | 名前 | 片道 | ひとりの費用の目安 | 見どころ | 理由）:\n");
    for (int i = 0; i < r->count && len + 400 < n; i++) {
        const Suggestion *s = &r->items[i];
        const Region *rg = &REGIONS[s->region];
        char t[32];
        engine_format_minutes(s->minutes, t, sizeof t);
        engine_format_yen(s->cost, yen, sizeof yen);
        len += (size_t)snprintf(buf + len, n - len, "%s | %s（%s） | %s | %s | %s |", rg->id, rg->name, rg->pref, t, yen,
                                rg->tagline[0] ? rg->tagline : SPOTS[rg->first].name);
        for (int k = 0; k < s->reason_count; k++) len += (size_t)snprintf(buf + len, n - len, " %s", s->reasons[k]);
        len += (size_t)snprintf(buf + len, n - len, "\n");
    }
    snprintf(buf + len, n - len,
             "\n候補の中からだけ選び、希望に合う順に並べてください。次の形の JSON だけを返してください。\n"
             "{\"order\": [\"id\", ...全部の候補], \"notes\": {\"id\": \"その行き先をすすめる一言（40字まで）\"}, "
             "\"summary\": \"全体へのひとこと（60字まで）\"}\n"
             "notes は上位3か所だけでよい。候補に無い場所や、確かめられない営業時間・料金は書かないでください。");
}

/* "http://host:port/path" を分ける */
static int split_url(const char *url, char *host, size_t hn, char *port, size_t pn, char *path, size_t ptn) {
    if (strncmp(url, "http://", 7) != 0) return 0;
    const char *h = url + 7, *slash = strchr(h, '/'), *colon = strchr(h, ':');
    if (!slash) slash = h + strlen(h);
    if (colon && colon < slash) {
        snprintf(host, hn, "%.*s", (int)(colon - h), h);
        snprintf(port, pn, "%.*s", (int)(slash - colon - 1), colon + 1);
    } else {
        snprintf(host, hn, "%.*s", (int)(slash - h), h);
        snprintf(port, pn, "80");
    }
    snprintf(path, ptn, "%s", *slash ? slash : "/");
    return host[0] != 0;
}

/* 送って、返事の本文を返す（呼んだ側で SDL_free）。失敗は NULL と err */
static char *http_post(const char *url, const char *body, char *err, size_t en) {
    char host[128], port[16], path[256];
    if (!split_url(url, host, sizeof host, port, sizeof port, path, sizeof path)) { snprintf(err, en, "問い合わせ先が http:// ではありません"); return NULL; }
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, port, &hints, &res) != 0 || !res) { snprintf(err, en, "%s が見つかりません", host); return NULL; }
    int fd = -1;
    for (struct addrinfo *a = res; a; a = a->ai_next) {
        fd = socket(a->ai_family, a->ai_socktype, a->ai_protocol);
        if (fd < 0) continue;
        struct timeval tv = {120, 0};   /* 大きなモデルは考えるのに時間がかかる */
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
        if (connect(fd, a->ai_addr, a->ai_addrlen) == 0) break;
        close(fd);
        fd = -1;
    }
    freeaddrinfo(res);
    if (fd < 0) { snprintf(err, en, "%.60s:%.8s につながりません（AI のサーバーが動いていないかも）", host, port); return NULL; }
    char head[512];
    int hl = snprintf(head, sizeof head,
                      "POST %s HTTP/1.1\r\nHost: %s:%s\r\nContent-Type: application/json\r\nContent-Length: %d\r\n"
                      "Connection: close\r\n\r\n", path, host, port, (int)strlen(body));
    if (send(fd, head, (size_t)hl, 0) != hl || send(fd, body, strlen(body), 0) != (ssize_t)strlen(body)) {
        close(fd);
        snprintf(err, en, "送れませんでした");
        return NULL;
    }
    size_t cap = 1 << 16, len = 0;
    char *buf = SDL_malloc(cap + 1);
    for (;;) {
        if (len == cap) {
            if (cap >= (1u << 22)) break;
            cap *= 2;
            buf = SDL_realloc(buf, cap + 1);
        }
        ssize_t k = recv(fd, buf + len, cap - len, 0);
        if (k <= 0) break;
        len += (size_t)k;
    }
    close(fd);
    buf[len] = 0;
    char *sep = strstr(buf, "\r\n\r\n");
    if (!sep || strncmp(buf, "HTTP/1.", 7) != 0) { SDL_free(buf); snprintf(err, en, "返事が来ませんでした"); return NULL; }
    int code = atoi(buf + 9);
    int chunked = SDL_strcasestr(buf, "transfer-encoding: chunked") && SDL_strcasestr(buf, "transfer-encoding: chunked") < sep;
    char *b = sep + 4;
    if (chunked) {   /* 小さな「区切って送る」形をつなぎ直す */
        char *o = b, *p = b;
        for (;;) {
            long n = strtol(p, &p, 16);
            p = strstr(p, "\r\n");
            if (!p || n <= 0) break;
            p += 2;
            memmove(o, p, (size_t)n);
            o += n;
            p += n + 2;
        }
        *o = 0;
    }
    if (code != 200) {
        snprintf(err, en, "AI のサーバーが %d を返しました（モデル %.60s は入っていますか）", code, S.model);
        SDL_free(buf);
        return NULL;
    }
    memmove(buf, b, strlen(b) + 1);
    return buf;
}

static int SDLCALL worker(void *arg) {
    Job *job = arg;
    char err[256] = "";
    AiAnswer ans;
    memset(&ans, 0, sizeof ans);
    char *resp = http_post(S.url, job->body, err, sizeof err);
    int ok = 0;
    if (resp) {
        char *content = SDL_malloc(1 << 16);
        if (ai_extract_message(resp, content, 1 << 16)) ok = ai_parse_content(content, &job->r, &ans);
        else snprintf(err, sizeof err, "返事の形が読めませんでした");
        if (!ok && !err[0]) snprintf(err, sizeof err, "%s", ans.error);
        SDL_free(content);
        SDL_free(resp);
    }
    SDL_LockMutex(S.mu);
    if (job->gen == S.gen) {
        if (ok) { S.ans = ans; S.state = AI_DONE; }
        else { snprintf(S.ans.error, sizeof S.ans.error, "%s", err); S.state = AI_FAILED; }
    }
    SDL_UnlockMutex(S.mu);
    SDL_free(job->body);
    SDL_free(job);
    return 0;
}
#endif

void ai_request(const char *text, const Result *r) {
    if (S.state == AI_OFF || !r || r->count == 0) return;
#if AI_NET
    static char prompt[16384];
    build_prompt(text, r, prompt, sizeof prompt);
    size_t n = sizeof prompt * 2 + 1024;
    char *body = SDL_malloc(n);
    snprintf(body, n, "{\"model\":");
    jcat(body, n, S.model);
    strcat(body, ",\"stream\":false,\"temperature\":0.3,\"response_format\":{\"type\":\"json_object\"},\"messages\":[{\"role\":\"system\",\"content\":");
    jcat(body, n, "あなたは日本の小旅行の案内人です。与えられた候補の中からだけ選び、指定の形の JSON だけで答えます。");
    strcat(body, "},{\"role\":\"user\",\"content\":");
    jcat(body, n, prompt);
    strcat(body, "}]}");
    Job *job = SDL_malloc(sizeof *job);
    SDL_LockMutex(S.mu);
    job->gen = ++S.gen;
    S.state = AI_RUNNING;
    SDL_UnlockMutex(S.mu);
    job->body = body;
    job->r = *r;
    SDL_Thread *t = SDL_CreateThread(worker, "ai", job);
    if (t) SDL_DetachThread(t);
    else {
        SDL_LockMutex(S.mu);
        S.state = AI_FAILED;
        snprintf(S.ans.error, sizeof S.ans.error, "糸を作れませんでした");
        SDL_UnlockMutex(S.mu);
        SDL_free(body);
        SDL_free(job);
    }
#else
    (void)text;
#endif
}

int ai_poll(AiAnswer *out) {
    if (S.state == AI_OFF) return AI_OFF;
    SDL_LockMutex(S.mu);
    int st = S.state;
    if (st == AI_DONE || st == AI_FAILED) {
        *out = S.ans;
        S.state = AI_IDLE;
    }
    SDL_UnlockMutex(S.mu);
    return st;
}

void ai_quit(void) {
    SDL_LockMutex(S.mu);
    S.gen++;            /* 走っている問い合わせの答えは捨てる */
    SDL_UnlockMutex(S.mu);
}
