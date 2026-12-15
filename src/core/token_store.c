/*
 * token_store.c - リフレッシュトークンの保存（Mac OS X の Keychain）
 */
#include "token_store.h"

#include <CoreServices/CoreServices.h>
#include <Security/Security.h>
#include <stdlib.h>
#include <string.h>

const char *token_store_service = "AquaCloudDisk";
static const char ACCOUNT[] = "Dropbox";

static OSStatus find(UInt32 *len, void **data, SecKeychainItemRef *item)
{
    /* 保存先と同じデフォルトのキーチェーンを先に見る。検索対象に入っていない場合や、
     * 別のキーチェーンに古い項目が残っている場合に、保存したものを読めなくなるのを防ぐ */
    SecKeychainRef def = NULL;
    OSStatus s = SecKeychainCopyDefault(&def);
    if (s == noErr) {
        s = SecKeychainFindGenericPassword(def, strlen(token_store_service), token_store_service,
                                           strlen(ACCOUNT), ACCOUNT, len, data, item);
        CFRelease(def);
        if (s != errSecItemNotFound) return s;
    }
    return SecKeychainFindGenericPassword(NULL, strlen(token_store_service), token_store_service,
                                          strlen(ACCOUNT), ACCOUNT, len, data, item);
}

int token_store_available(void)
{
    SecKeychainStatus s = 0;
    return SecKeychainGetStatus(NULL, &s) == noErr && (s & kSecUnlockStateStatus);
}

int token_store_exists(void)
{
    return find(NULL, NULL, NULL) == noErr;
}

static OSStatus add(const char *token)
{
    return SecKeychainAddGenericPassword(NULL, strlen(token_store_service), token_store_service,
                                         strlen(ACCOUNT), ACCOUNT, strlen(token), token, NULL);
}

int token_store_save(const char *token)
{
    SecKeychainItemRef item = NULL;
    OSStatus s = add(token);
    if (s == errSecDuplicateItem && (s = find(NULL, NULL, &item)) == noErr) {
        /* 以前の版が作った項目には、このアプリの読み出しが許可されていないことがある。
         * 作り直せば、このアプリの項目になる。消せないときだけ中身を書き換える */
        if (SecKeychainItemDelete(item) == noErr)
            s = add(token);
        else
            s = SecKeychainItemModifyAttributesAndData(item, NULL, strlen(token), token);
        CFRelease(item);
    }
    return (int)s;
}

int token_store_verify(const char *token)
{
    int s;
    char *got = token_store_load(&s);
    if (!got) return s;
    s = strcmp(got, token) == 0 ? 0 : TOKEN_STORE_MISMATCH;
    memset(got, 0, strlen(got));
    free(got);
    return s;
}

char *token_store_load(int *status)
{
    UInt32 len = 0;
    void *data = NULL;
    char *out = NULL;
    OSStatus s = find(&len, &data, NULL);
    if (s == noErr) {
        out = (char *)malloc(len + 1);
        if (out) {
            memcpy(out, data, len);
            out[len] = '\0';
        } else {
            s = memFullErr;
        }
        memset(data, 0, len);
        SecKeychainItemFreeContent(NULL, data);
    }
    *status = (int)s;
    return out;
}

int token_store_delete(void)
{
    SecKeychainItemRef item = NULL;
    OSStatus s = find(NULL, NULL, &item);
    if (s == noErr) {
        s = SecKeychainItemDelete(item);
        CFRelease(item);
    }
    return (int)s;
}

const char *token_store_message(int status)
{
    switch (status) {
    case 0:                           return "成功";
    case errSecItemNotFound:          return "接続情報がありません。aqc login で接続してください";
    case errSecInteractionNotAllowed: return "Keychainがロックされています（SSHでは security unlock-keychain を実行してください）";
    case errSecAuthFailed:            return "Keychainの使用が許可されませんでした";
    case userCanceledErr:             return "Keychainの使用がキャンセルされました";
    }
    return "Keychainのエラーです";
}
