/* AQEntry.h - 一覧の 1 行 */
#import <Cocoa/Cocoa.h>
#include "dbx_files.h"

@interface AQEntry : NSObject {
    NSString *name;
    NSString *path;
    NSString *kind;
    NSString *rev;        /* Dropbox 上の版。フォルダは nil */
    NSDate   *modified;   /* フォルダは nil */
    double    size;
    BOOL      folder;
}
- (id)initWithEntry:(const dbx_entry *)e;
- (NSString *)name;
- (NSString *)path;
- (NSString *)kind;
- (NSString *)rev;
- (NSDate *)modified;
- (double)size;
- (BOOL)isFolder;
- (NSString *)sizeText;
@end

/* 並べ替え。key は列の識別子（name/kind/size/modified）。フォルダは常に先頭 */
void AQSortEntries(NSMutableArray *entries, NSString *key, BOOL ascending);
