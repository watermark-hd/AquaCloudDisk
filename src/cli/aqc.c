/*
 * aqc - AquaCloudDisk 検証用 CLI（Phase 1/2）
 *
 *   aqc ls    [パス]                     一覧
 *   aqc get   [-r] <Dropboxパス> <保存先>  ダウンロード（-r: 同名なら別名で保存）
 *   aqc put   [-r] <ファイル> <Dropboxパス> アップロード（末尾 / でフォルダ指定）
 *   aqc mkdir <Dropboxパス>              フォルダ作成
 *   aqc hash  <ファイル>                 content_hash を計算（通信しない）
 *   aqc login / logout / status         接続 / 接続解除 / 接続状態
 *   aqc authtest                        検証用：PKCE の計算と、無効なトークンからの自動回復
 *
 * 環境変数: AQC_CAINFO  CA バンドル（既定: /usr/local/etc/openssl@3/cert.pem）
 *           AQC_PAGE    ls の 1 ページの件数（既定 200）
 *           AQC_DEV_TOKEN=1  Keychain の代わりに開発用トークンを使う（Phase 1/2 の検証用）
 * 終了コード: 0 成功 / 1 引数・設定エラー / 2 通信・API・ファイルのエラー / 130 中止
 */
#include "app_key.h"
#include "dbx_oauth.h"
#include "dbx_transfer.h"
#include "dbx_hash.h"
#include "dev_token.h"
#include "token_store.h"

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <unistd.h>

#define DEFAULT_CAINFO "/usr/local/etc/openssl@3/cert.pem"

static volatile sig_atomic_t g_cancel = 0;

static void on_sigint(int sig) { g_cancel = 1; }

static double now_sec(void)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return tv.tv_sec + tv.tv_usec / 1e6;
}

/* 進捗表示は端末のときだけ、1 秒に 2 回まで（描画の負荷を抑える） */
typedef struct { double last; int tty; } prog;

static int show_progress(void *user, double now, double total)
{
    prog *p = (prog *)user;
    double t;
    if (g_cancel) return 1;
    if (!p->tty || total == 0) return 0;
    if (total < 0) {
        fprintf(stderr, "\r通信が切れました。続きから再開します...");
        return 0;
    }
    t = now_sec();
    if (t - p->last < 0.5 && now < total) return 0;
    p->last = t;
    fprintf(stderr, "\r%3.0f%%  %.0f / %.0f KB", now * 100 / total, now / 1024, total / 1024);
    return 0;
}

static int report(dbx_status st, dbx_resp *er)
{
    fflush(stdout);
    if (isatty(2)) fprintf(stderr, "\n");
    fprintf(stderr, "エラー: %s", dbx_status_message(st));
    if (er->http_code && er->http_code != 200) fprintf(stderr, "（HTTP %ld）", er->http_code);
    if (er->detail[0]) fprintf(stderr, "\n詳細: %s", er->detail);
    fprintf(stderr, "\n");
    dbx_resp_free(er);
    return st == DBX_ERR_CANCELLED ? 130 : 2;
}

typedef struct { unsigned files, folders, others; double bytes; } counts;

static int print_entry(const dbx_entry *e, void *user)
{
    counts *k = (counts *)user;
    const char *t;
    switch (e->type) {
    case DBX_ENTRY_FILE:   t = "file";   k->files++; k->bytes += e->size; break;
    case DBX_ENTRY_FOLDER: t = "folder"; k->folders++; break;
    default:               t = "other";  k->others++; break;
    }
    printf("%-6s\t%12.0f\t%-20s\t%s\n", t, e->size,
           e->server_modified ? e->server_modified : "-", e->name);
    return g_cancel;
}

static int cmd_ls(dbx_ctx *c, const char *path)
{
    const char *pe = getenv("AQC_PAGE");
    unsigned pages = 0, page = pe ? (unsigned)strtoul(pe, NULL, 10) : 0;
    int aborted = 0;
    counts k = { 0, 0, 0, 0 };
    dbx_resp er;
    double t0 = now_sec();
    dbx_status st = dbx_list_folder(c, path, page, print_entry, &k, &pages, &aborted, &er);
    if (st != DBX_OK) return report(st, &er);
    fflush(stdout);
    fprintf(stderr, "---\nフォルダ %u / ファイル %u / その他 %u / 合計容量 %.0f バイト / %u ページ / %.2f 秒\n",
            k.folders, k.files, k.others, k.bytes, pages, now_sec() - t0);
    return aborted ? 130 : 0;
}

static void print_done(const char *what, const char *where, const dbx_meta *m, double sec)
{
    if (isatty(2)) fprintf(stderr, "\n");
    printf("%s: %s\n容量: %.0f バイト / %.2f 秒（%.0f KB/秒）\ncontent_hash: %s（一致）\n",
           what, where, m->size, sec, sec > 0 ? m->size / 1024 / sec : 0, m->content_hash);
}

static int cmd_get(dbx_ctx *c, const char *remote, const char *dest, int autorename)
{
    char final[DBX_PATH_MAX];
    dbx_meta m;
    dbx_resp er;
    prog p = { 0, isatty(2) };
    double t0 = now_sec();
    dbx_status st = dbx_download_file(c, remote, dest, autorename, show_progress, &p, final, &m, &er);
    if (st != DBX_OK) return report(st, &er);
    print_done("保存しました", final, &m, now_sec() - t0);
    dbx_resp_free(&er);
    return 0;
}

static int cmd_put(dbx_ctx *c, const char *local, const char *remote, int autorename)
{
    dbx_meta m;
    dbx_resp er;
    prog p = { 0, isatty(2) };
    double t0 = now_sec();
    dbx_status st = dbx_upload_file(c, local, remote, autorename, show_progress, &p, &m, &er);
    if (st != DBX_OK) return report(st, &er);
    print_done("送信しました", m.path_display, &m, now_sec() - t0);
    dbx_resp_free(&er);
    return 0;
}

static int cmd_mkdir(dbx_ctx *c, const char *path)
{
    dbx_meta m;
    dbx_resp er;
    char *nfc = dbx_to_nfc(path);
    dbx_status st;
    if (!nfc) {
        fprintf(stderr, "エラー: パスが不正です\n");
        return 1;
    }
    st = dbx_create_folder(c, nfc, &m, &er);
    free(nfc);
    if (st != DBX_OK) return report(st, &er);
    printf("作成しました: %s\n", m.path_display);
    return 0;
}

/* 前後の空白・改行を取り除く */
static char *trim(char *s)
{
    size_t n;
    s += strspn(s, " \t\r\n");
    n = strlen(s);
    while (n > 0 && strchr(" \t\r\n", s[n - 1])) s[--n] = '\0';
    return s;
}

static int cmd_login(dbx_ctx *c)
{
    dbx_pkce p;
    char url[512], line[1024], *code, *rt = NULL;
    dbx_resp er;
    dbx_status st;
    int ks;

    if (token_store_exists()) {
        fprintf(stderr, "エラー: すでに接続されています。やり直すには先に aqc logout を実行してください\n");
        return 1;
    }
    /* 許可を得た後で保存できないと困るため、先に確認する */
    if (!token_store_available()) {
        fprintf(stderr, "エラー: %s\n", token_store_message(-25308));
        return 1;
    }
    if (dbx_pkce_new(&p) != 0) {
        fprintf(stderr, "エラー: 乱数を生成できません\n");
        return 1;
    }
    dbx_authorize_url(DBX_APP_KEY, &p, url, sizeof url);
    printf("1. 次のURLを、新しい端末のブラウザで開いて許可してください。\n\n%s\n\n"
           "2. 表示されたコードを貼り付けて Enter を押してください。\nコード: ", url);
    fflush(stdout);
    if (!fgets(line, sizeof line, stdin) || g_cancel) {
        dbx_pkce_clear(&p);
        fprintf(stderr, "\n中止しました\n");
        return 130;
    }
    code = trim(line);
    if (!*code) {
        dbx_pkce_clear(&p);
        fprintf(stderr, "エラー: コードが空です\n");
        return 1;
    }
    st = dbx_exchange_code(c, DBX_APP_KEY, code, &p, &rt, &er);
    memset(line, 0, sizeof line);
    dbx_pkce_clear(&p);
    if (st != DBX_OK) {
        dbx_secure_free(rt);
        if (st == DBX_ERR_AUTH)
            fprintf(stderr, "コードが違うか、期限切れです。もう一度 aqc login からやり直してください\n");
        return report(st, &er);
    }
    ks = token_store_save(rt);
    dbx_secure_free(rt);
    if (ks != 0) {
        /* 安全に保存できないなら保持しない（仕様書 4章） */
        fprintf(stderr, "エラー: %s（%d）\n", token_store_message(ks), ks);
        st = dbx_revoke(c, &er);
        fprintf(stderr, st == DBX_OK ? "Dropbox側の許可は取り消しました\n"
                : "Dropbox側の許可を取り消せませんでした。Dropboxの設定画面の「接続済みアプリ」から解除してください\n");
        dbx_resp_free(&er);
        return 2;
    }
    printf("接続しました（接続情報はKeychainに保存しました）\n");
    return 0;
}

static int cmd_logout(dbx_ctx *c)
{
    dbx_resp er;
    dbx_status st = dbx_revoke(c, &er);
    int ks;
    if (st == DBX_OK)
        printf("Dropbox側の許可を取り消しました\n");
    else if (st == DBX_ERR_AUTH)
        printf("Dropbox側の許可は、すでに取り消されています\n");
    else
        fprintf(stderr, "警告: Dropbox側の許可を取り消せませんでした: %s\n"
                "Dropboxの設定画面の「接続済みアプリ」から解除してください\n", dbx_status_message(st));
    dbx_resp_free(&er);
    ks = token_store_delete();
    if (ks != 0) {
        fprintf(stderr, "エラー: Keychainから削除できません: %s（%d）\n", token_store_message(ks), ks);
        return 2;
    }
    printf("Keychainの接続情報を削除しました\n");
    return st == DBX_OK || st == DBX_ERR_AUTH ? 0 : 2;
}

/* 実際にトークンを更新できるかで接続状態を確かめる */
static int cmd_status(dbx_ctx *c)
{
    dbx_resp er;
    dbx_status st = dbx_refresh(c, &er);
    if (st != DBX_OK) return report(st, &er);
    printf("接続されています\n");
    return 0;
}

static int pkce_selftest(void)
{
    /* RFC 7636 付録 B の例 */
    dbx_pkce p;
    int ok;
    strcpy(p.verifier, "dBjftJeZ4CVP-mB92K27uhbUJU1p1r_wW1gFWFOEjXk");
    dbx_pkce_challenge(&p);
    ok = strcmp(p.challenge, "E9Melhoa2OwvFrEMTJguCHaoeK1t8URWbuGJSstw-cM") == 0;
    printf("PKCE（RFC 7636 の例）: %s\n", ok ? "OK" : "NG");
    return ok ? 0 : 2;
}

static int cmd_authtest(dbx_ctx *c)
{
    /* 期限に気づけなかった状況を再現：無効なトークンを「まだ有効」として設定する */
    if (dbx_set_access_token(c, "sl.DUMMY_INVALID", 3600) != 0) return 2;
    printf("無効なトークンで一覧を要求します（自動で更新されれば成功）\n");
    return cmd_ls(c, "");
}

static int usage(void)
{
    fprintf(stderr,
        "使い方:\n"
        "  aqc ls    [パス]\n"
        "  aqc get   [-r|-f] <Dropboxパス> <保存先>\n"
        "  aqc put   [-r|-f] <ファイル> <Dropboxパス>\n"
        "  aqc mkdir <Dropboxパス>\n"
        "  aqc hash  <ファイル>\n"
        "  aqc login | logout | status\n"
        "同じ名前があるとき（既定は中止） -r: 別名で保存  -f: 入れ替える\n");
    return 1;
}

int main(int argc, char **argv)
{
    const char *cmd = argc > 1 ? argv[1] : "", *remote;
    const char *cainfo = getenv("AQC_CAINFO");
    const char *dev = getenv("AQC_DEV_TOKEN");
    char err[256], *tok = NULL, *rt = NULL;
    char hash[DBX_HASH_HEX_LEN + 1];
    struct sigaction sa;
    dbx_ctx *c;
    int autorename = 0, n, rc, ks = 0;
    int is_login = strcmp(cmd, "login") == 0;
    int is_auth = is_login || !strcmp(cmd, "logout") || !strcmp(cmd, "status") || !strcmp(cmd, "authtest");
    int use_dev = dev && strcmp(dev, "1") == 0 && !is_auth;
    char **a;

    if (argc > 2 && strcmp(argv[2], "-r") == 0) autorename = 1;
    if (argc > 2 && strcmp(argv[2], "-f") == 0) autorename = DBX_CONFLICT_REPLACE;
    a = argv + 2 + (autorename != 0);
    n = argc - 2 - (autorename != 0);

    if (strcmp(cmd, "hash") == 0 && n == 1 && !autorename) {
        if (dbx_hash_file(a[0], hash) != 0) {
            fprintf(stderr, "エラー: ファイルを読めません\n");
            return 2;
        }
        printf("%s\n", hash);
        return 0;
    }
    if      (strcmp(cmd, "ls") == 0 && n <= 1 && !autorename)    remote = n == 1 ? a[0] : "";
    else if (strcmp(cmd, "get") == 0 && n == 2)                  remote = a[0];
    else if (strcmp(cmd, "put") == 0 && n == 2)                  remote = a[1];
    else if (strcmp(cmd, "mkdir") == 0 && n == 1 && !autorename) remote = a[0];
    else if (is_auth && argc == 2)                               remote = "";
    else return usage();

    /* Dropbox API ではルートは空文字（put では末尾 / がフォルダ指定になるため残す） */
    if (strcmp(remote, "/") == 0 && strcmp(cmd, "put") != 0) remote = "";
    if (*remote && remote[0] != '/') {
        fprintf(stderr, "エラー: Dropboxのパスは / で始めてください（例: /Photos）\n");
        return 1;
    }

    if (!cainfo || !*cainfo) cainfo = DEFAULT_CAINFO;
    if (strcmp(cmd, "authtest") == 0 && pkce_selftest() != 0) return 2;
    if (!use_dev && !DBX_APP_KEY[0]) {
        fprintf(stderr, "エラー: App key が設定されていません（src/core/app_key.h）\n");
        return 1;
    }
    if (use_dev) {
        tok = dev_token_load(err, sizeof err);
        if (!tok) {
            fprintf(stderr, "エラー: %s\n", err);
            return 1;
        }
    } else if (!is_login) {
        rt = token_store_load(&ks);
        if (!rt) {
            fprintf(stderr, "エラー: %s（%d）\n", token_store_message(ks), ks);
            return 1;
        }
    }
    if (dbx_global_init() != 0) {
        fprintf(stderr, "エラー: 通信ライブラリを初期化できません\n");
        dev_token_free(tok);
        dbx_secure_free(rt);
        return 1;
    }
    c = dbx_new(tok, cainfo);
    if (c && rt && dbx_set_refresh(c, DBX_APP_KEY, rt) != 0) {
        dbx_free(c);
        c = NULL;
    }
    dev_token_free(tok);  /* ctx 内にコピー済み。元の文字列はすぐ消去 */
    dbx_secure_free(rt);
    if (!c) {
        fprintf(stderr, "エラー: 初期化に失敗しました\n");
        dbx_global_cleanup();
        return 1;
    }

    /* Control+C は転送を安全に中止する（一時ファイルを片付けてから終了） */
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_sigint;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    if      (strcmp(cmd, "ls") == 0)    rc = cmd_ls(c, remote);
    else if (strcmp(cmd, "get") == 0)   rc = cmd_get(c, remote, a[1], autorename);
    else if (strcmp(cmd, "put") == 0)   rc = cmd_put(c, a[0], remote, autorename);
    else if (strcmp(cmd, "mkdir") == 0) rc = cmd_mkdir(c, remote);
    else if (is_login)                  rc = cmd_login(c);
    else if (strcmp(cmd, "logout") == 0) rc = cmd_logout(c);
    else if (strcmp(cmd, "status") == 0) rc = cmd_status(c);
    else                                rc = cmd_authtest(c);

    dbx_free(c);
    dbx_global_cleanup();
    return rc;
}
