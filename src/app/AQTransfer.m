/* AQTransfer.m - 転送の進行役（メインスレッド） */
#import "AQTransfer.h"
#import "AQEntry.h"
#include "dbx_transfer.h"

#define L(k) NSLocalizedString(k, nil)

@interface AQTransfer (Private)
- (void)startNext;
- (void)finish;
@end

@implementation AQTransfer

- (id)initWithDelegate:(id)d worker:(AQWorker *)w window:(NSWindow *)win
{
    if ((self = [super init])) {
        delegate = d;
        worker = w;
        window = win;
        items = [[NSMutableArray alloc] init];
        failures = [[NSMutableArray alloc] init];
    }
    return self;
}

- (BOOL)active { return total > 0; }

- (void)begin:(NSArray *)list upload:(BOOL)up
{
    if ([self active] || ![list count]) return;
    [items setArray:list];
    [failures removeAllObjects];
    total = [list count];
    done = 0;
    upload = up;
    cancelled = NO;
    [self startNext];
}

- (NSMutableDictionary *)itemFrom:(NSString *)src to:(NSString *)dst name:(NSString *)name
{
    return [NSMutableDictionary dictionaryWithObjectsAndKeys:src, @"src", dst, @"dst", name, @"name", nil];
}

- (void)upload:(NSArray *)files toFolder:(NSString *)remote
{
    NSMutableArray *a = [NSMutableArray array];
    NSString *dst = [remote stringByAppendingString:@"/"]; /* 末尾 / はフォルダ指定 */
    unsigned i;
    for (i = 0; i < [files count]; i++) {
        NSString *f = [files objectAtIndex:i];
        [a addObject:[self itemFrom:f to:dst name:[f lastPathComponent]]];
    }
    [self begin:a upload:YES];
}

- (void)download:(NSArray *)entries toFolder:(NSString *)local
{
    NSMutableArray *a = [NSMutableArray array];
    unsigned i;
    for (i = 0; i < [entries count]; i++) {
        AQEntry *e = [entries objectAtIndex:i];
        [a addObject:[self itemFrom:[e path] to:local name:[e name]]];
    }
    [self begin:a upload:NO];
}

- (void)cancel
{
    if (![self active]) return;
    cancelled = YES;
    [worker cancelTransfer];
    [delegate transferStatus:L(@"transfer.cancelling") fraction:-1];
}

- (void)startNext
{
    if (cancelled || ![items count]) {
        [self finish];
        return;
    }
    [self transferProgress:nil];
    [worker transfer:[items objectAtIndex:0] upload:upload target:self];
}

- (void)finish
{
    int n = done;
    NSArray *f = [[failures copy] autorelease];
    total = 0;
    [items removeAllObjects];
    [delegate transferFinishedUpload:upload done:n cancelled:cancelled failures:f];
}

/* 進捗：[現在のバイト数, 全体のバイト数]。開始時は nil */
- (void)transferProgress:(NSArray *)p
{
    double now = 0, all = 0;
    NSMutableString *s;
    if (![self active] || cancelled || ![items count]) return;
    if (p) {
        now = [[p objectAtIndex:0] doubleValue];
        all = [[p objectAtIndex:1] doubleValue];
    }
    if (all < 0) { /* 切れた所で待っている。進捗バーはそのまま残す */
        [delegate transferWaiting:L(@"transfer.waiting")];
        return;
    }
    s = [NSMutableString stringWithFormat:upload ? L(@"transfer.up") : L(@"transfer.down"),
         [[items objectAtIndex:0] objectForKey:@"name"]];
    if (total > 1) [s appendFormat:L(@"transfer.nth"), total - (int)[items count] + 1, total];
    if (all > 0) [s appendFormat:@"  %.1f / %.1f MB", now / 1048576, all / 1048576];
    [delegate transferStatus:s fraction:all > 0 ? now / all : -1];
}

- (void)next
{
    [items removeObjectAtIndex:0];
    [self startNext];
}

- (void)transferDone:(NSDictionary *)r
{
    NSDictionary *item = [items objectAtIndex:0];
    int st = [[r objectForKey:AQStatusKey] intValue];
    NSString *err = [r objectForKey:AQErrorKey];

    if (!err) {
        done++;
        [self next];
        return;
    }
    if (st == DBX_ERR_CANCELLED || cancelled) {
        cancelled = YES;
        [self finish];
        return;
    }
    if (st == DBX_ERR_EXISTS) {
        [NSApp requestUserAttention:NSInformationalRequest]; /* Finder が前面のときも気づけるように */
        NSAlert *a = [[[NSAlert alloc] init] autorelease];
        [a setMessageText:[NSString stringWithFormat:L(@"exists.title"), [item objectForKey:@"name"]]];
        [a setInformativeText:upload ? L(@"exists.info.up") : L(@"exists.info.down")];
        [a addButtonWithTitle:L(@"exists.keepboth")];
        [a addButtonWithTitle:L(@"exists.skip")];
        [a addButtonWithTitle:L(@"exists.replace")];
        [a addButtonWithTitle:L(@"exists.stop")];
        [a beginSheetModalForWindow:window modalDelegate:self
                     didEndSelector:@selector(existsAlert:code:context:) contextInfo:NULL];
        return;
    }
    [failures addObject:[NSString stringWithFormat:@"%@: %@", [item objectForKey:@"name"], err]];
    if (st == DBX_ERR_AUTH || st == DBX_ERR_NETWORK || st == DBX_ERR_TIMEOUT || st == DBX_ERR_TLS) {
        /* 続けても同じ結果になるため、残りは実行しない */
        if ([items count] > 1)
            [failures addObject:AQCountText(@"transfer.remaining", (int)[items count] - 1)];
        [self finish];
        if (st == DBX_ERR_AUTH) [delegate transferNeedsReconnect];
        return;
    }
    [self next];
}

- (void)existsAlert:(NSAlert *)a code:(NSInteger)code context:(void *)c
{
    [[a window] orderOut:nil];
    /* 既定のボタン（Return キー）は、何も失われない「両方とも残す」 */
    if (code == NSAlertFirstButtonReturn || code == NSAlertThirdButtonReturn) {
        int how = code == NSAlertFirstButtonReturn ? DBX_CONFLICT_RENAME : DBX_CONFLICT_REPLACE;
        [[items objectAtIndex:0] setObject:[NSNumber numberWithInt:how] forKey:@"conflict"];
        [self startNext];
    } else if (code == NSAlertSecondButtonReturn) {
        [self next];
    } else {
        cancelled = YES;
        [self finish];
    }
}
@end
