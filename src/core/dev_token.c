/*
 * dev_token.c - 開発用トークンの安全な読み込み（Phase 1/2 専用）
 */
#include "dev_token.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define TOKEN_MAX 4096

static void secure_zero(void *p, size_t n)
{
    volatile unsigned char *v = (volatile unsigned char *)p;
    while (n--) *v++ = 0;
}

/* 本人所有で、グループ・他人に権限が無いことを確認する */
static int check_owner_mode(const struct stat *st, mode_t forbid, const char *what,
                            char *err, size_t errlen)
{
    if (st->st_uid != getuid()) {
        snprintf(err, errlen, "%s の所有者が本人ではありません", what);
        return -1;
    }
    if (st->st_mode & forbid) {
        snprintf(err, errlen, "%s の権限が緩すぎます（現在 %03o）。chmod で修正してください",
                 what, (unsigned)(st->st_mode & 0777));
        return -1;
    }
    return 0;
}

char *dev_token_load(char *err, size_t errlen)
{
    const char *home = getenv("HOME");
    char dir[1024], path[1100];
    struct stat st;
    int fd;
    ssize_t n;
    size_t len;
    char buf[TOKEN_MAX + 1];
    char *start, *end, *tok;

    if (!home || !*home) {
        snprintf(err, errlen, "HOME が設定されていません");
        return NULL;
    }
    snprintf(dir, sizeof dir, "%s/.aquacloud", home);
    snprintf(path, sizeof path, "%s/dev_token", dir);

    if (stat(dir, &st) != 0) {
        snprintf(err, errlen, "~/.aquacloud がありません（手順書を参照）");
        return NULL;
    }
    if (check_owner_mode(&st, 077, "~/.aquacloud", err, errlen) != 0) return NULL;

    fd = open(path, O_RDONLY | O_NOFOLLOW);
    if (fd < 0) {
        snprintf(err, errlen, "~/.aquacloud/dev_token を開けません（%s）", strerror(errno));
        return NULL;
    }
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
        snprintf(err, errlen, "dev_token が通常ファイルではありません");
        close(fd);
        return NULL;
    }
    if (check_owner_mode(&st, 077, "~/.aquacloud/dev_token", err, errlen) != 0) {
        close(fd);
        return NULL;
    }

    len = 0;
    while (len < TOKEN_MAX && (n = read(fd, buf + len, TOKEN_MAX - len)) > 0) len += (size_t)n;
    close(fd);
    buf[len] = '\0';

    /* 前後の空白・改行を除去 */
    start = buf;
    while (*start && isspace((unsigned char)*start)) start++;
    end = buf + len;
    while (end > start && isspace((unsigned char)end[-1])) end--;
    *end = '\0';

    if (end == start) {
        snprintf(err, errlen, "dev_token が空です");
        secure_zero(buf, sizeof buf);
        return NULL;
    }
    if (strpbrk(start, " \t\r\n")) {
        snprintf(err, errlen, "dev_token に余分な文字（空白・改行）が含まれています");
        secure_zero(buf, sizeof buf);
        return NULL;
    }
    tok = strdup(start);
    secure_zero(buf, sizeof buf);
    if (!tok) snprintf(err, errlen, "メモリ不足");
    return tok;
}

void dev_token_free(char *tok)
{
    if (!tok) return;
    secure_zero(tok, strlen(tok));
    free(tok);
}
