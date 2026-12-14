/*
 * AQTransfer.h - 転送の進行役（メインスレッド）
 *
 * 転送は 1 件ずつ通信スレッドに渡し、結果を見てから次へ進む。
 * 同名があれば利用者に尋ねる（上書きという選択肢は無い）。
 */
#import <Cocoa/Cocoa.h>
#import "AQWorker.h"

@interface AQTransfer : NSObject {
    id               delegate;   /* 保持しない */
    AQWorker        *worker;
    NSWindow        *window;     /* 確認シートを出す先 */
    NSMutableArray  *items;      /* 残りの転送。先頭が実行中 */
    NSMutableArray  *failures;   /* 失敗の説明（NSString） */
    int              total, done;
    BOOL             upload, cancelled;
}
- (id)initWithDelegate:(id)d worker:(AQWorker *)w window:(NSWindow *)win;
- (BOOL)active;
- (void)upload:(NSArray *)files toFolder:(NSString *)remote;       /* remote はルートなら "" */
- (void)download:(NSArray *)entries toFolder:(NSString *)local;    /* AQEntry の配列 */
- (void)cancel;
@end

@interface NSObject (AQTransferDelegate)
- (void)transferStatus:(NSString *)text fraction:(double)f;        /* f<0 は不明 */
- (void)transferWaiting:(NSString *)text;                          /* 再接続待ち。進捗はそのまま */
- (void)transferFinishedUpload:(BOOL)up done:(int)n cancelled:(BOOL)c failures:(NSArray *)f;
- (void)transferNeedsReconnect;
@end
