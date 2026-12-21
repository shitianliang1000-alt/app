/* 旅さき C 版 — 行き先カードの絵（ベクターの風景画）
 *
 * SVG の絵のように、ベジェ曲線の輪郭とグラデーションの面で風景を描く。
 * 一度だけ大きな画用紙（2〜4 倍）に描いて縮め、なめらかなふちにしてから
 * 覚えておく（同じカードは次から貼るだけ）。波のきらめき・湯けむり・鳥・星など
 * 動くものだけは毎フレーム上に重ねる。
 */
#ifndef TABISAKI_ART_H
#define TABISAKI_ART_H

#include "ui.h"

/* エリアの絵を (x, y, w, h) に描く。t は景色の時計（秒）、month / hour は季節と時間帯。
 * 切り抜き・角丸は呼ぶ側で行う。 */
void art_draw(float x, float y, float w, float h, int region, float t, int month, int hour);
/* 毎フレームの始めに呼ぶ（1 フレームで新しく描く枚数を抑える） */
void art_frame(void);
/* 描きかけ・浮かび上がり中の絵があるか（あればフレームを回し続ける） */
int art_busy(void);
/* 覚えた絵を捨てる（画面の作り直し・GPU の取り直しのとき） */
void art_reset(void);

/* 試験用: 地形と名所の組（地形 * 16 + 名所） */
int art_kind(int region);

#endif
