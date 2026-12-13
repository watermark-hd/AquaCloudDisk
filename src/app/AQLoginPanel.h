/* AQLoginPanel.h - 接続シート（QR コードと認可コードの入力欄） */
#import <Cocoa/Cocoa.h>
#include "code_server.h"
#include "dbx_oauth.h"

@interface AQQRView : NSView {
    NSData *qr;
}
- (void)setText:(NSString *)text;
@end

@interface AQLoginPanel : NSObject {
    NSPanel             *panel;
    AQQRView            *qrView;
    NSTextField         *urlField, *codeField, *countField, *messageField, *stepField, *hintField;
    NSButton            *connectButton, *cancelButton, *nextButton;
    NSMatrix            *methodMatrix;   /* 0: iPhone などから送る  1: 手で入力 */
    NSProgressIndicator *spinner;
    dbx_pkce             pkce;
    id                   target;    /* 保持しない */
    BOOL                 busy;
    NSString            *authorizeURL;
    code_server         *server;         /* 2 つ目の QR コードを出している間だけ動く */
    char                 address[64];    /* LAN のアドレス。無ければ空 */
}
- (id)initWithTarget:(id)t;
- (NSPanel *)panel;
- (void)beginForWindow:(NSWindow *)w;
- (void)end;
- (void)showError:(NSString *)text;   /* 再入力できる状態に戻す */
- (const dbx_pkce *)pkce;
@end

@interface NSObject (AQLoginPanelTarget)
- (void)loginPanel:(AQLoginPanel *)p submitCode:(NSString *)code;
@end
