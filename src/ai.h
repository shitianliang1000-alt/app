/* ローカルAI（パソコンの Ollama・llama.cpp など）に、行き先の並べ方と一言を聞く。
 *
 * OpenAI 互換の /v1/chat/completions に HTTP で問い合わせます（暗号化なし。自分のパソコンか家の中のサーバー向け）。
 * 送るのは、希望の文・選んだ条件・候補の行き先の名前と理由だけです。外のサービスには何も送りません。
 * 問い合わせは別の糸（スレッド）で走り、画面は止まりません。答えが来なければ、距離と点数の並びのままです。 */
#ifndef TABISAKI_AI_H
#define TABISAKI_AI_H

#include "engine.h"

enum { AI_OFF, AI_IDLE, AI_RUNNING, AI_DONE, AI_FAILED };

#define AI_NOTE_LEN 200
typedef struct {
    int order[SUGGEST_MAX];          /* 並べ直した順（Result.items の番号）。count 個 */
    int count;
    char notes[SUGGEST_MAX][AI_NOTE_LEN];   /* Result.items の番号ごとの一言（空 = なし） */
    char summary[400];               /* 全体の一言 */
    char error[256];                 /* 失敗したときの理由 */
} AiAnswer;

/* 使えるようにする（パソコンでだけ有効。携帯では AI_OFF のまま） */
void ai_init(void);
int ai_available(void);
/* 問い合わせ先とモデルの名前（設定の画面に出す） */
const char *ai_endpoint(void);
const char *ai_model(void);

/* 問い合わせを始める。前の問い合わせは捨てる。text は希望の文 */
void ai_request(const char *text, const Result *r);
/* いまの状態。AI_DONE なら *out に答えを写す（一度だけ。次からは AI_IDLE） */
int ai_poll(AiAnswer *out);
void ai_quit(void);

/* 試験用: 答えの JSON を読む（ネットにはつながない） */
int ai_parse_content(const char *content, const Result *r, AiAnswer *out);
int ai_extract_message(const char *body, char *out, int n);

#endif
