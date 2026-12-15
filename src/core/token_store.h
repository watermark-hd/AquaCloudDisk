/*
 * token_store.h - リフレッシュトークンの保存（Mac OS X の Keychain）
 */
#ifndef TOKEN_STORE_H
#define TOKEN_STORE_H

/* 戻り値は Keychain の OSStatus（0 が成功） */
#define TOKEN_STORE_NOT_FOUND (-25300)
#define TOKEN_STORE_MISMATCH  1        /* 読み戻した内容が、保存したものと違う */

extern const char *token_store_service;  /* 項目名。画面の試験だけが別の名前に変える */

int   token_store_available(void);       /* ログインキーチェーンが使える（解除済み）なら真 */
int   token_store_save(const char *token);
int   token_store_verify(const char *token);  /* 保存した直後に読み戻して確かめる */
char *token_store_load(int *status);     /* dbx_secure_free で解放 */
int   token_store_exists(void);          /* 中身を読まずに有無だけ調べる */
int   token_store_delete(void);
const char *token_store_message(int status);

#endif
