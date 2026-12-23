/* AQController.m - アプリ本体（ウインドウ・ツールバー・一覧） */
#import "AQController.h"
#import "AQEntry.h"
#ifdef AQC_UI_TEST
#include "token_store.h"
#endif

#define L(k) NSLocalizedString(k, nil)

/* ツールバーの識別子。表示名は "tool.識別子" */
static NSString *TConnect = @"connect", *TUp = @"up", *TRefresh = @"refresh",
                *TUpload = @"upload", *TDownload = @"download", *TNewFolder = @"newfolder";

/* ---------- ツールバーの絵（画像ファイルを持たず、その場で描く） ---------- */

static void arrow(NSBezierPath *p, float cx, float tip, float dir)
{
    /* dir=1 で上向き、-1 で下向き */
    [p moveToPoint:NSMakePoint(cx, tip)];
    [p lineToPoint:NSMakePoint(cx + 8, tip - 9 * dir)];
    [p lineToPoint:NSMakePoint(cx + 3.5, tip - 9 * dir)];
    [p lineToPoint:NSMakePoint(cx + 3.5, tip - 19 * dir)];
    [p lineToPoint:NSMakePoint(cx - 3.5, tip - 19 * dir)];
    [p lineToPoint:NSMakePoint(cx - 3.5, tip - 9 * dir)];
    [p lineToPoint:NSMakePoint(cx - 8, tip - 9 * dir)];
    [p closePath];
}

static NSImage *tool_image(NSString *ident)
{
    NSImage *img, *folder;
    NSBezierPath *p = [NSBezierPath bezierPath];
    NSColor *blue  = [NSColor colorWithCalibratedRed:0.16 green:0.42 blue:0.78 alpha:1];
    NSColor *green = [NSColor colorWithCalibratedRed:0.20 green:0.58 blue:0.24 alpha:1];
    NSRect all = NSMakeRect(0, 0, 32, 32);

    img = [[[NSImage alloc] initWithSize:all.size] autorelease];
    folder = [[NSWorkspace sharedWorkspace] iconForFileType:NSFileTypeForHFSTypeCode('fldr')];
    [folder setSize:all.size];
    [img lockFocus];
    if ([ident isEqualToString:TConnect]) {
        /* 雲 */
        [blue set];
        [p appendBezierPathWithOvalInRect:NSMakeRect(2, 7, 13, 13)];
        [p appendBezierPathWithOvalInRect:NSMakeRect(8, 10, 16, 16)];
        [p appendBezierPathWithOvalInRect:NSMakeRect(18, 7, 12, 12)];
        [p appendBezierPathWithRect:NSMakeRect(8, 7, 16, 8)];
        [p fill];
    } else if ([ident isEqualToString:TRefresh]) {
        /* 円弧の矢印 */
        [green set];
        [p setLineWidth:4];
        [p appendBezierPathWithArcWithCenter:NSMakePoint(16, 16) radius:9.5 startAngle:60 endAngle:350];
        [p stroke];
        p = [NSBezierPath bezierPath];
        [p moveToPoint:NSMakePoint(15, 30)];
        [p lineToPoint:NSMakePoint(15, 18)];
        [p lineToPoint:NSMakePoint(26, 24)];
        [p closePath];
        [p fill];
    } else if ([ident isEqualToString:TNewFolder]) {
        [folder compositeToPoint:NSZeroPoint operation:NSCompositeSourceOver];
        [green set];
        NSRectFill(NSMakeRect(20, 6, 11, 3));
        NSRectFill(NSMakeRect(24, 2, 3, 11));
    } else if ([ident isEqualToString:TUp]) {
        [folder compositeToPoint:NSZeroPoint operation:NSCompositeSourceOver];
        arrow(p, 16, 24, 1);
        [[NSColor whiteColor] set];
        [p setLineWidth:2];
        [p stroke];
        [blue set];
        [p fill];
    } else {
        BOOL up = [ident isEqualToString:TUpload];
        [(up ? blue : green) set];
        arrow(p, 16, up ? 29 : 7, up ? 1 : -1);
        [p fill];
        NSRectFill(NSMakeRect(5, 2, 22, 3));
    }
    [img unlockFocus];
    return img;
}

/* Return キーで開けるようにした表 */
@interface AQTableView : NSTableView
@end
@implementation AQTableView
- (void)keyDown:(NSEvent *)e
{
    NSString *s = [e charactersIgnoringModifiers];
    unichar c = [s length] ? [s characterAtIndex:0] : 0;
    if ((c == '\r' || c == NSEnterCharacter) && [self selectedRow] >= 0)
        [NSApp sendAction:[self doubleAction] to:[self target] from:self];
    else
        [super keyDown:e];
}

/* Command＋Delete。Delete キーの文字は 0x7F で届くことがあり、メニューの 0x08 とは一致しない */
- (BOOL)performKeyEquivalent:(NSEvent *)e
{
    NSString *s = [e charactersIgnoringModifiers];
    unichar c = [s length] ? [s characterAtIndex:0] : 0;
    unsigned m = [e modifierFlags] & (NSCommandKeyMask | NSAlternateKeyMask | NSControlKeyMask | NSShiftKeyMask);
    if (m == NSCommandKeyMask && (c == NSDeleteCharacter || c == NSBackspaceCharacter))
        return [NSApp sendAction:@selector(deleteFiles:) to:[self target] from:self];
    return [super performKeyEquivalent:e];
}
@end

@interface AQController (Private)
- (void)showTransferControls:(BOOL)b;
- (void)showFailures:(NSArray *)f title:(NSString *)title;
- (void)startDelete:(NSArray *)list;
- (void)workerDeleteProgress:(NSNumber *)n;
- (BOOL)canPerform:(SEL)a;
- (BOOL)onlyFilesSelected;
- (void)loadPath:(NSString *)p;
- (void)quit:(id)s;
#ifdef AQC_UI_TEST
- (void)e2e:(id)unused;
#endif
@end

@implementation AQController

/* ---------- 画面の組み立て ---------- */

- (void)addColumn:(NSString *)ident width:(float)w min:(float)min
{
    NSTableColumn *c = [[[NSTableColumn alloc] initWithIdentifier:ident] autorelease];
    BOOL icon = [ident isEqualToString:@"icon"];
    [c setWidth:w];
    [c setMinWidth:min];
    [c setEditable:NO];
    [[c headerCell] setStringValue:icon ? @"" : L([@"col." stringByAppendingString:ident])];
    if (icon) {
        [c setMaxWidth:w];
        [c setDataCell:[[[NSImageCell alloc] init] autorelease]];
    } else {
        [[c dataCell] setFont:[NSFont systemFontOfSize:12]];
        [[c dataCell] setLineBreakMode:NSLineBreakByTruncatingMiddle];
        [c setSortDescriptorPrototype:
            [[[NSSortDescriptor alloc] initWithKey:ident ascending:YES] autorelease]];
    }
    if ([ident isEqualToString:@"size"]) {
        [[c dataCell] setAlignment:NSRightTextAlignment];
        [[c headerCell] setAlignment:NSRightTextAlignment];
    }
    [table addTableColumn:c];
}

- (NSTextField *)labelIn:(NSView *)v frame:(NSRect)f mask:(unsigned)mask
{
    NSTextField *t = [[[NSTextField alloc] initWithFrame:f] autorelease];
    [t setEditable:NO];
    [t setBordered:NO];
    [t setDrawsBackground:NO];
    [t setFont:[NSFont systemFontOfSize:[NSFont smallSystemFontSize]]];
    [[t cell] setLineBreakMode:NSLineBreakByTruncatingMiddle];
    [t setAutoresizingMask:mask];
    [v addSubview:t];
    return t;
}

- (void)buildWindow
{
    NSView *v;
    NSScrollView *sv;
    NSToolbar *tb;

    window = [[NSWindow alloc] initWithContentRect:NSMakeRect(120, 200, 680, 420)
                styleMask:NSTitledWindowMask | NSClosableWindowMask | NSMiniaturizableWindowMask | NSResizableWindowMask
                  backing:NSBackingStoreBuffered defer:YES];
    [window setTitle:@"AquaCloudDisk"];
    [window setMinSize:NSMakeSize(480, 280)];
    [window setDelegate:self];
    v = [window contentView];

    pathField = [self labelIn:v frame:NSMakeRect(10, 398, 660, 16) mask:NSViewWidthSizable | NSViewMinYMargin];

    sv = [[[NSScrollView alloc] initWithFrame:NSMakeRect(-1, 24, 682, 370)] autorelease];
    [sv setAutoresizingMask:NSViewWidthSizable | NSViewHeightSizable];
    [sv setHasVerticalScroller:YES];
    [sv setHasHorizontalScroller:NO];
    [sv setAutohidesScrollers:YES];
    [sv setBorderType:NSBezelBorder];
    table = [[[AQTableView alloc] initWithFrame:[[sv contentView] bounds]] autorelease];
    [table setRowHeight:18];
    [table setUsesAlternatingRowBackgroundColors:YES];
    [table setAllowsMultipleSelection:YES];
    [table setAllowsColumnReordering:NO];
    [table setColumnAutoresizingStyle:NSTableViewFirstColumnOnlyAutoresizingStyle];
    [self addColumn:@"icon" width:20 min:20];
    [self addColumn:@"name" width:290 min:120];
    [self addColumn:@"size" width:80 min:60];
    [self addColumn:@"kind" width:120 min:60];
    [self addColumn:@"modified" width:130 min:80];
    [table setColumnAutoresizingStyle:NSTableViewUniformColumnAutoresizingStyle];
    [table setDataSource:self];
    [table setDelegate:self];
    [table setTarget:self];
    [table setDoubleAction:@selector(openSelection:)];
    [table setAutosaveName:@"FileList"];
    [table setAutosaveTableColumns:YES];
    [sv setDocumentView:table];
    [v addSubview:sv];
    [table sizeToFit];

    spinner = [[[NSProgressIndicator alloc] initWithFrame:NSMakeRect(8, 4, 16, 16)] autorelease];
    [spinner setStyle:NSProgressIndicatorSpinningStyle];
    [spinner setControlSize:NSSmallControlSize];
    [spinner setDisplayedWhenStopped:NO];
    [v addSubview:spinner];
    statusField = [self labelIn:v frame:NSMakeRect(28, 4, 420, 16) mask:NSViewWidthSizable];
    progressBar = [[[NSProgressIndicator alloc] initWithFrame:NSMakeRect(456, 5, 130, 12)] autorelease];
    [progressBar setStyle:NSProgressIndicatorBarStyle];
    [progressBar setControlSize:NSSmallControlSize];
    [progressBar setMinValue:0];
    [progressBar setMaxValue:1];
    [progressBar setUsesThreadedAnimation:NO];
    [progressBar setAutoresizingMask:NSViewMinXMargin];
    [v addSubview:progressBar];
    stopButton = [[[NSButton alloc] initWithFrame:NSMakeRect(592, 3, 64, 18)] autorelease];
    [[stopButton cell] setControlSize:NSMiniControlSize];
    [stopButton setFont:[NSFont systemFontOfSize:9]];
    [stopButton setBezelStyle:NSRoundedBezelStyle];
    [stopButton setTitle:L(@"button.stop")];
    [stopButton setTarget:self];
    [stopButton setAction:@selector(stopTransfer:)];
    [stopButton setAutoresizingMask:NSViewMinXMargin];
    [v addSubview:stopButton];
    [self showTransferControls:NO];
    [table setDraggingSourceOperationMask:NSDragOperationCopy forLocal:NO];
    [table setDraggingSourceOperationMask:NSDragOperationNone forLocal:YES];
    [table registerForDraggedTypes:[NSArray arrayWithObject:NSFilenamesPboardType]];

    tb = [[[NSToolbar alloc] initWithIdentifier:@"MainToolbar"] autorelease];
    [tb setDelegate:self];
    [tb setAllowsUserCustomization:YES];
    [tb setAutosavesConfiguration:YES];
    [window setToolbar:tb];
    [window setFrameAutosaveName:@"MainWindow"];
    [window makeFirstResponder:table];
}

- (NSMenuItem *)add:(NSString *)key to:(NSMenu *)m action:(SEL)a key:(NSString *)k target:(id)t
{
    NSMenuItem *i = [m addItemWithTitle:L(key) action:a keyEquivalent:k];
    [i setTarget:t];
    return i;
}

- (NSMenu *)submenu:(NSString *)key in:(NSMenu *)bar
{
    NSMenuItem *i = [bar addItemWithTitle:@"" action:NULL keyEquivalent:@""];
    NSMenu *m = [[[NSMenu alloc] initWithTitle:L(key)] autorelease];
    [i setSubmenu:m];
    return m;
}

- (void)buildMenu
{
    NSMenu *bar = [[[NSMenu alloc] initWithTitle:@""] autorelease], *m, *app;
    unichar up = NSUpArrowFunctionKey, down = NSDownArrowFunctionKey;

    app = [self submenu:@"AquaCloudDisk" in:bar];
    [self add:@"menu.about" to:app action:@selector(orderFrontStandardAboutPanel:) key:@"" target:NSApp];
    [app addItem:[NSMenuItem separatorItem]];
    [self add:@"menu.hide" to:app action:@selector(hide:) key:@"h" target:NSApp];
    [[self add:@"menu.hideothers" to:app action:@selector(hideOtherApplications:) key:@"h" target:NSApp]
        setKeyEquivalentModifierMask:NSCommandKeyMask | NSAlternateKeyMask];
    [self add:@"menu.showall" to:app action:@selector(unhideAllApplications:) key:@"" target:NSApp];
    [app addItem:[NSMenuItem separatorItem]];
    [self add:@"menu.quit" to:app action:@selector(quit:) key:@"q" target:self];

    m = [self submenu:@"menu.file" in:bar];
    [self add:@"menu.connect" to:m action:@selector(toggleConnection:) key:@"k" target:self];
    [m addItem:[NSMenuItem separatorItem]];
    [self add:@"menu.newfolder" to:m action:@selector(newFolder:) key:@"N" target:self];
    [self add:@"menu.upload" to:m action:@selector(uploadFiles:) key:@"u" target:self];
    [self add:@"menu.download" to:m action:@selector(downloadFiles:) key:@"d" target:self];
    [m addItem:[NSMenuItem separatorItem]];
    /* Command＋Delete。Delete キーだけでは消えないようにする */
    [self add:@"menu.delete" to:m action:@selector(deleteFiles:) key:@"\b" target:self];
    [m addItem:[NSMenuItem separatorItem]];
    [self add:@"menu.stop" to:m action:@selector(stopTransfer:) key:@"." target:self];
    [m addItem:[NSMenuItem separatorItem]];
    [self add:@"menu.close" to:m action:@selector(performClose:) key:@"w" target:nil];

    m = [self submenu:@"menu.edit" in:bar];
    [self add:@"menu.cut" to:m action:@selector(cut:) key:@"x" target:nil];
    [self add:@"menu.copy" to:m action:@selector(copy:) key:@"c" target:nil];
    [self add:@"menu.paste" to:m action:@selector(paste:) key:@"v" target:nil];
    [self add:@"menu.selectall" to:m action:@selector(selectAll:) key:@"a" target:nil];

    m = [self submenu:@"menu.go" in:bar];
    [self add:@"menu.refresh" to:m action:@selector(refresh:) key:@"r" target:self];
    [self add:@"menu.up" to:m action:@selector(goUp:) key:[NSString stringWithCharacters:&up length:1] target:self];
    [self add:@"menu.open" to:m action:@selector(openSelection:) key:[NSString stringWithCharacters:&down length:1] target:self];

    m = [self submenu:@"menu.window" in:bar];
    [self add:@"menu.minimize" to:m action:@selector(performMiniaturize:) key:@"m" target:nil];
    [NSApp setWindowsMenu:m];

    m = [self submenu:@"menu.help" in:bar];
    [self add:@"menu.privacy" to:m action:@selector(showPrivacy:) key:@"" target:self];
    [self add:@"menu.licenses" to:m action:@selector(showLicenses:) key:@"" target:self];

    /* NIB を使わない場合、アプリメニューはこの方法で指定する必要がある（Tiger）。
     * setMainMenu: より先に指定しないと、アプリ名のメニューが二重に並ぶ */
    if ([NSApp respondsToSelector:@selector(setAppleMenu:)])
        [NSApp performSelector:@selector(setAppleMenu:) withObject:app];
    [NSApp setMainMenu:bar];
}

/* 同梱の文書は、標準の書類アプリ（テキストエディット）に任せて開く */
- (void)openDocument:(NSString *)name
{
    NSString *p = [[NSBundle mainBundle] pathForResource:name ofType:@"txt"];
    if (!p || ![[NSWorkspace sharedWorkspace] openFile:p]) NSBeep();
}

- (void)showPrivacy:(id)sender  { [self openDocument:@"Privacy"]; }
- (void)showLicenses:(id)sender { [self openDocument:@"Licenses"]; }

/* ---------- 状態の表示 ---------- */

- (void)setStatus:(NSString *)s error:(BOOL)err
{
    [statusField setTextColor:err ? [NSColor colorWithCalibratedRed:0.7 green:0 blue:0 alpha:1]
                                  : [NSColor controlTextColor]];
    [statusField setStringValue:s];
    [statusField setToolTip:err ? s : nil];
}

- (void)setLoading:(BOOL)b
{
    loading = b;
    if (b) [spinner startAnimation:nil]; else [spinner stopAnimation:nil];
}

- (void)setCurrentPath:(NSString *)p
{
    if (p != currentPath) {
        [currentPath release];
        currentPath = [p copy];
    }
    [pathField setStringValue:connected ? [@"Dropbox" stringByAppendingString:
                                           [p length] ? p : @"/"] : @""];
}

- (void)setConnected:(BOOL)b
{
    connected = b;
    if (!b) {
        [entries removeAllObjects];
        [table reloadData];
        [self setCurrentPath:@""];
    }
    [[window toolbar] validateVisibleItems];
}

- (void)loadPath:(NSString *)p
{
    [self setLoading:YES];
    [self setStatus:L(@"status.loading") error:NO];
    [worker listPath:p];
}

- (void)showTransferControls:(BOOL)b
{
    [progressBar setHidden:!b];
    [stopButton setHidden:!b];
    if (!b) {
        [progressBar stopAnimation:nil];
        [progressBar setIndeterminate:NO];
        [progressBar setDoubleValue:0];
    }
}

/* ---------- 転送 ---------- */

- (NSArray *)selectedEntries
{
    NSMutableArray *a = [NSMutableArray array];
    unsigned i;
    for (i = 0; i < [entries count]; i++)
        if ([table isRowSelected:i]) [a addObject:[entries objectAtIndex:i]];
    return a;
}

- (void)startTransferUI
{
    [stopButton setEnabled:YES];
    [self showTransferControls:YES];
    [[window toolbar] validateVisibleItems];
}

- (void)startUpload:(NSArray *)files toFolder:(NSString *)remote
{
    if (!connected || [transfer active]) return;
    [self startTransferUI];
    [transfer upload:files toFolder:remote];
}

- (void)uploadFiles:(id)s
{
    NSOpenPanel *p = [NSOpenPanel openPanel];
    [p setAllowsMultipleSelection:YES];
    [p setCanChooseDirectories:NO];
    [p setPrompt:L(@"tool.upload")];
    [p beginSheetForDirectory:nil file:nil types:nil modalForWindow:window modalDelegate:self
               didEndSelector:@selector(uploadPanel:code:context:) contextInfo:NULL];
}

- (void)uploadPanel:(NSOpenPanel *)p code:(NSInteger)code context:(void *)c
{
    [p orderOut:nil];
    if (code == NSOKButton) [self startUpload:[p filenames] toFolder:currentPath];
}

- (void)downloadFiles:(id)s
{
    NSOpenPanel *p = [NSOpenPanel openPanel];
    NSString *dir = [[NSUserDefaults standardUserDefaults] stringForKey:@"DownloadFolder"];
    [p setAllowsMultipleSelection:NO];
    [p setCanChooseFiles:NO];
    [p setCanChooseDirectories:YES];
    [p setCanCreateDirectories:YES];
    [p setMessage:L(@"download.where")];
    [p setPrompt:L(@"download.save")];
    /* 選択中の項目はシートを開いた時点で確定させる */
    [p beginSheetForDirectory:dir file:nil types:nil modalForWindow:window modalDelegate:self
               didEndSelector:@selector(downloadPanel:code:context:) contextInfo:[[self selectedEntries] retain]];
}

- (void)downloadPanel:(NSOpenPanel *)p code:(NSInteger)code context:(void *)c
{
    NSArray *list = [(NSArray *)c autorelease];
    NSString *dir;
    [p orderOut:nil];
    if (code != NSOKButton || !connected || [transfer active]) return;
    dir = [[p filenames] objectAtIndex:0];
    [[NSUserDefaults standardUserDefaults] setObject:dir forKey:@"DownloadFolder"];
    [self startTransferUI];
    [transfer download:list toFolder:dir];
}

- (void)stopTransfer:(id)s
{
    [stopButton setEnabled:NO];
    if (deleting) [worker cancelTransfer]; else [transfer cancel];
}

- (void)transferStatus:(NSString *)text fraction:(double)f
{
    BOOL unknown = f < 0;
    [self setStatus:text error:NO];
    if ([progressBar isIndeterminate] != unknown) {
        [progressBar setIndeterminate:unknown];
        if (unknown) [progressBar startAnimation:nil]; else [progressBar stopAnimation:nil];
    }
    if (!unknown) [progressBar setDoubleValue:f];
}

- (void)transferWaiting:(NSString *)text { [self setStatus:text error:NO]; }

- (void)setResultText:(NSString *)s
{
    [resultText release];
    resultText = [s copy];
}

- (void)transferFinishedUpload:(BOOL)up done:(int)n cancelled:(BOOL)c failures:(NSArray *)f
{
    NSString *s;
    [self showTransferControls:NO];
    if (quitting) {
        [NSApp replyToApplicationShouldTerminate:YES];
        return;
    }
    s = AQCountText(up ? @"transfer.upresult" : @"transfer.downresult", n);
    if (c) s = [NSString stringWithFormat:@"%@ %@", L(@"transfer.cancelled"), s];
    [self setStatus:s error:NO];
    [[window toolbar] validateVisibleItems];
    if (up && n > 0) {
        [self setResultText:s];
        [self loadPath:currentPath];
    }
    [self showFailures:f title:L(@"transfer.failed")];
}

- (void)showFailures:(NSArray *)f title:(NSString *)title
{
    if ([f count]) {
        NSAlert *a = [[[NSAlert alloc] init] autorelease];
        unsigned shown = [f count] > 8 ? 8 : [f count];
        NSString *t = [[f subarrayWithRange:NSMakeRange(0, shown)] componentsJoinedByString:@"\n"];
        if (shown < [f count]) t = [t stringByAppendingFormat:L(@"transfer.more"), (int)([f count] - shown)];
        [NSApp requestUserAttention:NSInformationalRequest];
        [a setMessageText:title];
        [a setInformativeText:t];
        [a setAlertStyle:NSWarningAlertStyle];
        [a beginSheetModalForWindow:window modalDelegate:nil didEndSelector:NULL contextInfo:NULL];
    }
}

- (void)transferNeedsReconnect { [self setConnected:NO]; }

/* ドラッグ＆ドロップ。フォルダの行に重ねたらその中へ、それ以外は表示中のフォルダへ送る */
- (NSDragOperation)tableView:(NSTableView *)t validateDrop:(id <NSDraggingInfo>)info
                 proposedRow:(NSInteger)row proposedDropOperation:(NSTableViewDropOperation)op
{
    if (![self canPerform:@selector(uploadFiles:)]) return NSDragOperationNone;
    if (op != NSTableViewDropOn || row < 0 || row >= (int)[entries count] ||
        ![[entries objectAtIndex:row] isFolder])
        [t setDropRow:-1 dropOperation:NSTableViewDropOn];
    return NSDragOperationCopy;
}

- (BOOL)tableView:(NSTableView *)t acceptDrop:(id <NSDraggingInfo>)info
              row:(NSInteger)row dropOperation:(NSTableViewDropOperation)op
{
    NSArray *files = [[info draggingPasteboard] propertyListForType:NSFilenamesPboardType];
    if (![files count]) return NO;
    [self startUpload:files toFolder:
        row >= 0 && row < (int)[entries count] ? [[entries objectAtIndex:row] path] : currentPath];
    return YES;
}

/* 一覧から Finder へのドラッグ。先に「後で届ける」と約束し、ドロップ先が決まってから保存を始める */
- (NSArray *)entriesAtRows:(NSIndexSet *)rows
{
    NSMutableArray *a = [NSMutableArray array];
    NSUInteger i; /* unsigned だと 64 ビットでは NSNotFound にならず、終わらない */
    for (i = [rows firstIndex]; i != NSNotFound; i = [rows indexGreaterThanIndex:i])
        if (i < [entries count]) [a addObject:[entries objectAtIndex:i]];
    return a;
}

- (BOOL)tableView:(NSTableView *)t writeRowsWithIndexes:(NSIndexSet *)rows toPasteboard:(NSPasteboard *)pb
{
    NSArray *a = [self entriesAtRows:rows];
    NSMutableArray *types = [NSMutableArray array];
    unsigned i;
    if (!connected || loading || [transfer active] || [window attachedSheet] || ![a count]) return NO;
    for (i = 0; i < [a count]; i++) {
        AQEntry *e = [a objectAtIndex:i];
        if ([e isFolder]) return NO; /* フォルダごとの保存は初期版の対象外 */
        [types addObject:[[e name] pathExtension]];
    }
    [pb declareTypes:[NSArray arrayWithObject:NSFilesPromisePboardType] owner:nil];
    return [pb setPropertyList:types forType:NSFilesPromisePboardType];
}

- (NSArray *)tableView:(NSTableView *)t namesOfPromisedFilesDroppedAtDestination:(NSURL *)dest
    forDraggedRowsWithIndexes:(NSIndexSet *)rows
{
    NSArray *a = [self entriesAtRows:rows];
    if (![dest isFileURL] || ![a count]) return nil;
    /* ドラッグの後処理が済んでから始める（ここで待つと Finder も待たされる） */
    [self performSelector:@selector(startDrop:) withObject:
        [NSArray arrayWithObjects:a, [dest path], nil] afterDelay:0];
    return [a valueForKey:@"name"];
}

- (void)startDrop:(NSArray *)arg
{
    if (!connected || [transfer active]) return;
    [self startTransferUI];
    [transfer download:[arg objectAtIndex:0] toFolder:[arg objectAtIndex:1]];
}

/* ---------- 削除（ファイルだけ。Dropbox の「削除したファイル」に移る） ---------- */

- (void)deleteFiles:(id)s
{
    NSArray *list = [self selectedEntries];
    NSAlert *a;
    if (![self canPerform:@selector(deleteFiles:)]) return;
    a = [[[NSAlert alloc] init] autorelease];
    [a setAlertStyle:NSWarningAlertStyle];
    [a setMessageText:[list count] == 1
        ? [NSString stringWithFormat:L(@"delete.title.one"), [[list objectAtIndex:0] name]]
        : [NSString stringWithFormat:L(@"delete.title"), (int)[list count]]];
    [a setInformativeText:L(@"delete.info")];
    /* 最初のボタンが Return キーで押される。うっかり消さないよう「キャンセル」にする */
    [a addButtonWithTitle:L(@"button.cancel")];
    [a addButtonWithTitle:L(@"button.delete")];
    /* 対象は確認を出した時点で確定させる */
    [a beginSheetModalForWindow:window modalDelegate:self
                 didEndSelector:@selector(deleteAlert:code:context:) contextInfo:[list retain]];
}

- (void)deleteAlert:(NSAlert *)a code:(NSInteger)code context:(void *)c
{
    NSArray *list = [(NSArray *)c autorelease];
    [[a window] orderOut:nil];
    if (code == NSAlertSecondButtonReturn && connected && ![transfer active]) [self startDelete:list];
}

- (void)startDelete:(NSArray *)list
{
    deleting = YES;
    deleteTotal = [list count];
    [self setLoading:YES];
    [self startTransferUI];
    [self workerDeleteProgress:[NSNumber numberWithInt:0]];
    [worker deleteEntries:list];
}

- (void)workerDeleteProgress:(NSNumber *)n
{
    int i = [n intValue];
    if (i >= deleteTotal) return;
    [self setStatus:deleteTotal == 1 ? L(@"delete.progress.one")
        : [NSString stringWithFormat:L(@"delete.progress"), i + 1, deleteTotal] error:NO];
    [progressBar setDoubleValue:(double)i / deleteTotal];
}

- (void)workerDidDelete:(NSDictionary *)r
{
    NSString *s = AQCountText(@"delete.result", [[r objectForKey:@"done"] intValue]);
    deleting = NO;
    [self setLoading:NO];
    [self showTransferControls:NO];
    if ([r objectForKey:@"cancelled"]) s = [NSString stringWithFormat:@"%@ %@", L(@"transfer.cancelled"), s];
    if ([r objectForKey:@"auth"]) {
        [self setConnected:NO];
        [self setStatus:s error:NO];
    } else {
        [table deselectAll:nil];
        [self setResultText:s];
        [self loadPath:currentPath]; /* 失敗したときも、今の状態を読み直して見せる */
    }
    [self showFailures:[r objectForKey:@"failures"] title:L(@"delete.failed")];
}

/* ---------- 新規フォルダ ---------- */

- (void)newFolder:(id)s
{
    if (!folderPanel) {
        NSView *v;
        NSButton *b;
        NSTextField *t;
        folderPanel = [[NSPanel alloc] initWithContentRect:NSMakeRect(0, 0, 340, 112) styleMask:NSTitledWindowMask
                                                   backing:NSBackingStoreBuffered defer:YES];
        v = [folderPanel contentView];
        t = [self labelIn:v frame:NSMakeRect(17, 80, 306, 17) mask:0];
        [t setFont:[NSFont systemFontOfSize:[NSFont systemFontSize]]];
        [t setStringValue:L(@"folder.prompt")];
        folderField = [[[NSTextField alloc] initWithFrame:NSMakeRect(20, 52, 300, 22)] autorelease];
        [v addSubview:folderField];
        b = [[[NSButton alloc] initWithFrame:NSMakeRect(226, 10, 100, 32)] autorelease];
        [b setBezelStyle:NSRoundedBezelStyle];
        [b setTitle:L(@"button.create")];
        [b setKeyEquivalent:@"\r"];
        [b setTarget:self];
        [b setAction:@selector(createFolder:)];
        [v addSubview:b];
        b = [[[NSButton alloc] initWithFrame:NSMakeRect(122, 10, 104, 32)] autorelease];
        [b setBezelStyle:NSRoundedBezelStyle];
        [b setTitle:L(@"button.cancel")];
        [b setKeyEquivalent:@"\033"];
        [b setTarget:self];
        [b setAction:@selector(endFolderPanel:)];
        [v addSubview:b];
    }
    [folderField setStringValue:L(@"folder.default")];
    [NSApp beginSheet:folderPanel modalForWindow:window modalDelegate:nil didEndSelector:NULL contextInfo:NULL];
    [folderField selectText:nil];
}

- (void)endFolderPanel:(id)s
{
    if (![folderPanel isVisible]) return;
    [NSApp endSheet:folderPanel];
    [folderPanel orderOut:nil];
}

- (void)createFolder:(id)s
{
    NSString *n = [[folderField stringValue] stringByTrimmingCharactersInSet:
                   [NSCharacterSet whitespaceAndNewlineCharacterSet]];
    /* "/" は階層の区切りになるため名前には使えない */
    if (![n length] || [n rangeOfString:@"/"].location != NSNotFound) {
        NSBeep();
        return;
    }
    [self endFolderPanel:nil];
    [self setLoading:YES];
    [self setStatus:L(@"folder.creating") error:NO];
    [worker createFolder:[NSString stringWithFormat:@"%@/%@", currentPath, n]];
}

- (void)workerDidCreateFolder:(NSDictionary *)r
{
    NSString *err = [r objectForKey:AQErrorKey];
    [self setLoading:NO];
    if (err) {
        if ([[r objectForKey:AQStatusKey] intValue] == DBX_ERR_AUTH) [self setConnected:NO];
        [self setStatus:err error:YES];
        return;
    }
    [selectName release];
    selectName = [[r objectForKey:@"name"] copy];
    [self loadPath:currentPath];
}

/* ---------- 操作 ---------- */

- (void)refresh:(id)s { [self loadPath:currentPath]; }

- (void)goUp:(id)s
{
    NSString *p;
    if (![currentPath length]) return;
    p = [currentPath stringByDeletingLastPathComponent];
    [self loadPath:[p isEqualToString:@"/"] ? @"" : p];
}

- (void)openSelection:(id)s
{
    int row = [table selectedRow];
    AQEntry *e;
    if (s == table && [table clickedRow] < 0 && [[NSApp currentEvent] type] != NSKeyDown) return; /* 見出しのダブルクリック */
    if (!connected || deleting || [transfer active] || row < 0 || [table numberOfSelectedRows] != 1) return;
    e = [entries objectAtIndex:row];
    if ([e isFolder]) [self loadPath:[e path]];
}

- (void)toggleConnection:(id)s
{
    NSAlert *a;
    if (!connected) {
        [loginPanel beginForWindow:window];
        return;
    }
    a = [[[NSAlert alloc] init] autorelease];
    [a setMessageText:L(@"logout.title")];
    [a setInformativeText:L(@"logout.info")];
    [a addButtonWithTitle:L(@"button.disconnect")];
    [a addButtonWithTitle:L(@"button.cancel")];
    [a beginSheetModalForWindow:window modalDelegate:self
                 didEndSelector:@selector(logoutAlert:code:context:) contextInfo:NULL];
}

- (void)logoutAlert:(NSAlert *)a code:(NSInteger)code context:(void *)ctx
{
    if (code != NSAlertFirstButtonReturn) return;
    [self setLoading:YES];
    [self setStatus:L(@"status.disconnecting") error:NO];
    [worker logout];
}

- (void)loginPanel:(AQLoginPanel *)p submitCode:(NSString *)code
{
#ifdef AQC_UI_TEST
    printf("受け取ったコード: %s\n", [code UTF8String]);
    fflush(stdout);
    [p showError:L(@"login.badcode")];
#else
    [worker loginWithCode:code pkce:[p pkce]];
#endif
}

/* ---------- 通信スレッドからの結果 ---------- */

- (void)workerDidLoadSession:(NSDictionary *)r
{
    NSString *err = [r objectForKey:AQErrorKey];
    [self setLoading:NO];
    if (err) {
        [self setConnected:NO];
        {
            NSString *why = [r objectForKey:AQWarningKey];
            [self setStatus:why ? why : err error:why != nil];
            if (![window attachedSheet]) {
                [loginPanel beginForWindow:window];
                if (why) [loginPanel showError:why];
            }
        }
        return;
    }
    [self setConnected:YES];
    [self loadPath:@""];
}

- (void)workerDidLogin:(NSDictionary *)r
{
    NSString *err = [r objectForKey:AQErrorKey];
    if (err) {
        [loginPanel showError:err];
        return;
    }
    [loginPanel end];
    [self setConnected:YES];
    [self loadPath:@""];
    if ([r objectForKey:AQWarningKey])
        [self showFailures:[NSArray arrayWithObject:[r objectForKey:AQWarningKey]] title:L(@"login.notsaved")];
}

- (void)workerDidLogout:(NSDictionary *)r
{
    NSString *err = [r objectForKey:AQErrorKey];
    [self setLoading:NO];
    [self setConnected:NO];
    [self setStatus:err ? err : L(@"status.disconnected") error:err != nil];
}

- (void)workerListCount:(NSNumber *)n
{
    if (loading)
        [self setStatus:[NSString stringWithFormat:L(@"status.loadingcount"), [n intValue]] error:NO];
}

- (void)workerDidList:(NSDictionary *)r
{
    NSString *err = [r objectForKey:AQErrorKey];
    NSString *p = [r objectForKey:AQPathKey];
    BOOL moved = ![p isEqualToString:currentPath];
    if (!connected) return;
    [self setLoading:NO];
    if (err) {
        [self setResultText:nil];
        /* 許可が取り消された場合だけ未接続に戻す。通信エラーなら表示中の一覧を残す */
        if ([[r objectForKey:AQStatusKey] intValue] == DBX_ERR_AUTH) [self setConnected:NO];
        [self setStatus:err error:YES];
        return;
    }
    [entries setArray:[r objectForKey:AQEntriesKey]];
    AQSortEntries(entries, sortKey, sortAscending);
    [self setCurrentPath:p];
    if (moved) {
        [table deselectAll:nil];
        [table scrollRowToVisible:0];
    }
    [table reloadData];
    if (selectName) {
        unsigned i;
        for (i = 0; i < [entries count]; i++)
            if ([[[entries objectAtIndex:i] name] isEqualToString:selectName]) {
                [table selectRowIndexes:[NSIndexSet indexSetWithIndex:i] byExtendingSelection:NO];
                [table scrollRowToVisible:i];
            }
        [selectName release];
        selectName = nil;
    }
    {
        NSString *s = AQCountText(@"status.count", (int)[entries count]);
        [self setStatus:resultText ? [NSString stringWithFormat:@"%@  /  %@", resultText, s] : s error:NO];
        [self setResultText:nil];
    }
    [[window toolbar] validateVisibleItems];
}

/* ---------- 表 ---------- */

- (NSInteger)numberOfRowsInTableView:(NSTableView *)t { return [entries count]; }

- (NSImage *)iconFor:(AQEntry *)e
{
    NSString *type = [e isFolder] ? NSFileTypeForHFSTypeCode('fldr') : [[[e name] pathExtension] lowercaseString];
    NSImage *i = [iconCache objectForKey:type];
    if (!i) {
        i = [[[[NSWorkspace sharedWorkspace] iconForFileType:type] copy] autorelease];
        [i setSize:NSMakeSize(16, 16)];
        [iconCache setObject:i forKey:type];
    }
    return i;
}

- (id)tableView:(NSTableView *)t objectValueForTableColumn:(NSTableColumn *)c row:(NSInteger)row
{
    NSString *k = [c identifier];
    AQEntry *e = [entries objectAtIndex:row];
    if ([k isEqualToString:@"icon"]) return [self iconFor:e];
    if ([k isEqualToString:@"name"]) return [e name];
    if ([k isEqualToString:@"size"]) return [e sizeText];
    if ([k isEqualToString:@"kind"]) return [e kind];
    return [e modified] ? [dateFormatter stringFromDate:[e modified]] : @"--";
}

- (void)tableView:(NSTableView *)t sortDescriptorsDidChange:(NSArray *)old
{
    NSArray *d = [t sortDescriptors];
    NSMutableArray *selected;
    NSMutableIndexSet *rows;
    unsigned i;
    if (![d count]) return;
    [sortKey release];
    sortKey = [[[d objectAtIndex:0] key] copy];
    sortAscending = [[d objectAtIndex:0] ascending];
    /* 並べ替えても同じ項目を選択したままにする */
    selected = [NSMutableArray array];
    for (i = 0; i < [entries count]; i++)
        if ([t isRowSelected:i]) [selected addObject:[entries objectAtIndex:i]];
    AQSortEntries(entries, sortKey, sortAscending);
    rows = [NSMutableIndexSet indexSet];
    for (i = 0; i < [selected count]; i++)
        [rows addIndex:[entries indexOfObjectIdenticalTo:[selected objectAtIndex:i]]];
    [t reloadData];
    [t selectRowIndexes:rows byExtendingSelection:NO];
}

/* ---------- ツールバーとメニュー ---------- */

- (NSArray *)toolbarDefaultItemIdentifiers:(NSToolbar *)t
{
    return [NSArray arrayWithObjects:TUp, TRefresh, NSToolbarSeparatorItemIdentifier,
            TUpload, TDownload, TNewFolder, NSToolbarFlexibleSpaceItemIdentifier, TConnect, nil];
}

- (NSArray *)toolbarAllowedItemIdentifiers:(NSToolbar *)t
{
    return [[self toolbarDefaultItemIdentifiers:t] arrayByAddingObject:NSToolbarSpaceItemIdentifier];
}

- (NSToolbarItem *)toolbar:(NSToolbar *)t itemForItemIdentifier:(NSString *)ident willBeInsertedIntoToolbar:(BOOL)f
{
    NSToolbarItem *i = [[[NSToolbarItem alloc] initWithItemIdentifier:ident] autorelease];
    NSString *name = L([@"tool." stringByAppendingString:ident]);
    [i setLabel:name];
    [i setPaletteLabel:name];
    [i setImage:tool_image(ident)];
    [i setTarget:self];
    if ([ident isEqualToString:TUp])           [i setAction:@selector(goUp:)];
    else if ([ident isEqualToString:TRefresh]) [i setAction:@selector(refresh:)];
    else if ([ident isEqualToString:TConnect]) [i setAction:@selector(toggleConnection:)];
    else if ([ident isEqualToString:TUpload])  [i setAction:@selector(uploadFiles:)];
    else if ([ident isEqualToString:TDownload]) [i setAction:@selector(downloadFiles:)];
    else                                       [i setAction:@selector(newFolder:)];
    return i;
}

/* 選択がファイルだけなら真（フォルダごとのダウンロードは初期版の対象外） */
- (BOOL)onlyFilesSelected
{
    NSArray *a = [self selectedEntries];
    unsigned i;
    for (i = 0; i < [a count]; i++)
        if ([[a objectAtIndex:i] isFolder]) return NO;
    return [a count] > 0;
}

/* シートが開いたままだと終了できないため、接続シートを閉じてから終了する */
- (void)quit:(id)s
{
    [loginPanel end];
    [self endFolderPanel:nil];
    [NSApp terminate:nil];
}

/* 転送中なら確認し、中止と後片付けが済んでから終了する */
- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication *)a
{
    if (![transfer active]) return NSTerminateNow;
    if ([window attachedSheet]) return NSTerminateCancel; /* 同名の確認に答えるまで待つ */
    if (NSRunAlertPanel(L(@"quit.title"), L(@"quit.info"), L(@"quit.stop"), L(@"button.cancel"), nil)
        != NSAlertDefaultReturn) return NSTerminateCancel;
    if (![transfer active]) return NSTerminateNow; /* 確認している間に終わった */
    quitting = YES;
    [self stopTransfer:nil];
    return NSTerminateLater;
}

- (BOOL)windowShouldClose:(id)s
{
    [self quit:nil];
    return NO;
}

- (BOOL)canPerform:(SEL)a
{
    if (a == @selector(quit:)) return YES;
    if ([window attachedSheet]) return NO;
    if (a == @selector(stopTransfer:)) return (deleting || [transfer active]) && [stopButton isEnabled];
    if (deleting || [transfer active]) return NO;    /* 転送は 1 件ずつ。終わるまで他の通信は行わない */
    if (a == @selector(uploadFiles:) || a == @selector(newFolder:)) return connected && !loading;
    if (a == @selector(downloadFiles:) || a == @selector(deleteFiles:)) return connected && !loading && [self onlyFilesSelected];
    if (a == @selector(goUp:))           return connected && [currentPath length] > 0;
    if (a == @selector(refresh:))        return connected;
    if (a == @selector(openSelection:))
        return connected && [table numberOfSelectedRows] == 1 && [[entries objectAtIndex:[table selectedRow]] isFolder];
    return YES;
}

- (BOOL)validateToolbarItem:(NSToolbarItem *)i
{
    if ([[i itemIdentifier] isEqualToString:TConnect]) {
        NSString *s = connected ? L(@"tool.disconnect") : L(@"tool.connect");
        if (![[i label] isEqualToString:s]) [i setLabel:s];
    }
    return [self canPerform:[i action]];
}

- (BOOL)validateMenuItem:(NSMenuItem *)i
{
    if ([i action] == @selector(toggleConnection:))
        [i setTitle:connected ? L(@"menu.disconnect") : L(@"menu.connect")];
    return [self canPerform:[i action]];
}

/* ---------- 起動と終了 ---------- */

/* 起動完了後にメニューを作ると、アプリ名のメニューが二重に並ぶことがある */
- (void)applicationWillFinishLaunching:(NSNotification *)n { [self buildMenu]; }

- (void)applicationDidFinishLaunching:(NSNotification *)n
{
    entries = [[NSMutableArray alloc] init];
    iconCache = [[NSMutableDictionary alloc] init];
    currentPath = @"";
    sortKey = @"name";
    sortAscending = YES;
    dateFormatter = [[NSDateFormatter alloc] init];
    [dateFormatter setFormatterBehavior:NSDateFormatterBehavior10_4];
    [dateFormatter setDateStyle:NSDateFormatterMediumStyle];
    [dateFormatter setTimeStyle:NSDateFormatterShortStyle];

    [self buildWindow];
    loginPanel = [[AQLoginPanel alloc] initWithTarget:self];
    [window makeKeyAndOrderFront:nil];
    worker = [[AQWorker alloc] initWithDelegate:self
                                         caPath:[[NSBundle mainBundle] pathForResource:@"cacert" ofType:@"pem"]];
    transfer = [[AQTransfer alloc] initWithDelegate:self worker:worker window:window];
#ifdef AQC_UI_TEST
    /* open で起動すると環境変数と標準出力を渡せないため、ここで設定する */
    setenv("https_proxy", "http://127.0.0.1:18090", 1);
    freopen("/tmp/aq_e2e/app.log", "w", stdout);
    [self performSelector:@selector(uiTest) withObject:nil afterDelay:0.5];
#else
    [self setLoading:YES];
    [self setStatus:L(@"status.connecting") error:NO];
    [worker loadSession];
#endif
}

- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication *)a { return YES; }

#ifdef AQC_UI_TEST
/* 画面確認用のビルドだけに入る。見本データを表示し、自分のウインドウだけを画像に書き出す */
- (void)snap:(NSWindow *)w to:(NSString *)file
{
    NSView *f = [[w contentView] superview];
    NSBitmapImageRep *r;
    [w display];
#if defined(__i386__) || defined(__x86_64__)
    /* 新しい macOS では lockFocus で読むと子のビューが写らないため、描き直して画像にする */
    r = [f bitmapImageRepForCachingDisplayInRect:[f bounds]];
    [f cacheDisplayInRect:[f bounds] toBitmapImageRep:r];
#else
    [f lockFocus];
    r = [[[NSBitmapImageRep alloc] initWithFocusedViewRect:[f bounds]] autorelease];
    [f unlockFocus];
#endif
    [[r representationUsingType:NSPNGFileType properties:nil] writeToFile:file atomically:YES];
}

/* メニューバーの左側だけを画像にする（デスクトップは読まない） */
- (void)snapMenuBar
{
    enum { W = 640, H = 22 };
    CGDirectDisplayID d = CGMainDisplayID();
#if defined(__i386__) || defined(__x86_64__)
    /* Intel 版：画面メモリを直接読む関数は新しい SDK に無いため、範囲を指定して画像にする */
    CGImageRef img;
    NSBitmapImageRep *r;
    if (![NSApp isActive] || !(img = CGDisplayCreateImageForRect(d, CGRectMake(0, 0, W, H)))) return;
    r = [[[NSBitmapImageRep alloc] initWithCGImage:img] autorelease];
    CGImageRelease(img);
    [[r representationUsingType:NSPNGFileType properties:[NSDictionary dictionary]] writeToFile:@"/tmp/aq_menubar.png" atomically:YES];
#else
    unsigned char *p = (unsigned char *)CGDisplayBaseAddress(d), *q;
    int x, y, row = CGDisplayBytesPerRow(d);
    NSBitmapImageRep *r = [[[NSBitmapImageRep alloc] initWithBitmapDataPlanes:NULL pixelsWide:W pixelsHigh:H
        bitsPerSample:8 samplesPerPixel:3 hasAlpha:NO isPlanar:NO colorSpaceName:NSDeviceRGBColorSpace
        bytesPerRow:W * 3 bitsPerPixel:24] autorelease];
    if (!p || CGDisplayBitsPerPixel(d) != 32 || ![NSApp isActive]) return;
    for (q = [r bitmapData], y = 0; y < H; y++)
        for (x = 0; x < W; x++, q += 3) memcpy(q, p + y * row + x * 4 + 1, 3);
    [[r representationUsingType:NSPNGFileType properties:nil] writeToFile:@"/tmp/aq_menubar.png" atomically:YES];
#endif
}

- (void)uiTest
{
    static const dbx_entry s[] = {
        { DBX_ENTRY_FILE, "IMG_10.jpg", "/IMG_10.jpg", "2026-12-12T10:30:14Z", NULL, 770368, NULL },
        { DBX_ENTRY_FILE, "IMG_9.jpg", "/IMG_9.jpg", "2026-12-11T23:30:14Z", NULL, 104857600, NULL },
        { DBX_ENTRY_FILE, "とても長い名前のファイルなので途中が省略されるはずです 2026年12月12日 最終版.txt", "/a.txt", "2026-12-12T10:30:13Z", NULL, 496, NULL },
        { DBX_ENTRY_FOLDER, "テスト　フォルダ", "/テスト　フォルダ", NULL, NULL, 0, NULL },
        { DBX_ENTRY_FILE, "noext", "/noext", "2026-01-01T00:00:00Z", NULL, 0, NULL } };
    NSMutableArray *a = [NSMutableArray array];
    unsigned i;
    for (i = 0; i < sizeof s / sizeof s[0]; i++)
        [a addObject:[[[AQEntry alloc] initWithEntry:&s[i]] autorelease]];
    [self setConnected:YES];
    {
        /* 説明書に載せる画面 */
        static const dbx_entry e[] = {
            { DBX_ENTRY_FOLDER, "Documents", "/Documents", NULL, NULL, 0, NULL },
            { DBX_ENTRY_FOLDER, "Photos", "/Photos", NULL, NULL, 0, NULL },
            { DBX_ENTRY_FOLDER, "Work", "/Work", NULL, NULL, 0, NULL },
            { DBX_ENTRY_FILE, "Manual.pdf", "/Manual.pdf", "2026-12-11T01:12:00Z", NULL, 8598323, NULL },
            { DBX_ENTRY_FILE, "Sunset.jpg", "/Sunset.jpg", "2026-12-12T09:30:00Z", NULL, 1770368, NULL } };
        NSMutableArray *d = [NSMutableArray array];
        for (i = 0; i < sizeof e / sizeof e[0]; i++)
            [d addObject:[[[AQEntry alloc] initWithEntry:&e[i]] autorelease]];
        [self workerDidList:[NSDictionary dictionaryWithObjectsAndKeys:d, AQEntriesKey, @"", AQPathKey, nil]];
        [self snap:window to:@"/tmp/aq_doc_main.png"];
    }
    [self workerDidList:[NSDictionary dictionaryWithObjectsAndKeys:a, AQEntriesKey, [NSString stringWithUTF8String:"/写真"], AQPathKey, nil]];
    [self snap:window to:@"/tmp/aq_main.png"];
    /* バージョン情報（アイコンと Credits.rtf）と、メニューの文言 */
    [NSApp orderFrontStandardAboutPanel:nil];
    for (i = 0; i < [[NSApp windows] count]; i++) {
        NSWindow *w = [[NSApp windows] objectAtIndex:i];
        if (w != window && [w isVisible] && [w frame].size.width > 100) [self snap:w to:@"/tmp/aq_about.png"];
    }
    for (i = 0; i < (unsigned)[[NSApp mainMenu] numberOfItems]; i++) {
        NSMenu *m = [[[NSApp mainMenu] itemAtIndex:i] submenu];
        printf("メニュー %s: %s\n", [[m title] UTF8String],
               [[[[m itemArray] valueForKey:@"title"] componentsJoinedByString:@" | "] UTF8String]);
    }
    printf("同梱文書: %s, %s\n", [[[NSBundle mainBundle] pathForResource:@"Privacy" ofType:@"txt"] UTF8String],
           [[[NSBundle mainBundle] pathForResource:@"Licenses" ofType:@"txt"] UTF8String]);
    [self setConnected:NO];
    [self setStatus:L(@"status.disconnected") error:NO];
    [loginPanel beginForWindow:window];
    [self snap:[loginPanel panel] to:@"/tmp/aq_doc_login.png"];
    [loginPanel showError:L(@"login.badcode")];
    [self snap:[loginPanel panel] to:@"/tmp/aq_login.png"];
    [loginPanel performSelector:@selector(toggleServer:) withObject:nil];
    [self snap:[loginPanel panel] to:@"/tmp/aq_login2.png"];
    /* 受付ページへ外から送る。結果は loginPanel:submitCode: が表示する */
    [[NSTask launchedTaskWithLaunchPath:@"/bin/bash" arguments:
        [NSArray arrayWithObjects:@"/tmp/aq_ui/tests/code_test.sh", [loginPanel performSelector:@selector(url)], nil]] retain];
    [self performSelector:@selector(uiTest2) withObject:nil afterDelay:20];
}

- (void)uiTest2
{
    /* キーチェーンの保存と読み戻し。本物とは別の名前の項目を使い、最後に消す */
    {
        const char *real = token_store_service;
        char *got;
        int s;
        token_store_service = "AquaCloudDiskTest";
        printf("キーチェーン 保存=%d", token_store_save("test-1"));
        printf(" 確認=%d 違う内容=%d", token_store_verify("test-1"), token_store_verify("other"));
        printf(" 作り直し=%d 確認=%d", token_store_save("test-2"), token_store_verify("test-2"));
        got = token_store_load(&s);
        printf(" 読み出し=%s", got ? got : "なし");
        free(got);
        printf(" 削除=%d", token_store_delete());
        printf(" 削除後=%d\n", token_store_verify("test-2"));
        token_store_service = real;
    }
    NSMatrix *m = [loginPanel performSelector:@selector(method)];
    [m selectCellAtRow:0 column:1];
    [loginPanel performSelector:@selector(methodChanged:) withObject:nil];
    [self snap:[loginPanel panel] to:@"/tmp/aq_login3.png"];
    [loginPanel end];
    /* 接続情報を読めなかったときの接続画面 */
    [self workerDidLoadSession:[NSDictionary dictionaryWithObjectsAndKeys:@"x", AQErrorKey,
        [NSString stringWithFormat:L(@"login.saved.missing"), -25300], AQWarningKey, nil]];
    [self snap:[loginPanel panel] to:@"/tmp/aq_login4.png"];
    [loginPanel end];
    [self snap:window to:@"/tmp/aq_nosaved.png"];
    [self snapMenuBar];
    [self setConnected:YES];
    [worker useDummyToken];
    [self e2e:nil];
}

/* tests/mock_dropbox.py を相手に、画面の操作と同じ経路を順に通す。結果は標準出力に書く */
- (void)e2e:(id)unused
{
    static int step = 0;
    static BOOL midSnap = NO;
    static NSArray *old = nil;
    NSWindow *sheet = [window attachedSheet];
    NSString *root = [NSString stringWithUTF8String:"/phase4_test"];
    NSArray *three = [NSArray arrayWithObjects:@"/tmp/aq_e2e/a.txt", @"/tmp/aq_e2e/big.bin", @"/tmp/aq_e2e/dir", @"/tmp/aq_e2e/missing.txt", nil];
    if (sheet && step > 1) {
        /* 同名の確認には「両方とも残す」、失敗の報告には OK（どちらも最初のボタン）を押す */
        printf("[sheet] step %d\n", step);
        if (step == 4) [self snap:sheet to:@"/tmp/aq_exists.png"];
        if (step == 3) [self snap:sheet to:@"/tmp/aq_failed.png"];
        /* step 9・10 は「入れ替える」を試す。ボタンが無いシートと、それ以外では既定のボタン */
        {
            NSArray *v = [[sheet contentView] subviews];
            id b = [sheet defaultButtonCell];
            unsigned i;
            for (i = 0; step >= 9 && i < [v count]; i++)
                if ([[v objectAtIndex:i] isKindOfClass:[NSButton class]] &&
                    [[[v objectAtIndex:i] title] isEqualToString:L(@"exists.replace")]) b = [v objectAtIndex:i];
            if (step == 9 && b == [sheet defaultButtonCell]) [self snap:sheet to:@"/tmp/aq_failed2.png"];
            if (step == 10) [self snap:sheet to:@"/tmp/aq_exists2.png"];
            /* step 12 は確認画面で「キャンセル」（既定のボタン）、14 は「削除」を押す */
            if (step == 12) {
                [self snap:sheet to:@"/tmp/aq_delete.png"];
                printf("既定のボタン: %s\n", [[b title] UTF8String]);
            }
            if (step == 13) [self snap:sheet to:@"/tmp/aq_failed3.png"];
            for (i = 0; step == 14 && i < [v count]; i++)
                if ([[v objectAtIndex:i] isKindOfClass:[NSButton class]] &&
                    [[[v objectAtIndex:i] title] isEqualToString:L(@"button.delete")]) b = [v objectAtIndex:i];
            [b performClick:nil];
        }
    } else if ([transfer active]) {
        if (step == 3 && !midSnap && [progressBar doubleValue] > 0.1) {
            midSnap = YES;
            [self snap:window to:@"/tmp/aq_progress.png"];
            printf("転送中の操作: 更新=%d 中止=%d\n", [self canPerform:@selector(refresh:)], [self canPerform:@selector(stopTransfer:)]);
        }
        if (step == 6 && [progressBar doubleValue] > 0.1) [self stopTransfer:nil];
    } else if (!loading) {
        printf("step %d: %s | %s | %d 項目 | 選択 %d\n", step, [[statusField stringValue] UTF8String],
               [[pathField stringValue] UTF8String], (int)[entries count], (int)[table numberOfSelectedRows]);
        fflush(stdout);
        switch (step++) {
        case 0: [self loadPath:@""]; break;
        case 1: [self newFolder:nil]; [folderField setStringValue:@"phase4_test"];
                [self snap:folderPanel to:@"/tmp/aq_folder.png"]; [self createFolder:nil]; break;
        case 2: [self openSelection:nil]; [self startUpload:three toFolder:root]; break;
        case 3: [self startUpload:[NSArray arrayWithObject:@"/tmp/aq_e2e/b/a.txt"] toFolder:currentPath]; break;
        case 4: [table selectAll:nil]; printf("ダウンロード可: %d\n", [self onlyFilesSelected]);
                [self startTransferUI]; [transfer download:[self selectedEntries] toFolder:@"/tmp/aq_e2e/out"]; break;
        case 5: [self startUpload:[NSArray arrayWithObject:@"/tmp/aq_e2e/cancel.bin"] toFolder:currentPath]; break;
        case 6: [self createFolder:nil]; break;
        case 7: {
            /* Finder へのドラッグと同じ呼び出しを順に行う */
            NSPasteboard *pb = [NSPasteboard pasteboardWithName:@"AquaCloudDiskTest"];
            NSIndexSet *files = [NSIndexSet indexSetWithIndexesInRange:NSMakeRange(1, 3)];
            printf("フォルダのドラッグ: %d\n", [self tableView:table writeRowsWithIndexes:[NSIndexSet indexSetWithIndex:0] toPasteboard:pb]);
            printf("ファイルのドラッグ: %d\n", [self tableView:table writeRowsWithIndexes:files toPasteboard:pb]);
            printf("約束した名前: %s\n", [[[self tableView:table namesOfPromisedFilesDroppedAtDestination:
                [NSURL fileURLWithPath:@"/tmp/aq_e2e/drag"] forDraggedRowsWithIndexes:files] componentsJoinedByString:@", "] UTF8String]);
            printf("ドラッグ種別: %s\n", [[[pb propertyListForType:NSFilesPromisePboardType] componentsJoinedByString:@","] UTF8String]);
            break;
        }
        case 8: [self startUpload:[NSArray arrayWithObjects:@"/tmp/aq_e2e/b/a.txt", @"/tmp/aq_e2e/b/phase4_test", nil]
                         toFolder:currentPath]; break;
        case 9: [table selectRowIndexes:[NSIndexSet indexSetWithIndex:2] byExtendingSelection:NO];
                [self startTransferUI]; [transfer download:[self selectedEntries] toFolder:@"/tmp/aq_e2e/out"]; break;
        case 10: old = [entries copy]; /* この後の入れ替えで、a.txt は版が古くなる */
                [self startUpload:[NSArray arrayWithObject:@"/tmp/aq_e2e/a.txt"] toFolder:currentPath]; break;
        case 11: [table selectRowIndexes:[NSIndexSet indexSetWithIndex:2] byExtendingSelection:NO];
                [self deleteFiles:nil]; break;
        case 12: [self startDelete:[old subarrayWithRange:NSMakeRange(1, 2)]]; break; /* 版が古い a.txt だけ消えない */
        case 13: {
            /* Delete キーだけでは何も起きず、Command＋Delete で確認が出ること */
            int i;
            /* 先頭の行はフォルダ。ファイルだけを選ぶ */
            [table selectRowIndexes:[NSIndexSet indexSetWithIndexesInRange:NSMakeRange(1, [entries count] - 1)] byExtendingSelection:NO];
            for (i = 0; i < 2; i++) {
                unichar bs = NSDeleteCharacter;
                NSString *k = [NSString stringWithCharacters:&bs length:1];
                NSEvent *ev = [NSEvent keyEventWithType:NSKeyDown location:NSZeroPoint modifierFlags:i ? NSCommandKeyMask : 0
                    timestamp:0 windowNumber:[window windowNumber] context:nil characters:k charactersIgnoringModifiers:k isARepeat:NO keyCode:51];
                if (i) [window performKeyEquivalent:ev]; else [table keyDown:ev];
                printf("%sDelete: 確認=%d\n", i ? "Command＋" : "", [window attachedSheet] != nil);
            }
            break;
        }
        case 14: [self startDelete:old]; break; /* もう無いファイルは成功とみなす */
        case 15: [self goUp:nil]; break;
        case 16: [table selectAll:nil]; printf("フォルダの削除: %d\n", [self canPerform:@selector(deleteFiles:)]);
                [old release]; [self refresh:nil]; break;
        default: printf("終了\n"); fflush(stdout); [self quit:nil]; return;
        }
    }
    [self performSelector:@selector(e2e:) withObject:nil afterDelay:0.3];
}
#endif
@end
