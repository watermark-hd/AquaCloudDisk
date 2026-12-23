/*
 * dbx_http.c - Dropbox API v2 通信層（libcurl ラッパ）
 */
#include "dbx_http.h"
#include "cJSON.h"

#include <curl/curl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>

#define DBX_API_HOST        "https://api.dropboxapi.com"
#define DBX_CONTENT_HOST    "https://content.dropboxapi.com"
#if defined(__i386__) || defined(__x86_64__)
#define DBX_USER_AGENT      "AquaCloudDisk/0.3 (Mac OS X; Intel)"
#else
#define DBX_USER_AGENT      "AquaCloudDisk/0.3 (Mac OS X; PowerPC)"
#endif
#define DBX_MAX_RPC_BODY    (16L * 1024 * 1024)  /* RPC 応答の上限。異常応答でメモリを食い潰さない */
#define DBX_MAX_RETRIES     3
#define DBX_REFRESH_MARGIN  120                  /* 期限のこの秒数前に更新する */
#define DBX_MAX_RETRY_WAIT  300                  /* Retry-After がこれを超えたら待たずに失敗を返す（秒） */

struct dbx_ctx {
    CURL *h;        /* 接続再利用のため使い回す（TLS ハンドシェイク回数＝CPU 負荷を減らす） */
    char *token;          /* アクセストークン（メモリ内のみ） */
    time_t expires;       /* 有効期限（0 は不明） */
    char *app_key;
    char *refresh_token;
    char *cainfo;
};

typedef struct {
    char  *buf;
    size_t len;
    size_t cap;
    int    overflow;
} membuf;

/* 1 回の HTTP 要求の状態 */
typedef struct {
    CURL           *h;
    membuf          mem;          /* RPC 応答、またはエラー時の本文 */
    dbx_sink_fn     sink;         /* 成功時の本文の書き先（download） */
    void           *sink_user;
    int             sink_failed;
    double          offset;       /* 途中からの取得：要求した開始位置 */
    double          skip;         /* 範囲指定が無視されたとき、読み捨てる残り */
    int             range_ok;     /* Content-Range の開始位置が要求どおり */
    dbx_source_fn   src;          /* 送信本文の読み元（upload） */
    void           *src_user;
    int             src_failed;
    dbx_progress_cb prog;
    void           *prog_user;
    int             is_upload;
    char           *api_result;   /* Dropbox-API-Result ヘッダ値 */
} xfer;

/* 秘密情報をメモリから消去する（最適化で消されないよう volatile 経由） */
static void secure_zero(void *p, size_t n)
{
    volatile unsigned char *v = (volatile unsigned char *)p;
    while (n--) *v++ = 0;
}

void dbx_secure_free(char *s)
{
    if (!s) return;
    secure_zero(s, strlen(s));
    free(s);
}

static int membuf_append(membuf *m, const char *p, size_t n)
{
    if (m->len + n + 1 > (size_t)DBX_MAX_RPC_BODY) {
        m->overflow = 1;
        return -1;
    }
    if (m->len + n + 1 > m->cap) {
        size_t ncap = m->cap ? m->cap : 8192;
        char *nb;
        while (ncap < m->len + n + 1) ncap *= 2;
        nb = (char *)realloc(m->buf, ncap);
        if (!nb) return -1;
        m->buf = nb;
        m->cap = ncap;
    }
    memcpy(m->buf + m->len, p, n);
    m->len += n;
    m->buf[m->len] = '\0';
    return 0;
}

static size_t on_write(char *ptr, size_t size, size_t nmemb, void *userdata)
{
    xfer *x = (xfer *)userdata;
    size_t n = size * nmemb;
    long code = 0;

    curl_easy_getinfo(x->h, CURLINFO_RESPONSE_CODE, &code);
    if (x->sink && code == 206 && !(x->offset > 0 && x->range_ok)) return 0; /* 求めた範囲ではない */
    if (x->sink && (code == 200 || code == 206)) {
        size_t all = n;
        if (code == 200 && x->skip > 0) {
            size_t k = x->skip < (double)n ? (size_t)x->skip : n;
            x->skip -= k;
            ptr += k;
            n -= k;
            if (n == 0) return all;
        }
        /* 成功応答の本文はファイル等へ直接流す（RAM に溜めない） */
        if (x->sink(ptr, n, x->sink_user) != n) {
            x->sink_failed = 1;
            return 0;
        }
        return all;
    }
    return membuf_append(&x->mem, ptr, n) == 0 ? n : 0;
}

static size_t on_read(char *buf, size_t size, size_t nmemb, void *userdata)
{
    xfer *x = (xfer *)userdata;
    size_t r = x->src(buf, size * nmemb, x->src_user);
    if (r == (size_t)-1) {
        x->src_failed = 1;
        return CURL_READFUNC_ABORT;
    }
    return r;
}

/* Dropbox-API-Result と Content-Range のヘッダを拾う */
static size_t on_header(char *buf, size_t size, size_t nitems, void *userdata)
{
    xfer *x = (xfer *)userdata;
    size_t n = size * nitems;
    static const char key[] = "Dropbox-API-Result:";
    static const char range[] = "Content-Range: bytes ";
    size_t klen = sizeof key - 1;
    if (n > sizeof range && strncasecmp(buf, range, sizeof range - 1) == 0) {
        char v[32];
        size_t i, m = n - (sizeof range - 1);
        for (i = 0; i < m && i < sizeof v - 1 && buf[sizeof range - 1 + i] != '-'; i++) v[i] = buf[sizeof range - 1 + i];
        v[i] = '\0';
        x->range_ok = i > 0 && strtod(v, NULL) == x->offset;
    }
    if (n > klen && strncasecmp(buf, key, klen) == 0) {
        const char *v = buf + klen;
        const char *e = buf + n;
        while (v < e && (*v == ' ' || *v == '\t')) v++;
        while (e > v && (e[-1] == '\r' || e[-1] == '\n' || e[-1] == ' ')) e--;
        free(x->api_result);
        x->api_result = (char *)malloc((size_t)(e - v) + 1);
        if (x->api_result) {
            memcpy(x->api_result, v, (size_t)(e - v));
            x->api_result[e - v] = '\0';
        }
    }
    return n;
}

static int on_progress(void *userdata, curl_off_t dltotal, curl_off_t dlnow,
                       curl_off_t ultotal, curl_off_t ulnow)
{
    xfer *x = (xfer *)userdata;
    if (!x->prog) return 0;
    if (x->is_upload) return x->prog(x->prog_user, (double)ulnow, (double)ultotal);
    return x->prog(x->prog_user, (double)dlnow, (double)dltotal);
}

int dbx_global_init(void)
{
    return curl_global_init(CURL_GLOBAL_DEFAULT) == CURLE_OK ? 0 : -1;
}

void dbx_global_cleanup(void)
{
    curl_global_cleanup();
}

dbx_ctx *dbx_new(const char *token, const char *cainfo)
{
    dbx_ctx *c;
    if (!cainfo) return NULL;
    c = (dbx_ctx *)calloc(1, sizeof *c);
    if (!c) return NULL;
    c->token  = token ? strdup(token) : NULL;
    c->cainfo = strdup(cainfo);
    c->h      = curl_easy_init();
    if ((token && !c->token) || !c->cainfo || !c->h) {
        dbx_free(c);
        return NULL;
    }
    return c;
}

void dbx_free(dbx_ctx *c)
{
    if (!c) return;
    if (c->h) curl_easy_cleanup(c->h);
    dbx_secure_free(c->token);
    dbx_secure_free(c->refresh_token);
    free(c->app_key);
    free(c->cainfo);
    free(c);
}

void dbx_resp_free(dbx_resp *r)
{
    if (!r) return;
    if (r->body) secure_zero(r->body, r->len); /* トークン応答を含み得る */
    free(r->body);
    free(r->api_result);
    r->body = NULL;
    r->api_result = NULL;
    r->len = 0;
}

/* 共通の安全設定（仕様書 4章：証明書・ホスト名検証必須、TLS1.2 以上、HTTPS のみ） */
static void apply_common_opts(dbx_ctx *c)
{
    CURL *h = c->h;
    curl_easy_setopt(h, CURLOPT_CAINFO, c->cainfo);
    curl_easy_setopt(h, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(h, CURLOPT_SSL_VERIFYHOST, 2L);
    curl_easy_setopt(h, CURLOPT_SSLVERSION, (long)CURL_SSLVERSION_TLSv1_2);
    /* G4 では ChaCha20-Poly1305 が AES-GCM の約 19 倍速い（実測 107 対 5.7 MB/秒）。
     * どちらも現行の標準方式なので、CPU 負荷の低い ChaCha20 を優先する */
    curl_easy_setopt(h, CURLOPT_TLS13_CIPHERS,
                     "TLS_CHACHA20_POLY1305_SHA256:TLS_AES_128_GCM_SHA256:TLS_AES_256_GCM_SHA384");
    curl_easy_setopt(h, CURLOPT_SSL_CIPHER_LIST, "ECDHE+CHACHA20:ECDHE+AESGCM");
    curl_easy_setopt(h, CURLOPT_PROTOCOLS_STR, "https");
    curl_easy_setopt(h, CURLOPT_FOLLOWLOCATION, 0L);
    curl_easy_setopt(h, CURLOPT_NOSIGNAL, 1L);
    /* IPv6 が不通な環境でも素早く IPv4 へ切り替える（Phase0 で判明した問題への対策） */
    curl_easy_setopt(h, CURLOPT_HAPPY_EYEBALLS_TIMEOUT_MS, 250L);
    curl_easy_setopt(h, CURLOPT_CONNECTTIMEOUT, 20L);
    /* 60 秒間ほぼ無通信なら中断（全体タイムアウトは大きなファイルで誤判定するため使わない） */
    curl_easy_setopt(h, CURLOPT_LOW_SPEED_LIMIT, 1L);
    curl_easy_setopt(h, CURLOPT_LOW_SPEED_TIME, 60L);
    curl_easy_setopt(h, CURLOPT_USERAGENT, DBX_USER_AGENT);
    curl_easy_setopt(h, CURLOPT_VERBOSE, 0L); /* 冗長ログはヘッダ（トークン）を出すため禁止 */
}

static dbx_status classify_curl(CURLcode cc)
{
    switch (cc) {
    case CURLE_OK:                    return DBX_OK;
    case CURLE_OPERATION_TIMEDOUT:    return DBX_ERR_TIMEOUT;
    case CURLE_PEER_FAILED_VERIFICATION:
    case CURLE_SSL_CONNECT_ERROR:
    case CURLE_SSL_CACERT_BADFILE:
    case CURLE_SSL_CERTPROBLEM:
    case CURLE_SSL_CIPHER:
        return DBX_ERR_TLS;
    case CURLE_ABORTED_BY_CALLBACK:   return DBX_ERR_CANCELLED;
    case CURLE_WRITE_ERROR:           return DBX_ERR_RESPONSE;
    case CURLE_OUT_OF_MEMORY:         return DBX_ERR_INTERNAL;
    default:                          return DBX_ERR_NETWORK;
    }
}

static dbx_status classify_http(long code)
{
    if (code >= 200 && code < 300) return DBX_OK;
    if (code == 400) return DBX_ERR_BAD_REQUEST;
    if (code == 401) return DBX_ERR_AUTH;
    if (code == 403) return DBX_ERR_FORBIDDEN;
    if (code == 409) return DBX_ERR_CONFLICT;
    if (code == 429) return DBX_ERR_RATE_LIMIT;
    if (code >= 500) return DBX_ERR_SERVER;
    return DBX_ERR_RESPONSE;
}

/* エラー応答から利用者向けの短い説明を取り出す。万一トークンが含まれていたら伏せる */
static void fill_detail(dbx_ctx *c, dbx_resp *out)
{
    cJSON *j, *s;
    out->detail[0] = '\0';
    if (!out->body || !out->len) return;
    j = cJSON_Parse(out->body);
    s = j ? cJSON_GetObjectItemCaseSensitive(j, "error_summary") : NULL;
    if (cJSON_IsString(s) && s->valuestring)
        snprintf(out->detail, sizeof out->detail, "%s", s->valuestring);
    else
        snprintf(out->detail, sizeof out->detail, "%.200s", out->body);
    cJSON_Delete(j);
    if ((c->token && strstr(out->detail, c->token)) ||
        (c->refresh_token && strstr(out->detail, c->refresh_token)))
        snprintf(out->detail, sizeof out->detail, "(秘密情報を含むため省略)");
}

/* 認証ヘッダ＋追加ヘッダを組み立てる */
static struct curl_slist *build_headers(dbx_ctx *c, const char *h1, const char *api_arg)
{
    struct curl_slist *hdr = NULL;
    size_t alen;
    char *auth;
    if (!c->token) return NULL;
    alen = strlen(c->token) + 32;
    auth = (char *)malloc(alen);
    if (!auth) return NULL;
    snprintf(auth, alen, "Authorization: Bearer %s", c->token);
    hdr = curl_slist_append(hdr, auth);
    secure_zero(auth, alen);
    free(auth);
    if (h1) hdr = curl_slist_append(hdr, h1);
    if (api_arg) {
        size_t n = strlen(api_arg) + 32;
        char *a = (char *)malloc(n);
        if (!a) { curl_slist_free_all(hdr); return NULL; }
        snprintf(a, n, "Dropbox-API-Arg: %s", api_arg);
        hdr = curl_slist_append(hdr, a);
        free(a);
    }
    /* libcurl が自動で付ける Expect: 100-continue は余計な往復になるため外す */
    hdr = curl_slist_append(hdr, "Expect:");
    return hdr;
}

/* ヘッダリスト内のトークンのコピーも消去してから解放 */
static void free_headers(struct curl_slist *hdr)
{
    struct curl_slist *p;
    for (p = hdr; p; p = p->next) secure_zero(p->data, strlen(p->data));
    curl_slist_free_all(hdr);
}

/* 要求を 1 回実行し、結果を out に詰める（再試行判断は呼び出し側） */
static dbx_status perform_once(dbx_ctx *c, xfer *x, dbx_resp *out)
{
    CURLcode cc = curl_easy_perform(c->h);
    long code = 0;
    curl_off_t ra = 0;

    curl_easy_setopt(c->h, CURLOPT_HTTPHEADER, NULL);
    curl_easy_getinfo(c->h, CURLINFO_RETRY_AFTER, &ra);
    curl_easy_getinfo(c->h, CURLINFO_RESPONSE_CODE, &code);

    dbx_resp_free(out);
    out->http_code  = code;
    out->retry_after = (long)ra;
    out->body       = x->mem.buf;
    out->len        = x->mem.len;
    out->api_result = x->api_result;
    x->mem.buf = NULL;
    x->api_result = NULL;
    out->detail[0] = '\0';

    if (x->sink_failed) return DBX_ERR_LOCAL_IO;
    if (x->src_failed)  return DBX_ERR_LOCAL_IO;
    if (x->mem.overflow) return DBX_ERR_RESPONSE;
    if (cc != CURLE_OK) {
        snprintf(out->detail, sizeof out->detail, "%s", curl_easy_strerror(cc));
        return classify_curl(cc);
    }
    if (code != 200 && !(code == 206 && x->offset > 0)) {
        fill_detail(c, out);
        return classify_http(code);
    }
    return DBX_OK;
}

static void setup_xfer(dbx_ctx *c, xfer *x, const char *url, struct curl_slist *hdr)
{
    curl_easy_reset(c->h); /* 接続キャッシュは保持される */
    apply_common_opts(c);
    x->h = c->h;
    curl_easy_setopt(c->h, CURLOPT_URL, url);
    curl_easy_setopt(c->h, CURLOPT_HTTPHEADER, hdr);
    curl_easy_setopt(c->h, CURLOPT_WRITEFUNCTION, on_write);
    curl_easy_setopt(c->h, CURLOPT_WRITEDATA, x);
    curl_easy_setopt(c->h, CURLOPT_HEADERFUNCTION, on_header);
    curl_easy_setopt(c->h, CURLOPT_HEADERDATA, x);
    if (x->prog) {
        curl_easy_setopt(c->h, CURLOPT_XFERINFOFUNCTION, on_progress);
        curl_easy_setopt(c->h, CURLOPT_XFERINFODATA, x);
        curl_easy_setopt(c->h, CURLOPT_NOPROGRESS, 0L);
    }
}

char *dbx_urlencode(const char *s)
{
    static const char hex[] = "0123456789ABCDEF";
    char *out = (char *)malloc(strlen(s) * 3 + 1), *o = out;
    if (!out) return NULL;
    for (; *s; s++) {
        unsigned char ch = (unsigned char)*s;
        if ((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') ||
            (ch >= '0' && ch <= '9') || strchr("-._~", ch)) {
            *o++ = (char)ch;
        } else {
            *o++ = '%';
            *o++ = hex[ch >> 4];
            *o++ = hex[ch & 15];
        }
    }
    *o = '\0';
    return out;
}

int dbx_set_access_token(dbx_ctx *c, const char *token, long lifetime)
{
    char *t = strdup(token);
    if (!t) return -1;
    dbx_secure_free(c->token);
    c->token = t;
    c->expires = lifetime > 0 ? time(NULL) + lifetime : 0;
    return 0;
}

int dbx_set_refresh(dbx_ctx *c, const char *app_key, const char *refresh_token)
{
    char *k = strdup(app_key), *r = strdup(refresh_token);
    if (!k || !r) {
        free(k);
        dbx_secure_free(r);
        return -1;
    }
    free(c->app_key);
    dbx_secure_free(c->refresh_token);
    c->app_key = k;
    c->refresh_token = r;
    return 0;
}

dbx_status dbx_token_request(dbx_ctx *c, const char *form, dbx_resp *out)
{
    xfer x;
    struct curl_slist *hdr;
    dbx_status st;
    cJSON *j, *e;

    memset(out, 0, sizeof *out);
    hdr = curl_slist_append(NULL, "Content-Type: application/x-www-form-urlencoded");
    if (!hdr) return DBX_ERR_INTERNAL;
    memset(&x, 0, sizeof x);
    setup_xfer(c, &x, DBX_API_HOST "/oauth2/token", hdr);
    curl_easy_setopt(c->h, CURLOPT_POSTFIELDS, form);
    curl_easy_setopt(c->h, CURLOPT_POSTFIELDSIZE, (long)strlen(form));
    st = perform_once(c, &x, out);
    curl_easy_setopt(c->h, CURLOPT_POSTFIELDS, NULL);
    free_headers(hdr);

    /* コード・リフレッシュトークンが無効なら {"error":"invalid_grant",...} が返る */
    if (st == DBX_ERR_BAD_REQUEST && out->body && (j = cJSON_Parse(out->body)) != NULL) {
        e = cJSON_GetObjectItemCaseSensitive(j, "error");
        if (cJSON_IsString(e)) {
            if (strcmp(e->valuestring, "invalid_grant") == 0) st = DBX_ERR_AUTH;
            snprintf(out->detail, sizeof out->detail, "%s", e->valuestring);
        }
        cJSON_Delete(j);
    }
    return st;
}

dbx_status dbx_refresh(dbx_ctx *c, dbx_resp *out)
{
    char *rt, *ck, *form;
    size_t n;
    dbx_status st;
    cJSON *j, *at, *ex;

    memset(out, 0, sizeof *out);
    if (!c->refresh_token || !c->app_key) return DBX_ERR_AUTH;
    rt = dbx_urlencode(c->refresh_token);
    ck = dbx_urlencode(c->app_key);
    n = (rt ? strlen(rt) : 0) + (ck ? strlen(ck) : 0) + 64;
    form = (char *)malloc(n);
    if (!rt || !ck || !form) {
        st = DBX_ERR_INTERNAL;
        goto done;
    }
    snprintf(form, n, "grant_type=refresh_token&refresh_token=%s&client_id=%s", rt, ck);
    st = dbx_token_request(c, form, out);
    secure_zero(form, n);
    if (st != DBX_OK) goto done;

    j = cJSON_Parse(out->body);
    at = cJSON_GetObjectItemCaseSensitive(j, "access_token");
    ex = cJSON_GetObjectItemCaseSensitive(j, "expires_in");
    if (!cJSON_IsString(at))
        st = DBX_ERR_RESPONSE;
    else if (dbx_set_access_token(c, at->valuestring,
                                  cJSON_IsNumber(ex) ? (long)ex->valuedouble : 0) != 0)
        st = DBX_ERR_INTERNAL;
    if (cJSON_IsString(at)) secure_zero(at->valuestring, strlen(at->valuestring));
    cJSON_Delete(j);
    dbx_resp_free(out);
done:
    free(form);
    dbx_secure_free(rt);
    free(ck);
    return st;
}

/* 要求の前に呼ぶ。アクセストークンが無いか期限間近なら取り直す */
static dbx_status ensure_token(dbx_ctx *c, dbx_resp *out)
{
    time_t now = time(NULL);
    if (c->token && (!c->refresh_token || c->expires == 0 ||
                     now < c->expires - DBX_REFRESH_MARGIN)) return DBX_OK;
    return dbx_refresh(c, out);
}

dbx_status dbx_rpc(dbx_ctx *c, const char *endpoint, const char *json_body,
                   int idempotent, dbx_resp *out)
{
    int refreshed = 0;
    char url[512];
    const char *body = json_body ? json_body : "null";
    int attempt;
    dbx_status st = DBX_ERR_INTERNAL;

    memset(out, 0, sizeof *out);
    if (!c || !endpoint) return DBX_ERR_INTERNAL;
    snprintf(url, sizeof url, "%s%s", DBX_API_HOST, endpoint);

    for (attempt = 0; attempt <= DBX_MAX_RETRIES; attempt++) {
        xfer x;
        struct curl_slist *hdr;
        unsigned wait;

        dbx_resp_free(out);
        st = ensure_token(c, out);
        if (st != DBX_OK) return st;
        hdr = build_headers(c, "Content-Type: application/json", NULL);
        if (!hdr) return DBX_ERR_INTERNAL;
        memset(&x, 0, sizeof x);
        setup_xfer(c, &x, url, hdr);
        curl_easy_setopt(c->h, CURLOPT_POSTFIELDS, body);
        curl_easy_setopt(c->h, CURLOPT_POSTFIELDSIZE, (long)strlen(body));

        st = perform_once(c, &x, out);
        free_headers(hdr);

        if (st == DBX_OK) return DBX_OK;
        /* 時計のずれ等で期限切れに気づけなかった場合。401 は未処理なので再送しても安全 */
        if (st == DBX_ERR_AUTH && c->refresh_token && !refreshed) {
            refreshed = 1;
            dbx_resp_free(out);
            st = dbx_refresh(c, out);
            if (st != DBX_OK) return st;
            attempt--;
            continue;
        }
        /* 証明書エラー・認証エラー等は再試行しない。読み取り系の一時的な失敗のみ再試行 */
        if (!idempotent) return st;
        if (st != DBX_ERR_TIMEOUT && st != DBX_ERR_NETWORK &&
            st != DBX_ERR_RATE_LIMIT && st != DBX_ERR_SERVER) return st;
        /* 429 は Retry-After を尊重する */
        wait = out->retry_after > 0 ? (unsigned)out->retry_after : (1u << attempt);
        if (wait > DBX_MAX_RETRY_WAIT) return st;
        if (attempt < DBX_MAX_RETRIES) {
            fprintf(stderr, "再試行します（%u 秒後、%d/%d）: %s\n",
                    wait, attempt + 1, DBX_MAX_RETRIES, dbx_status_message(st));
            sleep(wait);
        }
    }
    return st;
}

dbx_status dbx_content_download(dbx_ctx *c, const char *endpoint, const char *api_arg,
                                double offset, dbx_sink_fn sink, void *sink_user,
                                dbx_progress_cb progress, void *progress_user,
                                dbx_resp *out)
{
    char url[512], range[64];
    xfer x;
    struct curl_slist *hdr;
    dbx_status st;

    memset(out, 0, sizeof *out);
    if (!c || !endpoint || !api_arg || !sink) return DBX_ERR_INTERNAL;
    snprintf(url, sizeof url, "%s%s", DBX_CONTENT_HOST, endpoint);

    st = ensure_token(c, out);
    if (st != DBX_OK) return st;
    hdr = build_headers(c, NULL, api_arg);
    if (!hdr) return DBX_ERR_INTERNAL;
    memset(&x, 0, sizeof x);
    x.sink = sink;
    x.offset = x.skip = offset;
    x.sink_user = sink_user;
    x.prog = progress;
    x.prog_user = progress_user;
    setup_xfer(c, &x, url, hdr);
    /* download は本文なしの POST。Content-Type を付けると 400 になるため空にする */
    curl_easy_setopt(c->h, CURLOPT_POSTFIELDS, "");
    curl_easy_setopt(c->h, CURLOPT_POSTFIELDSIZE, 0L);
    hdr = curl_slist_append(hdr, "Content-Type:");
    if (offset > 0) { /* CURLOPT_RANGE は POST では使えないため、ヘッダで指定する */
        snprintf(range, sizeof range, "Range: bytes=%.0f-", offset);
        hdr = curl_slist_append(hdr, range);
    }

    curl_easy_setopt(c->h, CURLOPT_HTTPHEADER, hdr);
    st = perform_once(c, &x, out);
    free_headers(hdr);
    return st;
}

dbx_status dbx_content_upload(dbx_ctx *c, const char *endpoint, const char *api_arg,
                              dbx_source_fn src, void *src_user, off_t size,
                              dbx_progress_cb progress, void *progress_user,
                              dbx_resp *out)
{
    char url[512];
    xfer x;
    struct curl_slist *hdr;
    dbx_status st;

    memset(out, 0, sizeof *out);
    if (!c || !endpoint || !api_arg || !src) return DBX_ERR_INTERNAL;
    snprintf(url, sizeof url, "%s%s", DBX_CONTENT_HOST, endpoint);

    st = ensure_token(c, out);
    if (st != DBX_OK) return st;
    hdr = build_headers(c, "Content-Type: application/octet-stream", api_arg);
    if (!hdr) return DBX_ERR_INTERNAL;
    memset(&x, 0, sizeof x);
    x.src = src;
    x.src_user = src_user;
    x.prog = progress;
    x.prog_user = progress_user;
    x.is_upload = 1;
    setup_xfer(c, &x, url, hdr);
    curl_easy_setopt(c->h, CURLOPT_POST, 1L);
    curl_easy_setopt(c->h, CURLOPT_READFUNCTION, on_read);
    curl_easy_setopt(c->h, CURLOPT_READDATA, &x);
    curl_easy_setopt(c->h, CURLOPT_POSTFIELDSIZE_LARGE, (curl_off_t)size);

    st = perform_once(c, &x, out);
    free_headers(hdr);
    return st;
}

/* UTF-8 を 1 文字デコード。不正なら -1 */
static long utf8_decode(const unsigned char **pp)
{
    const unsigned char *p = *pp;
    long cp;
    int n, i;
    if (p[0] < 0x80) { *pp = p + 1; return p[0]; }
    if ((p[0] & 0xE0) == 0xC0) { cp = p[0] & 0x1F; n = 1; }
    else if ((p[0] & 0xF0) == 0xE0) { cp = p[0] & 0x0F; n = 2; }
    else if ((p[0] & 0xF8) == 0xF0) { cp = p[0] & 0x07; n = 3; }
    else return -1;
    for (i = 1; i <= n; i++) {
        if ((p[i] & 0xC0) != 0x80) return -1;
        cp = (cp << 6) | (p[i] & 0x3F);
    }
    *pp = p + n + 1;
    return cp;
}

char *dbx_json_ascii(const char *json)
{
    const unsigned char *p = (const unsigned char *)json;
    size_t cap = strlen(json) * 6 + 1; /* 最悪でも 1 バイト→\uXXXX(6) に収まる（4バイト→12） */
    char *out = (char *)malloc(cap), *o = out;
    if (!out) return NULL;
    while (*p) {
        long cp = utf8_decode(&p);
        if (cp < 0) { free(out); return NULL; }
        if (cp < 0x80) {
            *o++ = (char)cp;
        } else if (cp < 0x10000) {
            o += sprintf(o, "\\u%04lx", cp);
        } else {
            cp -= 0x10000; /* サロゲートペア */
            o += sprintf(o, "\\u%04lx\\u%04lx", 0xD800 + (cp >> 10), 0xDC00 + (cp & 0x3FF));
        }
    }
    *o = '\0';
    return out;
}

const char *dbx_status_message(dbx_status s)
{
    switch (s) {
    case DBX_OK:              return "成功";
    case DBX_ERR_NETWORK:     return "ネットワークに接続できません（または通信が途中で切れました）";
    case DBX_ERR_TIMEOUT:     return "通信がタイムアウトしました";
    case DBX_ERR_TLS:         return "安全な接続を確立できません（証明書またはTLSのエラー）";
    case DBX_ERR_BAD_REQUEST: return "要求が不正です（アプリの不具合の可能性）";
    case DBX_ERR_AUTH:        return "認証が無効または期限切れです。再接続が必要です";
    case DBX_ERR_FORBIDDEN:   return "この操作の権限がありません";
    case DBX_ERR_CONFLICT:    return "Dropbox側で操作を完了できませんでした";
    case DBX_ERR_RATE_LIMIT:  return "要求が多すぎます。しばらく待ってから再試行してください";
    case DBX_ERR_SERVER:      return "Dropboxのサーバでエラーが発生しました";
    case DBX_ERR_RESPONSE:    return "サーバの応答が不正です";
    case DBX_ERR_CANCELLED:   return "中止しました";
    case DBX_ERR_LOCAL_IO:    return "ファイルの読み書きに失敗しました（容量不足・権限など）";
    case DBX_ERR_HASH:        return "内容の検証に失敗しました（content_hash 不一致）";
    case DBX_ERR_EXISTS:      return "同じ名前のファイルがあります（上書きしません）";
    case DBX_ERR_TOO_LARGE:   return "ファイルが大きすぎます（上限は 2 GB）";
    case DBX_ERR_UNKNOWN_RESULT: return "送信結果を確認できませんでした。Dropbox上の状態を確認してください";
    case DBX_ERR_INTERNAL:    return "内部エラー（メモリ不足など）";
    }
    return "不明なエラー";
}
