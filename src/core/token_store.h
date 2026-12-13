/*
 * token_store.h - リフレッシュトークンの保存（Mac OS X の Keychain）
 */
#ifndef TOKEN_STORE_H
#define TOKEN_STORE_H

/* 戻り値は Keychain の OSStatus（0 が成功） */
#define TOKEN_STORE_NOT_FOUND (-25300)

int   token_store_available(void);       /* ログインキーチェーンが使える（解除済み）なら真 */
int   token_store_save(const char *token);
char *token_store_load(int *status);     /* dbx_secure_free で解放 */
int   token_store_exists(void);          /* 中身を読まずに有無だけ調べる */
int   token_store_delete(void);
const char *token_store_message(int status);

#endif
