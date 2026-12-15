/* AQLoginPanel.m - 接続シート */
#import "AQLoginPanel.h"
#include "app_key.h"
#include "qrcodegen.h"

#define CODE_LENGTH 43   /* 2026-12 時点で表示される認可コードの長さ。目安の表示だけに使う */

@implementation AQQRView
- (void)dealloc { [qr release]; [super dealloc]; }
- (BOOL)isFlipped { return YES; }
- (BOOL)isOpaque  { return YES; }

- (void)setText:(NSString *)text
{
    uint8_t tmp[qrcodegen_BUFFER_LEN_FOR_VERSION(20)], out[qrcodegen_BUFFER_LEN_FOR_VERSION(20)];
    [qr release];
    qr = nil;
    if (text && qrcodegen_encodeText([text UTF8String], tmp, out, qrcodegen_Ecc_LOW, 1, 20,
                                     qrcodegen_Mask_AUTO, true))
        qr = [[NSData alloc] initWithBytes:out length:sizeof out];
    [self setNeedsDisplay:YES];
}

- (void)drawRect:(NSRect)rect
{
    NSRect b = [self bounds];
    const uint8_t *q = [qr bytes];
    int n, x, y, m, off;
    [[NSColor whiteColor] set];
    NSRectFill(b);
    if (!q) return;
    n = qrcodegen_getSize(q);
    m = (int)(b.size.width / (n + 8));       /* 周囲に規格どおり 4 マスの余白を取る */
    if (m < 1) m = 1;
    off = ((int)b.size.width - n * m) / 2;
    [[NSColor blackColor] set];
    for (y = 0; y < n; y++)
        for (x = 0; x < n; x++)
            if (qrcodegen_getModule(q, x, y)) NSRectFill(NSMakeRect(off + x * m, off + y * m, m, m));
}
@end

static NSTextField *label(NSView *parent, NSRect f, NSString *s, float size)
{
    NSTextField *t = [[[NSTextField alloc] initWithFrame:f] autorelease];
    [t setEditable:NO];
    [t setSelectable:NO];
    [t setBordered:NO];
    [t setDrawsBackground:NO];
    [t setFont:[NSFont systemFontOfSize:size]];
    [t setStringValue:s];
    [parent addSubview:t];
    return t;
}

static NSButton *button(NSView *parent, NSRect f, NSString *title, id target, SEL action)
{
    NSButton *b = [[[NSButton alloc] initWithFrame:f] autorelease];
    [b setBezelStyle:NSRoundedBezelStyle];
    [b setTitle:title];
    [b setTarget:target];
    [b setAction:action];
    [parent addSubview:b];
    return b;
}

#define L(k) NSLocalizedString(k, nil)

@interface AQLoginPanel (Private)
- (void)submit:(id)sender;
@end

@implementation AQLoginPanel

- (id)initWithTarget:(id)t
{
    NSView *v;
    NSButtonCell *proto;
    float small = [NSFont smallSystemFontSize], normal = [NSFont systemFontSize];

    if (!(self = [super init])) return nil;
    target = t;
    panel = [[NSPanel alloc] initWithContentRect:NSMakeRect(0, 0, 580, 450)
                                       styleMask:NSTitledWindowMask
                                         backing:NSBackingStoreBuffered defer:YES];
    v = [panel contentView];
    [label(v, NSMakeRect(20, 418, 540, 18), L(@"login.title"), normal)
        setFont:[NSFont boldSystemFontOfSize:normal]];

    qrView = [[[AQQRView alloc] initWithFrame:NSMakeRect(20, 162, 244, 244)] autorelease];
    [v addSubview:qrView];

    stepField = label(v, NSMakeRect(282, 300, 280, 106), @"", normal);
    label(v, NSMakeRect(282, 252, 280, 34), L(@"login.url"), small);
    urlField = label(v, NSMakeRect(282, 200, 278, 48), @"", small);
    [urlField setSelectable:YES];
    [urlField setBezeled:YES];
    [urlField setDrawsBackground:YES];
    button(v, NSMakeRect(276, 160, 150, 32), L(@"login.copy"), self, @selector(copyURL:));

    label(v, NSMakeRect(20, 126, 130, 18), L(@"login.method"), normal);
    proto = [[[NSButtonCell alloc] init] autorelease];
    [proto setButtonType:NSRadioButton];
    methodMatrix = [[[NSMatrix alloc] initWithFrame:NSMakeRect(150, 125, 410, 20) mode:NSRadioModeMatrix
                        prototype:proto numberOfRows:1 numberOfColumns:2] autorelease];
    [methodMatrix setCellSize:NSMakeSize(200, 20)];
    [[methodMatrix cellAtRow:0 column:0] setTitle:L(@"login.method.phone")];
    [[methodMatrix cellAtRow:0 column:1] setTitle:L(@"login.method.type")];
    [methodMatrix setTarget:self];
    [methodMatrix setAction:@selector(methodChanged:)];
    [v addSubview:methodMatrix];

    /* 「iPhone などから送る」のときに見せる */
    hintField = label(v, NSMakeRect(20, 70, 410, 44), @"", small);
    nextButton = button(v, NSMakeRect(440, 80, 124, 32), @"", self, @selector(toggleServer:));

    /* 「手で入力」のときに見せる。l と I、0 と O を見分けやすい Monaco を使う */
    codeField = [[[NSTextField alloc] initWithFrame:NSMakeRect(20, 86, 430, 24)] autorelease];
    [codeField setFont:[NSFont fontWithName:@"Monaco" size:14]];
    [codeField setDelegate:self];
    [[codeField cell] setScrollable:YES];
    [v addSubview:codeField];
    countField = label(v, NSMakeRect(454, 88, 108, 17), @"", small);
    [countField setAlignment:NSRightTextAlignment];

    spinner = [[[NSProgressIndicator alloc] initWithFrame:NSMakeRect(20, 22, 16, 16)] autorelease];
    [spinner setStyle:NSProgressIndicatorSpinningStyle];
    [spinner setControlSize:NSSmallControlSize];
    [spinner setDisplayedWhenStopped:NO];
    [v addSubview:spinner];
    messageField = label(v, NSMakeRect(42, 8, 310, 48), @"", small);

    cancelButton  = button(v, NSMakeRect(356, 12, 104, 32), L(@"button.cancel"), self, @selector(cancel:));
    connectButton = button(v, NSMakeRect(460, 12, 104, 32), L(@"button.connect"), self, @selector(submit:));
    [cancelButton setKeyEquivalent:@"\033"];
    return self;
}

- (void)dealloc
{
    code_server_stop(server);
    [authorizeURL release];
    dbx_pkce_clear(&pkce);
    [panel release];
    [super dealloc];
}

- (NSPanel *)panel        { return panel; }
- (const dbx_pkce *)pkce  { return &pkce; }
#ifdef AQC_UI_TEST
- (NSString *)url    { return [urlField stringValue]; }
- (NSMatrix *)method { return methodMatrix; }
#endif

/* 手入力や貼り付けで混ざった空白・改行を除く */
- (NSString *)code
{
    NSArray *parts = [[codeField stringValue] componentsSeparatedByString:@" "];
    return [[parts componentsJoinedByString:@""]
            stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]];
}

/* 表示する QR コードと URL を切り替える */
- (void)showURL:(NSString *)u step:(NSString *)text
{
    [qrView setText:u];
    [urlField setStringValue:u ? u : @""];
    [stepField setStringValue:text];
}

- (BOOL)byPhone { return [methodMatrix selectedColumn] == 0; }

/* サーバーのスレッドから呼ばれる */
static void on_code(const char *code, void *user)
{
    NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
    [(AQLoginPanel *)user performSelectorOnMainThread:@selector(receivedCode:)
        withObject:[NSString stringWithUTF8String:code] waitUntilDone:NO];
    [pool release];
}

- (void)stopServer
{
    code_server_stop(server);
    server = NULL;
}

- (void)updateState
{
    unsigned n = [[self code] length];
    BOOL phone = [self byPhone];
    [hintField setHidden:!phone];
    [nextButton setHidden:!phone];
    [codeField setHidden:phone];
    [countField setHidden:phone];
    [connectButton setHidden:phone];
    [hintField setStringValue:server ? L(@"login.hint2") : L(@"login.hint1")];
    [nextButton setTitle:server ? L(@"button.back") : L(@"button.next")];
    [nextButton setEnabled:!busy];
    [methodMatrix setEnabled:!busy];
    [[methodMatrix cellAtRow:0 column:0] setEnabled:!busy && address[0]];
    /* Return キーは、今見えている主ボタンに割り当てる */
    [connectButton setKeyEquivalent:phone ? @"" : @"\r"];
    [nextButton setKeyEquivalent:phone && !server ? @"\r" : @""];
    [countField setStringValue:[NSString stringWithFormat:L(@"login.count"), n, CODE_LENGTH]];
    [connectButton setEnabled:!busy && n > 0];
    [cancelButton setEnabled:!busy];
    [codeField setEnabled:!busy];
}

- (void)setBusy:(BOOL)b
{
    busy = b;
    if (b) [spinner startAnimation:nil]; else [spinner stopAnimation:nil];
    [self updateState];
}

- (void)controlTextDidChange:(NSNotification *)n { [self updateState]; }

- (void)showAuthorize
{
    [self stopServer];
    [self showURL:authorizeURL step:L(@"login.step1")];
    [self updateState];
}

- (void)methodChanged:(id)s
{
    [messageField setStringValue:@""];
    [self showAuthorize];
    if (![self byPhone]) [panel makeFirstResponder:codeField];
}

/* 「次へ」で受付を始めて 2 つ目の QR コードを出し、「戻る」で止める */
- (void)toggleServer:(id)s
{
    char url[128];
    code_server_text t;
    [messageField setStringValue:@""];
    if (server) {
        [self showAuthorize];
        return;
    }
    t.title       = [L(@"page.title") UTF8String];
    t.instruction = [L(@"page.instruction") UTF8String];
    t.button      = [L(@"page.button") UTF8String];
    t.done        = [L(@"page.done") UTF8String];
    t.invalid     = [L(@"page.invalid") UTF8String];
    t.placeholder = [L(@"page.placeholder") UTF8String];
    server = code_server_start(address, &t, on_code, self, url, sizeof url);
    if (!server) {
        [messageField setTextColor:[NSColor redColor]];
        [messageField setStringValue:L(@"login.noserver")];
        return;
    }
    [self showURL:[NSString stringWithUTF8String:url] step:L(@"login.step2")];
    [self updateState];
}

- (void)receivedCode:(NSString *)code
{
    /* 届く前に「戻る」やキャンセルを押した場合、処理中に重ねて届いた場合は使わない */
    if (!server || busy) return;
    [codeField setStringValue:code];
    [self submit:nil];
}

- (void)beginForWindow:(NSWindow *)w
{
    char url[512];
    [codeField setStringValue:@""];
    if (dbx_pkce_new(&pkce) != 0) {
        NSBeep();
        return;
    }
    dbx_authorize_url(DBX_APP_KEY, &pkce, url, sizeof url);
    [authorizeURL release];
    authorizeURL = [[NSString alloc] initWithUTF8String:url];
    if (code_server_address(address, sizeof address) != 0) address[0] = '\0';
    [methodMatrix selectCellAtRow:0 column:address[0] ? 0 : 1];
    [messageField setStringValue:@""];
    [self setBusy:NO];
    [self showAuthorize];
    [NSApp beginSheet:panel modalForWindow:w modalDelegate:nil didEndSelector:NULL contextInfo:NULL];
    if (![self byPhone]) [panel makeFirstResponder:codeField];
}

- (void)end
{
    [self stopServer];
    [self setBusy:NO];
    dbx_pkce_clear(&pkce);
    [codeField setStringValue:@""];
    if ([panel isVisible]) {
        [NSApp endSheet:panel];
        [panel orderOut:nil];
    }
}

- (void)showError:(NSString *)text
{
    [self setBusy:NO];
    [messageField setTextColor:[NSColor redColor]];
    [messageField setStringValue:text];
    if (![self byPhone]) [panel makeFirstResponder:codeField];
}

- (void)copyURL:(id)sender
{
    NSPasteboard *pb = [NSPasteboard generalPasteboard];
    [pb declareTypes:[NSArray arrayWithObject:NSStringPboardType] owner:nil];
    [pb setString:[urlField stringValue] forType:NSStringPboardType];
}

- (void)cancel:(id)sender { if (!busy) [self end]; }

- (void)submit:(id)sender
{
    NSString *c = [self code];
    if (busy || ![c length]) return;
    [messageField setTextColor:[NSColor controlTextColor]];
    [messageField setStringValue:L(@"login.connecting")];
    [self setBusy:YES];
    [target loginPanel:self submitCode:c];
}
@end
