#import <AppKit/AppKit.h>

#include <fileclipboard/fileclipboard.h>

static NSString *read_message(fileclipboard_status status)
{
    switch (status) {
    case FILECLIPBOARD_NO_FILES:
        return @"No file URLs on the clipboard.";
    case FILECLIPBOARD_CHANGED:
        return @"The clipboard changed during the read. Paste again.";
    case FILECLIPBOARD_INVALID_DATA:
        return @"The clipboard contains an invalid file URL.";
    case FILECLIPBOARD_LIMIT_EXCEEDED:
        return @"The file list exceeds the library limits.";
    case FILECLIPBOARD_TIMED_OUT:
        return @"The clipboard read timed out.";
    default:
        return [NSString stringWithFormat:@"Clipboard read failed (%d).", (int)status];
    }
}

@interface ClipboardExample : NSObject <NSApplicationDelegate, NSMenuItemValidation>
@end

@implementation ClipboardExample {
    fileclipboard_context *_clipboard;
    NSWindow *_window;
    NSTextView *_paths;
    NSTextField *_clipboardStatus;
    BOOL _hasToken;
    fileclipboard_change_token _token;
}

- (void)applicationDidFinishLaunching:(NSNotification *)notification
{
    (void)notification;
    NSMenu *menuBar = [[NSMenu alloc] init];
    NSMenuItem *applicationItem = [[NSMenuItem alloc] init];
    NSMenu *applicationMenu = [[NSMenu alloc] init];
    [applicationMenu addItemWithTitle:@"Quit" action:@selector(terminate:) keyEquivalent:@"q"];
    applicationItem.submenu = applicationMenu;
    [menuBar addItem:applicationItem];

    NSMenuItem *editItem = [[NSMenuItem alloc] init];
    NSMenu *editMenu = [[NSMenu alloc] initWithTitle:@"Edit"];
    NSMenuItem *paste = [editMenu addItemWithTitle:@"Paste" action:@selector(pasteFiles:)
                                   keyEquivalent:@"v"];
    paste.target = self;
    editItem.submenu = editMenu;
    [menuBar addItem:editItem];
    NSApp.mainMenu = menuBar;

    _window = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 760, 360)
        styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskResizable
        backing:NSBackingStoreBuffered defer:NO];
    _window.title = @"libfileclipboard Example";
    _window.minSize = NSMakeSize(440, 220);

    _clipboardStatus = [NSTextField labelWithString:@""];
    _clipboardStatus.lineBreakMode = NSLineBreakByTruncatingTail;
    _clipboardStatus.translatesAutoresizingMaskIntoConstraints = NO;

    NSScrollView *scroll = [NSTextView scrollableTextView];
    scroll.translatesAutoresizingMaskIntoConstraints = NO;
    _paths = (NSTextView *)scroll.documentView;
    _paths.editable = NO;
    _paths.richText = NO;
    _paths.font = [NSFont userFixedPitchFontOfSize:13];
    _paths.textContainerInset = NSMakeSize(10, 10);
    _paths.string = @"Copy files or folders in Finder, then choose Edit → Paste (⌘V).";

    NSView *content = _window.contentView;
    [content addSubview:_clipboardStatus];
    [content addSubview:scroll];
    [NSLayoutConstraint activateConstraints:@[
        [_clipboardStatus.topAnchor constraintEqualToAnchor:content.topAnchor constant:16],
        [_clipboardStatus.leadingAnchor constraintEqualToAnchor:content.leadingAnchor constant:16],
        [_clipboardStatus.trailingAnchor constraintEqualToAnchor:content.trailingAnchor constant:-16],
        [scroll.topAnchor constraintEqualToAnchor:_clipboardStatus.bottomAnchor constant:12],
        [scroll.leadingAnchor constraintEqualToAnchor:content.leadingAnchor constant:16],
        [scroll.trailingAnchor constraintEqualToAnchor:content.trailingAnchor constant:-16],
        [scroll.bottomAnchor constraintEqualToAnchor:content.bottomAnchor constant:-16]
    ]];

    if (fileclipboard_create(&_clipboard) == FILECLIPBOARD_OK) {
        [self refreshClipboardStatus];
        __weak ClipboardExample *example = self;
        [NSTimer scheduledTimerWithTimeInterval:0.35 repeats:YES block:^(NSTimer *timer) {
            (void)timer;
            [example refreshClipboardStatus];
        }];
    } else {
        _clipboardStatus.stringValue = @"Could not open the clipboard.";
    }

    [_window center];
    [_window makeKeyAndOrderFront:nil];
    [NSApp activateIgnoringOtherApps:YES];
}

- (void)refreshClipboardStatus
{
    fileclipboard_change_token token;
    if (fileclipboard_get_change_token(_clipboard, &token) != FILECLIPBOARD_OK) {
        _clipboardStatus.stringValue = @"Clipboard unavailable";
        return;
    }
    BOOL changed = _hasToken && token != _token;
    if (changed && _paths.string.length > 0) {
        _paths.string = @"Clipboard changed. Copy files in Finder and paste to list them.";
    }
    _token = token;
    _hasToken = YES;

    fileclipboard_presence presence = fileclipboard_probe(_clipboard);
    NSString *availability = @"File URL availability unknown";
    if (presence == FILECLIPBOARD_PRESENCE_YES) {
        availability = @"File URLs available";
    } else if (presence == FILECLIPBOARD_PRESENCE_NO) {
        availability = @"No file URLs on the clipboard";
    }
    _clipboardStatus.stringValue =
        [NSString stringWithFormat:@"%@  ·  Clipboard token %llu", availability,
                                   (unsigned long long)token];
}

- (BOOL)validateMenuItem:(NSMenuItem *)item
{
    if (item.action == @selector(pasteFiles:)) {
        return _clipboard && fileclipboard_probe(_clipboard) != FILECLIPBOARD_PRESENCE_NO;
    }
    return YES;
}

- (void)pasteFiles:(id)sender
{
    (void)sender;
    // Refresh first so the timer leaves the new result visible.
    [self refreshClipboardStatus];
    fileclipboard_result *result = NULL;
    fileclipboard_status status = fileclipboard_read_start(_clipboard);
    if (status == FILECLIPBOARD_OK) {
        status = fileclipboard_read_take(_clipboard, &result);
    }
    if (status != FILECLIPBOARD_OK) {
        _paths.string = read_message(status);
        return;
    }

    NSMutableArray<NSString *> *lines = [NSMutableArray array];
    for (size_t i = 0; i < fileclipboard_result_count(result); ++i) {
        NSString *path = [NSString stringWithUTF8String:fileclipboard_result_path(result, i)];
        [lines addObject:[NSString stringWithFormat:@"%zu. %@", i + 1, path]];
    }
    _paths.string = [lines componentsJoinedByString:@"\n"];
    fileclipboard_result_free(result);
}

- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication *)application
{
    (void)application;
    return YES;
}

- (void)applicationWillTerminate:(NSNotification *)notification
{
    (void)notification;
    fileclipboard_destroy(_clipboard);
    _clipboard = NULL;
}

@end

int main(void)
{
    @autoreleasepool {
        NSApplication *app = NSApplication.sharedApplication;
        [app setActivationPolicy:NSApplicationActivationPolicyRegular];
        ClipboardExample *example = [[ClipboardExample alloc] init];
        app.delegate = example;
        [app run];
    }
    return 0;
}
