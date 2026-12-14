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
#define MAX_RESUME     8                /* 少しも進まないまま再開を試す回数（合わせて 3 分ほど） */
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

/* 時間をおけば直る見込みのある失敗か。証明書エラーや認証エラーは含めない */
static int is_transient(dbx_status st)
{
    return st == DBX_ERR_NETWORK || st == DBX_ERR_TIMEOUT ||
           st == DBX_ERR_SERVER || st == DBX_ERR_RATE_LIMIT;
}

/* 転送の途中で切れたとき、続きから再開する前に待つ。1 なら再開、0 ならあきらめる、-1 は中止。
 * fails は続けて失敗した回数（呼び出し側が、少しでも進んだら 0 に戻す） */
static int resume_wait(dbx_status st, const dbx_resp *r, int *fails, double now,
                       dbx_progress_cb progress, void *user)
{
    unsigned w;
    if (!is_transient(st) || ++*fails > MAX_RESUME) return 0;
    w = 1u << *fails;                       /* 2, 4, 8, 16, 30, 30 ... 秒 */
    if (w > 30) w = 30;
    if (r->retry_after > 0) w = (unsigned)r->retry_after;
    if (w > MAX_RATE_WAIT) return 0;
    for (; w > 0; w--) {
        if (progress && progress(user, now, -1)) return -1;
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
    double      size;        /* 以下は進捗用 */
    dbx_progress_cb progress;
    void       *user;
} dl_sink;

/* 再開すると libcurl の数え方は 0 に戻るため、書き込んだ量で知らせる */
static int dl_progress(void *user, double now, double total)
{
    dl_sink *s = (dl_sink *)user;
    return s->progress ? s->progress(s->user, s->total, s->size) : 0;
}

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
    int n, attempt, e, refreshed = 0, fails = 0, w;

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
    s.size = meta->size;
    s.progress = progress;
    s.user = user;
    for (attempt = 0; ; attempt++) {
        double before = s.total;
        st = dbx_content_download(c, "/2/files/download", arg, s.total, dl_write, &s,
                                  dl_progress, &s, &r);
        if (st == DBX_OK) break;
        if (s.total > before) fails = refreshed = 0;
        if (s.total > 0 && is_transient(st)) {
            if (s.total >= meta->size) { /* 最後まで届いた後に切れた。内容は下のハッシュで確かめる */
                r.detail[0] = '\0';
                st = DBX_OK;
                break;
            }
            w = resume_wait(st, &r, &fails, s.total, progress, user);
            if (w < 0) st = DBX_ERR_CANCELLED;
            if (w <= 0) break;
        } else if (!should_retry(c, st, &r, attempt, &refreshed, progress, user)) {
            break;
        }
        dbx_resp_free(&r);
    }
    *err = r; /* 以後 r の所有権は err。呼び出し側が解放する */
    if (st != DBX_OK) {
        if (s.err) set_detail(err, "一時ファイルに書き込めません", s.err);
        goto fail;
    }

    /* 受信した内容を、応答ヘッダのメタデータと照合する */
    dbx_hasher_final(s.h, hash);
    if (!err->api_result || dbx_meta_parse(err->api_result, &got) != 0) got = *meta;
    if (!got.content_hash[0]) {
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
    double      size;        /* ファイル全体の大きさ（開始時に確定） */
    double      pos, end;    /* 今の要求で読む範囲 */
    double      hashed;      /* ハッシュに入れ終えた位置。送り直しで二重に数えないため */
    dbx_progress_cb progress;
    void       *user;
} ul_source;

static size_t ul_read(void *buf, size_t len, void *user)
{
    ul_source *s = (ul_source *)user;
    size_t n;
    /* 送信中にファイルが伸びても、最初に確認した大きさまでしか送らない */
    if ((double)len > s->end - s->pos) len = (size_t)(s->end - s->pos);
    if (len == 0) return 0;
    n = fread(buf, 1, len, s->fp);
    if (n == 0) return (size_t)-1; /* 読み取りエラー、または途中で縮んだ */
    if (s->pos + n > s->hashed) {
        size_t k = s->hashed > s->pos ? (size_t)(s->hashed - s->pos) : 0;
        dbx_hasher_update(s->h, (const char *)buf + k, n - k);
        s->hashed = s->pos + n;
    }
    s->pos += n;
    return n;
}

/* 分割送信の進捗：1 回の要求の中ではなく、ファイル全体の中での位置を知らせる */
static int ul_progress(void *user, double now, double total)
{
    ul_source *s = (ul_source *)user;
    return s->progress ? s->progress(s->user, s->pos, s->size) : 0;
}

static int ul_seek(ul_source *s, double start, double len)
{
    s->pos = start;
    s->end = start + len;
    return fseeko(s->fp, (off_t)start, SEEK_SET);
}

static cJSON *commit_info(const char *path, int conflict, time_t mtime)
{
    cJSON *o = cJSON_CreateObject();
    char ts[32];
    struct tm tm;
    if (!o) return NULL;
    cJSON_AddStringToObject(o, "path", path);
    cJSON_AddStringToObject(o, "mode",
                            conflict == DBX_CONFLICT_REPLACE ? "overwrite" : "add");
    cJSON_AddBoolToObject(o, "autorename", conflict == DBX_CONFLICT_RENAME);
    if (gmtime_r(&mtime, &tm) && strftime(ts, sizeof ts, "%Y-%m-%dT%H:%M:%SZ", &tm))
        cJSON_AddStringToObject(o, "client_modified", ts);
    return o;
}

/* Dropbox-API-Arg 用の文字列にする。o は解放する */
static char *header_arg(cJSON *o)
{
    char *json = o ? cJSON_PrintUnformatted(o) : NULL, *arg;
    cJSON_Delete(o);
    if (!json) return NULL;
    arg = dbx_json_ascii(json);
    free(json);
    return arg;
}

/* 分割送信の {"cursor": ..., "commit": ...}。commit が NULL なら追加（append）用 */
static char *session_arg(const char *sid, double offset, cJSON *commit)
{
    cJSON *o = cJSON_CreateObject(), *k = o ? cJSON_AddObjectToObject(o, "cursor") : NULL;
    if (!k) {
        cJSON_Delete(o);
        cJSON_Delete(commit);
        return NULL;
    }
    cJSON_AddStringToObject(k, "session_id", sid);
    cJSON_AddNumberToObject(k, "offset", offset);
    if (commit) cJSON_AddItemToObject(o, "commit", commit);
    return header_arg(o);
}

/* 応答を受け取れなかった送信が、実際には完了していたかを確認する（仕様書 4章）。
 * hash はファイルの content_hash */
static dbx_status resolve_unknown(dbx_ctx *c, const char *remote, const char *hash,
                                  dbx_status orig, dbx_meta *meta, dbx_resp *err)
{
    dbx_resp r;
    dbx_status st = dbx_get_metadata(c, remote, meta, &r);
    int missing = st != DBX_OK && dbx_is_not_found(&r);
    dbx_resp_free(&r);
    if (missing) return orig; /* 保存されていない：元のエラーとして扱ってよい */
    if (st == DBX_OK && strcmp(hash, meta->content_hash) == 0) {
        dbx_resp_free(err);
        err->detail[0] = '\0';
        return DBX_OK;
    }
    return DBX_ERR_UNKNOWN_RESULT;
}

/* 同名の項目があって確定できなかったときの結果 */
static dbx_status conflict_status(int conflict, dbx_resp *err)
{
    if (conflict != DBX_CONFLICT_REPLACE) return DBX_ERR_EXISTS;
    set_detail(err, NOT_REPLACEABLE, 0);
    return DBX_ERR_CONFLICT;
}

/* Dropbox の空きが足りないと分かれば真。調べられないときは偽（送信してみる） */
static int lacks_space(dbx_ctx *c, double size)
{
    dbx_resp r;
    int lacks = 0;
    if (dbx_rpc(c, "/2/users/get_space_usage", NULL, 0, &r) == DBX_OK && r.body) {
        cJSON *j = cJSON_Parse(r.body);
        cJSON *used = cJSON_GetObjectItemCaseSensitive(j, "used");
        cJSON *al = cJSON_GetObjectItemCaseSensitive(j, "allocation");
        cJSON *tag = cJSON_GetObjectItemCaseSensitive(al, ".tag");
        cJSON *max = cJSON_GetObjectItemCaseSensitive(al, "allocated");
        if (cJSON_IsNumber(used) && cJSON_IsNumber(max) && cJSON_IsString(tag) &&
            strcmp(tag->valuestring, "individual") == 0)
            lacks = max->valuedouble - used->valuedouble < size;
        cJSON_Delete(j);
    }
    dbx_resp_free(&r);
    return lacks;
}

/* サーバーが「次はここから」と返した位置。その応答でなければ -1 */
static double correct_offset(const dbx_resp *r)
{
    cJSON *j = r->http_code == 409 && r->body ? cJSON_Parse(r->body) : NULL;
    cJSON *e = cJSON_GetObjectItemCaseSensitive(j, "error");
    cJSON *o = cJSON_GetObjectItemCaseSensitive(e, "correct_offset");
    double v = cJSON_IsNumber(o) ? o->valuedouble : -1;
    cJSON_Delete(j);
    return v;
}

/* 分割送信。切れたときは、切れた部分だけを送り直す */
static dbx_status upload_session(dbx_ctx *c, const char *path, int conflict, time_t mtime,
                                 ul_source *s, dbx_meta *meta, dbx_resp *err)
{
    char sid[512] = "", hash[DBX_HASH_HEX_LEN + 1];
    char *arg;
    cJSON *j, *v;
    struct stat sb;
    double off = 0, len;
    dbx_status st;
    int attempt, refreshed = 0, fails = 0, w;

    /* 長い送信の最後に失敗しないよう、分かることは先に確かめる */
    if (conflict != DBX_CONFLICT_RENAME) {
        st = dbx_get_metadata(c, path, meta, err);
        if (st == DBX_OK) {
            if (conflict == DBX_CONFLICT_STOP || meta->type != DBX_ENTRY_FILE)
                return conflict_status(conflict, err);
        } else if (!dbx_is_not_found(err)) {
            return st;
        }
        dbx_resp_free(err);
    }
    if (conflict != DBX_CONFLICT_REPLACE && lacks_space(c, s->size)) {
        set_detail(err, "Dropbox の空き容量が足りません", 0);
        return DBX_ERR_CONFLICT;
    }

    /* 開始 */
    for (attempt = 0; ; attempt++) {
        ul_seek(s, 0, 0);
        st = dbx_content_upload(c, "/2/files/upload_session/start", "{\"close\":false}",
                                ul_read, s, 0, ul_progress, s, err);
        if (!should_retry(c, st, err, attempt, &refreshed, s->progress, s->user)) break;
        dbx_resp_free(err);
    }
    if (st != DBX_OK) return st;
    j = cJSON_Parse(err->body);
    v = cJSON_GetObjectItemCaseSensitive(j, "session_id");
    if (cJSON_IsString(v) && strlen(v->valuestring) < sizeof sid) strcpy(sid, v->valuestring);
    cJSON_Delete(j);
    if (!sid[0]) return DBX_ERR_RESPONSE;

    /* 中身 */
    while (off < s->size) {
        len = s->size - off < DBX_UPLOAD_PART ? s->size - off : DBX_UPLOAD_PART;
        dbx_resp_free(err);
        arg = session_arg(sid, off, NULL);
        if (!arg || ul_seek(s, off, len) != 0) {
            free(arg);
            return DBX_ERR_INTERNAL;
        }
        st = dbx_content_upload(c, "/2/files/upload_session/append_v2", arg, ul_read, s,
                                (off_t)len, ul_progress, s, err);
        free(arg);
        /* 届いていたのに応答だけ失われた場合、送り直すとこのエラーになる */
        if (st == DBX_ERR_CONFLICT && correct_offset(err) == off + len) st = DBX_OK;
        if (st == DBX_OK) {
            off += len;
            fails = refreshed = 0;
            continue;
        }
        if (is_transient(st)) {
            w = resume_wait(st, err, &fails, off, s->progress, s->user);
            if (w < 0) return DBX_ERR_CANCELLED;
            if (w == 0) return st;
        } else if (!should_retry(c, st, err, 0, &refreshed, s->progress, s->user)) {
            return st;
        }
    }

    /* 確定。ここで初めて Dropbox にファイルが現れる */
    if (fstat(fileno(s->fp), &sb) != 0 || (double)sb.st_size != s->size || sb.st_mtime != mtime) {
        set_detail(err, "送信中にファイルが変更されました", 0);
        return DBX_ERR_LOCAL_IO;
    }
    dbx_hasher_final(s->h, hash);
    for (;;) {
        dbx_resp_free(err);
        arg = session_arg(sid, s->size, commit_info(path, conflict, mtime));
        if (!arg) return DBX_ERR_INTERNAL;
        ul_seek(s, s->size, 0);
        st = dbx_content_upload(c, "/2/files/upload_session/finish", arg, ul_read, s, 0,
                                ul_progress, s, err);
        free(arg);
        if (st == DBX_OK) break;
        if (st == DBX_ERR_CONFLICT) {
            /* 応答が失われると libcurl が自動で送り直すことがあり、確定済みならそれがエラーになる。
             * そのため、エラーでも保存済みでないかを調べる */
            int exists = strstr(err->detail, "conflict") != NULL;
            if (!exists && !strstr(err->detail, "lookup_failed")) return st;
            st = resolve_unknown(c, path, hash, st, meta, err);
            return st != DBX_OK && exists ? conflict_status(conflict, err) : st;
        }
        if (st == DBX_ERR_CANCELLED) return resolve_unknown(c, path, hash, st, meta, err);
        if (!is_transient(st)) {
            if (!should_retry(c, st, err, 0, &refreshed, s->progress, s->user)) return st;
            continue;
        }
        /* 応答を失った。確定済みかを調べ、まだなら確定をやり直す */
        for (;;) {
            dbx_status q;
            w = resume_wait(st, err, &fails, s->size, s->progress, s->user);
            if (w <= 0) return resolve_unknown(c, path, hash, w < 0 ? DBX_ERR_CANCELLED : st, meta, err);
            dbx_resp_free(err);
            q = dbx_get_metadata(c, path, meta, err);
            if (q == DBX_OK) return strcmp(hash, meta->content_hash) == 0 ? DBX_OK : DBX_ERR_UNKNOWN_RESULT;
            if (dbx_is_not_found(err)) break;
            if (!is_transient(q)) return DBX_ERR_UNKNOWN_RESULT;
        }
    }
    if (dbx_meta_parse(err->body, meta) != 0) return DBX_ERR_UNKNOWN_RESULT;
    if (meta->size != s->size || strcmp(meta->content_hash, hash) != 0) return DBX_ERR_HASH;
    return DBX_OK;
}

/* 1 回の要求で送る（DBX_SINGLE_UPLOAD 以下） */
static dbx_status upload_single(dbx_ctx *c, const char *path, int conflict, time_t mtime,
                                ul_source *s, dbx_meta *meta, dbx_resp *err)
{
    char hash[DBX_HASH_HEX_LEN + 1], *arg = header_arg(commit_info(path, conflict, mtime));
    dbx_status st;
    int attempt, refreshed = 0, fails = 0, w;

    if (!arg) return DBX_ERR_INTERNAL;
    for (attempt = 0; ; attempt++) {
        dbx_hasher_free(s->h);
        s->h = dbx_hasher_new();
        s->hashed = 0;
        if (!s->h || ul_seek(s, 0, s->size) != 0) {
            st = DBX_ERR_INTERNAL;
            break;
        }
        st = dbx_content_upload(c, "/2/files/upload", arg, ul_read, s, (off_t)s->size,
                                ul_progress, s, err);
        if (is_transient(st) && st != DBX_ERR_RATE_LIMIT && s->pos > 0 && s->pos < s->size) {
            /* 途中で切れた。全部は届いていないので、最初から送り直しても二重にならない */
            w = resume_wait(st, err, &fails, s->pos, s->progress, s->user);
            if (w < 0) st = DBX_ERR_CANCELLED;
            if (w <= 0) break;
            dbx_resp_free(err);
            continue;
        }
        if (!should_retry(c, st, err, attempt, &refreshed, s->progress, s->user)) break;
        dbx_resp_free(err);
    }
    free(arg);

    if (st == DBX_OK) {
        dbx_hasher_final(s->h, hash);
        if (dbx_meta_parse(err->body, meta) != 0)
            st = DBX_ERR_UNKNOWN_RESULT;
        else if (meta->size != s->pos || strcmp(meta->content_hash, hash) != 0)
            st = DBX_ERR_HASH;
    } else if (st == DBX_ERR_CONFLICT && strstr(err->detail, "conflict")) {
        st = conflict_status(conflict, err);
    } else if ((st == DBX_ERR_NETWORK || st == DBX_ERR_TIMEOUT || st == DBX_ERR_SERVER ||
                st == DBX_ERR_CANCELLED) && s->pos == s->size) {
        /* 全部送った後に失敗した場合だけ、保存済みの可能性がある */
        dbx_hasher_final(s->h, hash);
        st = resolve_unknown(c, path, hash, st, meta, err);
    }
    return st;
}

dbx_status dbx_upload_file(dbx_ctx *c, const char *local, const char *remote,
                           int conflict,
                           dbx_progress_cb progress, void *user,
                           dbx_meta *meta, dbx_resp *err)
{
    char path[DBX_PATH_MAX];
    const char *base;
    char *nfc = NULL;
    struct stat sb;
    ul_source s;
    dbx_status st;
    size_t rl = strlen(remote);
    int n;

    memset(err, 0, sizeof *err);
    memset(meta, 0, sizeof *meta);
    memset(&s, 0, sizeof s);
    s.progress = progress;
    s.user = user;

    s.fp = fopen(local, "rb");
    if (!s.fp) {
        set_detail(err, "送信するファイルを開けません", errno);
        return DBX_ERR_LOCAL_IO;
    }
    if (fstat(fileno(s.fp), &sb) != 0 || !S_ISREG(sb.st_mode)) {
        /* フォルダやパッケージ形式（.app 等）は対象外 */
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
    if (!nfc) {
        set_detail(err, "送信先のパスが不正です", 0);
        st = DBX_ERR_LOCAL_IO;
        goto done;
    }
    s.h = dbx_hasher_new();
    if (!s.h)
        st = DBX_ERR_INTERNAL;
    else if (s.size > DBX_SINGLE_UPLOAD)
        st = upload_session(c, nfc, conflict, sb.st_mtime, &s, meta, err);
    else
        st = upload_single(c, nfc, conflict, sb.st_mtime, &s, meta, err);

done:
    fclose(s.fp);
    dbx_hasher_free(s.h);
    free(nfc);
    return st;
}
