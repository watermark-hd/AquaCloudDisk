/*
 * dbx_oauth.c - OAuth 2.0 Authorization Code + PKCE
 */
#include "dbx_oauth.h"
#include "cJSON.h"

#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* 32 バイトを base64url（パディングなし、43 文字）にする */
static void b64url32(const unsigned char in[32], char out[44])
{
    unsigned char tmp[48];
    int i;
    EVP_EncodeBlock(tmp, in, 32); /* 44 文字。最後は '=' */
    for (i = 0; i < 43; i++)
        out[i] = tmp[i] == '+' ? '-' : tmp[i] == '/' ? '_' : (char)tmp[i];
    out[43] = '\0';
    OPENSSL_cleanse(tmp, sizeof tmp);
}

void dbx_pkce_challenge(dbx_pkce *p)
{
    unsigned char d[EVP_MAX_MD_SIZE];
    unsigned int n = 0;
    EVP_Digest(p->verifier, strlen(p->verifier), d, &n, EVP_sha256(), NULL);
    b64url32(d, p->challenge);
}

int dbx_pkce_new(dbx_pkce *p)
{
    unsigned char r[32];
    if (RAND_bytes(r, sizeof r) != 1) return -1;
    b64url32(r, p->verifier);
    OPENSSL_cleanse(r, sizeof r);
    dbx_pkce_challenge(p);
    return 0;
}

void dbx_pkce_clear(dbx_pkce *p)
{
    OPENSSL_cleanse(p, sizeof *p);
}

void dbx_authorize_url(const char *app_key, const dbx_pkce *p, char *out, size_t outlen)
{
    snprintf(out, outlen,
             "https://www.dropbox.com/oauth2/authorize?client_id=%s&response_type=code"
             "&code_challenge=%s&code_challenge_method=S256&token_access_type=offline",
             app_key, p->challenge);
}

dbx_status dbx_exchange_code(dbx_ctx *c, const char *app_key, const char *code,
                             const dbx_pkce *p, char **refresh_token, dbx_resp *err)
{
    char *ec = dbx_urlencode(code), *form;
    size_t n = (ec ? strlen(ec) : 0) + strlen(app_key) + 256;
    dbx_status st;
    cJSON *j, *at, *rt, *ex;

    *refresh_token = NULL;
    memset(err, 0, sizeof *err);
    form = (char *)malloc(n);
    if (!ec || !form) {
        free(form);
        dbx_secure_free(ec);
        return DBX_ERR_INTERNAL;
    }
    snprintf(form, n, "grant_type=authorization_code&code=%s&code_verifier=%s&client_id=%s",
             ec, p->verifier, app_key);
    st = dbx_token_request(c, form, err);
    OPENSSL_cleanse(form, n);
    free(form);
    dbx_secure_free(ec);
    if (st != DBX_OK) return st;

    j  = cJSON_Parse(err->body);
    at = cJSON_GetObjectItemCaseSensitive(j, "access_token");
    rt = cJSON_GetObjectItemCaseSensitive(j, "refresh_token");
    ex = cJSON_GetObjectItemCaseSensitive(j, "expires_in");
    if (!cJSON_IsString(at) || !cJSON_IsString(rt)) {
        st = DBX_ERR_RESPONSE;
    } else {
        *refresh_token = strdup(rt->valuestring);
        if (!*refresh_token ||
            dbx_set_access_token(c, at->valuestring,
                                 cJSON_IsNumber(ex) ? (long)ex->valuedouble : 0) != 0 ||
            dbx_set_refresh(c, app_key, *refresh_token) != 0)
            st = DBX_ERR_INTERNAL;
    }
    if (cJSON_IsString(at)) OPENSSL_cleanse(at->valuestring, strlen(at->valuestring));
    if (cJSON_IsString(rt)) OPENSSL_cleanse(rt->valuestring, strlen(rt->valuestring));
    cJSON_Delete(j);
    dbx_resp_free(err); /* 本文のトークンも消去される */
    return st;
}

dbx_status dbx_revoke(dbx_ctx *c, dbx_resp *err)
{
    return dbx_rpc(c, "/2/auth/token/revoke", NULL, 0, err);
}
