/*
 * dbx_http.h - Dropbox API v2 通信層（libcurl ラッパ）
 *
 * GUI（Cocoa）と CLI の両方から使う共通部品。UI に依存しない純粋な C。
 * 秘密情報（アクセストークン）はログ・標準出力に一切出さない。
 */
#ifndef DBX_HTTP_H
#define DBX_HTTP_H

#include <stddef.h>
#include <stdio.h>
#include <sys/types.h>

/* エラー分類（仕様書 4章：401/403/409/429/5xx/タイムアウトを区別） */
typedef enum {
    DBX_OK = 0,
    DBX_ERR_NETWORK,      /* 接続不可・DNS 失敗・通信途中の切断など */
    DBX_ERR_TIMEOUT,      /* タイムアウト */
    DBX_ERR_TLS,          /* 証明書検証失敗・TLS ハンドシェイク失敗 */
    DBX_ERR_BAD_REQUEST,  /* 400：要求の形式誤り（アプリ側の不具合） */
    DBX_ERR_AUTH,         /* 401：トークン無効・期限切れ */
    DBX_ERR_FORBIDDEN,    /* 403：権限不足 */
    DBX_ERR_CONFLICT,     /* 409：API 固有エラー（パスが無い・同名あり等） */
    DBX_ERR_RATE_LIMIT,   /* 429：レート制限（再試行上限超過） */
    DBX_ERR_SERVER,       /* 5xx：サーバ側エラー（再試行上限超過） */
    DBX_ERR_RESPONSE,     /* 応答が不正・大きすぎる */
    DBX_ERR_CANCELLED,    /* 利用者が中止した */
    DBX_ERR_LOCAL_IO,     /* ローカルの読み書き失敗（容量不足など） */
    DBX_ERR_HASH,         /* content_hash 不一致（内容が壊れている） */
    DBX_ERR_EXISTS,       /* 保存先に同名ファイルがある（上書きしない） */
    DBX_ERR_TOO_LARGE,    /* 上限（DBX_MAX_FILE_SIZE）を超えるファイル */
    DBX_ERR_UNKNOWN_RESULT, /* 送信結果が不明（状態確認も失敗） */
    DBX_ERR_INTERNAL      /* メモリ不足など */
} dbx_status;

typedef struct dbx_ctx dbx_ctx;

typedef struct {
    long   http_code;     /* HTTP ステータス（通信失敗時は 0） */
    char  *body;          /* 応答本文（NUL 終端）。dbx_resp_free で解放 */
    size_t len;
    char  *api_result;    /* Dropbox-API-Result ヘッダ（download の結果メタデータ JSON） */
    long   retry_after;   /* 429 の Retry-After（秒、無ければ 0） */
    char   detail[256];   /* 利用者向けの補足（409 の error_summary 等）。秘密情報は含めない */
} dbx_resp;

/* 進捗通知。now/total はバイト数。total が負なら、通信が切れて再接続を待っている。
 * 0 以外を返すと転送を中止する */
typedef int (*dbx_progress_cb)(void *user, double now, double total);

/* 初期化。cainfo は CA バンドルのパス。token はコピーして保持し、破棄時に消去する */
/* token は NULL でもよい（OAuth の手続き中、またはリフレッシュトークンで取得する場合） */
dbx_ctx   *dbx_new(const char *token, const char *cainfo);
/* リフレッシュトークンを設定する。以後、アクセストークンは必要なときに自動で取得・更新する */
int        dbx_set_refresh(dbx_ctx *c, const char *app_key, const char *refresh_token);
/* アクセストークンを差し替える。lifetime は有効秒数（0 以下なら不明） */
int        dbx_set_access_token(dbx_ctx *c, const char *token, long lifetime);
/* リフレッシュトークンでアクセストークンを取り直す。許可が取り消されていれば DBX_ERR_AUTH */
dbx_status dbx_refresh(dbx_ctx *c, dbx_resp *out);
/* 認証ヘッダなしで /oauth2/token へフォームを POST する。out->body は秘密情報を含む
 * （dbx_resp_free が消去してから解放する） */
dbx_status dbx_token_request(dbx_ctx *c, const char *form, dbx_resp *out);
/* URL エンコードした文字列を返す（free で解放） */
char      *dbx_urlencode(const char *s);
void       dbx_secure_free(char *s);  /* 内容を消去してから解放 */
void       dbx_free(dbx_ctx *c);

/* RPC エンドポイント（api.dropboxapi.com）へ JSON を POST する。
 * endpoint 例："/2/files/list_folder"。json_body が NULL なら "null" を送る。
 * idempotent が真なら、タイムアウト・429・5xx で上限付き再試行を行う。 */
dbx_status dbx_rpc(dbx_ctx *c, const char *endpoint, const char *json_body,
                   int idempotent, dbx_resp *out);

/* コンテンツ取得（content.dropboxapi.com）。成功時（HTTP 200）の本文は sink に書く。
 * api_arg は Dropbox-API-Arg に入れる JSON（ASCII のみ。dbx_json_ascii で変換済みのもの）。
 * offset が 0 より大きければ、その位置から先だけを要求する（途中からの再開）。
 * サーバーが範囲指定を無視して先頭から返した場合は、offset までを読み捨てる。
 * sink への書き込み失敗は DBX_ERR_LOCAL_IO。再試行はしない（呼び出し側で続きから再開する） */
typedef size_t (*dbx_sink_fn)(const void *data, size_t len, void *user);
dbx_status dbx_content_download(dbx_ctx *c, const char *endpoint, const char *api_arg,
                                double offset, dbx_sink_fn sink, void *sink_user,
                                dbx_progress_cb progress, void *progress_user,
                                dbx_resp *out);

/* コンテンツ送信。src から size バイトを読みながら送る（ファイル全体を RAM に載せない）。
 * src の読み取り失敗は DBX_ERR_LOCAL_IO。再試行はしない（結果確認は呼び出し側） */
typedef size_t (*dbx_source_fn)(void *buf, size_t len, void *user);
dbx_status dbx_content_upload(dbx_ctx *c, const char *endpoint, const char *api_arg,
                              dbx_source_fn src, void *src_user, off_t size,
                              dbx_progress_cb progress, void *progress_user,
                              dbx_resp *out);

void        dbx_resp_free(dbx_resp *r);
const char *dbx_status_message(dbx_status s);

/* JSON 文字列中の非 ASCII 文字を \uXXXX に置き換えた新しい文字列を返す（free で解放）。
 * HTTP ヘッダ（Dropbox-API-Arg）には ASCII しか入れられないため */
char *dbx_json_ascii(const char *json);

/* グローバル初期化（プロセスで 1 回） */
int  dbx_global_init(void);
void dbx_global_cleanup(void);

#endif
