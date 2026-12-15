/*
 * dbx_files.h - Dropbox ファイル操作（一覧取得）
 */
#ifndef DBX_FILES_H
#define DBX_FILES_H

#include "dbx_http.h"

typedef enum { DBX_ENTRY_FILE, DBX_ENTRY_FOLDER, DBX_ENTRY_OTHER } dbx_entry_type;

typedef struct {
    dbx_entry_type type;
    const char *name;             /* 表示名（UTF-8） */
    const char *path_display;     /* 表示用パス */
    const char *server_modified;  /* ISO8601（UTC）。フォルダは NULL */
    const char *content_hash;     /* フォルダは NULL */
    double      size;             /* バイト数（フォルダは 0）。32bit 環境でも 2^53 まで正確 */
    const char *rev;              /* ファイルの版。フォルダは NULL */
} dbx_entry;

/* 1 件ごとに呼ばれる。0 以外を返すと取得を中止する（UI からの中止用） */
typedef int (*dbx_entry_cb)(const dbx_entry *e, void *user);

/* path は "" (ルート) または "/" で始まるパス。ページ分割を自動で辿る。
 * page_limit は 1 回の要求あたりの件数（0 なら既定値）。
 * 中止された場合は DBX_OK を返し *aborted を真にする */
dbx_status dbx_list_folder(dbx_ctx *c, const char *path, unsigned page_limit,
                           dbx_entry_cb cb, void *user,
                           unsigned *pages, int *aborted, dbx_resp *err_out);

/* 1 件のメタデータ（get_metadata / upload の結果 / download の結果ヘッダ） */
#define DBX_NAME_MAX 1024
#define DBX_PATH_MAX 4096
typedef struct {
    dbx_entry_type type;
    char   name[DBX_NAME_MAX];
    char   path_display[DBX_PATH_MAX];
    char   content_hash[65];  /* フォルダは空文字 */
    double size;
} dbx_meta;

/* JSON（メタデータ 1 件）を dbx_meta に読み込む。成功 0 */
int dbx_meta_parse(const char *json, dbx_meta *m);

/* /2/files/get_metadata。存在しなければ DBX_ERR_CONFLICT（detail に path/not_found/） */
dbx_status dbx_get_metadata(dbx_ctx *c, const char *path, dbx_meta *m, dbx_resp *err_out);

/* {"path": ...} の JSON を作る（free で解放） */
char *dbx_path_arg(const char *path);

/* 409 応答が path/not_found かどうか */
int dbx_is_not_found(const dbx_resp *r);

/* /2/files/create_folder_v2（autorename=false）。作成したパスを m に返す */
dbx_status dbx_create_folder(dbx_ctx *c, const char *path, dbx_meta *m, dbx_resp *err_out);

/* /2/files/delete_v2。ファイルだけが対象で、Dropbox 上の版が rev と同じときだけ削除する。
 * すでに無ければ成功とみなす。版が変わっていれば DBX_ERR_CONFLICT（detail に conflict）。
 * 応答を失い、消えたかどうかを確かめられなければ DBX_ERR_UNKNOWN_RESULT */
dbx_status dbx_delete_file(dbx_ctx *c, const char *path, const char *rev, dbx_resp *err_out);

/* UTF-8 文字列を Unicode 正規化形式 C（NFC）にした新しい文字列を返す（free で解放）。
 * HFS+ のファイル名は NFD のため、Dropbox へ送る名前は NFC に揃える */
char *dbx_to_nfc(const char *utf8);

#endif
