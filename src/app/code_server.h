/*
 * code_server.h - 認可コードを LAN 内の端末から受け取る、小さな HTTP サーバー
 *
 * 接続シートで 2 つ目の QR コードを出している間だけ動かす。
 * 通信は暗号化されないが、認可コードは code_verifier（この Mac のメモリ内）が
 * なければ使えない。URL に乱数を含め、それを知らない要求はすべて 404 にする。
 * Dropbox の認可 URL はこのページに載せない（code_challenge を知られると、
 * 別のアカウントのコードを送り込まれる恐れがあるため）。
 */
#ifndef CODE_SERVER_H
#define CODE_SERVER_H

typedef struct code_server code_server;

/* ページの文言（UTF-8、HTML の特殊文字を含まないこと） */
typedef struct {
    const char *title, *instruction, *button, *done, *invalid, *placeholder;
} code_server_text;

/* コードを受け取ったときに、サーバーのスレッドから呼ばれる */
typedef void (*code_server_cb)(const char *code, void *user);

/* LAN の IPv4 アドレスを得る。無ければ -1 */
int code_server_address(char *out, unsigned outlen);

/* 開始する。失敗なら NULL。url に QR コード用の URL を書く */
code_server *code_server_start(const char *addr, const code_server_text *t,
                               code_server_cb cb, void *user, char *url, unsigned urllen);
/* 停止する。戻った後はコールバックは呼ばれない */
void code_server_stop(code_server *s);

#endif
