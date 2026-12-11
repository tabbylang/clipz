// macclip.m — Tabby native plugin: the macOS backend of the platform-neutral
// clipboard/hotkey/tray contract (ABI v1). It exports the SAME clipz_* symbols
// as the Windows backend (winclip.c), so the front-end clip.tb is byte-for-byte
// identical across platforms — only the loaded binary differs (macclip.dylib).
//
// Contract (identical names/arities/semantics to winclip.c; see docs §4.1):
//   clipz_clip_seq()           -> int    (NSPasteboard.changeCount)
//   clipz_clip_read()          -> string (pasteboard string, UTF-8; "" if none)
//   clipz_clip_write(s)        -> int    (1 ok / 0 fail / negative arg error)
//   clipz_clip_debug()         -> dict   (private diagnostics; not in clip.tb)
//   clipz_clip_format()        -> string(files|image|rich|text|"")
//   clipz_clip_save_image(p)   -> dict   (save pasteboard image to PNG; ok/width/height/bytes/ext)
//   clipz_clip_write_image(p)  -> int    (put an image file back on the pasteboard)
//   clipz_clip_read_files()    -> string(file URLs joined by '\n')
//   clipz_clip_write_files(s)  -> int    (write '\n'-joined paths back as file URLs)
//   clipz_owner_title()        -> string (source app name — macOS has no public pasteboard-owner API)
//   clipz_owner_proc()         -> string (source app bundle executable name)
//   clipz_hotkey_register_str(s)-> int   (parse combo -> keycode+mods for state polling; 1 ok / 0 fail)
//   clipz_hotkey_unregister()  -> int    (unregister the hot key)
//   clipz_hotkey_wait(ms)      -> int    (1 hit / 0 timeout / -1 exit)
//   clipz_single_instance(n)   -> int    (flock on a per-user lock file: 1 first / 0 taken / -1 err)
//   clipz_single_release()     -> int    (release the lock)
//   clipz_tray_add(tip,open,exit)-> int  (NSStatusItem + menu on the main thread; 1 ok)
//   clipz_tray_wait(ms)        -> int    (1 open / 2 exit / 0 timeout / -1 quit)
//   clipz_tray_remove()        -> int    (remove the status item; main thread)
//
// Platform notes (why this differs from the Win32 backend):
//   * Image format is PNG (ext="png"), the natural macOS pasteboard image type;
//     the neutral contract lets the backend choose (decision 4). The watcher names
//     the blob from the returned ext, so nothing is hard-coded to .bmp.
//   * Global hotkeys are detected by POLLING CGEventSourceKeyState for the combo's keys
//     (see the hotkey section below). Event-delivery APIs were tried first and none
//     delivered in this session: a CGEventTap was never fed, and Carbon
//     RegisterEventHotKey registered but its kEventHotKeyPressed handler never fired.
//   * The status item (tray) is main-thread-only AppKit, so it is created/removed via
//     dispatch to the main queue; tray_wait polls a flag the menu actions set. In a
//     headless session (no GUI run loop) the item simply never appears and wait times
//     out — again the contract's graceful-degradation path.
//   * owner_* reports the frontmost application captured at copy time (the watcher
//     samples it the instant the pasteboard changes), because macOS exposes no public
//     "who owns the pasteboard" window handle like Win32 GetClipboardOwner.
//
// Build (macOS): see CMakeLists.txt in this directory. Produces macclip.dylib,
// copied next to the project (./plugins/) so plugin_load(`macclip`) resolves it.

#include "tabby_plugin.h"

#import <Cocoa/Cocoa.h>
#import <Carbon/Carbon.h>                     // kVK_* virtual key codes + modifier constants
#import <CoreFoundation/CoreFoundation.h>     // CoreFoundation types
#import <CoreGraphics/CGEvent.h>              // CGKeyCode + CGEvent types
#import <CoreGraphics/CGEventSource.h>        // CGEventSourceKeyState (hotkey state polling)
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <unistd.h>
#include <fcntl.h>
#include <time.h>
#include <sys/file.h>            // flock

static const TabbyHostApi* H = NULL;   // host vtable, captured in tabby_plugin_init

// ---------------------------------------------------------------------------
// Small bridges between Tabby values and Foundation objects
// ---------------------------------------------------------------------------

// Return an NSString as a Tabby UTF-8 string (nil/empty -> "").
static void ret_nsstring(TbCtx* ctx, NSString* s)
{
    if (s == nil) { H->ret_string(ctx, "", 0); return; }
    const char* u = [s UTF8String];
    if (u == NULL) { H->ret_string(ctx, "", 0); return; }
    H->ret_string(ctx, u, (int)strlen(u));
}

// Borrow argument idx as an NSString (UTF-8). nil if absent/not a string.
static NSString* arg_nsstring(TbCtx* ctx, int idx)
{
    int len = 0;
    const char* s = H->arg_string(ctx, idx, &len);
    if (s == NULL) return nil;
    if (len < 0) len = 0;
    return [[NSString alloc] initWithBytes:s length:(size_t)len encoding:NSUTF8StringEncoding];
}

// ---------------------------------------------------------------------------
// Clipboard: sequence / read / write
// ---------------------------------------------------------------------------

// clipz_clip_seq() -> int
// NSPasteboard.changeCount increments on every owner change; the cheap poll the
// watcher uses to detect "did the clipboard change since last time".
static void clipz_clip_seq(TbCtx* ctx)
{
    @autoreleasepool {
        NSInteger cc = [[NSPasteboard generalPasteboard] changeCount];
        H->ret_int(ctx, (long long)cc);
    }
}

// clipz_clip_read() -> string
// Current pasteboard text as UTF-8; "" when there is no string content.
static void clipz_clip_read(TbCtx* ctx)
{
    @autoreleasepool {
        NSString* s = [[NSPasteboard generalPasteboard] stringForType:NSPasteboardTypeString];
        ret_nsstring(ctx, s);
    }
}

// clipz_clip_write(s) -> int
// Replace the pasteboard with a single UTF-8 string. 1 ok / 0 fail / negative arg error.
static void clipz_clip_write(TbCtx* ctx)
{
    @autoreleasepool {
        NSString* s = arg_nsstring(ctx, 0);
        if (s == nil) { H->ret_int(ctx, -1); return; }
        NSPasteboard* pb = [NSPasteboard generalPasteboard];
        [pb clearContents];
        BOOL ok = [pb setString:s forType:NSPasteboardTypeString];
        H->ret_int(ctx, ok ? 1 : 0);
    }
}

// clipz_clip_debug() -> dict (private; mirrors the Win32 backend's diagnostics slot)
static void clipz_clip_debug(TbCtx* ctx)
{
    @autoreleasepool {
        NSPasteboard* pb = [NSPasteboard generalPasteboard];
        TbColl* d = H->dict_new(ctx);
        H->dict_set_int(ctx, d, "change_count", (long long)[pb changeCount]);
        H->dict_set_int(ctx, d, "can_open", 1);
        H->dict_set_int(ctx, d, "last_error", 0);
        NSArray<NSPasteboardType>* types = [pb types];
        H->dict_set_int(ctx, d, "type_count", (long long)[types count]);
        H->ret_coll(ctx, d);
    }
}

// ---------------------------------------------------------------------------
// Format detection
// ---------------------------------------------------------------------------

// clipz_clip_format() -> string
// Best single label, same precedence as the Win32 backend:
//   files > image > rich > text > "" (none).
static void clipz_clip_format(TbCtx* ctx)
{
    @autoreleasepool {
        NSArray<NSPasteboardType>* types = [[NSPasteboard generalPasteboard] types];
        const char* kind = "";
        BOOL hasFiles = [types containsObject:NSPasteboardTypeFileURL];
        BOOL hasImage = [types containsObject:NSPasteboardTypeTIFF] ||
                        [types containsObject:NSPasteboardTypePNG];
        BOOL hasRich  = [types containsObject:NSPasteboardTypeRTF] ||
                        [types containsObject:NSPasteboardTypeRTFD] ||
                        [types containsObject:NSPasteboardTypeHTML];
        BOOL hasText  = [types containsObject:NSPasteboardTypeString];
        if (hasFiles)      kind = "files";
        else if (hasImage) kind = "image";
        else if (hasRich)  kind = "rich";
        else if (hasText)  kind = "text";
        H->ret_string(ctx, kind, (int)strlen(kind));
    }
}

// ---------------------------------------------------------------------------
// Image (PNG on macOS; the neutral contract reports the chosen ext)
// ---------------------------------------------------------------------------

// Failure result for clipz_clip_save_image so the return is always a dict.
static void save_image_fail(TbCtx* ctx, int err)
{
    TbColl* d = H->dict_new(ctx);
    H->dict_set_int(ctx, d, "ok", 0);
    H->dict_set_int(ctx, d, "err", err);
    H->dict_set_string(ctx, d, "ext", 3, "", 0);
    H->ret_coll(ctx, d);
}

// clipz_clip_save_image(path) -> dict {ok,width,height,bytes,ext}
// Reads the pasteboard image (PNG preferred, else TIFF), re-encodes to PNG and
// writes it to `path`. ext is always "png" on this backend.
static void clipz_clip_save_image(TbCtx* ctx)
{
    @autoreleasepool {
        NSString* path = arg_nsstring(ctx, 0);
        if (path == nil || [path length] == 0) { save_image_fail(ctx, -1); return; }

        NSPasteboard* pb = [NSPasteboard generalPasteboard];
        NSData* data = [pb dataForType:NSPasteboardTypePNG];
        if (data == nil) data = [pb dataForType:NSPasteboardTypeTIFF];
        if (data == nil) { save_image_fail(ctx, -3); return; }

        NSImage* img = [[NSImage alloc] initWithData:data];
        if (img == nil) { save_image_fail(ctx, -4); return; }

        // Normalize to a bitmap rep so we can force a PNG encoding + read pixel dims.
        NSBitmapImageRep* rep = [NSBitmapImageRep imageRepWithData:data];
        if (rep == nil) { save_image_fail(ctx, -5); return; }

        NSData* png = [rep representationUsingType:NSBitmapImageFileTypePNG properties:@{}];
        if (png == nil) { save_image_fail(ctx, -6); return; }

        BOOL wok = [png writeToFile:path atomically:YES];
        if (!wok) { save_image_fail(ctx, -7); return; }

        int W   = (int)[rep pixelsWide];
        int Hh  = (int)[rep pixelsHigh];
        TbColl* d = H->dict_new(ctx);
        H->dict_set_int(ctx, d, "ok", 1);
        H->dict_set_int(ctx, d, "width", W);
        H->dict_set_int(ctx, d, "height", Hh);
        H->dict_set_int(ctx, d, "bytes", (long long)[png length]);
        // Neutral contract: report the on-disk format so the watcher names the blob.
        H->dict_set_string(ctx, d, "ext", 3, "png", 3);
        H->ret_coll(ctx, d);
    }
}

// clipz_clip_write_image(path) -> int
// Load an image file (any format NSImage understands: PNG/TIFF/JPEG/BMP/GIF) and
// put it back on the pasteboard. 1 ok / negative step code.
static void clipz_clip_write_image(TbCtx* ctx)
{
    @autoreleasepool {
        NSString* path = arg_nsstring(ctx, 0);
        if (path == nil || [path length] == 0) { H->ret_int(ctx, -1); return; }

        NSImage* img = [[NSImage alloc] initWithContentsOfFile:path];
        if (img == nil) { H->ret_int(ctx, -3); return; }

        NSPasteboard* pb = [NSPasteboard generalPasteboard];
        [pb clearContents];
        BOOL ok = [pb writeObjects:@[ img ]];   // declares TIFF/PNG representations
        H->ret_int(ctx, ok ? 1 : -9);
    }
}

// ---------------------------------------------------------------------------
// Files (file URLs)
// ---------------------------------------------------------------------------

// clipz_clip_read_files() -> string
// File URLs on the pasteboard, paths joined by '\n' ("" when none).
static void clipz_clip_read_files(TbCtx* ctx)
{
    @autoreleasepool {
        NSPasteboard* pb = [NSPasteboard generalPasteboard];
        NSArray<NSURL*>* urls = [pb readObjectsForClasses:@[ [NSURL class] ]
                                                 options:@{ NSPasteboardURLReadingFileURLsOnlyKey : @YES }];
        NSMutableString* out = [NSMutableString string];
        for (NSURL* u in urls) {
            NSString* p = [u path];
            if (p == nil || [p length] == 0) continue;
            if ([out length] > 0) [out appendString:@"\n"];
            [out appendString:p];
        }
        ret_nsstring(ctx, out);
    }
}

// clipz_clip_write_files(paths) -> int
// `paths` is a '\n'-joined UTF-8 list; put them on the pasteboard as file URLs.
static void clipz_clip_write_files(TbCtx* ctx)
{
    @autoreleasepool {
        NSString* s = arg_nsstring(ctx, 0);
        if (s == nil || [s length] == 0) { H->ret_int(ctx, -1); return; }

        NSArray<NSString*>* lines = [s componentsSeparatedByString:@"\n"];
        NSMutableArray<NSURL*>* urls = [NSMutableArray array];
        for (NSString* ln in lines) {
            if ([ln length] == 0) continue;
            [urls addObject:[NSURL fileURLWithPath:ln]];
        }
        if ([urls count] == 0) { H->ret_int(ctx, -3); return; }

        NSPasteboard* pb = [NSPasteboard generalPasteboard];
        [pb clearContents];
        BOOL ok = [pb writeObjects:urls];
        H->ret_int(ctx, ok ? 1 : -6);
    }
}

// ---------------------------------------------------------------------------
// Source application (owner_*)
// ---------------------------------------------------------------------------

// The frontmost application at the moment of the call. The watcher samples this
// the instant the pasteboard changes, so it is the app the user copied from.
static NSRunningApplication* front_app(void)
{
    return [[NSWorkspace sharedWorkspace] frontmostApplication];
}

// clipz_owner_title() -> string
// macOS exposes no public "pasteboard owner window", so the neutral contract's
// "source window title" is best served by the source application's name.
static void clipz_owner_title(TbCtx* ctx)
{
    @autoreleasepool {
        NSRunningApplication* app = front_app();
        ret_nsstring(ctx, [app localizedName]);
    }
}

// clipz_owner_proc() -> string
// Executable/bundle name of the source application (e.g. "Safari.app").
static void clipz_owner_proc(TbCtx* ctx)
{
    @autoreleasepool {
        NSRunningApplication* app = front_app();
        NSString* name = nil;
        NSURL* burl = [app bundleURL];
        if (burl != nil) name = [[burl path] lastPathComponent];
        if (name == nil || [name length] == 0) name = [app localizedName];
        ret_nsstring(ctx, name);
    }
}


// ---------------------------------------------------------------------------
// Global hotkey (key-state polling via CGEventSourceKeyState)
// ---------------------------------------------------------------------------
//
// combo text -> (virtual key code, Carbon modifier mask). The neutral "win" token
// maps to Command (the mac primary key), "alt" to Option. The kVK_ANSI_* codes
// double as Carbon virtual key codes, so combo_char_to_keycode is reused as-is.

// ANSI (US) virtual key codes for the characters a combo may name as its main key.
static const struct { char c; int64_t code; } kAnsiMap[] = {
    {'a',kVK_ANSI_A},{'b',kVK_ANSI_B},{'c',kVK_ANSI_C},{'d',kVK_ANSI_D},{'e',kVK_ANSI_E},
    {'f',kVK_ANSI_F},{'g',kVK_ANSI_G},{'h',kVK_ANSI_H},{'i',kVK_ANSI_I},{'j',kVK_ANSI_J},
    {'k',kVK_ANSI_K},{'l',kVK_ANSI_L},{'m',kVK_ANSI_M},{'n',kVK_ANSI_N},{'o',kVK_ANSI_O},
    {'p',kVK_ANSI_P},{'q',kVK_ANSI_Q},{'r',kVK_ANSI_R},{'s',kVK_ANSI_S},{'t',kVK_ANSI_T},
    {'u',kVK_ANSI_U},{'v',kVK_ANSI_V},{'w',kVK_ANSI_W},{'x',kVK_ANSI_X},{'y',kVK_ANSI_Y},
    {'z',kVK_ANSI_Z},
    {'0',kVK_ANSI_0},{'1',kVK_ANSI_1},{'2',kVK_ANSI_2},{'3',kVK_ANSI_3},{'4',kVK_ANSI_4},
    {'5',kVK_ANSI_5},{'6',kVK_ANSI_6},{'7',kVK_ANSI_7},{'8',kVK_ANSI_8},{'9',kVK_ANSI_9},
    {'-',kVK_ANSI_Minus},{'=',kVK_ANSI_Equal},{'[',kVK_ANSI_LeftBracket},
    {']',kVK_ANSI_RightBracket},{'\\',kVK_ANSI_Backslash},{';',kVK_ANSI_Semicolon},
    {'\'',kVK_ANSI_Quote},{',',kVK_ANSI_Comma},{'.',kVK_ANSI_Period},{'/',kVK_ANSI_Slash},
    {'`',kVK_ANSI_Grave}
};

static int64_t combo_char_to_keycode(char c)
{
    for (size_t i = 0; i < sizeof(kAnsiMap)/sizeof(kAnsiMap[0]); i++) {
        if (kAnsiMap[i].c == c) return kAnsiMap[i].code;
    }
    return -1;
}

// --- Global hotkey state (key-state POLLING) ---
// Neither event-DELIVERY mechanism works in this session: a CGEventTap armed its run
// loop but was never fed (CFRunLoopRunResult=3), and Carbon RegisterEventHotKey
// registered fine (status=0, valid ref) yet its kEventHotKeyPressed handler never
// fired — the WindowServer simply does not dispatch global key events to this process
// here (typical of a virtualized / remote-display macOS). So detection is done by
// POLLING: clipz_hotkey_wait queries CGEventSourceKeyState() every 10 ms for the
// combo's keys and reports a hit on the up->down edge. This needs no event tap, no
// Carbon dispatch, no run loop and no Input Monitoring — it just reads key state, which
// reflects both physical and injected (screen-sharing) events. It also never
// reserves/swallows the combo the way RegisterEventHotKey would.
static UInt32            g_hkKeyCode    = 0;   // main key (kVK_ANSI_*); 0 = nothing registered
static UInt32            g_hkMods       = 0;   // Carbon modifier mask (cmdKey/controlKey/optionKey/shiftKey)
static volatile int      g_comboWasDown = 0;   // edge detector: 1 while the combo is held

// vkey_down(kc) -> 1 if virtual key kc is currently down, read from the combined session
// state (reflects physical + injected events). Synchronous query; no run loop needed.
static int vkey_down(CGKeyCode kc)
{
    return CGEventSourceKeyState(kCGEventSourceStateCombinedSessionState, kc) ? 1 : 0;
}

// combo_is_down() -> 1 if the registered combo's main key AND every required modifier
// are currently held. Modifier key codes come in left/right pairs; either side counts.
// Returns 0 when nothing is registered yet.
static int combo_is_down(void)
{
    if (g_hkKeyCode == 0) return 0;
    if (!vkey_down((CGKeyCode)g_hkKeyCode)) return 0;
    if ((g_hkMods & controlKey) && !vkey_down(kVK_Control) && !vkey_down(kVK_RightControl)) return 0;
    if ((g_hkMods & shiftKey)   && !vkey_down(kVK_Shift)   && !vkey_down(kVK_RightShift))   return 0;
    if ((g_hkMods & optionKey)  && !vkey_down(kVK_Option)  && !vkey_down(kVK_RightOption))  return 0;
    if ((g_hkMods & cmdKey)     && !vkey_down(kVK_Command) && !vkey_down(kVK_RightCommand)) return 0;
    return 1;
}

// clipz_hotkey_register_str(combo) -> int
// Parse a neutral combo ("ctrl+shift+c") into (keycode, modifier mask) that wait() polls
// via CGEventSourceKeyState. 1 ok / 0 fail (unparsable main key).
static void clipz_hotkey_register_str(TbCtx* ctx)
{
    @autoreleasepool {
        int len = 0;
        const char* combo = H->arg_string(ctx, 0, &len);
        if (combo == NULL || len <= 0) { H->ret_int(ctx, 0); return; }

        char buf[64];
        if (len > (int)sizeof(buf) - 1) len = (int)sizeof(buf) - 1;
        memcpy(buf, combo, (size_t)len);
        buf[len] = '\0';
        for (int i = 0; i < len; i++) {
            if (buf[i] >= 'A' && buf[i] <= 'Z') buf[i] = (char)(buf[i] - 'A' + 'a');
        }

        UInt32 mods = 0;
        int64_t kc = -1;
        char* lastplus = strrchr(buf, '+');
        char* mainkey  = lastplus ? lastplus + 1 : buf;
        if (strlen(mainkey) == 1) kc = combo_char_to_keycode(mainkey[0]);
        if (lastplus) {
            *lastplus = '\0';
            char* save = NULL;
            for (char* t = strtok_r(buf, "+", &save); t; t = strtok_r(NULL, "+", &save)) {
                if      (!strcmp(t,"win")||!strcmp(t,"cmd")||!strcmp(t,"command")) mods |= cmdKey;
                else if (!strcmp(t,"ctrl")||!strcmp(t,"control"))                  mods |= controlKey;
                else if (!strcmp(t,"alt")||!strcmp(t,"option"))                    mods |= optionKey;
                else if (!strcmp(t,"shift"))                                       mods |= shiftKey;
            }
        }
        if (kc < 0) { H->ret_int(ctx, 0); return; }

        // No system registration: clipz_hotkey_wait polls CGEventSourceKeyState for this
        // combo. Store the parsed keycode + modifier mask and (re)arm the edge detector.
        g_hkKeyCode    = (UInt32)kc;
        g_hkMods       = mods;
        g_comboWasDown = 0;
        H->ret_int(ctx, 1);
    }
}

// clipz_hotkey_unregister() -> int. Returns 1.
static void clipz_hotkey_unregister(TbCtx* ctx)
{
    g_hkKeyCode    = 0;
    g_hkMods       = 0;
    g_comboWasDown = 0;
    H->ret_int(ctx, 1);
}

// clipz_hotkey_wait(ms) -> int
// Poll CGEventSourceKeyState for the registered combo every 10 ms, for up to ms, inside a
// blocking region (interpreter lock released, so the GUI/other tasks keep running). A hit
// is reported on the up->down edge; g_comboWasDown suppresses re-firing while held. No
// host calls and no run-loop pumping in here — just a lightweight key-state query.
// 1 hit / 0 timeout.
static void clipz_hotkey_wait(TbCtx* ctx)
{
    long long ms = 50;
    H->arg_int(ctx, 0, &ms);
    if (ms < 0) ms = 0;
    if (ms > 10000) ms = 10000;

    int wait_ms = H->blocking_begin(ctx, (int)ms);
    if (wait_ms < 0) wait_ms = (int)ms;   // -1 = unlimited; bound it to the request

    int result = 0;
    for (int elapsed = 0; elapsed < wait_ms; elapsed += 10) {
        int down = combo_is_down();
        if (down && !g_comboWasDown) {  // up -> down edge = one press
            g_comboWasDown = 1;
            result = 1;
            break;
        }
        g_comboWasDown = down;

        struct timespec ts; ts.tv_sec = 0; ts.tv_nsec = 10 * 1000000L;
        nanosleep(&ts, NULL);
    }

    H->blocking_end(ctx);
    H->ret_int(ctx, result);
}

// ---------------------------------------------------------------------------
// Single instance (flock on a per-user lock file)
// ---------------------------------------------------------------------------
//
// The portable POSIX equivalent of a Win32 named mutex: an exclusive advisory lock
// on a file under $TMPDIR. The lock lives with the open file description, so a second
// open+flock (same or another process) fails with EWOULDBLOCK -> "already running".
// The kernel drops the lock automatically when the process exits (even on crash).

static int  g_lockfd = -1;

// clipz_single_instance(name) -> int. 1 first / 0 taken / -1 error.
static void clipz_single_instance(TbCtx* ctx)
{
    @autoreleasepool {
        int len = 0;
        const char* nm = H->arg_string(ctx, 0, &len);
        if (nm == NULL || len <= 0) { H->ret_int(ctx, -1); return; }

        NSString* name = [[NSString alloc] initWithBytes:nm length:(size_t)len encoding:NSUTF8StringEncoding];
        if (name == nil) { H->ret_int(ctx, -1); return; }
        NSString* safe = [name stringByReplacingOccurrencesOfString:@"/" withString:@"_"];
        NSString* lp = [NSTemporaryDirectory() stringByAppendingPathComponent:
                        [NSString stringWithFormat:@"clipz_%@.lock", safe]];
        const char* lpath = [lp fileSystemRepresentation];

        int fd = open(lpath, O_RDWR | O_CREAT, 0600);
        if (fd < 0) { H->ret_int(ctx, -1); return; }
        if (flock(fd, LOCK_EX | LOCK_NB) != 0) {
            close(fd);
            H->ret_int(ctx, 0);   // a live instance already holds the lock
            return;
        }
        if (g_lockfd >= 0) { flock(g_lockfd, LOCK_UN); close(g_lockfd); }
        g_lockfd = fd;
        H->ret_int(ctx, 1);
    }
}

// clipz_single_release() -> int. Returns 1.
static void clipz_single_release(TbCtx* ctx)
{
    if (g_lockfd >= 0) { flock(g_lockfd, LOCK_UN); close(g_lockfd); g_lockfd = -1; }
    H->ret_int(ctx, 1);
}

// ---------------------------------------------------------------------------
// System tray (NSStatusItem, main-thread AppKit)
// ---------------------------------------------------------------------------
//
// AppKit status items must live on the main thread, so creation/removal are
// dispatched to the main queue; menu actions set a flag that clipz_tray_wait
// (running on the tray emit task) polls inside its blocking region.

static volatile int g_trayEvent = 0;   // 0 none, 1 open, 2 exit
static NSStatusItem* g_statusItem = nil;
static NSString* g_openText = nil;
static NSString* g_exitText = nil;

@interface MacClipTrayTarget : NSObject
- (void)openPanel:(id)sender;
- (void)exitApp:(id)sender;
@end

@implementation MacClipTrayTarget
- (void)openPanel:(id)sender { (void)sender; g_trayEvent = 1; }
- (void)exitApp:(id)sender   { (void)sender; g_trayEvent = 2; }
@end

static MacClipTrayTarget* g_trayTarget = nil;

// clipz_tray_add(tooltip, open_text, exit_text) -> int. 1 ok / 0 fail.
static void clipz_tray_add(TbCtx* ctx)
{
    @autoreleasepool {
        NSString* tip   = arg_nsstring(ctx, 0);
        NSString* openT = arg_nsstring(ctx, 1);
        NSString* exitT = arg_nsstring(ctx, 2);
        if (tip   == nil || [tip length]   == 0) tip   = @"ClipZ";
        if (openT == nil || [openT length] == 0) openT = @"Open";
        if (exitT == nil || [exitT length] == 0) exitT = @"Exit";
        g_openText = openT;
        g_exitText = exitT;
        g_trayEvent = 0;
        if (g_trayTarget == nil) g_trayTarget = [[MacClipTrayTarget alloc] init];

        NSString* tipCap = tip;
        void (^blk)(void) = ^{
            @autoreleasepool {
                NSStatusItem* item = [[NSStatusBar systemStatusBar]
                                      statusItemWithLength:NSVariableStatusItemLength];
                if (item.button != nil) { item.button.title = @"ClipZ"; item.button.toolTip = tipCap; }
                NSMenu* menu = [[NSMenu alloc] init];
                NSMenuItem* mo = [menu addItemWithTitle:g_openText action:@selector(openPanel:) keyEquivalent:@""];
                mo.target = g_trayTarget;
                [menu addItem:[NSMenuItem separatorItem]];
                NSMenuItem* me = [menu addItemWithTitle:g_exitText action:@selector(exitApp:) keyEquivalent:@""];
                me.target = g_trayTarget;
                item.menu = menu;
                g_statusItem = item;
            }
        };
        if ([NSThread isMainThread]) blk();
        else dispatch_async(dispatch_get_main_queue(), blk);
        H->ret_int(ctx, 1);
    }
}

// clipz_tray_wait(ms) -> int. 1 open / 2 exit / 0 timeout / -1 quit.
static void clipz_tray_wait(TbCtx* ctx)
{
    long long ms = 50;
    H->arg_int(ctx, 0, &ms);
    if (ms < 0) ms = 0;
    if (ms > 10000) ms = 10000;

    int wait_ms = H->blocking_begin(ctx, (int)ms);
    if (wait_ms < 0) wait_ms = (int)ms;

    int result = 0;
    // Poll the flag the main-thread menu action sets. No host calls in here.
    for (int elapsed = 0; elapsed < wait_ms; elapsed += 20) {
        int e = g_trayEvent;
        if (e != 0) { g_trayEvent = 0; result = e; break; }
        struct timespec ts; ts.tv_sec = 0; ts.tv_nsec = 20 * 1000000L;
        nanosleep(&ts, NULL);
    }
    if (result == 0) { int e = g_trayEvent; if (e != 0) { g_trayEvent = 0; result = e; } }

    H->blocking_end(ctx);
    H->ret_int(ctx, result);
}

// clipz_tray_remove() -> int. Returns 1.
static void clipz_tray_remove(TbCtx* ctx)
{
    void (^blk)(void) = ^{
        @autoreleasepool {
            if (g_statusItem != nil) {
                [[NSStatusBar systemStatusBar] removeStatusItem:g_statusItem];
                g_statusItem = nil;
            }
        }
    };
    if ([NSThread isMainThread]) blk();
    else dispatch_async(dispatch_get_main_queue(), blk);
    g_trayEvent = 0;
    H->ret_int(ctx, 1);
}

// ---------------------------------------------------------------------------
// Plugin descriptor — SAME clipz_* names/arities as the Windows backend, so the
// front-end clip.tb compiles and runs unchanged against either binary.
// ---------------------------------------------------------------------------

#define MACCLIP_ENTRIES(X)                    \
    X(clipz_clip_seq,          0, clipz_clip_seq)          \
    X(clipz_clip_read,         0, clipz_clip_read)         \
    X(clipz_clip_write,        1, clipz_clip_write)        \
    X(clipz_clip_debug,        0, clipz_clip_debug)        \
    X(clipz_clip_format,       0, clipz_clip_format)       \
    X(clipz_clip_save_image,   1, clipz_clip_save_image)   \
    X(clipz_clip_write_image,  1, clipz_clip_write_image)  \
    X(clipz_clip_read_files,   0, clipz_clip_read_files)   \
    X(clipz_clip_write_files,  1, clipz_clip_write_files)  \
    X(clipz_owner_title,       0, clipz_owner_title)       \
    X(clipz_owner_proc,        0, clipz_owner_proc)        \
    X(clipz_hotkey_register_str, 1, clipz_hotkey_register_str) \
    X(clipz_hotkey_unregister, 0, clipz_hotkey_unregister) \
    X(clipz_hotkey_wait,       1, clipz_hotkey_wait)       \
    X(clipz_single_instance,   1, clipz_single_instance)   \
    X(clipz_single_release,    0, clipz_single_release)    \
    X(clipz_tray_add,          3, clipz_tray_add)          \
    X(clipz_tray_wait,         1, clipz_tray_wait)         \
    X(clipz_tray_remove,       0, clipz_tray_remove)

// "" capability: pure native Cocoa/Carbon, no sandbox gating (matches winclip).
TABBY_PLUGIN_DEFINE("macclip", "", MACCLIP_ENTRIES);

TABBY_EXPORT const TabbyPluginDesc* tabby_plugin_init(const TabbyHostApi* host)
{
    if (!host || host->abi_version != TABBY_PLUGIN_ABI) return NULL;
    H = host;
    return TABBY_PLUGIN_DESC;
}
