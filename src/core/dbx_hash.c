/*
 * dbx_hash.c - Dropbox content_hash の逐次計算（OpenSSL 3 の EVP を使用）
 */
#include "dbx_hash.h"

#include <openssl/evp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BLOCK_SIZE (4u * 1024 * 1024)

struct dbx_hasher {
    EVP_MD_CTX *block;    /* 現在の 4 MiB ブロック */
    EVP_MD_CTX *overall;  /* ブロックハッシュの連結に対する SHA-256 */
    size_t      in_block; /* 現在のブロックに入ったバイト数 */
};

static void finish_block(dbx_hasher *h)
{
    unsigned char d[EVP_MAX_MD_SIZE];
    unsigned int n = 0;
    EVP_DigestFinal_ex(h->block, d, &n);
    EVP_DigestUpdate(h->overall, d, n);
    EVP_DigestInit_ex(h->block, EVP_sha256(), NULL);
    h->in_block = 0;
}

dbx_hasher *dbx_hasher_new(void)
{
    dbx_hasher *h = (dbx_hasher *)calloc(1, sizeof *h);
    if (!h) return NULL;
    h->block   = EVP_MD_CTX_new();
    h->overall = EVP_MD_CTX_new();
    if (!h->block || !h->overall ||
        !EVP_DigestInit_ex(h->block, EVP_sha256(), NULL) ||
        !EVP_DigestInit_ex(h->overall, EVP_sha256(), NULL)) {
        dbx_hasher_free(h);
        return NULL;
    }
    return h;
}

void dbx_hasher_update(dbx_hasher *h, const void *data, size_t len)
{
    const unsigned char *p = (const unsigned char *)data;
    while (len > 0) {
        size_t room = BLOCK_SIZE - h->in_block;
        size_t n = len < room ? len : room;
        EVP_DigestUpdate(h->block, p, n);
        h->in_block += n;
        p += n;
        len -= n;
        if (h->in_block == BLOCK_SIZE) finish_block(h);
    }
}

void dbx_hasher_final(dbx_hasher *h, char out[DBX_HASH_HEX_LEN + 1])
{
    unsigned char d[EVP_MAX_MD_SIZE];
    unsigned int n = 0, i;
    /* 端数ブロックがあれば確定。空ファイルはブロック 0 個（連結が空）の SHA-256 */
    if (h->in_block > 0) finish_block(h);
    EVP_DigestFinal_ex(h->overall, d, &n);
    for (i = 0; i < n && i < 32; i++) sprintf(out + i * 2, "%02x", d[i]);
    out[DBX_HASH_HEX_LEN] = '\0';
}

void dbx_hasher_free(dbx_hasher *h)
{
    if (!h) return;
    EVP_MD_CTX_free(h->block);
    EVP_MD_CTX_free(h->overall);
    free(h);
}

int dbx_hash_file(const char *path, char out[DBX_HASH_HEX_LEN + 1])
{
    FILE *fp = fopen(path, "rb");
    dbx_hasher *h;
    char *buf;
    size_t n;
    int err;

    if (!fp) return -1;
    h = dbx_hasher_new();
    buf = (char *)malloc(64 * 1024);
    if (!h || !buf) {
        dbx_hasher_free(h);
        free(buf);
        fclose(fp);
        return -1;
    }
    while ((n = fread(buf, 1, 64 * 1024, fp)) > 0) dbx_hasher_update(h, buf, n);
    err = ferror(fp);
    fclose(fp);
    free(buf);
    if (err) {
        dbx_hasher_free(h);
        return -1;
    }
    dbx_hasher_final(h, out);
    dbx_hasher_free(h);
    return 0;
}
