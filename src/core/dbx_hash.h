/*
 * dbx_hash.h - Dropbox content_hash の逐次計算
 *
 * 仕様：内容を 4 MiB ごとに区切って各ブロックの SHA-256 を求め、
 *       それらを連結したバイト列の SHA-256 を 16 進 64 文字で表す。
 *       （ファイル全体の単純な SHA-256 とは異なる）
 * データを少しずつ与えられるので、ファイル全体を RAM に載せない。
 */
#ifndef DBX_HASH_H
#define DBX_HASH_H

#include <stddef.h>

#define DBX_HASH_HEX_LEN 64

typedef struct dbx_hasher dbx_hasher;

dbx_hasher *dbx_hasher_new(void);
void        dbx_hasher_update(dbx_hasher *h, const void *data, size_t len);
/* out は 65 バイト以上。呼び出し後 h は再利用できない */
void        dbx_hasher_final(dbx_hasher *h, char out[DBX_HASH_HEX_LEN + 1]);
void        dbx_hasher_free(dbx_hasher *h);

/* ファイルの content_hash を計算。成功 0、読み取り失敗 -1 */
int dbx_hash_file(const char *path, char out[DBX_HASH_HEX_LEN + 1]);

#endif
