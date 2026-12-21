/* 電車・バスの時刻（SDL に頼らない）
 *
 * 時刻表は、オープンデータの GTFS（GTFS-JP）を tools/gtfs_pack.py で小さくした
 * 「時刻の束」（assets/gtfs の .tsv）から読みます（形は tools/gtfs_pack.py の先頭に）。収録した見どころの近く（600m 以内）の
 * 乗り場と、そこを通る便だけを入れてあります。乗り換えはせず、1本で行ける便を探します。
 *
 * 見つからないとき（束に入っていない路線・時間帯・日）は 0 を返すので、
 * 呼ぶ側は今までどおり距離からの目安を出します。
 *
 * 時刻の出どころは「提供元」として並べてあり、あとから足せます。
 * たとえば公共交通オープンデータセンター（ODPT）の API は、利用者の登録と鍵、
 * それに HTTPS の部品が要るので今は入れていませんが、transit.c の PROVIDERS に
 * find を足せば、同じ transit_find から使えます。
 */
#ifndef TABISAKI_TRANSIT_H
#define TABISAKI_TRANSIT_H

#include <stddef.h>

typedef struct {
    char route[64];       /* 「206系統」「市バス 急行100号」 */
    char headsign[64];    /* 行き先（「北大路バスターミナル」。無ければ空） */
    char agency[64];      /* 「京都市交通局」 */
    char from[64], to[64];/* 乗る・降りる乗り場の名前 */
    int walk_to, walk_from;   /* 乗り場まで・降りてから歩く（分） */
    int dep, arr;         /* 0時からの分（24時を超えることがある） */
    const char *source;   /* 「GTFS（京都市交通局・CC BY 4.0）」など、出典の短い書き方 */
} Ride;

/* 時刻の束（tools/gtfs_pack.py の出力）を読み込む。読めた便の数を返す（0 = 読めない） */
int transit_load_pack(const char *text, size_t len);
/* 読み込んだものを全部捨てる */
void transit_clear(void);
/* 読み込んだ束の数と、出典（許諾つき）の一覧を i 番目から */
int transit_feed_count(void);
const char *transit_feed_credit(int i);

/* (flat,flng) から (tlat,tlng) へ、ymd（20261220）・wday（0 = 日曜）の
 * after 分以降に出る便のうち、着くのがいちばん早いもの（乗り場まで歩く時間を含む）。
 * 見つかれば 1 を返し out を埋める */
int transit_find(double flat, double flng, double tlat, double tlng, int ymd, int wday, int after, Ride *out);

/* その日に動いているか（試験用にも使う） */
int transit_service_active(int feed, int service, int ymd, int wday);

#endif
