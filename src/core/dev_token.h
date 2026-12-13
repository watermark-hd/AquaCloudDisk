/*
 * dev_token.h - Phase 1/2 専用：開発用短命アクセストークンの読み込み
 *
 * Developer Console の "Generated access token" を、本人のみ読めるファイル
 * (~/.aquacloud/dev_token, 権限 600) から読む。Phase 3 で OAuth/PKCE と
 * Keychain に置き換えるため、配布版には含めない。
 */
#ifndef DEV_TOKEN_H
#define DEV_TOKEN_H

#include <stddef.h>

/* 成功時はトークン文字列（呼び出し側で dev_token_free）を返す。
 * 失敗時は NULL を返し、err に日本語の理由を書く（トークンの内容は書かない） */
char *dev_token_load(char *err, size_t errlen);
void  dev_token_free(char *tok);

#endif
