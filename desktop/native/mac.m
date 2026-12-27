// The tray icon of macOS (a status item of the menu bar), its notifications, and bringing the window to the front.
#import <AppKit/AppKit.h>
#import <UserNotifications/UserNotifications.h>
#include "unix.h"

static void on_main(void (^what)(void)) {
    if ([NSThread isMainThread]) what();
    else dispatch_async(dispatch_get_main_queue(), what);
}

// The loop of the window waits for an event of the app; an empty one ends the wait.
void buk_unix_wake(void) {
    dispatch_async(dispatch_get_main_queue(), ^{
        if (!NSApp) return;
        NSEvent *e = [NSEvent otherEventWithType:NSEventTypeApplicationDefined location:NSZeroPoint modifierFlags:0 timestamp:0
                                    windowNumber:0 context:nil subtype:0 data1:0 data2:0];
        [NSApp postEvent:e atStart:NO];
    });
}

void buk_unix_front(uint32_t pid) {
    on_main(^{
        if (pid != (uint32_t)getpid()) {
            [[NSRunningApplication runningApplicationWithProcessIdentifier:(pid_t)pid] activateWithOptions:NSApplicationActivateAllWindows];
            return;
        }
        if (!NSApp) return;
        for (NSWindow *w in [NSApp orderedWindows]) {
            if (!w.canBecomeKeyWindow || !(w.isVisible || w.isMiniaturized)) continue;
            if (w.isMiniaturized) [w deminiaturize:nil];
            [NSApp activateIgnoringOtherApps:YES];
            [w makeKeyAndOrderFront:nil];
            return;
        }
    });
}

@interface BukTray : NSObject <NSMenuDelegate, UNUserNotificationCenterDelegate>
@end

@implementation BukTray {
@public
    NSStatusItem *item;
    NSMenu *menu;
    BukModel model;
    BukModel wait;      // a model with other items that came while the menu was up
    bool waits, up;
    BukEvents events;
}

- (void)click:(id)sender {
    (void)sender;
    buk_events_push(&events, 1, "");
    buk_unix_wake();
}

- (void)choose:(NSMenuItem *)sender {
    buk_events_push(&events, 2, [sender.representedObject UTF8String] ?: "");
    buk_unix_wake();
}

- (void)menuWillOpen:(NSMenu *)m { if (m == menu) up = true; }

- (void)menuDidClose:(NSMenu *)m {
    if (m != menu) return;
    up = false;
    if (!waits) return;
    // The item that was chosen still sends its action after this.
    dispatch_async(dispatch_get_main_queue(), ^{
        if (!self->waits || self->up) return;
        self->waits = false;
        BukModel next = self->wait;
        self->wait = (BukModel){};
        [self take:next];
    });
}

- (void)write:(const BukItem *)from to:(NSMenuItem *)to {
    to.title = @(from->text) ?: @"";
    to.enabled = from->enabled;
    to.state = from->checked ? NSControlStateValueOn : NSControlStateValueOff;
}

// Fills `into` with the items below `parent`, or writes them into the ones that are there.
- (void)fill:(NSMenu *)into parent:(int32_t)parent anew:(bool)anew {
    NSInteger at = 0;
    into.autoenablesItems = NO;
    for (int32_t i = parent + 1; i < model.len; i++) {
        const BukItem *b = &model.items[i];
        if (b->parent != parent || b->kind == 'e') {
            if (b->kind == 'e' && b->parent == (parent < 0 ? -1 : model.items[parent].parent) && parent >= 0) return;
            continue;
        }
        if (b->kind == '-') {
            if (anew) [into addItem:[NSMenuItem separatorItem]];
            at++;
            continue;
        }
        NSMenuItem *m;
        if (anew) {
            m = [[NSMenuItem alloc] initWithTitle:@"" action:b->kind == 's' ? nil : @selector(choose:) keyEquivalent:@""];
            m.target = self;
            m.representedObject = @(b->id);
            [into addItem:m];
            if (b->kind == 's') m.submenu = [[NSMenu alloc] initWithTitle:@""];
        } else m = [into itemAtIndex:at];
        [self write:b to:m];
        if (b->kind == 's') [self fill:m.submenu parent:i anew:anew];
        at++;
    }
}

- (void)take:(BukModel)next {
    bool same = menu && buk_model_same(&model, &next);
    if (!same && up) {
        if (waits) buk_model_drop(&wait);
        wait = next;
        waits = true;
        return;
    }
    if (waits) {
        buk_model_drop(&wait);
        waits = false;
    }
    buk_model_drop(&model);
    model = next;
    if (!same) {
        menu = [[NSMenu alloc] initWithTitle:@""];
        menu.delegate = self;
    }
    [self fill:menu parent:-1 anew:!same];
    NSString *tip = @(model.tip) ?: @"";
    item.button.toolTip = tip;
    item.button.accessibilityLabel = tip;
    // On macOS a click on the icon opens the menu. Without one it is a click.
    item.menu = model.len ? menu : nil;
    item.button.target = self;
    item.button.action = @selector(click:);
}

- (void)userNotificationCenter:(UNUserNotificationCenter *)center willPresentNotification:(UNNotification *)n
         withCompletionHandler:(void (^)(UNNotificationPresentationOptions))done {
    (void)center; (void)n;
    done(UNNotificationPresentationOptionBanner | UNNotificationPresentationOptionList);
}

- (void)userNotificationCenter:(UNUserNotificationCenter *)center didReceiveNotificationResponse:(UNNotificationResponse *)r
         withCompletionHandler:(void (^)(void))done {
    (void)center;
    if ([r.actionIdentifier isEqualToString:UNNotificationDefaultActionIdentifier]) {
        NSString *id = r.notification.request.content.userInfo[@"id"];
        buk_events_push(&events, 3, id.UTF8String ?: "");
        buk_unix_wake();
    }
    done();
}
@end

static NSImage *picture(const uint8_t *rgba, uint32_t w, uint32_t h) {
    NSImage *image = nil;
    if (w && h) {
        NSBitmapImageRep *rep = [[NSBitmapImageRep alloc] initWithBitmapDataPlanes:NULL pixelsWide:w pixelsHigh:h bitsPerSample:8
            samplesPerPixel:4 hasAlpha:YES isPlanar:NO colorSpaceName:NSDeviceRGBColorSpace
            bitmapFormat:NSBitmapFormatAlphaNonpremultiplied bytesPerRow:w * 4 bitsPerPixel:32];
        if (!rep) return nil;
        memcpy(rep.bitmapData, rgba, (size_t)w * h * 4);
        image = [[NSImage alloc] initWithSize:NSMakeSize(w, h)];
        [image addRepresentation:rep];
    } else image = [NSApp.applicationIconImage copy];
    image.size = NSMakeSize(18, 18);
    return image;
}

// The icon in the Dock. A bundle has one of its own.
void buk_unix_icon(const uint8_t *rgba, uint32_t w, uint32_t h) {
    if (!w || !h || NSBundle.mainBundle.bundleIdentifier) return;
    NSImage *image = picture(rgba, w, h);
    image.size = NSMakeSize(w, h);
    if (image) on_main(^{ [NSApplication sharedApplication].applicationIconImage = image; });
}

// `rgba` with a width of 0: the icon of the app. 0 when `model` can't be read or this is not the main thread.
uint64_t buk_unix_tray_open(const uint8_t *model, uint64_t n, const uint8_t *rgba, uint32_t w, uint32_t h) {
    BukModel first;
    if (![NSThread isMainThread] || !buk_model_read(&first, model, n)) return 0;
    [NSApplication sharedApplication];
    BukTray *t = [BukTray new];
    pthread_mutex_init(&t->events.mu, NULL);
    t->item = [NSStatusBar.systemStatusBar statusItemWithLength:NSSquareStatusItemLength];
    t->item.button.image = picture(rgba, w, h);
    [t take:first];
    return (uint64_t)(uintptr_t)CFBridgingRetain(t);
}

static BukTray *tray(uint64_t h) { return (__bridge BukTray *)(void *)(uintptr_t)h; }

void buk_unix_tray_set(uint64_t h, const uint8_t *model, uint64_t n) {
    BukTray *t = tray(h);
    BukModel next;
    if (!buk_model_read(&next, model, n)) return;
    on_main(^{ [t take:next]; });
}

void buk_unix_tray_icon(uint64_t h, const uint8_t *rgba, uint32_t w, uint32_t ht) {
    BukTray *t = tray(h);
    NSImage *image = picture(rgba, w, ht);
    if (image) on_main(^{ t->item.button.image = image; });
}

// Without a bundle the system takes no notification from an app itself, so its script tool shows it; that one can't be clicked.
static void by_script(NSString *title, NSString *text) {
    NSTask *task = [NSTask new];
    task.executableURL = [NSURL fileURLWithPath:@"/usr/bin/osascript"];
    task.arguments = @[ @"-e", @"on run argv", @"-e", @"display notification (item 2 of argv) with title (item 1 of argv)",
                        @"-e", @"end run", title, text ];
    [task launchAndReturnError:nil];
}

void buk_unix_tray_notify(uint64_t h, const uint8_t *what) {
    BukTray *t = tray(h);
    const char *id = (const char *)what, *title = id + strlen(id) + 1, *text = title + strlen(title) + 1;
    NSString *i = @(id) ?: @"", *a = @(title) ?: @"", *b = @(text) ?: @"";
    on_main(^{
        if (!NSBundle.mainBundle.bundleIdentifier) { by_script(a, b); return; }
        UNUserNotificationCenter *center = UNUserNotificationCenter.currentNotificationCenter;
        center.delegate = t;
        UNMutableNotificationContent *c = [UNMutableNotificationContent new];
        c.title = a;
        c.body = b;
        c.userInfo = @{ @"id" : i };
        [center requestAuthorizationWithOptions:UNAuthorizationOptionAlert completionHandler:^(BOOL ok, NSError *e) {
            (void)e;
            // One name, so that a newer one takes the place of the last.
            if (ok) [center addNotificationRequest:[UNNotificationRequest requestWithIdentifier:@"buk" content:c trigger:nil] withCompletionHandler:nil];
        }];
    });
}

int64_t buk_unix_tray_next(uint64_t h, uint8_t *out, uint64_t cap) { return buk_events_pop(&tray(h)->events, out, cap); }

uint32_t buk_unix_tray_there(uint64_t h) { (void)h; return 1; }

void buk_unix_tray_close(uint64_t h) {
    BukTray *t = CFBridgingRelease((void *)(uintptr_t)h);
    void (^end)(void) = ^{
        if (NSBundle.mainBundle.bundleIdentifier) UNUserNotificationCenter.currentNotificationCenter.delegate = nil;
        [t->menu cancelTracking];
        [NSStatusBar.systemStatusBar removeStatusItem:t->item];
        t->item = nil;
        t->waits = false;
        buk_model_drop(&t->model);
        buk_model_drop(&t->wait);
        buk_events_drop(&t->events);
    };
    if ([NSThread isMainThread]) end();
    else dispatch_sync(dispatch_get_main_queue(), end);
}

// Chooses the item with this id as a click would, for the tests: 1 when it is there and not grey.
uint32_t buk_unix_tray_pick(uint64_t h, const uint8_t *id) {
    BukTray *t = tray(h);
    NSString *want = @((const char *)id);
    NSMutableArray<NSMenu *> *menus = [NSMutableArray arrayWithObject:t->menu];
    while (menus.count) {
        NSMenu *m = menus.lastObject;
        [menus removeLastObject];
        for (NSInteger i = 0; i < m.numberOfItems; i++) {
            NSMenuItem *x = [m itemAtIndex:i];
            if (x.submenu) [menus addObject:x.submenu];
            else if (x.enabled && [x.representedObject isEqual:want]) {
                [m performActionForItemAtIndex:i];
                return 1;
            }
        }
    }
    return 0;
}
