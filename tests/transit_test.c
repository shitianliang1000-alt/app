/* 電車・バスの時刻（GTFS の束）の試験。画面なしで走ります。
 *   cc -O2 -Isrc tests/transit_test.c src/transit.c -lm -o transit_test && ./transit_test tests/fixtures/transit_mini.tsv
 * 束は tools/gtfs_pack.py で作った、試験のための作りものです（実在の時刻ではありません）。
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "transit.h"

static int failures = 0;
#define CHECK(cond, ...) do { if (!(cond)) { failures++; printf("NG  "); } else printf("ok  "); printf(__VA_ARGS__); printf("\n"); } while (0)

/* 祇園四条駅・清水寺・銀閣寺（収録の緯度・経度） */
#define GION 35.00370, 135.77190
#define KIYOMIZU 34.99490, 135.78500
#define GINKAKU 35.02700, 135.79820

int main(int argc, char **argv) {
    const char *path = argc > 1 ? argv[1] : "tests/fixtures/transit_mini.tsv";
    FILE *f = fopen(path, "rb");
    if (!f) { printf("%s が開けません\n", path); return 1; }
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *buf = malloc((size_t)n);
    if (!buf || fread(buf, 1, (size_t)n, f) != (size_t)n) { fclose(f); return 1; }
    fclose(f);

    int trips = transit_load_pack(buf, (size_t)n);
    free(buf);
    CHECK(trips == 10, "便を 10 本読む（%d）", trips);
    CHECK(transit_feed_count() == 1, "束はひとつ");
    CHECK(strstr(transit_feed_credit(0), "試験交通") != NULL, "出典に事業者の名前: %s", transit_feed_credit(0));

    Ride r;
    /* 月曜 9:05 に祇園四条 → 清水寺。乗り場まで 1 分なので 9:10 の 206 */
    int ok = transit_find(GION, KIYOMIZU, 20261221, 1, 9 * 60 + 5, &r);
    CHECK(ok && r.dep == 550 && r.arr == 558, "平日は 9:10 発 9:18 着（%d → %d）", r.dep, r.arr);
    CHECK(ok && strcmp(r.route, "206") == 0 && strcmp(r.headsign, "北大路バスターミナル") == 0, "206 の北大路バスターミナル行（%s・%s）", r.route, r.headsign);
    CHECK(ok && strcmp(r.from, "四条京阪前") == 0 && strcmp(r.to, "清水道") == 0, "四条京阪前から清水道へ");
    CHECK(ok && r.walk_to == 1 && r.walk_from >= 8 && r.walk_from <= 11, "歩く: 乗り場まで %d 分、降りて %d 分", r.walk_to, r.walk_from);

    /* 土曜は 206 が走らず、5 系統で銀閣寺へ */
    ok = transit_find(GION, KIYOMIZU, 20261226, 6, 9 * 60, &r);
    CHECK(!ok, "土曜は清水寺への便なし（距離の目安にもどす）");
    ok = transit_find(GION, GINKAKU, 20261226, 6, 600, &r);
    CHECK(ok && r.dep == 620 && r.arr == 645 && strcmp(r.route, "5系統 岩倉行") == 0, "土曜 10:00 以降は 10:20 発の 5 系統（%d・%s）", r.dep, r.route);

    /* 12/31（木）は平日の便を止め、休日の便を走らせる */
    CHECK(!transit_find(GION, KIYOMIZU, 20261231, 4, 9 * 60, &r), "12/31 は平日の便が止まる");
    CHECK(transit_find(GION, GINKAKU, 20261231, 4, 9 * 60, &r), "12/31 は休日の便が走る");

    /* 期間の外・近くに乗り場がない・遅すぎる */
    CHECK(!transit_find(GION, KIYOMIZU, 20270501, 6, 9 * 60, &r), "運行の期間の外は無し");
    CHECK(!transit_find(35.68, 139.76, 35.69, 139.70, 20261221, 1, 9 * 60, &r), "東京には乗り場が無い");
    CHECK(!transit_find(GION, KIYOMIZU, 20261221, 1, 10 * 60, &r), "最終の便のあとは無し");
    CHECK(transit_find(KIYOMIZU, GION, 20261221, 1, 23 * 60, &r) && r.dep == 1450, "24時を超える便も読む（%d）", r.dep);

    /* 壊れた行は読み飛ばす */
    transit_clear();
    const char *bad = "S\tx\t1\t2\nF\tb\ta\tl\tu\nS\tA\t35\t135\nT\t5\t0\t\t0,1;0,2\nR\tr\t\nC\t1111111\t0\t99999999\t\t\nT\t0\t0\t9\t0,1\nT\t0\t0\t\t0,1;7,2\n";
    CHECK(transit_load_pack(bad, strlen(bad)) == 0, "形のくずれた便は数えない");
    transit_clear();
    CHECK(transit_feed_count() == 0, "捨てたあとは空");

    printf("\n%s（失敗 %d）\n", failures ? "失敗あり" : "すべて ok", failures);
    return failures ? 1 : 0;
}
