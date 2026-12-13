/*
 * dbx_transfer.c - ファイルのダウンロード／アップロード（内容検証つき）
 */
#include "dbx_transfer.h"
#include "dbx_hash.h"
#include "cJSON.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/param.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define MAX_RATE_RETRY 3
#define MAX_RATE_WAIT  300
#define DISK_MARGIN    (1024.0 * 1024)  /* 空き容量の余裕 */

#define NOT_REPLACEABLE "フォルダなど、入れ替えられない項目です"

static void set_detail(dbx_resp *e, const char *msg, int err)
{
    if (err) snprintf(e->detail, sizeof e->detail, "%s: %s", msg, strerror(err));
    else     snprintf(e->detail, sizeof e->detail, "%s", msg);
}

/* やり直すべきなら真を返す。429：指定時間待つ（上限回数・時間つき）。
 * 401：トークンを更新する（1 回だけ）。どちらもサーバーは本文を処理していない */
static int should_retry(dbx_ctx *c, dbx_status st, const dbx_resp *r, int attempt, int *refreshed,
                        dbx_progress_cb progress, void *user)
{
    unsigned w;
    if (st == DBX_ERR_AUTH && r->http_code == 401 && !*refreshed) {
        dbx_resp t;
        int ok;
        *refreshed = 1;
        ok = dbx_refresh(c, &t) == DBX_OK;
        dbx_resp_free(&t);
        return ok;
    }
    if (st != DBX_ERR_RATE_LIMIT || attempt >= MAX_RATE_RETRY) return 0;
    w = r->retry_after > 0 ? (unsigned)r->retry_after : (1u << attempt);
    if (w > MAX_RATE_WAIT) return 0;
    for (; w > 0; w--) {
        if (progress && progress(user, 0, 0)) return 0; /* 待っている間も中止できる */
        sleep(1);
    }
    return 1;
}

/* ---------- ダウンロード ---------- */

typedef struct {
    int         fd;
    dbx_hasher *h;
    double      total;
    int         err;
} dl_sink;

static size_t dl_write(const void *data, size_t len, void *user)
{
    dl_sink *s = (dl_sink *)user;
    const char *p = (const char *)data;
    size_t left = len;
    while (left > 0) {
        ssize_t n = write(s->fd, p, left);
        if (n < 0) {
            if (errno == EINTR) continue;
            s->err = errno;
            return 0;
        }
        p += n;
        left -= (size_t)n;
    }
    dbx_hasher_update(s->h, data, len);
    s->total += len;
    return len;
}

/* "dir/name.ext" → n=1 なら "dir/name (1).ext" */
static void numbered_path(const char *path, int n, char *out, size_t outlen)
{
    const char *slash = strrchr(path, '/');
    const char *base = slash ? slash + 1 : path;
    const char *dot = strrchr(base, '.');
    if (!dot || dot == base) dot = path + strlen(path);
    snprintf(out, outlen, "%.*s (%d)%s", (int)(dot - path), path, n, dot);
}

/* 一時ファイルを正式名にする。既存ファイルがあれば決して置き換えず EEXIST を返す */
static int commit_noclobber(const char *tmp, const char *dest)
{
    int fd;
    if (link(tmp, dest) == 0) {
        unlink(tmp);
        return 0;
    }
    if (errno == EEXIST) return EEXIST;
    /* ハードリンク非対応のボリューム（FAT 等）：排他的に名前を確保してから置き換える */
    fd = open(dest, O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (fd < 0) return errno;
    close(fd);
    if (rename(tmp, dest) != 0) {
        int e = errno;
        unlink(dest);
        return e;
    }
    return 0;
}

dbx_status dbx_download_file(dbx_ctx *c, const char *remote, const char *local_dest,
                             int conflict,
                             dbx_progress_cb progress, void *user,
                             char *final_path, dbx_meta *meta, dbx_resp *err)
{
    char base[DBX_PATH_MAX], dir[DBX_PATH_MAX], tmp[DBX_PATH_MAX];
    char hash[DBX_HASH_HEX_LEN + 1];
    struct stat sb;
    struct statfs fs;
    dl_sink s;
    dbx_meta got;
    dbx_resp r;
    dbx_status st;
    char *json, *arg, *slash;
    mode_t um;
    int n, attempt, e, refreshed = 0;

    final_path[0] = '\0';

    /* 先に種類・大きさ・正式な名前を確認する */
    st = dbx_get_metadata(c, remote, meta, err);
    if (st != DBX_OK) return st;
    if (meta->type != DBX_ENTRY_FILE) {
        set_detail(err, "ファイルではありません", 0);
        return DBX_ERR_CONFLICT;
    }
    if (meta->size > DBX_MAX_FILE_SIZE) return DBX_ERR_TOO_LARGE;
    if (strchr(meta->name, '/') || !strcmp(meta->name, ".") || !strcmp(meta->name, "..")) {
        set_detail(err, "保存できないファイル名です", 0);
        return DBX_ERR_RESPONSE;
    }

    /* 保存先を決める */
    if (stat(local_dest, &sb) == 0 && S_ISDIR(sb.st_mode))
        n = snprintf(base, sizeof base, "%s/%s", local_dest, meta->name);
    else
        n = snprintf(base, sizeof base, "%s", local_dest);
    if (n < 0 || n >= (int)sizeof base - 16) {
        set_detail(err, "保存先のパスが長すぎます", 0);
        return DBX_ERR_LOCAL_IO;
    }
    snprintf(final_path, DBX_PATH_MAX, "%s", base);
    if (conflict != DBX_CONFLICT_RENAME && lstat(final_path, &sb) == 0) {
        if (conflict != DBX_CONFLICT_REPLACE) return DBX_ERR_EXISTS;
        if (!S_ISREG(sb.st_mode)) {
            set_detail(err, NOT_REPLACEABLE, 0);
            return DBX_ERR_LOCAL_IO;
        }
    }

    snprintf(dir, sizeof dir, "%s", base);
    slash = strrchr(dir, '/');
    if (!slash)            strcpy(dir, ".");
    else if (slash == dir) dir[1] = '\0';
    else                   *slash = '\0';

    if (statfs(dir, &fs) != 0) {
        set_detail(err, "保存先フォルダを確認できません", errno);
        return DBX_ERR_LOCAL_IO;
    }
    if ((double)fs.f_bavail * (double)fs.f_bsize < meta->size + DISK_MARGIN) {
        set_detail(err, "保存先の空き容量が足りません", 0);
        return DBX_ERR_LOCAL_IO;
    }

    n = snprintf(tmp, sizeof tmp, "%s/%sXXXXXX", dir, DBX_PART_PREFIX);
    if (n < 0 || n >= (int)sizeof tmp) {
        set_detail(err, "保存先のパスが長すぎます", 0);
        return DBX_ERR_LOCAL_IO;
    }
    memset(&s, 0, sizeof s);
    s.fd = mkstemp(tmp);
    if (s.fd < 0) {
        set_detail(err, "一時ファイルを作れません", errno);
        return DBX_ERR_LOCAL_IO;
    }
    s.h = dbx_hasher_new();

    json = dbx_path_arg(remote);
    arg = json ? dbx_json_ascii(json) : NULL;
    free(json);
    if (!s.h || !arg) {
        st = DBX_ERR_INTERNAL;
        goto fail;
    }
    for (attempt = 0; ; attempt++) {
        st = dbx_content_download(c, "/2/files/download", arg, dl_write, &s,
                                  progress, user, &r);
        if (!should_retry(c, st, &r, attempt, &refreshed, progress, user)) break;
        dbx_resp_free(&r);
    }
    *err = r; /* 以後 r の所有権は err。呼び出し側が解放する */
    if (st != DBX_OK) {
        if (s.err) set_detail(err, "一時ファイルに書き込めません", s.err);
        goto fail;
    }

    /* 受信した内容を、応答ヘッダのメタデータと照合する */
    dbx_hasher_final(s.h, hash);
    if (dbx_meta_parse(err->api_result, &got) != 0 || !got.content_hash[0]) {
        set_detail(err, "応答に検証用の情報がありません", 0);
        st = DBX_ERR_RESPONSE;
        goto fail;
    }
    if (got.size != s.total || strcmp(got.content_hash, hash) != 0) {
        st = DBX_ERR_HASH;
        goto fail;
    }
    *meta = got;

    /* mkstemp は 600 で作るため、通常のファイルと同じ権限にする */
    um = umask(0);
    umask(um);
    fchmod(s.fd, 0666 & ~um);
    if (fsync(s.fd) != 0) {
        set_detail(err, "ディスクへの書き込みを完了できません", errno);
        st = DBX_ERR_LOCAL_IO;
        goto fail;
    }
    e = close(s.fd) != 0 ? errno : 0;
    s.fd = -1;
    if (e) {
        set_detail(err, "ディスクへの書き込みを完了できません", e);
        st = DBX_ERR_LOCAL_IO;
        goto fail;
    }

    /* 入れ替えは、検証まで済んだ後の rename で一度に行う。途中で失敗しても元のファイルが残る */
    if (conflict == DBX_CONFLICT_REPLACE)
        e = rename(tmp, final_path) != 0 ? errno : 0;
    else
        e = commit_noclobber(tmp, final_path);
    for (n = 1; e == EEXIST && conflict == DBX_CONFLICT_RENAME && n < 1000; n++) {
        numbered_path(base, n, final_path, DBX_PATH_MAX);
        e = commit_noclobber(tmp, final_path);
    }
    if (e) {
        if (e != EEXIST) set_detail(err, "正式な名前で保存できません", e);
        st = e == EEXIST ? DBX_ERR_EXISTS : DBX_ERR_LOCAL_IO;
        goto fail;
    }
    free(arg);
    dbx_hasher_free(s.h);
    return DBX_OK;

fail:
    if (s.fd >= 0) close(s.fd);
    unlink(tmp);
    free(arg);
    dbx_hasher_free(s.h);
    return st;
}

/* ---------- アップロード ---------- */

typedef struct {
    FILE       *fp;
    dbx_hasher *h;
    double      size, sent;
} ul_source;

static size_t ul_read(void *buf, size_t len, void *user)
{
    ul_source *s = (ul_source *)user;
    size_t n;
    /* 送信中にファイルが伸びても、最初に確認した大きさまでしか送らない */
    if ((double)len > s->size - s->sent) len = (size_t)(s->size - s->sent);
    if (len == 0) return 0;
    n = fread(buf, 1, len, s->fp);
    if (n == 0) return (size_t)-1; /* 読み取りエラー、または途中で縮んだ */
    dbx_hasher_update(s->h, buf, n);
    s->sent += n;
    return n;
}

static char *upload_arg(const char *path, int conflict, time_t mtime)
{
    cJSON *o = cJSON_CreateObject();
    char *json, *arg, ts[32];
    struct tm tm;
    if (!o) return NULL;
    cJSON_AddStringToObject(o, "path", path);
    cJSON_AddStringToObject(o, "mode",
                            conflict == DBX_CONFLICT_REPLACE ? "overwrite" : "add");
    cJSON_AddBoolToObject(o, "autorename", conflict == DBX_CONFLICT_RENAME);
    if (gmtime_r(&mtime, &tm) && strftime(ts, sizeof ts, "%Y-%m-%dT%H:%M:%SZ", &tm))
        cJSON_AddStringToObject(o, "client_modified", ts);
    json = cJSON_PrintUnformatted(o);
    cJSON_Delete(o);
    if (!json) return NULL;
    arg = dbx_json_ascii(json);
    free(json);
    return arg;
}

/* 応答を受け取れなかった送信が、実際には完了していたかを確認する（仕様書 4章） */
static dbx_status resolve_unknown(dbx_ctx *c, const char *remote, const char *local,
                                  dbx_status orig, dbx_meta *meta, dbx_resp *err)
{
    char hash[DBX_HASH_HEX_LEN + 1];
    dbx_resp r;
    dbx_status st = dbx_get_metadata(c, remote, meta, &r);
    int missing = st != DBX_OK && dbx_is_not_found(&r);
    dbx_resp_free(&r);
    if (missing) return orig; /* 保存されていない：元のエラーとして扱ってよい */
    if (st == DBX_OK && dbx_hash_file(local, hash) == 0 &&
        strcmp(hash, meta->content_hash) == 0) {
        dbx_resp_free(err);
        err->detail[0] = '\0';
        return DBX_OK;
    }
    return DBX_ERR_UNKNOWN_RESULT;
}

dbx_status dbx_upload_file(dbx_ctx *c, const char *local, const char *remote,
                           int conflict,
                           dbx_progress_cb progress, void *user,
                           dbx_meta *meta, dbx_resp *err)
{
    char path[DBX_PATH_MAX], hash[DBX_HASH_HEX_LEN + 1];
    const char *base;
    char *nfc = NULL, *arg = NULL;
    struct stat sb;
    ul_source s;
    dbx_resp r;
    dbx_status st;
    size_t rl = strlen(remote);
    int n, attempt, refreshed = 0;

    memset(err, 0, sizeof *err);
    memset(meta, 0, sizeof *meta);
    memset(&s, 0, sizeof s);

    s.fp = fopen(local, "rb");
    if (!s.fp) {
        set_detail(err, "送信するファイルを開けません", errno);
        return DBX_ERR_LOCAL_IO;
    }
    if (fstat(fileno(s.fp), &sb) != 0 || !S_ISREG(sb.st_mode)) {
        /* フォルダやパッケージ形式（.app 等）は初期版の対象外 */
        set_detail(err, "通常のファイルではありません（フォルダやパッケージは送れません）", 0);
        st = DBX_ERR_LOCAL_IO;
        goto done;
    }
    if ((double)sb.st_size > DBX_MAX_FILE_SIZE) {
        st = DBX_ERR_TOO_LARGE;
        goto done;
    }
    s.size = (double)sb.st_size;

    base = strrchr(local, '/');
    base = base ? base + 1 : local;
    if (rl == 0 || remote[rl - 1] == '/')
        n = snprintf(path, sizeof path, "%s%s%s", remote, rl ? "" : "/", base);
    else
        n = snprintf(path, sizeof path, "%s", remote);
    nfc = (n > 0 && n < (int)sizeof path) ? dbx_to_nfc(path) : NULL;
    arg = nfc ? upload_arg(nfc, conflict, sb.st_mtime) : NULL;
    if (!arg) {
        set_detail(err, "送信先のパスが不正です", 0);
        st = DBX_ERR_LOCAL_IO;
        goto done;
    }

    for (attempt = 0; ; attempt++) {
        dbx_hasher_free(s.h);
        s.h = dbx_hasher_new();
        s.sent = 0;
        if (!s.h || fseeko(s.fp, 0, SEEK_SET) != 0) {
            st = DBX_ERR_INTERNAL;
            goto done;
        }
        st = dbx_content_upload(c, "/2/files/upload", arg, ul_read, &s, sb.st_size,
                                progress, user, &r);
        if (!should_retry(c, st, &r, attempt, &refreshed, progress, user)) break;
        dbx_resp_free(&r);
    }
    *err = r;

    if (st == DBX_OK) {
        dbx_hasher_final(s.h, hash);
        if (dbx_meta_parse(err->body, meta) != 0)
            st = DBX_ERR_UNKNOWN_RESULT;
        else if (meta->size != s.sent || strcmp(meta->content_hash, hash) != 0)
            st = DBX_ERR_HASH;
    } else if (st == DBX_ERR_CONFLICT && strstr(err->detail, "conflict")) {
        st = DBX_ERR_EXISTS;
        if (conflict == DBX_CONFLICT_REPLACE) {
            set_detail(err, NOT_REPLACEABLE, 0);
            st = DBX_ERR_CONFLICT;
        }
    } else if ((st == DBX_ERR_NETWORK || st == DBX_ERR_TIMEOUT || st == DBX_ERR_SERVER ||
                st == DBX_ERR_CANCELLED) && s.sent == s.size) {
        /* 全部送った後に失敗した場合だけ、保存済みの可能性がある */
        st = resolve_unknown(c, nfc, local, st, meta, err);
    }

done:
    fclose(s.fp);
    dbx_hasher_free(s.h);
    free(nfc);
    free(arg);
    return st;
}
