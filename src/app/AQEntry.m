/* AQEntry.m - 一覧の 1 行 */
#import "AQEntry.h"
#include <time.h>

/* "2026-12-12T10:30:13Z"（UTC）→ NSDate */
static NSDate *parse_date(const char *s)
{
    struct tm tm;
    memset(&tm, 0, sizeof tm);
    if (!s || sscanf(s, "%d-%d-%dT%d:%d:%d", &tm.tm_year, &tm.tm_mon, &tm.tm_mday,
                     &tm.tm_hour, &tm.tm_min, &tm.tm_sec) != 6) return nil;
    tm.tm_year -= 1900;
    tm.tm_mon  -= 1;
    return [NSDate dateWithTimeIntervalSince1970:timegm(&tm)];
}

/* 拡張子から種類の名前を得る。Launch Services への問い合わせは拡張子ごとに 1 回だけ */
static NSString *kind_for_extension(NSString *ext)
{
    static NSMutableDictionary *cache = nil;
    NSString *k;
    CFStringRef s = NULL;
    if (!cache) cache = [[NSMutableDictionary alloc] init];
    ext = [ext lowercaseString];
    k = [cache objectForKey:ext];
    if (k) return k;
    if ([ext length] &&
        LSCopyKindStringForTypeInfo(kLSUnknownType, kLSUnknownCreator, (CFStringRef)ext, &s) == noErr && s)
        k = [(NSString *)s autorelease];
    else
        k = NSLocalizedString(@"kind.file", nil);
    [cache setObject:k forKey:ext];
    return k;
}

@implementation AQEntry

- (id)initWithEntry:(const dbx_entry *)e
{
    if ((self = [super init])) {
        folder = e->type == DBX_ENTRY_FOLDER;
        name = [[NSString alloc] initWithUTF8String:e->name];
        path = [[NSString alloc] initWithUTF8String:e->path_display ? e->path_display : ""];
        rev = e->rev ? [[NSString alloc] initWithUTF8String:e->rev] : nil;
        size = e->size;
        modified = [parse_date(e->server_modified) retain];
        kind = [(folder ? NSLocalizedString(@"kind.folder", nil)
                        : kind_for_extension([name pathExtension])) retain];
    }
    return self;
}

- (void)dealloc
{
    [name release];
    [path release];
    [kind release];
    [rev release];
    [modified release];
    [super dealloc];
}

- (NSString *)name     { return name; }
- (NSString *)path     { return path; }
- (NSString *)kind     { return kind; }
- (NSString *)rev      { return rev; }
- (NSDate *)modified   { return modified; }
- (double)size         { return size; }
- (BOOL)isFolder       { return folder; }

- (NSString *)sizeText
{
    if (folder) return @"--";
    if (size < 1024) return [NSString stringWithFormat:NSLocalizedString(@"size.bytes", nil), size];
    if (size < 1024 * 1024) return [NSString stringWithFormat:@"%.0f KB", size / 1024];
    if (size < 1024.0 * 1024 * 1024) return [NSString stringWithFormat:@"%.1f MB", size / 1024 / 1024];
    return [NSString stringWithFormat:@"%.2f GB", size / 1024 / 1024 / 1024];
}
@end

typedef struct { NSString *key; BOOL asc; } sort_ctx;

static NSInteger compare_entries(id a, id b, void *context)
{
    sort_ctx *c = (sort_ctx *)context;
    AQEntry *x = a, *y = b;
    NSInteger r = NSOrderedSame;
    if ([x isFolder] != [y isFolder]) return [x isFolder] ? NSOrderedAscending : NSOrderedDescending;
    if ([c->key isEqualToString:@"size"])
        r = [x size] < [y size] ? -1 : [x size] > [y size] ? 1 : 0;
    else if ([c->key isEqualToString:@"modified"]) {
        if ([x modified] && [y modified]) r = [[x modified] compare:[y modified]];
    } else if ([c->key isEqualToString:@"kind"])
        r = [[x kind] compare:[y kind]];
    if (r == NSOrderedSame) {
        r = [[x name] compare:[y name] options:NSCaseInsensitiveSearch | NSNumericSearch];
        if (![c->key isEqualToString:@"name"]) return r; /* 同値のときの名前順は常に昇順 */
    }
    return c->asc ? r : -r;
}

void AQSortEntries(NSMutableArray *entries, NSString *key, BOOL ascending)
{
    sort_ctx c;
    c.key = key;
    c.asc = ascending;
    [entries sortUsingFunction:compare_entries context:&c];
}
