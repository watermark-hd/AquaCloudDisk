/* AQController.h - アプリ本体（ウインドウ・ツールバー・一覧） */
#import <Cocoa/Cocoa.h>
#import "AQWorker.h"
#import "AQLoginPanel.h"
#import "AQTransfer.h"

@interface AQController : NSObject {
    NSWindow            *window;
    NSTableView         *table;
    NSTextField         *pathField, *statusField;
    NSProgressIndicator *spinner, *progressBar;
    NSButton            *stopButton;
    NSDateFormatter     *dateFormatter;
    NSMutableDictionary *iconCache;

    AQWorker            *worker;
    AQLoginPanel        *loginPanel;
    AQTransfer          *transfer;
    NSPanel             *folderPanel;
    NSTextField         *folderField;
    NSString            *resultText;    /* 転送後の一覧更新が終わったら表示する文 */
    NSString            *selectName;    /* 一覧更新後に選択する項目 */
    BOOL                 quitting;

    NSMutableArray      *entries;
    NSString            *currentPath;   /* 表示中のフォルダ。ルートは "" */
    NSString            *sortKey;
    BOOL                 sortAscending;
    BOOL                 connected;
    BOOL                 loading;
    BOOL                 deleting;
    int                  deleteTotal;
}
@end
