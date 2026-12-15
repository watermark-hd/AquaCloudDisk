/*
 * dbx_files.c - Dropbox ファイル操作（一覧取得）
 *   /2/files/list_folder と /2/files/list_folder/continue を使う
 */
#include "dbx_files.h"
#include "cJSON.h"

#include <CoreFoundation/CoreFoundation.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#define DEFAULT_PAGE_LIMIT 200  /* 1 ページの件数。大きすぎると G4 で JSON 解析が重くなる */

static const char *jstr(const cJSON *o, const char *key)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);
    return cJSON_IsString(v) ? v->valuestring : NULL;
}

/* 1 ページ分の応答を処理し、続きがあれば cursor を返す（呼び出し側で free） */
static int process_page(const char *body, dbx_entry_cb cb, void *user,
                        char **cursor_out, int *has_more, int *aborted)
{
    cJSON *root = cJSON_Parse(body);
    const cJSON *entries, *it, *hm;
    const char *cur;

    *cursor_out = NULL;
    *has_more = 0;
    if (!root) return -1;

    entries = cJSON_GetObjectItemCaseSensitive(root, "entries");
    if (!cJSON_IsArray(entries)) {
        cJSON_Delete(root);
        return -1;
    }
    cJSON_ArrayForEach(it, entries) {
        dbx_entry e;
        const char *tag = jstr(it, ".tag");
        const cJSON *sz = cJSON_GetObjectItemCaseSensitive(it, "size");
        memset(&e, 0, sizeof e);
        if (tag && strcmp(tag, "file") == 0)        e.type = DBX_ENTRY_FILE;
        else if (tag && strcmp(tag, "folder") == 0) e.type = DBX_ENTRY_FOLDER;
        else                                        e.type = DBX_ENTRY_OTHER;
        e.name            = jstr(it, "name");
        e.path_display    = jstr(it, "path_display");
        e.server_modified = jstr(it, "server_modified");
        e.content_hash    = jstr(it, "content_hash");
        e.rev             = jstr(it, "rev");
        e.size            = cJSON_IsNumber(sz) ? sz->valuedouble : 0;
        if (!e.name) continue;
        if (cb && cb(&e, user) != 0) {
            *aborted = 1;
            cJSON_Delete(root);
            return 0;
        }
    }
    hm  = cJSON_GetObjectItemCaseSensitive(root, "has_more");
    cur = jstr(root, "cursor");
    *has_more = cJSON_IsTrue(hm);
    if (*has_more) {
        if (!cur) {
            cJSON_Delete(root);
            return -1;
        }
        *cursor_out = strdup(cur);
    }
    cJSON_Delete(root);
    return 0;
}

dbx_status dbx_list_folder(dbx_ctx *c, const char *path, unsigned page_limit,
                           dbx_entry_cb cb, void *user,
                           unsigned *pages, int *aborted, dbx_resp *err_out)
{
    cJSON *req;
    char *body;
    char *cursor = NULL;
    int has_more = 0;
    dbx_status st;
    dbx_resp r;

    *pages = 0;
    *aborted = 0;
    memset(err_out, 0, sizeof *err_out);

    /* JSON はライブラリで組み立てる（日本語・引用符を含むパスも正しくエスケープされる） */
    req = cJSON_CreateObject();
    if (!req) return DBX_ERR_INTERNAL;
    cJSON_AddStringToObject(req, "path", path ? path : "");
    cJSON_AddNumberToObject(req, "limit", page_limit ? page_limit : DEFAULT_PAGE_LIMIT);
    body = cJSON_PrintUnformatted(req);
    cJSON_Delete(req);
    if (!body) return DBX_ERR_INTERNAL;

    st = dbx_rpc(c, "/2/files/list_folder", body, 1, &r);
    free(body);

    for (;;) {
        if (st != DBX_OK) {
            *err_out = r;  /* 呼び出し側で詳細を表示・解放 */
            free(cursor);
            return st;
        }
        (*pages)++;
        free(cursor);
        cursor = NULL;
        if (process_page(r.body, cb, user, &cursor, &has_more, aborted) != 0) {
            dbx_resp_free(&r);
            return DBX_ERR_RESPONSE;
        }
        dbx_resp_free(&r);
        if (*aborted || !has_more) break;

        req = cJSON_CreateObject();
        if (!req) { free(cursor); return DBX_ERR_INTERNAL; }
        cJSON_AddStringToObject(req, "cursor", cursor);
        body = cJSON_PrintUnformatted(req);
        cJSON_Delete(req);
        if (!body) { free(cursor); return DBX_ERR_INTERNAL; }
        st = dbx_rpc(c, "/2/files/list_folder/continue", body, 1, &r);
        free(body);
    }
    free(cursor);
    return DBX_OK;
}

int dbx_meta_parse(const char *json, dbx_meta *m)
{
    cJSON *root;
    const cJSON *md, *sz;
    const char *tag, *s;

    memset(m, 0, sizeof *m);
    if (!json) return -1;
    root = cJSON_Parse(json);
    if (!root) return -1;
    /* create_folder_v2 の応答は {"metadata": {...}} の形 */
    md = cJSON_GetObjectItemCaseSensitive(root, "metadata");
    if (!cJSON_IsObject(md)) md = root;

    tag = jstr(md, ".tag");
    if (tag && strcmp(tag, "folder") == 0)    m->type = DBX_ENTRY_FOLDER;
    else if (tag && strcmp(tag, "file") == 0) m->type = DBX_ENTRY_FILE;
    else if (cJSON_GetObjectItemCaseSensitive(md, "content_hash")) m->type = DBX_ENTRY_FILE;
    else m->type = DBX_ENTRY_OTHER;

    if ((s = jstr(md, "name")) != NULL)         snprintf(m->name, sizeof m->name, "%s", s);
    if ((s = jstr(md, "path_display")) != NULL) snprintf(m->path_display, sizeof m->path_display, "%s", s);
    if ((s = jstr(md, "content_hash")) != NULL) snprintf(m->content_hash, sizeof m->content_hash, "%s", s);
    sz = cJSON_GetObjectItemCaseSensitive(md, "size");
    m->size = cJSON_IsNumber(sz) ? sz->valuedouble : 0;
    cJSON_Delete(root);
    return m->name[0] ? 0 : -1;
}

char *dbx_path_arg(const char *path)
{
    cJSON *req = cJSON_CreateObject();
    char *body;
    if (!req) return NULL;
    cJSON_AddStringToObject(req, "path", path);
    body = cJSON_PrintUnformatted(req);
    cJSON_Delete(req);
    return body;
}

dbx_status dbx_get_metadata(dbx_ctx *c, const char *path, dbx_meta *m, dbx_resp *err_out)
{
    char *body = dbx_path_arg(path);
    dbx_status st;
    dbx_resp r;

    memset(err_out, 0, sizeof *err_out);
    if (!body) return DBX_ERR_INTERNAL;
    st = dbx_rpc(c, "/2/files/get_metadata", body, 1, &r);
    free(body);
    if (st != DBX_OK) {
        *err_out = r;
        return st;
    }
    if (dbx_meta_parse(r.body, m) != 0) st = DBX_ERR_RESPONSE;
    dbx_resp_free(&r);
    return st;
}

int dbx_is_not_found(const dbx_resp *r)
{
    return r->http_code == 409 && strstr(r->detail, "not_found") != NULL;
}

dbx_status dbx_create_folder(dbx_ctx *c, const char *path, dbx_meta *m, dbx_resp *err_out)
{
    cJSON *req = cJSON_CreateObject();
    char *body;
    dbx_status st;
    dbx_resp r;

    memset(err_out, 0, sizeof *err_out);
    if (!req) return DBX_ERR_INTERNAL;
    cJSON_AddStringToObject(req, "path", path);
    cJSON_AddFalseToObject(req, "autorename");
    body = cJSON_PrintUnformatted(req);
    cJSON_Delete(req);
    if (!body) return DBX_ERR_INTERNAL;
    /* 作成は冪等ではないので自動再試行しない */
    st = dbx_rpc(c, "/2/files/create_folder_v2", body, 0, &r);
    free(body);
    if (st != DBX_OK) {
        *err_out = r;
        return st;
    }
    if (dbx_meta_parse(r.body, m) != 0) st = DBX_ERR_RESPONSE;
    dbx_resp_free(&r);
    return st;
}

dbx_status dbx_delete_file(dbx_ctx *c, const char *path, const char *rev, dbx_resp *err_out)
{
    cJSON *req;
    char *body;
    dbx_status st, q;
    dbx_meta m;
    dbx_resp r;

    memset(err_out, 0, sizeof *err_out);
    /* 版が分からないもの（フォルダなど）は、中身ごと消える恐れがあるため要求を出さない */
    if (!path || path[0] != '/' || !path[1] || !rev || !*rev) return DBX_ERR_INTERNAL;
    req = cJSON_CreateObject();
    if (!req) return DBX_ERR_INTERNAL;
    cJSON_AddStringToObject(req, "path", path);
    cJSON_AddStringToObject(req, "parent_rev", rev);
    body = cJSON_PrintUnformatted(req);
    cJSON_Delete(req);
    if (!body) return DBX_ERR_INTERNAL;
    st = dbx_rpc(c, "/2/files/delete_v2", body, 0, err_out);
    free(body);
    if (st == DBX_OK || dbx_is_not_found(err_out)) {
        dbx_resp_free(err_out);
        err_out->detail[0] = '\0';
        return DBX_OK;
    }
    if (st != DBX_ERR_NETWORK && st != DBX_ERR_TIMEOUT && st != DBX_ERR_SERVER) return st;
    /* 応答を受け取れなかった。消えたかどうかを調べる */
    q = dbx_get_metadata(c, path, &m, &r);
    if (q != DBX_OK) {
        st = dbx_is_not_found(&r) ? DBX_OK : DBX_ERR_UNKNOWN_RESULT;
        err_out->detail[0] = '\0';
    }
    dbx_resp_free(&r);
    return st;
}

char *dbx_to_nfc(const char *utf8)
{
    CFMutableStringRef s;
    CFIndex len, max;
    char *out;

    s = CFStringCreateMutable(kCFAllocatorDefault, 0);
    if (!s) return NULL;
    CFStringAppendCString(s, utf8, kCFStringEncodingUTF8);
    CFStringNormalize(s, kCFStringNormalizationFormC);
    len = CFStringGetLength(s);
    if (len == 0 && utf8[0] != '\0') {
        /* 不正な UTF-8。空文字（＝ルート）と取り違えないよう失敗にする */
        CFRelease(s);
        return NULL;
    }
    max = CFStringGetMaximumSizeForEncoding(len, kCFStringEncodingUTF8) + 1;
    out = (char *)malloc((size_t)max);
    if (out && !CFStringGetCString(s, out, max, kCFStringEncodingUTF8)) {
        free(out);
        out = NULL;
    }
    CFRelease(s);
    return out;
}
