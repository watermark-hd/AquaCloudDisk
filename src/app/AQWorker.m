/* AQWorker.m - 通信専用スレッド */
#import "AQWorker.h"
#import "AQEntry.h"
#include "app_key.h"
#include "dbx_transfer.h"
#include "token_store.h"
#include <sys/time.h>

NSString *AQErrorKey   = @"error";
NSString *AQWarningKey = @"warning";

/* 前回つないだまま終了したか。接続情報が消えていたときに、初回の起動と区別する */
static NSString *SavedKey = @"SavedLogin";

NSString *AQStatusKey  = @"status";
NSString *AQPathKey    = @"path";
NSString *AQEntriesKey = @"entries";

enum { QUEUE_EMPTY = 0, QUEUE_READY = 1 };

#define LIST_PAGE 500

/* 表示用のエラー文。文言は Localizable.strings の "err.番号" */
static NSString *error_text(dbx_status st, const dbx_resp *r)
{
    NSString *key = [NSString stringWithFormat:@"err.%d", (int)st];
    NSString *msg = NSLocalizedString(key, nil);
    if (r && r->detail[0]) {
        NSString *d = [NSString stringWithUTF8String:r->detail];
        /* 詳細文の原文は日本語。「文: OS のエラー」の形なら前半だけを訳す。訳が無ければ原文のまま */
        NSRange sep = d ? [d rangeOfString:@": "] : NSMakeRange(NSNotFound, 0);
        if (sep.location != NSNotFound)
            d = [NSLocalizedString([d substringToIndex:sep.location], nil)
                    stringByAppendingString:[d substringFromIndex:sep.location]];
        else if (d)
            d = NSLocalizedString(d, nil);
        if (d) msg = [NSString stringWithFormat:@"%@ (%@)", msg, d];
    }
    return msg;
}

/* 個数を含む文。英語では 1 個のときだけ形が変わるため、"キー.one" を使い分ける */
NSString *AQCountText(NSString *key, int n)
{
    if (n == 1) return NSLocalizedString([key stringByAppendingString:@".one"], nil);
    return [NSString stringWithFormat:NSLocalizedString(key, nil), n];
}

static NSString *keychain_text(int ks)
{
    return [NSString stringWithFormat:NSLocalizedString(@"keychain.error", nil), ks];
}

static NSMutableDictionary *error_result(dbx_status st, NSString *text)
{
    return [NSMutableDictionary dictionaryWithObjectsAndKeys:
            [NSNumber numberWithInt:st], AQStatusKey, text, AQErrorKey, nil];
}

@implementation AQWorker

- (id)initWithDelegate:(id)d caPath:(NSString *)ca
{
    if ((self = [super init])) {
        delegate = d;
        caPath = [ca copy];
        queue = [[NSMutableArray alloc] init];
        lock = [[NSConditionLock alloc] initWithCondition:QUEUE_EMPTY];
        dbx_global_init();
        [NSThread detachNewThreadSelector:@selector(threadMain:) toTarget:self withObject:nil];
    }
    return self;
}

/* アプリの終了まで動き続けるため dealloc は不要 */

- (void)enqueue:(SEL)sel with:(NSDictionary *)arg
{
    [lock lock];
    [queue addObject:[NSArray arrayWithObjects:NSStringFromSelector(sel), arg, nil]];
    [lock unlockWithCondition:QUEUE_READY];
}

- (void)threadMain:(id)unused
{
    for (;;) {
        NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
        NSArray *job;
        [lock lockWhenCondition:QUEUE_READY];
        job = [[queue objectAtIndex:0] retain];
        [queue removeObjectAtIndex:0];
        [lock unlockWithCondition:[queue count] ? QUEUE_READY : QUEUE_EMPTY];
        [self performSelector:NSSelectorFromString([job objectAtIndex:0])
                   withObject:([job count] > 1 ? [job objectAtIndex:1] : nil)];
        [job release];
        [pool release];
    }
}

- (void)reply:(SEL)sel with:(id)result
{
    [delegate performSelectorOnMainThread:sel withObject:result waitUntilDone:NO];
}

/* ---- メインスレッドから呼ぶ ---- */

- (void)loadSession { [self enqueue:@selector(doLoad:) with:nil]; }
- (void)logout      { [self enqueue:@selector(doLogout:) with:nil]; }

- (void)loginWithCode:(NSString *)code pkce:(const dbx_pkce *)pkce
{
    [self enqueue:@selector(doLogin:) with:
        [NSDictionary dictionaryWithObjectsAndKeys:code, @"code",
            [NSData dataWithBytes:pkce length:sizeof *pkce], @"pkce", nil]];
}

- (void)listPath:(NSString *)path
{
    listGeneration++;
    [self enqueue:@selector(doList:) with:
        [NSDictionary dictionaryWithObjectsAndKeys:path, AQPathKey,
            [NSNumber numberWithInt:listGeneration], @"gen", nil]];
}

- (void)createFolder:(NSString *)path
{
    [self enqueue:@selector(doCreate:) with:[NSDictionary dictionaryWithObject:path forKey:AQPathKey]];
}

- (void)transfer:(NSDictionary *)item upload:(BOOL)up target:(id)target
{
    NSMutableDictionary *d = [NSMutableDictionary dictionaryWithDictionary:item];
    [d setObject:[NSNumber numberWithBool:up] forKey:@"upload"];
    [d setObject:target forKey:@"target"];
    transferCancel = 0;
    [self enqueue:@selector(doTransfer:) with:d];
}

- (void)cancelTransfer { transferCancel = 1; }

- (void)deleteEntries:(NSArray *)list
{
    transferCancel = 0;
    [self enqueue:@selector(doDelete:) with:[NSDictionary dictionaryWithObject:list forKey:AQEntriesKey]];
}

- (int)transferCancel  { return transferCancel; }

#ifdef AQC_UI_TEST
- (void)useDummyToken { ctx = dbx_new("sl.DUMMY", [caPath fileSystemRepresentation]); }
#endif

/* ---- 以下は通信スレッドで動く ---- */

- (void)doCreate:(NSDictionary *)arg
{
    NSString *path = [arg objectForKey:AQPathKey];
    NSMutableDictionary *r;
    dbx_meta m;
    dbx_resp er;
    char *nfc = dbx_to_nfc([path UTF8String]);
    dbx_status st = ctx ? DBX_ERR_INTERNAL : DBX_ERR_AUTH;
    memset(&er, 0, sizeof er);
    if (nfc && ctx) st = dbx_create_folder(ctx, nfc, &m, &er);
    free(nfc);
    if (st == DBX_ERR_CONFLICT && strstr(er.detail, "conflict")) {
        st = DBX_ERR_EXISTS;
        er.detail[0] = '\0';
    }
    if (st == DBX_OK)
        r = [NSMutableDictionary dictionaryWithObject:[NSString stringWithUTF8String:m.name] forKey:@"name"];
    else
        r = error_result(st, error_text(st, &er));
    dbx_resp_free(&er);
    [self reply:@selector(workerDidCreateFolder:) with:r];
}

- (void)doDelete:(NSDictionary *)arg
{
    NSArray *list = [arg objectForKey:AQEntriesKey];
    NSMutableArray *failures = [NSMutableArray array];
    NSMutableDictionary *r = [NSMutableDictionary dictionary];
    unsigned i, n = [list count];
    int done = 0;

    for (i = 0; i < n && !transferCancel; i++) {
        NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
        AQEntry *e = [list objectAtIndex:i];
        NSString *why;
        dbx_resp er;
        dbx_status st = ctx ? DBX_ERR_INTERNAL : DBX_ERR_AUTH;
        memset(&er, 0, sizeof er);
        if (ctx && ![e isFolder])
            st = dbx_delete_file(ctx, [[e path] UTF8String], [[e rev] UTF8String], &er);
        if (st == DBX_OK) {
            done++;
        } else {
            if (st == DBX_ERR_CONFLICT && strstr(er.detail, "conflict"))
                why = NSLocalizedString(@"delete.changed", nil);
            else if (st == DBX_ERR_UNKNOWN_RESULT)
                why = NSLocalizedString(@"delete.unknown", nil);
            else
                why = error_text(st, &er);
            [failures addObject:[NSString stringWithFormat:@"%@: %@", [e name], why]];
        }
        dbx_resp_free(&er);
        [self reply:@selector(workerDeleteProgress:) with:[NSNumber numberWithUnsignedInt:i + 1]];
        [pool release];
        if (st == DBX_ERR_AUTH) [r setObject:@"" forKey:@"auth"];
        /* 通信や接続の問題なら、残りも同じ結果になるためやめる */
        if (st == DBX_ERR_AUTH || st == DBX_ERR_NETWORK || st == DBX_ERR_TIMEOUT ||
            st == DBX_ERR_TLS || st == DBX_ERR_UNKNOWN_RESULT) {
            i++;
            break;
        }
    }
    if (i < n) {
        if ([failures count])
            [failures addObject:AQCountText(@"delete.remaining", (int)(n - i))];
        else
            [r setObject:@"" forKey:@"cancelled"];
    }
    [r setObject:[NSNumber numberWithInt:done] forKey:@"done"];
    [r setObject:failures forKey:@"failures"];
    [self reply:@selector(workerDidDelete:) with:r];
}

typedef struct {
    AQWorker *worker;
    id        target;
    double    last, awake;
} progress_ctx;

static int on_progress(void *user, double now, double total)
{
    progress_ctx *p = (progress_ctx *)user;
    struct timeval tv;
    double t;
    if ([p->worker transferCancel]) return 1;
    if (total == 0) return 0; /* 負なら再接続を待っている（AQTransfer が表示する） */
    gettimeofday(&tv, NULL);
    t = tv.tv_sec + tv.tv_usec / 1e6;
    /* 画面の更新は 1 秒に 3 回まで（描画の負荷を抑える）。時計が戻った場合も止まらないようにする */
    if (t - p->last < 0.33 && t >= p->last) return 0;
    p->last = t;
    /* 長い転送の途中で、操作が無いための自動スリープに入らないようにする（20 秒ごと） */
    if (t - p->awake > 20 || t < p->awake) {
        p->awake = t;
        UpdateSystemActivity(IdleActivity);
    }
    {
        NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
        [p->target performSelectorOnMainThread:@selector(transferProgress:)
            withObject:[NSArray arrayWithObjects:[NSNumber numberWithDouble:now],
                        [NSNumber numberWithDouble:total], nil]
            waitUntilDone:NO];
        [pool release];
    }
    return 0;
}

- (void)doTransfer:(NSDictionary *)arg
{
    NSString *src = [arg objectForKey:@"src"], *dst = [arg objectForKey:@"dst"];
    int conflict = [[arg objectForKey:@"conflict"] intValue]; /* 未設定なら 0＝DBX_CONFLICT_STOP */
    BOOL isDir = NO;
    char final[DBX_PATH_MAX];
    progress_ctx p;
    dbx_meta m;
    dbx_resp er;
    dbx_status st;

    p.worker = self;
    p.target = [arg objectForKey:@"target"];
    if ([[arg objectForKey:@"upload"] boolValue] &&
        [[NSFileManager defaultManager] fileExistsAtPath:src isDirectory:&isDir] && isDir) {
        [p.target performSelectorOnMainThread:@selector(transferDone:)
            withObject:error_result(DBX_ERR_LOCAL_IO, NSLocalizedString(@"transfer.nofolder", nil))
            waitUntilDone:NO];
        return;
    }
    p.last = p.awake = 0;
    memset(&er, 0, sizeof er);
    if (!ctx)
        st = DBX_ERR_AUTH;
    else if ([[arg objectForKey:@"upload"] boolValue])
        st = dbx_upload_file(ctx, [src fileSystemRepresentation], [dst UTF8String], conflict, on_progress, &p, &m, &er);
    else
        st = dbx_download_file(ctx, [src UTF8String], [dst fileSystemRepresentation], conflict, on_progress, &p, final, &m, &er);
    [p.target performSelectorOnMainThread:@selector(transferDone:)
        withObject:(st == DBX_OK ? [NSMutableDictionary dictionary] : error_result(st, error_text(st, &er)))
        waitUntilDone:NO];
    dbx_resp_free(&er);
}

- (void)replaceContext:(dbx_ctx *)c
{
    dbx_free(ctx);
    ctx = c;
}

- (void)doLoad:(NSDictionary *)arg
{
    int ks = 0;
    char *rt = token_store_load(&ks);
    dbx_ctx *c;
    if (!rt) {
        NSMutableDictionary *r = error_result(DBX_ERR_AUTH,
            ks == TOKEN_STORE_NOT_FOUND ? NSLocalizedString(@"status.disconnected", nil) : keychain_text(ks));
        /* 初めての起動でなければ、読めなかった理由を接続画面に出す */
        if (ks != TOKEN_STORE_NOT_FOUND)
            [r setObject:[NSString stringWithFormat:NSLocalizedString(@"login.saved.unreadable", nil), ks] forKey:AQWarningKey];
        else if ([[NSUserDefaults standardUserDefaults] boolForKey:SavedKey])
            [r setObject:[NSString stringWithFormat:NSLocalizedString(@"login.saved.missing", nil), ks] forKey:AQWarningKey];
        [self reply:@selector(workerDidLoadSession:) with:r];
        return;
    }
    c = dbx_new(NULL, [caPath fileSystemRepresentation]);
    if (c && dbx_set_refresh(c, DBX_APP_KEY, rt) != 0) {
        dbx_free(c);
        c = NULL;
    }
    dbx_secure_free(rt);
    [self replaceContext:c];
    [self reply:@selector(workerDidLoadSession:) with:
        c ? [NSMutableDictionary dictionary] : error_result(DBX_ERR_INTERNAL, error_text(DBX_ERR_INTERNAL, NULL))];
}

- (void)doLogin:(NSDictionary *)arg
{
    dbx_pkce pkce;
    char *rt = NULL;
    dbx_resp er;
    dbx_status st;
    int ks;
    dbx_ctx *c = dbx_new(NULL, [caPath fileSystemRepresentation]);
    NSMutableDictionary *r;

    if (!c) {
        [self reply:@selector(workerDidLogin:) with:
            error_result(DBX_ERR_INTERNAL, error_text(DBX_ERR_INTERNAL, NULL))];
        return;
    }
    [[arg objectForKey:@"pkce"] getBytes:&pkce length:sizeof pkce];
    st = dbx_exchange_code(c, DBX_APP_KEY, [[arg objectForKey:@"code"] UTF8String], &pkce, &rt, &er);
    dbx_pkce_clear(&pkce);
    if (st != DBX_OK) {
        r = error_result(st, st == DBX_ERR_AUTH ? NSLocalizedString(@"login.badcode", nil) : error_text(st, &er));
        dbx_resp_free(&er);
        dbx_secure_free(rt);
        dbx_free(c);
        [self reply:@selector(workerDidLogin:) with:r];
        return;
    }
    ks = token_store_save(rt);
    r = [NSMutableDictionary dictionary];
    if (ks == 0) {
        /* 次の起動で読めるかを、ここで確かめる。読めなくても、今回の接続はそのまま使える */
        int v = token_store_verify(rt);
        if (v != 0) {
            token_store_delete();
            [r setObject:[NSString stringWithFormat:NSLocalizedString(@"login.notsaved.info", nil), v] forKey:AQWarningKey];
        }
        [[NSUserDefaults standardUserDefaults] setBool:v == 0 forKey:SavedKey];
        [[NSUserDefaults standardUserDefaults] synchronize];
    }
    dbx_secure_free(rt);
    if (ks != 0) {
        /* 安全に保存できないなら保持しない（仕様書 4章） */
        NSString *t = keychain_text(ks);
        if (dbx_revoke(c, &er) != DBX_OK)
            t = [NSString stringWithFormat:@"%@ %@", t, NSLocalizedString(@"logout.manual", nil)];
        dbx_resp_free(&er);
        dbx_free(c);
        [self reply:@selector(workerDidLogin:) with:error_result(DBX_ERR_LOCAL_IO, t)];
        return;
    }
    [self replaceContext:c];
    [self reply:@selector(workerDidLogin:) with:r];
}

- (void)doLogout:(NSDictionary *)arg
{
    dbx_resp er;
    dbx_status st = DBX_OK;
    int ks;
    NSMutableDictionary *r = [NSMutableDictionary dictionary];
    if (ctx) {
        st = dbx_revoke(ctx, &er);
        dbx_resp_free(&er);
    }
    ks = token_store_delete();
    [[NSUserDefaults standardUserDefaults] removeObjectForKey:SavedKey];
    [self replaceContext:NULL];
    if (ks != 0 && ks != TOKEN_STORE_NOT_FOUND)
        r = error_result(DBX_ERR_LOCAL_IO, keychain_text(ks));
    else if (st != DBX_OK && st != DBX_ERR_AUTH) /* AUTH は「すでに取り消し済み」 */
        r = error_result(st, NSLocalizedString(@"logout.manual", nil));
    [self reply:@selector(workerDidLogout:) with:r];
}

typedef struct {
    AQWorker       *worker;
    NSMutableArray *entries;
    int             gen;
} list_ctx;

- (int)listGeneration { return listGeneration; }

static int on_entry(const dbx_entry *e, void *user)
{
    list_ctx *l = (list_ctx *)user;
    AQEntry *x = [[AQEntry alloc] initWithEntry:e];
    [l->entries addObject:x];
    [x release];
    if ([l->entries count] % LIST_PAGE == 0)
        [l->worker reply:@selector(workerListCount:) with:[NSNumber numberWithUnsignedInt:[l->entries count]]];
    return [l->worker listGeneration] != l->gen; /* 別のフォルダへ移動したら打ち切る */
}

- (void)doList:(NSDictionary *)arg
{
    NSString *path = [arg objectForKey:AQPathKey];
    list_ctx l;
    dbx_resp er;
    dbx_status st;
    unsigned pages = 0;
    int aborted = 0;
    NSMutableDictionary *r;

    l.worker = self;
    l.entries = [NSMutableArray array];
    l.gen = [[arg objectForKey:@"gen"] intValue];
    if (l.gen != listGeneration) return; /* すでに古い要求 */
    if (!ctx) {
        r = error_result(DBX_ERR_AUTH, NSLocalizedString(@"status.disconnected", nil));
    } else {
        st = dbx_list_folder(ctx, [path UTF8String], LIST_PAGE, on_entry, &l, &pages, &aborted, &er);
        if (l.gen != listGeneration) {
            dbx_resp_free(&er);
            return;
        }
        if (st == DBX_OK)
            r = [NSMutableDictionary dictionaryWithObject:l.entries forKey:AQEntriesKey];
        else
            r = error_result(st, error_text(st, &er));
        dbx_resp_free(&er);
    }
    [r setObject:path forKey:AQPathKey];
    [self reply:@selector(workerDidList:) with:r];
}
@end
