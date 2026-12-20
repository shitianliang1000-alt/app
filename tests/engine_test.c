/* 行き先を選ぶ仕組みの試験。画面なしで走ります。
 *   cc -O2 -Isrc tests/engine_test.c src/engine.c src/data_gen.c -lm -o engine_test && ./engine_test
 */
#include <stdio.h>
#include <string.h>
#include "engine.h"

static int failures = 0;
#define CHECK(cond, ...) do { if (!(cond)) { failures++; printf("NG  "); printf(__VA_ARGS__); printf("\n"); } else { printf("ok  "); printf(__VA_ARGS__); printf("\n"); } } while (0)

static void show(const char *text, uint32_t genres, int days, int origin, int m, int d, Result *r) {
    Query q; memset(&q, 0, sizeof q);
    snprintf(q.text, sizeof q.text, "%s", text);
    q.genres = genres; q.days = days; q.origin = origin; q.month = m; q.day = d;
    engine_suggest(&q, r);
    printf("\n「%s」 %s発 %d日\n", text, ORIGINS[r->origin].name, r->days);
    for (int i = 0; i < r->count && i < 5; i++) {
        const Suggestion *s = &r->items[i];
        char t[32]; engine_format_minutes(s->minutes, t, sizeof t);
        printf("  %d. %s（%s）%s  %.1f点", i + 1, REGIONS[s->region].name, REGIONS[s->region].pref, t, s->score);
        for (int k = 0; k < s->reason_count; k++) printf(" / %s", s->reasons[k]);
        printf("\n");
    }
}

static int has_pref(const Result *r, const char *pref, int top) {
    for (int i = 0; i < r->count && i < top; i++) if (strcmp(REGIONS[r->items[i].region].pref, pref) == 0) return 1;
    return 0;
}

int main(void) {
    Result r;
    printf("収録 %d エリア・%d か所\n", REGION_COUNT, SPOT_COUNT);
    CHECK(REGION_COUNT > 100 && SPOT_COUNT > 1000, "収録が入っている");

    show("紅葉がきれいな温泉に行きたい", 0, 0, 2, 11, 20, &r);
    CHECK(r.count >= 5, "5件以上出る");
    CHECK(r.parsed.genres & G_ONSEN, "温泉を読める");
    CHECK(r.parsed.tags & T_AUTUMN, "紅葉を読める");

    show("大阪から日帰りで歴史を感じたい", 0, 0, 2, 4, 5, &r);
    CHECK(r.origin == 5, "大阪から を出発地として読む");
    CHECK(r.days == DAYS_DAYTRIP, "日帰りを読む");
    CHECK(r.count && r.items[0].minutes <= 180, "日帰りの一番目は3時間以内（%d分）", r.count ? r.items[0].minutes : -1);

    show("京都で1泊", 0, 0, 2, 6, 1, &r);
    CHECK(has_pref(&r, "京都府", 3), "京都と書くと京都府が上に来る");
    CHECK(r.days == DAYS_ONE_NIGHT, "1泊を読む");

    show("", G_SEA, DAYS_LONG, 0, 8, 1, &r);
    CHECK(r.count >= 5, "札だけでも出る");

    show("子どもと動物を見に行く", 0, DAYS_DAYTRIP, 3, 5, 3, &r);
    CHECK(r.parsed.family, "子どもと を読む");

    /* 回りかた */
    Plan p;
    engine_plan(r.items[0].region, 1, 3, G_FAMILY, &p);
    CHECK(p.count >= 2, "日帰りで2か所以上回る（%d）", p.count);
    int ok = 1;
    for (int i = 1; i < p.count; i++) if (p.stops[i].day == p.stops[i-1].day && p.stops[i].arrive < p.stops[i-1].leave) ok = 0;
    CHECK(ok, "時刻が前後しない");
    for (int i = 0; i < p.count; i++) {
        const Spot *s = &SPOTS[p.stops[i].spot];
        printf("    %d日目 %02d:%02d-%02d:%02d %s（移動%d分%s）\n", p.stops[i].day, p.stops[i].arrive/60, p.stops[i].arrive%60,
               p.stops[i].leave/60, p.stops[i].leave%60, s->name, p.stops[i].move_min, p.stops[i].walk ? "・徒歩" : "");
    }
    engine_plan(r.items[0].region, 3, 2, 0, &p);
    CHECK(p.days == 3, "2泊3日の計画");
    for (int i = 0; i < p.count; i++) CHECK(p.stops[i].leave <= 20 * 60, "%d日目 %s が20時までに終わる", p.stops[i].day, SPOTS[p.stops[i].spot].name);

    /* ---- 予算・人数・移動手段・まわる場所 ---- */
    {
        Query q; memset(&q, 0, sizeof q);
        q.days = DAYS_ONE_NIGHT; q.origin = 2; q.month = 11; q.day = 20; q.people = 2; q.budget = 30000;
        snprintf(q.text, sizeof q.text, "温泉");
        engine_suggest(&q, &r);
        int under = 0;
        for (int i = 0; i < r.count && i < 5; i++) {
            char y[24]; engine_format_yen(r.items[i].cost, y, sizeof y);
            printf("    %d. %s ひとり約%s\n", i + 1, REGIONS[r.items[i].region].name, y);
            if (r.items[i].cost <= q.budget) under++;
        }
        CHECK(under >= 4, "予算3万円なら、上の5件のうち4件以上が予算内（%d件）", under);
        CHECK(r.people == 2 && r.budget == 30000, "選んだ人数と予算が結果に残る");

        Cost c1, c2, c3;
        engine_cost(r.items[0].region, 2, DAYS_DAYTRIP, 1, TR_ANY, &c1);
        engine_cost(r.items[0].region, 2, DAYS_LONG, 1, TR_ANY, &c2);
        CHECK(c2.total > c1.total && c1.stay == 0 && c2.stay > 0, "泊まるほど費用が増え、日帰りは宿代なし");
        engine_cost(r.items[0].region, 2, DAYS_DAYTRIP, 4, TR_CAR, &c3);
        Cost c4; engine_cost(r.items[0].region, 2, DAYS_DAYTRIP, 1, TR_CAR, &c4);
        CHECK(c3.travel < c4.travel, "車は人数で割るので、4人のほうがひとりの交通費が安い");
        CHECK(c1.total % 500 == 0, "費用は500円単位");

        char y[24];
        engine_format_yen(18400, y, sizeof y); CHECK(strcmp(y, "1.8万円") == 0, "18400円は「1.8万円」（%s）", y);
        engine_format_yen(20000, y, sizeof y); CHECK(strcmp(y, "2万円") == 0, "20000円は「2万円」（%s）", y);
        engine_format_yen(6500, y, sizeof y); CHECK(strcmp(y, "6,500円") == 0, "6500円は「6,500円」（%s）", y);

        double km = 300;
        CHECK(engine_travel_minutes_by(km, TR_LOCAL) > engine_travel_minutes_by(km, TR_ANY), "普通列車のみは時間がかかる");
        CHECK(strcmp(engine_travel_mode_by(km, TR_CAR), "車") == 0, "車を選ぶと乗り物は「車」");
        CHECK(strcmp(engine_travel_mode_by(1000, TR_TRANSIT), "飛行機") != 0, "電車を選ぶと遠くても飛行機にしない");

        memset(&q, 0, sizeof q);
        q.days = DAYS_DAYTRIP; q.origin = 2; q.month = 11; q.day = 20; q.mix = MIX_HIDDEN;
        engine_suggest(&q, &r);
        int hidden = 0;
        for (int i = 0; i < r.count; i++)
            for (int k = 0; k < r.items[i].reason_count; k++) if (strstr(r.items[i].reasons[k], "穴場")) hidden++;
        CHECK(hidden >= 1, "穴場多めにすると、穴場の理由がつく所が出る（%d件）", hidden);
    }

    /* ---- 出発・帰宅の時刻 ---- */
    {
        Query q; memset(&q, 0, sizeof q);
        q.days = DAYS_DAYTRIP; q.origin = 2; q.month = 12; q.day = 20;
        q.depart = 10 * 60; q.back = 16 * 60;   /* 10時に出て16時に帰る（6時間） */
        engine_suggest(&q, &r);
        int ok_t = r.count > 0;
        for (int i = 0; i < r.count && i < 5; i++)
            if ((q.back - q.depart) - 2 * r.items[i].minutes < 120) ok_t = 0;
        CHECK(ok_t, "6時間しかないときは、上の5件とも現地に2時間以上いられる");
        CHECK(r.depart == 600 && r.back == 960, "出発と帰宅の時刻が結果に残る");
        Plan pt;
        engine_plan_at(r.items[0].region, 1, 2, 0, TR_ANY, 10 * 60, 16 * 60, &pt);
        CHECK(pt.day_start[0] >= 10 * 60 + pt.travel_min, "10時発なら、着いてから回り始める");
        int last_ok = 1;
        for (int i = 0; i < pt.count; i++)
            if (pt.stops[i].leave + pt.travel_min > 16 * 60 + 60) last_ok = 0;
        CHECK(last_ok, "16時に帰れるよう、最後の場所を早めに出る");
    }

    printf("\n%s（失敗 %d）\n", failures ? "NG" : "すべて ok", failures);
    return failures ? 1 : 0;
}
