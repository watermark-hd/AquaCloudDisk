/*
 * dbx_oauth.h - OAuth 2.0 Authorization Code + PKCE（S256、リダイレクトなし）
 *
 * 1. dbx_pkce_new で検証用の値を作る（メモリ内のみ）
 * 2. dbx_authorize_url の URL を、別端末を含むブラウザで開いて許可する
 * 3. 画面に出た認可コードを dbx_exchange_code に渡す
 */
#ifndef DBX_OAUTH_H
#define DBX_OAUTH_H

#include "dbx_http.h"

typedef struct {
    char verifier[44];   /* 秘密：32 バイトの乱数を base64url にした 43 文字 */
    char challenge[44];  /* 公開してよい：verifier の SHA-256 */
} dbx_pkce;

int  dbx_pkce_new(dbx_pkce *p);
void dbx_pkce_challenge(dbx_pkce *p);  /* verifier から challenge を計算 */
void dbx_pkce_clear(dbx_pkce *p);

void dbx_authorize_url(const char *app_key, const dbx_pkce *p, char *out, size_t outlen);

/* 認可コードを交換する。成功すると c にトークンが設定され、
 * *refresh_token に保存用の値を返す（dbx_secure_free で解放） */
dbx_status dbx_exchange_code(dbx_ctx *c, const char *app_key, const char *code,
                             const dbx_pkce *p, char **refresh_token, dbx_resp *err);

/* Dropbox 側の許可を取り消す（リフレッシュトークンも無効になる） */
dbx_status dbx_revoke(dbx_ctx *c, dbx_resp *err);

#endif
