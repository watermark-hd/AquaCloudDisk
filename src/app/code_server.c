/* code_server.c - 認可コードを LAN 内の端末から受け取る、小さな HTTP サーバー */
#include "code_server.h"

#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <openssl/rand.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#define PORT         48123   /* ファイアウォールで許可しやすいよう固定。使用中なら空きポート */
#define MAX_CLIENTS  8
#define MAX_REQUEST  8192
#define MAX_CODE     256
#define IDLE_SECONDS 10

typedef struct {
    int    fd;               /* -1 は空き */
    time_t since;
    size_t len;
    char   buf[MAX_REQUEST + 1];
} client;

struct code_server {
    int            lfd, stop[2];
    pthread_t      thread;
    char           path[40];  /* "/" + 乱数 32 文字 */
    char          *text[6];
    code_server_cb cb;
    void          *user;
    client         c[MAX_CLIENTS];
};

/* 家庭や職場の LAN で使われるアドレスか */
static int is_private(unsigned long a)
{
    return (a >> 24) == 10 || (a >> 20) == 0xAC1 || (a >> 16) == 0xC0A8;
}

int code_server_address(char *out, unsigned outlen)
{
    struct ifaddrs *list, *i;
    int found = -1;
    if (getifaddrs(&list) != 0) return -1;
    for (i = list; i && found != 0; i = i->ifa_next) {
        struct sockaddr_in *a = (struct sockaddr_in *)i->ifa_addr;
        if (!a || a->sin_family != AF_INET) continue;
        if (!(i->ifa_flags & IFF_UP) || (i->ifa_flags & (IFF_LOOPBACK | IFF_POINTOPOINT))) continue;
        if (!is_private(ntohl(a->sin_addr.s_addr))) continue;
        if (inet_ntop(AF_INET, &a->sin_addr, out, outlen)) found = 0;
    }
    freeifaddrs(list);
    return found;
}

static void drop(client *c)
{
    if (c->fd >= 0) close(c->fd);
    memset(c, 0, sizeof *c);  /* コードが残らないように消す */
    c->fd = -1;
}

static void reply(int fd, const char *status, const char *body)
{
    char head[512];
    size_t n, off = 0, len = strlen(body);
    n = (size_t)snprintf(head, sizeof head,
        "HTTP/1.1 %s\r\nContent-Type: text/html; charset=utf-8\r\nContent-Length: %lu\r\n"
        "Cache-Control: no-store\r\nReferrer-Policy: no-referrer\r\nX-Content-Type-Options: nosniff\r\n"
        "Content-Security-Policy: default-src 'none'; style-src 'unsafe-inline'; form-action 'self'\r\n"
        "Connection: close\r\n\r\n", status, (unsigned long)len);
    /* 応答は小さく送信バッファに収まるため、待たずに書き切れる */
    if (write(fd, head, n) != (ssize_t)n) return;
    while (off < len) {
        ssize_t w = write(fd, body + off, len - off);
        if (w <= 0) return;
        off += (size_t)w;
    }
    shutdown(fd, SHUT_WR);
}

static void page(code_server *s, int fd, const char *status, const char *message, int form)
{
    char b[4096], f[1024] = "";
    if (form)
        snprintf(f, sizeof f,
            "<form method=\"post\" action=\"%s\"><textarea name=\"code\" rows=\"3\" autocomplete=\"off\" "
            "autocapitalize=\"off\" autocorrect=\"off\" spellcheck=\"false\" placeholder=\"%s\"></textarea>"
            "<button>%s</button></form>", s->path, s->text[5], s->text[2]);
    snprintf(b, sizeof b,
        "<!DOCTYPE html><html><head><meta charset=\"utf-8\">"
        "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\"><title>%s</title><style>"
        "body{font:17px -apple-system,sans-serif;margin:32px 20px;color:#222;background:#fff}"
        "h1{font-size:22px}textarea{width:100%%;box-sizing:border-box;font:17px monospace;padding:12px;"
        /* 入力欄だと一目で分かるよう、濃い枠と薄い青の地にする */
        "border:3px solid #2a6bc7;border-radius:8px;background:#eef5ff;color:#000;-webkit-appearance:none}"
        "textarea::placeholder{color:#4a5a70;font-family:-apple-system,sans-serif}"
        "button{width:100%%;margin-top:14px;padding:14px;font-size:18px;border:0;border-radius:8px;"
        "background:#2a6bc7;color:#fff}</style></head><body><h1>%s</h1><p>%s</p>%s</body></html>",
        s->text[0], s->text[0], message, f);
    reply(fd, status, b);
}

static int hexval(int c)
{
    if (c >= '0' && c <= '9') return c - '0';
    c = tolower(c);
    return c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

/* "code=..." を取り出す。空白と改行は除く。URL で使う文字以外があれば失敗 */
static int parse_code(const char *body, char *out)
{
    size_t n = 0;
    if (strncmp(body, "code=", 5) != 0) return -1;
    for (body += 5; *body && *body != '&'; body++) {
        int ch = (unsigned char)*body;
        if (ch == '+') ch = ' ';
        else if (ch == '%') {
            int h = hexval((unsigned char)body[1]), l = h < 0 ? -1 : hexval((unsigned char)body[2]);
            if (l < 0) return -1;
            ch = h * 16 + l;
            body += 2;
        }
        if (ch == ' ' || ch == '\r' || ch == '\n' || ch == '\t') continue;
        if (ch >= 0x80 || !(isalnum(ch) || strchr("-._~", ch)) || ch == 0 || n >= MAX_CODE) return -1;
        out[n++] = (char)ch;
    }
    out[n] = '\0';
    return n > 0 ? 0 : -1;
}

/* 要求がそろっていれば処理して 1、まだなら 0、捨てるべきなら -1 を返す */
static int handle(code_server *s, client *c)
{
    char *end = strstr(c->buf, "\r\n\r\n"), *p, *line;
    char method[8], path[64], code[MAX_CODE + 1];
    long need = 0;

    if (!end) return c->len >= MAX_REQUEST ? -1 : 0;
    if (sscanf(c->buf, "%7s %63s", method, path) != 2) return -1;
    if (strcmp(path, s->path) != 0) {
        reply(c->fd, "404 Not Found", "404");
        return 1;
    }
    if (strcmp(method, "GET") == 0) {
        page(s, c->fd, "200 OK", s->text[1], 1);
        return 1;
    }
    if (strcmp(method, "POST") != 0) {
        reply(c->fd, "405 Method Not Allowed", "405");
        return 1;
    }
    for (line = strstr(c->buf, "\r\n"); line && line < end; line = strstr(line + 2, "\r\n"))
        if (strncasecmp(line + 2, "Content-Length:", 15) == 0) need = strtol(line + 17, NULL, 10);
    p = end + 4;
    if (need <= 0 || need > MAX_REQUEST - (p - c->buf)) return -1;
    if ((long)(c->len - (size_t)(p - c->buf)) < need) return 0;
    p[need] = '\0';
    if (parse_code(p, code) != 0) {
        page(s, c->fd, "400 Bad Request", s->text[4], 1);
        return 1;
    }
    page(s, c->fd, "200 OK", s->text[3], 0);
    s->cb(code, s->user);
    memset(code, 0, sizeof code);
    return 1;
}

static void *run(void *arg)
{
    code_server *s = (code_server *)arg;
    for (;;) {
        fd_set r;
        struct timeval tv = { 2, 0 };
        int i, max = s->lfd > s->stop[0] ? s->lfd : s->stop[0], active = 0;
        FD_ZERO(&r);
        FD_SET(s->lfd, &r);
        FD_SET(s->stop[0], &r);
        for (i = 0; i < MAX_CLIENTS; i++)
            if (s->c[i].fd >= 0) {
                FD_SET(s->c[i].fd, &r);
                if (s->c[i].fd > max) max = s->c[i].fd;
                active = 1;
            }
        /* 接続が無い間は時間制限なしで眠る */
        if (select(max + 1, &r, NULL, NULL, active ? &tv : NULL) < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (FD_ISSET(s->stop[0], &r)) break;
        for (i = 0; i < MAX_CLIENTS; i++) {
            client *c = &s->c[i];
            if (c->fd < 0) continue;
            if (FD_ISSET(c->fd, &r)) {
                ssize_t n = read(c->fd, c->buf + c->len, MAX_REQUEST - c->len);
                if (n <= 0) {
                    drop(c);
                    continue;
                }
                c->len += (size_t)n;
                c->buf[c->len] = '\0';
                if (handle(s, c) != 0 || c->len >= MAX_REQUEST) drop(c);
            } else if (time(NULL) - c->since > IDLE_SECONDS) {
                drop(c);
            }
        }
        if (FD_ISSET(s->lfd, &r)) {
            int fd = accept(s->lfd, NULL, NULL), one = 1;
            for (i = 0; fd >= 0 && i < MAX_CLIENTS && s->c[i].fd >= 0; i++) ;
            if (fd >= 0 && i < MAX_CLIENTS && fd < FD_SETSIZE) {
                /* 相手が先に切っても、アプリごと終了しないようにする */
                setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
                fcntl(fd, F_SETFL, O_NONBLOCK);
                s->c[i].fd = fd;
                s->c[i].since = time(NULL);
            } else if (fd >= 0) {
                close(fd);
            }
        }
    }
    return NULL;
}

static void destroy(code_server *s)
{
    int i;
    for (i = 0; i < MAX_CLIENTS; i++) drop(&s->c[i]);
    for (i = 0; i < 6; i++) free(s->text[i]);
    if (s->lfd >= 0) close(s->lfd);
    if (s->stop[0] >= 0) close(s->stop[0]);
    if (s->stop[1] >= 0) close(s->stop[1]);
    free(s);
}

code_server *code_server_start(const char *addr, const code_server_text *t,
                               code_server_cb cb, void *user, char *url, unsigned urllen)
{
    code_server *s = (code_server *)calloc(1, sizeof *s);
    struct sockaddr_in a;
    socklen_t al = sizeof a;
    unsigned char rnd[16];
    int i, one = 1;

    if (!s) return NULL;
    s->lfd = s->stop[0] = s->stop[1] = -1;
    for (i = 0; i < MAX_CLIENTS; i++) s->c[i].fd = -1;
    s->cb = cb;
    s->user = user;
    s->text[0] = strdup(t->title);
    s->text[1] = strdup(t->instruction);
    s->text[2] = strdup(t->button);
    s->text[3] = strdup(t->done);
    s->text[4] = strdup(t->invalid);
    s->text[5] = strdup(t->placeholder);
    if (!s->text[0] || !s->text[1] || !s->text[2] || !s->text[3] || !s->text[4] || !s->text[5]) goto fail;
    if (RAND_bytes(rnd, sizeof rnd) != 1) goto fail;
    s->path[0] = '/';
    for (i = 0; i < 16; i++) sprintf(s->path + 1 + i * 2, "%02x", rnd[i]);

    memset(&a, 0, sizeof a);
    a.sin_len = sizeof a;
    a.sin_family = AF_INET;
    a.sin_port = htons(PORT);
    if (inet_pton(AF_INET, addr, &a.sin_addr) != 1) goto fail;
    s->lfd = socket(AF_INET, SOCK_STREAM, 0);
    if (s->lfd < 0) goto fail;
    setsockopt(s->lfd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    if (bind(s->lfd, (struct sockaddr *)&a, sizeof a) != 0) {
        a.sin_port = 0;
        if (bind(s->lfd, (struct sockaddr *)&a, sizeof a) != 0) goto fail;
    }
    /* 接続直後に相手が切っても accept で止まらないようにする */
    fcntl(s->lfd, F_SETFL, O_NONBLOCK);
    if (listen(s->lfd, 8) != 0 || getsockname(s->lfd, (struct sockaddr *)&a, &al) != 0) goto fail;
    if (pipe(s->stop) != 0) goto fail;
    snprintf(url, urllen, "http://%s:%d%s", addr, ntohs(a.sin_port), s->path);
    if (pthread_create(&s->thread, NULL, run, s) != 0) goto fail;
    return s;
fail:
    destroy(s);
    return NULL;
}

void code_server_stop(code_server *s)
{
    if (!s) return;
    while (write(s->stop[1], "x", 1) < 0 && errno == EINTR) ;
    pthread_join(s->thread, NULL);
    destroy(s);
}
