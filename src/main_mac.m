#import <Cocoa/Cocoa.h>
#include "app.h"
#include "keys.h"
#include <dlfcn.h>
#include <copyfile.h>
#define ENGINE_API(X)                                                                                                                                    \
    X(headless_main) X(engine_bind) X(app_init) X(app_restore_session) X(app_should_quit) X(app_close) X(app_set_active) X(app_open_path)               \
    X(app_files_changed) X(app_mouse_moved) X(app_cursor_at) X(app_resize) X(app_dirty_add) X(app_draw) X(app_term_focused) X(app_term_key)          \
    X(git_commit_go) X(app_command) X(app_insert_text) X(app_set_marked) X(app_caret_rect) X(app_mouse) X(app_scroll) X(app_menu) X(app_menu_enabled) \
    X(app_doc) X(keys_load) X(keys_count) X(keys_at) X(app_key_recording) X(app_key_record) X(app_magnify)
typedef struct {
    App *g;
#define X(n) __typeof__(n) *n;
    ENGINE_API(X)
#undef X
} Eng;
@class PapView;
@interface Win : NSObject <NSWindowDelegate> {
  @public
    Eng e;
    FSEventStreamRef st;
    int closed;
}
@property(strong) NSWindow *win;
@property(strong) PapView *view;
@end
static NSMutableArray<Win *> *g_wins, *g_dead;
static Win *g_first;
static const char *g_test;
static const PlatHost HOST;
static int mods_of(NSEventModifierFlags f) {
    int m = 0;
    if (f & NSEventModifierFlagShift) m |= MOD_SHIFT;
    if (f & NSEventModifierFlagCommand) m |= MOD_CMD;
    if (f & NSEventModifierFlagOption) m |= MOD_ALT;
    if (f & NSEventModifierFlagControl) m |= MOD_CTRL;
    return m;
}
@interface PapView : NSView <NSTextInputClient>
@property int *pick;
@property Eng *e;
@end
@implementation PapView {
    NSString *_marked;
    NSTrackingArea *_ta;
}
- (instancetype)initWithFrame:(NSRect)r {
    if ((self = [super initWithFrame:r])) {
        [self registerForDraggedTypes:@[ NSPasteboardTypeFileURL ]];
    }
    return self;
}
- (BOOL)isFlipped { return YES; }
- (BOOL)isOpaque { return YES; }
- (BOOL)acceptsFirstResponder { return YES; }
- (BOOL)acceptsFirstMouse:(NSEvent *)e { return YES; }
- (BOOL)mouseDownCanMoveWindow { return NO; }
- (void)updateTrackingAreas {
    if (_ta) [self removeTrackingArea:_ta];
    _ta = [[NSTrackingArea alloc] initWithRect:self.bounds
                                       options:NSTrackingMouseMoved | NSTrackingActiveInKeyWindow |
                                               NSTrackingInVisibleRect | NSTrackingCursorUpdate
                                         owner:self
                                      userInfo:nil];
    [self addTrackingArea:_ta];
    [super updateTrackingAreas];
}
- (void)updateCursorAt:(NSPoint)p {
    switch (_e->app_cursor_at(p.x, p.y)) {
    case 1: [[NSCursor IBeamCursor] set]; break;
    case 2: [[NSCursor resizeLeftRightCursor] set]; break;
    case 3: [[NSCursor resizeUpDownCursor] set]; break;
    case 4: [[NSCursor pointingHandCursor] set]; break;
    default: [[NSCursor arrowCursor] set]; break;
    }
}
- (void)mouseMoved:(NSEvent *)e {
    NSPoint p = [self convertPoint:e.locationInWindow fromView:nil];
    [self updateCursorAt:p];
    _e->app_mouse_moved(p.x, p.y);
}
- (void)cursorUpdate:(NSEvent *)e { [self updateCursorAt:[self convertPoint:e.locationInWindow fromView:nil]]; }
- (void)drawRect:(NSRect)dirty {
    CGContextRef c = [[NSGraphicsContext currentContext] CGContext];
    NSSize s = self.bounds.size;
    _e->app_resize(s.width, s.height);
    const NSRect *rs;
    NSInteger nr;
    [self getRectsBeingDrawn:&rs count:&nr];
    for (NSInteger i = 0; i < nr; i++) _e->app_dirty_add(rs[i].origin.x, rs[i].origin.y, rs[i].size.width, rs[i].size.height);
    if (!nr) _e->app_dirty_add(dirty.origin.x, dirty.origin.y, dirty.size.width, dirty.size.height);
    _e->app_draw(c);
}
- (void)keyDown:(NSEvent *)e {
    NSEventModifierFlags f = e.modifierFlags;
    if (_e->app_term_focused() && !(f & NSEventModifierFlagCommand) && !_marked.length) {
        NSString *ci = e.charactersIgnoringModifiers;
        unichar u = ci.length ? [ci characterAtIndex:0] : 0;
        int m = mods_of(f), k = 0;
        switch (u) {
        case NSUpArrowFunctionKey: k = K_UP; break;
        case NSDownArrowFunctionKey: k = K_DOWN; break;
        case NSLeftArrowFunctionKey: k = K_LEFT; break;
        case NSRightArrowFunctionKey: k = K_RIGHT; break;
        case NSHomeFunctionKey: k = K_HOME; break;
        case NSEndFunctionKey: k = K_END; break;
        case NSPageUpFunctionKey: k = K_PGUP; break;
        case NSPageDownFunctionKey: k = K_PGDN; break;
        case NSDeleteFunctionKey: k = K_DEL; break;
        case 0x7f: k = K_BS; break;
        case '\r': case 3: k = K_RET; break;
        case '\t': k = (f & NSEventModifierFlagShift) ? K_BACKTAB : K_TAB; break;
        case 0x19: k = K_BACKTAB; break;
        case 0x1b: k = K_ESC; break;
        default: if (u >= NSF1FunctionKey && u <= NSF12FunctionKey) k = K_F1 + (u - NSF1FunctionKey); break;
        }
        if (k ? _e->app_term_key(k, 0, m) : ((f & NSEventModifierFlagControl) && _e->app_term_key(0, u, m))) return;
    }
    if (_e->g->ov == OV_GITCOMMIT && (f & NSEventModifierFlagCommand) && (e.keyCode == 36 || e.keyCode == 76)) { _e->git_commit_go((f & (NSEventModifierFlagShift | NSEventModifierFlagOption)) != 0); [self setNeedsDisplay:YES]; return; }
    if (_e->g->ov && (f & NSEventModifierFlagShift) && (e.keyCode == 36 || e.keyCode == 76)) { _e->app_command("insertNewlineShift:"); return; }
    if ((f & NSEventModifierFlagControl) && !(f & NSEventModifierFlagCommand) &&
        [e.charactersIgnoringModifiers isEqualToString:@"c"]) {
        _e->app_command("rosettaInterrupt:");
        return;
    }
    [self interpretKeyEvents:@[ e ]];
}
- (void)doCommandBySelector:(SEL)sel { _e->app_command(sel_getName(sel)); }
- (void)insertText:(id)s replacementRange:(NSRange)r {
    NSString *str = [s isKindOfClass:[NSAttributedString class]] ? [s string] : s;
    _marked = nil;
    _e->app_insert_text(str.UTF8String ? str.UTF8String : "");
}
- (void)setMarkedText:(id)s selectedRange:(NSRange)sel replacementRange:(NSRange)r {
    NSString *str = [s isKindOfClass:[NSAttributedString class]] ? [s string] : s;
    _marked = str.length ? [str copy] : nil;
    _e->app_set_marked(_marked ? _marked.UTF8String : "");
}
- (void)unmarkText { _marked = nil; _e->app_set_marked(""); }
- (BOOL)hasMarkedText { return _marked.length > 0; }
- (NSRange)markedRange { return _marked.length ? NSMakeRange(0, _marked.length) : NSMakeRange(NSNotFound, 0); }
- (NSRange)selectedRange { return NSMakeRange(_marked.length, 0); }
- (NSArray<NSAttributedStringKey> *)validAttributesForMarkedText { return @[]; }
- (NSAttributedString *)attributedSubstringForProposedRange:(NSRange)r actualRange:(NSRangePointer)a { return nil; }
- (NSUInteger)characterIndexForPoint:(NSPoint)p { return NSNotFound; }
- (NSRect)firstRectForCharacterRange:(NSRange)r actualRange:(NSRangePointer)a {
    double x, y, h;
    _e->app_caret_rect(&x, &y, &h);
    NSRect wr = [self convertRect:NSMakeRect(x, y, 1, h) toView:nil];
    return [self.window convertRectToScreen:wr];
}
- (void)mouseEvent:(NSEvent *)e type:(int)t {
    NSPoint p = [self convertPoint:e.locationInWindow fromView:nil];
    _e->app_mouse(t, p.x, p.y, (int)e.clickCount, mods_of(e.modifierFlags));
}
- (void)mouseDown:(NSEvent *)e { [self mouseEvent:e type:0]; }
- (void)rightMouseDown:(NSEvent *)e { [self mouseEvent:e type:3]; }
- (void)menuPick:(NSMenuItem *)m { if (self.pick) *self.pick = (int)m.tag - 1000; }
- (void)mouseDragged:(NSEvent *)e { [self mouseEvent:e type:1]; }
- (void)mouseUp:(NSEvent *)e { [self mouseEvent:e type:2]; [self updateCursorAt:[self convertPoint:e.locationInWindow fromView:nil]]; }
- (void)magnifyWithEvent:(NSEvent *)e {
    NSPoint p = [self convertPoint:e.locationInWindow fromView:nil];
    _e->app_magnify(p.x, p.y, e.magnification);
}
- (void)scrollWheel:(NSEvent *)e {
    _e->g->scroll_mods = mods_of(e.modifierFlags);
    NSPoint p = [self convertPoint:e.locationInWindow fromView:nil];
    _e->app_scroll(p.x, p.y, e.scrollingDeltaX, e.scrollingDeltaY, e.hasPreciseScrollingDeltas);
}
- (void)menuAction:(NSMenuItem *)m { _e->app_menu((int)m.tag); }
- (BOOL)validateMenuItem:(NSMenuItem *)m {
    const App *g = _e->g;
    if (m.tag == M_SAN_NONE || m.tag == M_SAN_ASAN || m.tag == M_SAN_TSAN)
        m.state = (g->sanitize == (int)(m.tag - M_SAN_NONE)) ? NSControlStateValueOn : NSControlStateValueOff;
    if (m.tag == M_SOFT_WRAP) m.state = (_e->app_doc() && _e->app_doc()->wrap) ? NSControlStateValueOn : NSControlStateValueOff;
    if (m.tag == M_SPLIT) m.state = g->npane > 1 ? NSControlStateValueOn : NSControlStateValueOff;
    if (m.tag == M_SPLIT_ORIENT) m.state = g->split_stack ? NSControlStateValueOn : NSControlStateValueOff;
    if (m.tag == M_BPMUTE) m.state = g->bp_mute ? NSControlStateValueOn : NSControlStateValueOff;
    if (m.tag == M_SIDE_RIGHT) m.state = g->side_right ? NSControlStateValueOn : NSControlStateValueOff;
    if (m.tag == M_PANEL_RIGHT) m.state = g->panel_right ? NSControlStateValueOn : NSControlStateValueOff;
    if (m.action == @selector(menuAction:)) return _e->app_menu_enabled((int)m.tag);
    return YES;
}
- (NSDragOperation)draggingEntered:(id<NSDraggingInfo>)s { return NSDragOperationCopy; }
- (BOOL)performDragOperation:(id<NSDraggingInfo>)s {
    NSArray<NSURL *> *urls = [s.draggingPasteboard readObjectsForClasses:@[ [NSURL class] ]
                                                                 options:@{ NSPasteboardURLReadingFileURLsOnlyKey : @YES }];
    for (NSURL *u in urls) _e->app_open_path(u.fileSystemRepresentation);
    return urls.count > 0;
}
@end
static Win *W(void *w) { return (__bridge Win *)w; }
static void h_redraw(void *w) { if (!W(w)->closed) [W(w).view setNeedsDisplay:YES]; }
static void h_redraw_rect(void *w, double x, double y, double ww, double h) { if (!W(w)->closed) [W(w).view setNeedsDisplayInRect:NSMakeRect(x, y, ww, h)]; }
static void h_set_title(void *w, const char *t) {
    if (!W(w).win || W(w)->closed) return;
    NSString *ts = [NSString stringWithUTF8String:t];
    W(w).win.title = ts ? ts : @APP_NAME;
}
static NSPasteboard *clip(void *w) {
    static NSPasteboard *own;
    if (!W(w)->e.g->headless) return NSPasteboard.generalPasteboard;
    if (!own) own = [NSPasteboard pasteboardWithUniqueName];
    return own;
}
static void h_clipboard_set(void *w, const char *s, size_t n) {
    NSString *str = [[NSString alloc] initWithBytes:s length:n encoding:NSUTF8StringEncoding];
    if (!str) str = [[NSString alloc] initWithBytes:s length:n encoding:NSISOLatin1StringEncoding];
    if (!str) return;
    NSPasteboard *pb = clip(w);
    [pb clearContents];
    [pb setString:str forType:NSPasteboardTypeString];
}
static char *h_clipboard_get(void *w, size_t *n) {
    NSString *s = [clip(w) stringForType:NSPasteboardTypeString];
    if (!s) return NULL;
    const char *u = s.UTF8String;
    if (!u) return NULL;
    *n = strlen(u);
    return strdup(u);
}
static char *h_open_panel(void *w) {
    if (!W(w).win || W(w)->closed) return NULL;
    NSOpenPanel *p = [NSOpenPanel openPanel];
    p.canChooseFiles = YES;
    p.canChooseDirectories = YES;
    p.allowsMultipleSelection = NO;
    p.message = @"Choose a file, or a folder to open as a project";
    if ([p runModal] == NSModalResponseOK) return strdup(p.URL.fileSystemRepresentation);
    return NULL;
}
static char *h_save_panel(void *w, const char *name) {
    if (!W(w).win || W(w)->closed) return NULL;
    NSSavePanel *p = [NSSavePanel savePanel];
    NSString *ns = [NSString stringWithUTF8String:name];
    p.nameFieldStringValue = ns ? ns : @"untitled";
    if ([p runModal] == NSModalResponseOK) return strdup(p.URL.fileSystemRepresentation);
    return NULL;
}
static int h_alert(void *w, const char *msg, const char *info, const char *b1, const char *b2, const char *b3) {
    const App *g = W(w)->e.g;
    if (!W(w).win || W(w)->closed) return g->headless && g->test_alert ? g->test_alert - 1 : 2;
    NSAlert *a = [NSAlert new];
    NSString *ms = [NSString stringWithUTF8String:msg];
    a.messageText = ms ? ms : @"";
    NSString *is = info ? [NSString stringWithUTF8String:info] : nil;
    a.informativeText = is ? is : @"";
    if (b1) [a addButtonWithTitle:@(b1)];
    if (b2) [a addButtonWithTitle:@(b2)];
    if (b3) [a addButtonWithTitle:@(b3)];
    NSModalResponse r = [a runModal];
    return (int)(r - NSAlertFirstButtonReturn);
}
static int h_menu(void *w, const char *const *items, int n, double x, double y) {
    PapView *v = W(w).view;
    if (!v || W(w)->closed) {
        App *g = W(w)->e.g;
        size_t k = 0;
        for (int i = 0; i < n && k + 2 < sizeof(g->test_menu); i++) k += (size_t)snprintf(g->test_menu + k, sizeof(g->test_menu) - k, "%s|", items[i]);
        if (!g->headless) return -1;
        int pick = g->test_pick;
        if (g->test_pick_next) { g->test_pick = g->test_pick_next - 1; g->test_pick_next = 0; }
        return pick;
    }
    NSMenu *m = [[NSMenu alloc] initWithTitle:@""], *cur = m, *stack[4];
    double z = W(w)->e.g->ui_zoom;
    NSFont *mf = z > 0 ? [NSFont menuFontOfSize:[NSFont menuFontOfSize:0].pointSize * z] : nil;
    int sp = 0;
    m.autoenablesItems = NO;
    if (mf) m.font = mf;
    for (int i = 0; i < n; i++) {
        if (!strcmp(items[i], "<")) { if (sp) cur = stack[--sp]; continue; }
        if (items[i][0] == '>' && sp < 4) {
            NSMenuItem *head = [cur addItemWithTitle:@(items[i] + 1) action:nil keyEquivalent:@""];
            NSMenu *sub = [[NSMenu alloc] initWithTitle:@(items[i] + 1)];
            sub.autoenablesItems = NO;
            if (mf) sub.font = mf;
            [cur setSubmenu:sub forItem:head];
            stack[sp++] = cur;
            cur = sub;
            continue;
        }
        if (!strcmp(items[i], "-")) { [cur addItem:[NSMenuItem separatorItem]]; continue; }
        int off = items[i][0] == '!';
        NSMenuItem *it = [cur addItemWithTitle:@(items[i] + off) action:@selector(menuPick:) keyEquivalent:@""];
        it.enabled = !off;
        it.tag = 1000 + i;
        it.target = v;
    }
    int pick = -1;
    v.pick = &pick;
    [m popUpMenuPositioningItem:nil atLocation:NSMakePoint(x, y) inView:v];
    v.pick = NULL;
    return pick;
}
static void fs_event(ConstFSEventStreamRef st, void *ctx, size_t n, void *paths, const FSEventStreamEventFlags *fl, const FSEventStreamEventId *ids) {
    char **p = paths;
    int hit = 0;
    for (size_t i = 0; i < n; i++)
        hit |= (fl[i] & (kFSEventStreamEventFlagItemCreated | kFSEventStreamEventFlagItemRemoved | kFSEventStreamEventFlagItemRenamed | kFSEventStreamEventFlagMustScanSubDirs)) && !strstr(p[i], "/.git/");
    if (hit && !W(ctx)->closed) W(ctx)->e.app_files_changed();
}
static void h_watch(void *w, const char *root) {
    Win *x = W(w);
    if (x->st) { FSEventStreamStop(x->st); FSEventStreamInvalidate(x->st); FSEventStreamRelease(x->st); x->st = NULL; }
    NSString *r = root && !x->closed ? [NSString stringWithUTF8String:root] : nil;
    if (!r) return;
    FSEventStreamContext cx = { 0, w, NULL, NULL, NULL };
    x->st = FSEventStreamCreate(NULL, fs_event, &cx, (__bridge CFArrayRef)@[ r ], kFSEventStreamEventIdSinceNow, 0.3, kFSEventStreamCreateFlagFileEvents | kFSEventStreamCreateFlagNoDefer);
    if (!x->st) return;
    FSEventStreamSetDispatchQueue(x->st, dispatch_get_main_queue());
    FSEventStreamStart(x->st);
}
static int h_trash(void *w, const char *path) {
    if (W(w)->e.g->headless) return remove(path) == 0 ? 0 : -1;
    NSError *e = nil;
    return [[NSFileManager defaultManager] trashItemAtURL:[NSURL fileURLWithPath:@(path)] resultingItemURL:nil error:&e] ? 0 : -1;
}
static void h_reveal(void *w, const char *path) {
    if (path && *path) [[NSWorkspace sharedWorkspace] activateFileViewerSelectingURLs:@[ [NSURL fileURLWithPath:@(path)] ]];
}
static int h_resource(void *w, const char *name, char *out, size_t cap) {
    NSString *nm = @(name);
    NSString *p = [[NSBundle mainBundle] pathForResource:nm.stringByDeletingPathExtension ofType:nm.pathExtension];
    if (!p) {
        NSString *exe = [[NSBundle mainBundle] executablePath];
        p = [[[exe stringByDeletingLastPathComponent] stringByAppendingPathComponent:@"../Rosetta Stoned.app/Contents/Resources"] stringByAppendingPathComponent:nm];
        if (![[NSFileManager defaultManager] fileExistsAtPath:p]) return 0;
    }
    snprintf(out, cap, "%s", p.fileSystemRepresentation);
    return 1;
}
static NSMenuItem *add(NSMenu *m, NSString *title, int tag, NSString *key, NSEventModifierFlags mods) {
    NSMenuItem *it = [[NSMenuItem alloc] initWithTitle:title action:@selector(menuAction:) keyEquivalent:key ? key : @""];
    it.tag = tag;
    it.keyEquivalentModifierMask = mods;
    [m addItem:it];
    return it;
}
static NSMenu *submenu(NSMenu *bar, NSString *title) {
    NSMenuItem *top = [[NSMenuItem alloc] initWithTitle:title action:nil keyEquivalent:@""];
    NSMenu *m = [[NSMenu alloc] initWithTitle:title];
    top.submenu = m;
    [bar addItem:top];
    return m;
}
static NSString *fkey(unichar k) { return [NSString stringWithCharacters:&k length:1]; }
static NSString *key_ns(const char *k) {
    static const struct { const char *n; unichar u; } SP[] = { { "Esc", 0x1b }, { "Up", NSUpArrowFunctionKey }, { "Down", NSDownArrowFunctionKey },
                                                               { "Left", NSLeftArrowFunctionKey }, { "Right", NSRightArrowFunctionKey }, { "Return", '\r' },
                                                               { "Tab", '\t' }, { "Space", ' ' }, { "Delete", NSDeleteFunctionKey } };
    if (k[0] == 'F' && k[1] >= '1' && k[1] <= '9') return fkey((unichar)(NSF1FunctionKey + atoi(k + 1) - 1));
    for (size_t i = 0; i < sizeof(SP) / sizeof(SP[0]); i++) if (!strcmp(k, SP[i].n)) return fkey(SP[i].u);
    return @(k);
}
static NSEventModifierFlags ns_mods(int m) {
    return ((m & MOD_CMD) ? NSEventModifierFlagCommand : 0) | ((m & MOD_SHIFT) ? NSEventModifierFlagShift : 0) |
           ((m & MOD_ALT) ? NSEventModifierFlagOption : 0) | ((m & MOD_CTRL) ? NSEventModifierFlagControl : 0);
}
static void h_set_key(void *w, int tag, const char *key, int mods) {
    for (NSMenuItem *top in NSApp.mainMenu.itemArray) {
        NSMenuItem *it = [top.submenu itemWithTag:tag];
        if (it) { it.keyEquivalent = key_ns(key); it.keyEquivalentModifierMask = ns_mods(mods); }
    }
}
static void ev_key(NSEvent *e, char *out, size_t cap) {
    NSString *k = [e charactersByApplyingModifiers:0];
    unichar u = k.length ? [k characterAtIndex:0] : 0;
    const char *nm = u == 0x1b ? "Esc" : u == NSUpArrowFunctionKey ? "Up" : u == NSDownArrowFunctionKey ? "Down" : u == NSLeftArrowFunctionKey ? "Left" :
                     u == NSRightArrowFunctionKey ? "Right" : u == '\r' ? "Return" : u == '\t' ? "Tab" : u == ' ' ? "Space" : u == 0x7f ? "Backspace" :
                     u == NSDeleteFunctionKey ? "Delete" : NULL;
    if (u >= NSF1FunctionKey && u <= NSF12FunctionKey) snprintf(out, cap, "F%d", u - NSF1FunctionKey + 1);
    else if (nm) snprintf(out, cap, "%s", nm);
    else snprintf(out, cap, "%s", k.lowercaseString.UTF8String ? k.lowercaseString.UTF8String : "");
}
static Win *key_win(void) {
    for (Win *w in g_wins) if (w.win.isKeyWindow) return w;
    return g_wins.firstObject;
}
static void build_menus(Eng *e, id del) {
    e->keys_load();
    NSMenu *bar = [NSMenu new];
    NSMenu *app = submenu(bar, @APP_NAME), *cur = app;
    [app addItemWithTitle:@"About " APP_NAME action:@selector(orderFrontStandardAboutPanel:) keyEquivalent:@""];
    [app addItem:[NSMenuItem separatorItem]];
    const char *curname = APP_NAME;
    for (int i = 0; i < e->keys_count(); i++) {
        MenuCmd *m = e->keys_at(i);
        if (strcmp(m->menu, curname)) {
            if (cur == app) {
                [app addItem:[NSMenuItem separatorItem]];
                [app addItemWithTitle:@"Hide " APP_NAME action:@selector(hide:) keyEquivalent:@"h"];
                NSMenuItem *ho = [app addItemWithTitle:@"Hide Others" action:@selector(hideOtherApplications:) keyEquivalent:@"h"];
                ho.keyEquivalentModifierMask = NSEventModifierFlagCommand | NSEventModifierFlagOption;
                [app addItemWithTitle:@"Show All" action:@selector(unhideAllApplications:) keyEquivalent:@""];
                [app addItem:[NSMenuItem separatorItem]];
                [app addItemWithTitle:@"Quit " APP_NAME action:@selector(terminate:) keyEquivalent:@"q"];
            }
            cur = submenu(bar, @(m->menu));
            curname = m->menu;
        }
        if (!m->tag) { [cur addItem:[NSMenuItem separatorItem]]; continue; }
        add(cur, @(m->title), m->tag, key_ns(m->key), ns_mods(m->mods));
    }
    NSMenu *win = submenu(bar, @"Window");
    [win addItemWithTitle:@"Minimize" action:@selector(performMiniaturize:) keyEquivalent:@"m"];
    [win addItemWithTitle:@"Zoom" action:@selector(performZoom:) keyEquivalent:@""];
    [win addItem:[NSMenuItem separatorItem]];
    NSMenuItem *cy = [win addItemWithTitle:@"Cycle Through Windows" action:@selector(cycle:) keyEquivalent:@"`"];
    cy.target = del;
    cy = [win addItemWithTitle:@"Cycle Backwards" action:@selector(cycle:) keyEquivalent:@"~"];
    cy.keyEquivalentModifierMask = NSEventModifierFlagCommand | NSEventModifierFlagShift;
    cy.target = del;
    cy.tag = 1;
    NSApp.mainMenu = bar;
    NSApp.windowsMenu = win;
    [NSEvent addLocalMonitorForEventsMatchingMask:NSEventMaskKeyDown handler:^NSEvent *(NSEvent *ev) {
        Win *k = key_win();
        if (!k || !k->e.app_key_recording()) return ev;
        char kb[32];
        ev_key(ev, kb, sizeof(kb));
        k->e.app_key_record(kb, mods_of(ev.modifierFlags));
        return nil;
    }];
}
static int eng_load(Eng *e) {
    static int n;
    char dir[PATH_MAX], src[PATH_MAX], tmp[PATH_MAX];
    const char *ex = NSBundle.mainBundle.executablePath.stringByDeletingLastPathComponent.fileSystemRepresentation;
    void *h = NULL;
    snprintf(dir, sizeof(dir), "%s", ex ? ex : ".");
    snprintf(src, sizeof(src), "%s/../Frameworks/RosettaEngine.dylib", dir);
    if (access(src, R_OK)) snprintf(src, sizeof(src), "%s/RosettaEngine.dylib", dir);
    if (access(src, R_OK)) h = n++ ? NULL : dlopen(NULL, RTLD_NOW);
    else if (!n++) h = dlopen(src, RTLD_NOW | RTLD_LOCAL);
    else {
        snprintf(tmp, sizeof(tmp), "%s/rosetta-engine-%d-%d.dylib", NSTemporaryDirectory().fileSystemRepresentation, (int)getpid(), n);
        if (copyfile(src, tmp, NULL, COPYFILE_DATA) == 0) h = dlopen(tmp, RTLD_NOW | RTLD_LOCAL);
        unlink(tmp);
    }
    if (!h) return 0;
#define X(f)                              \
    *(void **)&e->f = dlsym(h, #f);       \
    if (!e->f) return 0;
    ENGINE_API(X)
#undef X
    e->g = dlsym(h, "G");
    return e->g != NULL;
}
static Win *win_load(void) {
    Win *w = [Win new];
    if (!eng_load(&w->e)) return nil;
    w->e.engine_bind(&HOST, (__bridge void *)w);
    return w;
}
static void win_show(Win *w, NSArray<NSString *> *open) {
    Win *prev = key_win();
    NSRect frame = NSMakeRect(0, 0, 1280, 820);
    NSWindowStyleMask style = NSWindowStyleMaskTitled | NSWindowStyleMaskClosable |
                              NSWindowStyleMaskMiniaturizable | NSWindowStyleMaskResizable;
    NSWindow *nw = [[NSWindow alloc] initWithContentRect:frame styleMask:style backing:NSBackingStoreBuffered defer:NO];
    nw.releasedWhenClosed = NO;
    nw.appearance = [NSAppearance appearanceNamed:NSAppearanceNameAqua];
    nw.titlebarAppearsTransparent = YES;
    nw.backgroundColor = [NSColor colorWithSRGBRed:0xeb / 255.0 green:0xeb / 255.0 blue:0xeb / 255.0 alpha:1];
    nw.minSize = NSMakeSize(640, 420);
    nw.delegate = w;
    nw.title = @APP_NAME;
    nw.tabbingMode = NSWindowTabbingModeDisallowed;
    [nw center];
    if (!prev) [nw setFrameAutosaveName:@"RosettaStonedMainWindow"];
    else {
        [nw setFrame:prev.win.frame display:NO];
        NSPoint tl = NSMakePoint(NSMinX(prev.win.frame), NSMaxY(prev.win.frame));
        [nw setFrameTopLeftPoint:[nw cascadeTopLeftFromPoint:tl]];
    }
    PapView *v = [[PapView alloc] initWithFrame:frame];
    v.e = &w->e;
    v.wantsLayer = YES;
    v.layerContentsRedrawPolicy = NSViewLayerContentsRedrawDuringViewResize;
    nw.contentView = v;
    [nw makeFirstResponder:v];
    w.win = nw;
    w.view = v;
    [g_wins addObject:w];
    w->e.app_init();
    if (!open.count && !w->e.g->fresh) w->e.app_restore_session();
    for (NSString *p in open) w->e.app_open_path(p.fileSystemRepresentation);
    if (g_test) [nw setFrameOrigin:NSMakePoint(-30000, -30000)];
    [nw makeKeyAndOrderFront:nil];
}
static void h_new_window(void *w) {
    Win *n = win_load();
    if (!n) { NSBeep(); return; }
    n->e.g->fresh = 1;
    win_show(n, @[]);
}
static const PlatHost HOST = { h_redraw, h_redraw_rect, h_set_title, h_clipboard_set, h_clipboard_get, h_open_panel, h_save_panel, h_alert, h_menu,
                               h_watch, h_trash, h_reveal, h_resource, h_set_key, h_new_window };
@implementation Win
- (BOOL)windowShouldClose:(NSWindow *)nw {
    if (g_wins.count <= 1) { [NSApp terminate:nil]; return NO; }
    if (!e.app_should_quit()) return NO;
    e.app_close();
    closed = 1;
    [g_dead addObject:self];
    [g_wins removeObject:self];
    return YES;
}
- (void)windowDidBecomeKey:(NSNotification *)n { if (!closed) e.app_set_active(1); }
- (void)windowDidResignKey:(NSNotification *)n { if (!closed) e.app_set_active(0); }
@end
@interface AppDelegate : NSObject <NSApplicationDelegate>
@property(strong) NSMutableArray<NSString *> *pending;
@end
@implementation AppDelegate
- (void)applicationWillFinishLaunching:(NSNotification *)n {
    build_menus(&g_first->e, self);
}
- (void)applicationDidFinishLaunching:(NSNotification *)n {
    win_show(g_first, self.pending);
    [self.pending removeAllObjects];
    [NSApp activateIgnoringOtherApps:YES];
    if (g_test) dispatch_async(dispatch_get_main_queue(), ^{ [self windowsTest]; });
}
- (void)windowsTest {
    char a[PATH_MAX], b[PATH_MAX];
    snprintf(a, sizeof(a), "%s/one.c", g_test);
    snprintf(b, sizeof(b), "%s/two.c", g_test);
    Win *w1 = g_wins.firstObject;
    h_new_window((__bridge void *)w1);
    Win *w2 = g_wins.count > 1 ? g_wins[1] : nil;
    int sep = w2 && w2->e.g != w1->e.g && w2->e.app_init != w1->e.app_init;
    w1->e.app_open_path(a);
    if (w2) w2->e.app_open_path(b);
    int own = sep && w1->e.g->ndocs == 1 && w2->e.g->ndocs == 1 && strcmp(w1->e.app_doc()->name, w2->e.app_doc()->name);
    [w1.win makeKeyAndOrderFront:nil];
    for (int i = 0; i < 50 && !w1.win.isKeyWindow; i++) [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.1]];
    NSMenuItem *it = [NSMenuItem new];
    int k0 = w1.win.isKeyWindow;
    [self cycle:it];
    int cyc = k0 && w2.win.isKeyWindow;
    [self cycle:it];
    cyc = cyc && w1.win.isKeyWindow;
    [w2.win performClose:nil];
    int shut = w2 && w2->closed && g_wins.count == 1 && !w1->closed;
    printf("[%s] windows: ⌘⇧N opens a window in the same app with its own engine (%s), each window keeps its own files (%s), ⌘` cycles (%s), closing one keeps the other (%s)\n",
           sep && own && cyc && shut ? " ok " : "FAIL", sep ? "✓" : "✗", own ? "✓" : "✗", cyc ? "✓" : "✗", shut ? "✓" : "✗");
    exit(sep && own && cyc && shut ? 0 : 1);
}
- (void)cycle:(NSMenuItem *)m {
    NSUInteger c = g_wins.count, k = 0;
    if (c < 2) return;
    for (NSUInteger i = 0; i < c; i++) if (g_wins[i].win.isKeyWindow) k = i;
    [g_wins[(k + (m.tag ? c - 1 : 1)) % c].win makeKeyAndOrderFront:nil];
}
- (BOOL)application:(NSApplication *)a openFile:(NSString *)f {
    Win *k = key_win();
    if (k) k->e.app_open_path(f.fileSystemRepresentation);
    else if (![self.pending containsObject:f]) [self.pending addObject:f];
    return YES;
}
- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication *)s {
    for (Win *w in [g_wins copy]) if (!w->e.app_should_quit()) return NSTerminateCancel;
    return NSTerminateNow;
}
- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication *)s { return YES; }
- (void)applicationDidBecomeActive:(NSNotification *)n {
    Win *k = key_win();
    if (k) k->e.app_set_active(1);
}
- (void)applicationDidResignActive:(NSNotification *)n { for (Win *w in g_wins) w->e.app_set_active(0); }
@end
int main(int argc, char **argv) {
    @autoreleasepool {
        g_wins = [NSMutableArray new];
        g_dead = [NSMutableArray new];
        g_first = win_load();
        if (!g_first) { fprintf(stderr, "Rosetta Stoned: the engine could not be loaded\n"); return 1; }
        int h = g_first->e.headless_main(argc, argv);
        if (h >= 0) return h;
        NSApplication *app = [NSApplication sharedApplication];
        [app setActivationPolicy:NSApplicationActivationPolicyRegular];
        AppDelegate *del = [AppDelegate new];
        del.pending = [NSMutableArray new];
        if (argc >= 3 && !strcmp(argv[1], "--windows-test")) {
            g_test = argv[2];
            g_first->e.g->fresh = 1;
            argc = 1;
        }
        for (int i = 1; i < argc; i++) {
            if (argv[i][0] == '-') {
                if (!strcmp(argv[i], "--fresh")) g_first->e.g->fresh = 1;
                if (i + 1 < argc && argv[i][1] == 'N' && argv[i][2] == 'S') i++;
                continue;
            }
            char real[PATH_MAX];
            const char *p = realpath(argv[i], real) ? real : argv[i];
            NSString *s = [NSString stringWithUTF8String:p];
            if (s) [del.pending addObject:s];
        }
        app.delegate = del;
        [app run];
    }
    return 0;
}
