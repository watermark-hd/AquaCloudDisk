/*
 * AQWorker.h - 通信専用スレッド
 *
 * 仕事を 1 件ずつ順に実行する。仕事が無い間は眠って待つため CPU を使わない。
 * Dropbox の接続（dbx_ctx）と Keychain に触れるのは、このスレッドだけ。
 * メソッドはメインスレッドから呼び、結果もメインスレッドの delegate に返る。
 */
#import <Cocoa/Cocoa.h>
#include "dbx_http.h"
#include "dbx_oauth.h"

/* 結果の辞書のキー */
extern NSString *AQErrorKey;    /* NSString：表示用の文章。成功時は無い */
extern NSString *AQWarningKey;  /* NSString：成功したが、伝えるべきこと */
extern NSString *AQStatusKey;   /* NSNumber：dbx_status */
extern NSString *AQPathKey;     /* NSString */
extern NSString *AQEntriesKey;  /* NSArray（AQEntry） */

/* 個数を含む表示文（1 個のときは "キー.one" を使う） */
NSString *AQCountText(NSString *key, int n);

@interface AQWorker : NSObject {
    id               delegate;   /* 保持しない */
    NSConditionLock *lock;
    NSMutableArray  *queue;
    NSString        *caPath;
    dbx_ctx         *ctx;        /* 通信スレッド専用 */
    volatile int     transferCancel;
    volatile int     listGeneration;  /* 新しい一覧要求が来たら、古い要求を打ち切る */
}
- (id)initWithDelegate:(id)d caPath:(NSString *)ca;
- (void)loadSession;
- (void)loginWithCode:(NSString *)code pkce:(const dbx_pkce *)pkce;
- (void)logout;
- (void)listPath:(NSString *)path;
- (void)createFolder:(NSString *)path;
/* item: src / dst / rename（あれば別名で保存）。結果は target の transferProgress: と transferDone: に返る */
- (void)transfer:(NSDictionary *)item upload:(BOOL)up target:(id)target;
- (void)cancelTransfer;
/* AQEntry（ファイルだけ）の配列を 1 件ずつ削除する。cancelTransfer で残りをやめる */
- (void)deleteEntries:(NSArray *)list;
#ifdef AQC_UI_TEST
- (void)useDummyToken;
#endif
@end

@interface NSObject (AQWorkerTransferTarget)
- (void)transferProgress:(NSArray *)p;
- (void)transferDone:(NSDictionary *)result;
@end

@interface NSObject (AQWorkerDelegate)
- (void)workerDidLoadSession:(NSDictionary *)result;  /* エラーなし＝接続情報あり。warning は接続画面に出す理由 */
- (void)workerDidLogin:(NSDictionary *)result;
- (void)workerDidLogout:(NSDictionary *)result;
- (void)workerDidList:(NSDictionary *)result;
- (void)workerDidCreateFolder:(NSDictionary *)result;
- (void)workerDeleteProgress:(NSNumber *)done;        /* 処理が済んだ件数 */
- (void)workerDidDelete:(NSDictionary *)result;       /* done（件数）/ failures（説明の配列）/ cancelled / auth */
- (void)workerListCount:(NSNumber *)count;            /* 取得途中の件数 */
@end
