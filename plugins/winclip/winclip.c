// winclip.c — Tabby native plugin for Windows clipboard & hotkey operations.
//
// Provides:
//   clipz_clip_seq()           -> int   (GetClipboardSequenceNumber)
//   clipz_clip_read()          -> string (CF_UNICODETEXT as UTF-8)
//   clipz_clip_write(s)        -> int   (write UTF-8 string to clipboard)
//   clipz_clip_format()        -> string(files|image|rich|text|"")
//   clipz_clip_save_image(p)   -> dict  (save clipboard image to BMP; ok/width/height/bytes/ext)
//   clipz_clip_write_image(p)  -> int   (put a BMP file back as CF_DIB/CF_BITMAP)
//   clipz_clip_read_files()    -> string(CF_HDROP paths joined by '\n')
//   clipz_clip_write_files(s)  -> int   (write '\n'-joined paths back as CF_HDROP)
//   clipz_owner_title()        -> string (clipboard owner window title)
//   clipz_owner_proc()         -> string (owner process executable name)
//   clipz_hotkey_register_str(s)-> int  (parse combo str -> RegisterHotKey, 1=ok 0=fail)
//   clipz_hotkey_unregister()  -> int   (UnregisterHotKey)
//   clipz_hotkey_wait(ms)      -> int   (1=hit, 0=timeout, -1=exit)
//   clipz_single_instance(n)   -> int   (named mutex: 1=first, 0=already running, -1=err)
//   clipz_single_release()     -> int   (release single-instance mutex)
//   clipz_tray_add(tip,open,exit)-> int (Shell_NotifyIcon + popup menu, 1=ok)
//   clipz_tray_wait(ms)        -> int   (1=open panel, 2=exit, 0=timeout, -1=quit)
//   clipz_tray_remove()        -> int   (remove tray icon; same thread as add)
//
// Build: cmake -B build; cmake --build build --config Release
// Output: winclip.dll -> copy to <project>/plugins/

#include "tabby_plugin.h"
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>   // Shell_NotifyIcon / NOTIFYICONDATA / DragQueryFile (excluded by WIN32_LEAN_AND_MEAN)
#include <psapi.h>

// DROPFILES lives in shlobj*.h in recent SDKs; define it locally to keep the
// include set lean. Layout is fixed and documented (CF_HDROP payload header).
typedef struct {
    DWORD pFiles;   // offset of the file list from the start of this struct
    POINT pt;       // drop point (client coords)
    BOOL  fNC;      // TRUE if pt is in non-client area
    BOOL  fWide;    // TRUE if the file list is wide chars
} TB_DROPFILES;
#endif

static const TabbyHostApi* H = NULL;

// Forward declaration
static char* get_window_title_utf8(HWND hwnd);

// ---------------------------------------------------------------------------
// Hidden message window for clipboard ownership
// ---------------------------------------------------------------------------
#ifdef _WIN32
static HWND g_clipWnd = NULL;
static const wchar_t* CLIP_WND_CLASS = L"TabbyWinClipHidden";

static LRESULT CALLBACK ClipWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

static HWND ensure_clip_window(void)
{
    if (g_clipWnd) return g_clipWnd;
    
    HINSTANCE hInst = GetModuleHandleW(NULL);
    WNDCLASSW wc = {0};
    wc.lpfnWndProc = ClipWndProc;
    wc.hInstance = hInst;
    wc.lpszClassName = CLIP_WND_CLASS;
    
    if (!RegisterClassW(&wc)) {
        // Class might already exist
        DWORD err = GetLastError();
        if (err != ERROR_CLASS_ALREADY_EXISTS) {
            return NULL;
        }
    }
    
    // Create message-only window (HWND_MESSAGE parent)
    g_clipWnd = CreateWindowExW(0, CLIP_WND_CLASS, L"TabbyWinClip", 0,
                                 0, 0, 0, 0, HWND_MESSAGE, NULL, hInst, NULL);
    return g_clipWnd;
}
#endif

// ---------------------------------------------------------------------------
// Clipboard operations
// ---------------------------------------------------------------------------

// clipz_clip_seq() -> int
// Returns GetClipboardSequenceNumber(); 0 if unavailable.
static void clipz_clip_seq(TbCtx* ctx)
{
#ifdef _WIN32
    DWORD seq = GetClipboardSequenceNumber();
    H->ret_int(ctx, (long long)seq);
#else
    H->ret_int(ctx, 0);
#endif
}

// Helper: open clipboard with retry (other apps may hold it briefly)
// Returns: 0=success, negative=error (GetLastError)
static int open_clipboard_retry(HWND hwnd)
{
    DWORD lastErr = 0;
    // Try up to 100 times with 30ms delay = 3 seconds total
    for (int i = 0; i < 100; i++) {
        if (OpenClipboard(hwnd)) {
            return 0;
        }
        lastErr = GetLastError();
        Sleep(30);
    }
    return -(int)lastErr;  // Return negative error code
}

// clipz_clip_debug() -> dict with clipboard state info
static void clipz_clip_debug(TbCtx* ctx)
{
#ifdef _WIN32
    TbColl* d = H->dict_new(ctx);
    
    // Check which window has clipboard open
    HWND openWnd = GetOpenClipboardWindow();
    H->dict_set_int(ctx, d, "open_wnd", (long long)(intptr_t)openWnd);
    
    // Get window title if any
    if (openWnd) {
        char* title = get_window_title_utf8(openWnd);
        if (title) {
            H->dict_set_string(ctx, d, "open_wnd_title", 14, title, strlen(title));
            free(title);
        } else {
            H->dict_set_string(ctx, d, "open_wnd_title", 14, "", 0);
        }
    } else {
        H->dict_set_string(ctx, d, "open_wnd_title", 14, "", 0);
    }
    
    // Try to open clipboard
    BOOL canOpen = OpenClipboard(NULL);
    H->dict_set_int(ctx, d, "can_open", canOpen ? 1 : 0);
    if (canOpen) {
        CloseClipboard();
    }
    H->dict_set_int(ctx, d, "last_error", (long long)GetLastError());
    
    H->ret_coll(ctx, d);
#else
    H->ret_null(ctx);
#endif
}

// clipz_clip_read() -> string
// Reads CF_UNICODETEXT from clipboard, converts UTF-16 to UTF-8.
// Returns "" if no text or failure.
static void clipz_clip_read(TbCtx* ctx)
{
#ifdef _WIN32
    HWND hwnd = ensure_clip_window();
    int openErr = open_clipboard_retry(hwnd);
    if (openErr != 0) {
        // Return empty string on failure (could also return error code)
        H->ret_string(ctx, "", 0);
        return;
    }

    HANDLE hData = GetClipboardData(CF_UNICODETEXT);
    if (!hData) {
        CloseClipboard();
        H->ret_string(ctx, "", 0);
        return;
    }

    wchar_t* pWide = (wchar_t*)GlobalLock(hData);
    if (!pWide) {
        CloseClipboard();
        H->ret_string(ctx, "", 0);
        return;
    }

    // Get UTF-16 length
    int wlen = lstrlenW(pWide);
    
    // Convert to UTF-8
    int utf8len = WideCharToMultiByte(CP_UTF8, 0, pWide, wlen, NULL, 0, NULL, NULL);
    if (utf8len <= 0) {
        GlobalUnlock(hData);
        CloseClipboard();
        H->ret_string(ctx, "", 0);
        return;
    }

    char* utf8buf = (char*)H->alloc(utf8len + 1);
    WideCharToMultiByte(CP_UTF8, 0, pWide, wlen, utf8buf, utf8len, NULL, NULL);
    utf8buf[utf8len] = '\0';

    H->ret_string(ctx, utf8buf, utf8len);
    H->free_(utf8buf);

    GlobalUnlock(hData);
    CloseClipboard();
#else
    H->ret_string(ctx, "", 0);
#endif
}

// clipz_clip_write(s) -> int
// Writes UTF-8 string to clipboard as CF_UNICODETEXT.
// Returns: 1=success, negative=error code (for debugging)
static void clipz_clip_write(TbCtx* ctx)
{
#ifdef _WIN32
    int len = 0;
    const char* utf8 = H->arg_string(ctx, 0, &len);
    if (!utf8) {
        H->ret_int(ctx, -1);  // arg_string failed
        return;
    }
    if (len < 0) {
        H->ret_int(ctx, -2);  // invalid length
        return;
    }

    // Convert UTF-8 to UTF-16
    int wlen = MultiByteToWideChar(CP_UTF8, 0, utf8, len, NULL, 0);
    if (wlen <= 0) {
        H->ret_int(ctx, -3);  // MultiByteToWideChar probe failed
        return;
    }

    wchar_t* wbuf = (wchar_t*)H->alloc((wlen + 1) * sizeof(wchar_t));
    if (!wbuf) {
        H->ret_int(ctx, -4);  // alloc failed
        return;
    }
    MultiByteToWideChar(CP_UTF8, 0, utf8, len, wbuf, wlen);
    wbuf[wlen] = L'\0';

    // Write to clipboard - try NULL first, then hidden window
    int openErr = open_clipboard_retry(NULL);
    if (openErr != 0) {
        HWND hwnd = ensure_clip_window();
        if (hwnd) {
            openErr = open_clipboard_retry(hwnd);
        }
    }
    if (openErr != 0) {
        H->free_(wbuf);
        H->ret_int(ctx, openErr);  // Return actual Win32 error code (negative)
        return;
    }

    EmptyClipboard();

    HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, (wlen + 1) * sizeof(wchar_t));
    if (!hMem) {
        CloseClipboard();
        H->free_(wbuf);
        H->ret_int(ctx, -6);  // GlobalAlloc failed
        return;
    }

    wchar_t* pMem = (wchar_t*)GlobalLock(hMem);
    if (!pMem) {
        GlobalFree(hMem);
        CloseClipboard();
        H->free_(wbuf);
        H->ret_int(ctx, -7);  // GlobalLock failed
        return;
    }

    memcpy(pMem, wbuf, (wlen + 1) * sizeof(wchar_t));
    GlobalUnlock(hMem);
    H->free_(wbuf);

    if (!SetClipboardData(CF_UNICODETEXT, hMem)) {
        GlobalFree(hMem);
        CloseClipboard();
        H->ret_int(ctx, -8);  // SetClipboardData failed
        return;
    }

    // Ownership transferred to system; do NOT GlobalFree
    CloseClipboard();
    H->ret_int(ctx, 1);
#else
    H->ret_int(ctx, 0);
#endif
}

// ---------------------------------------------------------------------------
// Clipboard format detection + non-text formats (image / files / rich text)
// ---------------------------------------------------------------------------

// Compute the byte offset from the start of a DIB (BITMAPINFOHEADER...) to the
// pixel bits: header + optional BI_BITFIELDS masks + optional palette.
static int dib_bits_offset(const BITMAPINFOHEADER* h)
{
    int off = (int)h->biSize;
    // 3 DWORD color masks follow the classic 40-byte header when BI_BITFIELDS.
    if (h->biCompression == BI_BITFIELDS && h->biSize == sizeof(BITMAPINFOHEADER)) {
        off += 12;
    }
    if (h->biBitCount > 0 && h->biBitCount <= 8) {
        int ncolors = h->biClrUsed ? (int)h->biClrUsed : (1 << h->biBitCount);
        off += ncolors * (int)sizeof(RGBQUAD);
    }
    return off;
}

// clipz_clip_format() -> string
// Best single label for what is currently on the clipboard:
//   "files" (CF_HDROP) > "image" (CF_DIB/CF_DIBV5/CF_BITMAP) >
//   "rich" (text + HTML Format / RTF) > "text" (CF_UNICODETEXT/CF_TEXT) > "" (none).
static void clipz_clip_format(TbCtx* ctx)
{
#ifdef _WIN32
    HWND hwnd = ensure_clip_window();
    if (open_clipboard_retry(hwnd) != 0) { H->ret_string(ctx, "", 0); return; }

    const char* kind = "";
    if (IsClipboardFormatAvailable(CF_HDROP)) {
        kind = "files";
    } else if (IsClipboardFormatAvailable(CF_DIB) ||
               IsClipboardFormatAvailable(CF_DIBV5) ||
               IsClipboardFormatAvailable(CF_BITMAP)) {
        kind = "image";
    } else if (IsClipboardFormatAvailable(CF_UNICODETEXT) ||
               IsClipboardFormatAvailable(CF_TEXT)) {
        UINT html = RegisterClipboardFormatW(L"HTML Format");
        UINT rtf  = RegisterClipboardFormatW(L"Rich Text Format");
        if ((html && IsClipboardFormatAvailable(html)) ||
            (rtf  && IsClipboardFormatAvailable(rtf))) {
            kind = "rich";
        } else {
            kind = "text";
        }
    }
    CloseClipboard();
    H->ret_string(ctx, kind, (int)strlen(kind));
#else
    H->ret_string(ctx, "", 0);
#endif
}

// Build a failure result dict {ok:0, err:code} for clipz_clip_save_image so the
// return type is always a dict (callers bind it to `var dict`).
static void save_image_fail(TbCtx* ctx, int err)
{
    TbColl* d = H->dict_new(ctx);
    H->dict_set_int(ctx, d, "ok", 0);
    H->dict_set_int(ctx, d, "err", err);
    H->dict_set_string(ctx, d, "ext", 3, "", 0);
    H->ret_coll(ctx, d);
}

// clipz_clip_save_image(path) -> dict {ok, width, height, bytes}
// Saves the clipboard image as a BMP file at `path` (UTF-8). Prefers CF_DIB /
// CF_DIBV5 (written verbatim behind a BITMAPFILEHEADER); falls back to CF_BITMAP
// normalized to a 32bpp BMP via GetDIBits. ok=1 on success, 0 on failure.
static void clipz_clip_save_image(TbCtx* ctx)
{
#ifdef _WIN32
    int len = 0;
    const char* pathU = H->arg_string(ctx, 0, &len);
    if (!pathU || len <= 0) { save_image_fail(ctx, -1); return; }
    wchar_t wpath[1024];
    int wn = MultiByteToWideChar(CP_UTF8, 0, pathU, len, wpath, 1023);
    if (wn <= 0) { save_image_fail(ctx, -2); return; }
    wpath[wn] = L'\0';

    HWND hwnd = ensure_clip_window();
    if (open_clipboard_retry(hwnd) != 0) { save_image_fail(ctx, -3); return; }

    int ok = 0, W = 0, Hh = 0; long long bytes = 0;

    HANDLE hDib = GetClipboardData(CF_DIB);
    if (!hDib) hDib = GetClipboardData(CF_DIBV5);
    if (hDib) {
        DWORD dibSize = GlobalSize(hDib);
        BYTE* p = (BYTE*)GlobalLock(hDib);
        if (p && dibSize >= sizeof(BITMAPINFOHEADER)) {
            BITMAPINFOHEADER* bih = (BITMAPINFOHEADER*)p;
            W = bih->biWidth; Hh = bih->biHeight < 0 ? -bih->biHeight : bih->biHeight;
            BITMAPFILEHEADER bfh; ZeroMemory(&bfh, sizeof(bfh));
            bfh.bfType = 0x4D42;               // 'BM'
            bfh.bfSize = (DWORD)(14 + dibSize);
            bfh.bfOffBits = (DWORD)(14 + dib_bits_offset(bih));
            HANDLE hf = CreateFileW(wpath, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                                    FILE_ATTRIBUTE_NORMAL, NULL);
            if (hf != INVALID_HANDLE_VALUE) {
                DWORD wrote = 0; BOOL w = TRUE;
                if (!WriteFile(hf, &bfh, 14, &wrote, NULL)) w = FALSE;
                if (w && !WriteFile(hf, p, dibSize, &wrote, NULL)) w = FALSE;
                CloseHandle(hf);
                if (w) { bytes = 14 + (long long)dibSize; ok = 1; }
            }
        }
        if (p) GlobalUnlock(hDib);
    }

    if (!ok) {
        HBITMAP hb = (HBITMAP)GetClipboardData(CF_BITMAP);
        BITMAP bm;
        if (hb && GetObjectW(hb, sizeof(bm), &bm)) {
            W = bm.bmWidth; Hh = bm.bmHeight < 0 ? -bm.bmHeight : bm.bmHeight;
            if (W > 0 && Hh > 0) {
                BITMAPINFO bi; ZeroMemory(&bi, sizeof(bi));
                bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
                bi.bmiHeader.biWidth = W;
                bi.bmiHeader.biHeight = Hh;      // bottom-up, matches BMP
                bi.bmiHeader.biPlanes = 1;
                bi.bmiHeader.biBitCount = 32;
                bi.bmiHeader.biCompression = BI_RGB;
                int stride = ((W * 32 + 31) / 32) * 4;
                DWORD bitsLen = (DWORD)stride * (DWORD)Hh;
                BYTE* bits = (BYTE*)malloc(bitsLen ? bitsLen : 1);
                HDC hdc = GetDC(NULL);
                int got = (hdc && bits) ? GetDIBits(hdc, hb, 0, Hh, bits, &bi, DIB_RGB_COLORS) : 0;
                if (hdc) ReleaseDC(NULL, hdc);
                if (got == Hh) {
                    BITMAPFILEHEADER bfh; ZeroMemory(&bfh, sizeof(bfh));
                    bfh.bfType = 0x4D42;
                    bfh.bfSize = 14 + sizeof(BITMAPINFOHEADER) + bitsLen;
                    bfh.bfOffBits = 14 + sizeof(BITMAPINFOHEADER);
                    HANDLE hf = CreateFileW(wpath, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                                            FILE_ATTRIBUTE_NORMAL, NULL);
                    if (hf != INVALID_HANDLE_VALUE) {
                        DWORD wrote = 0; BOOL w = TRUE;
                        if (!WriteFile(hf, &bfh, 14, &wrote, NULL)) w = FALSE;
                        if (w && !WriteFile(hf, &bi.bmiHeader, sizeof(BITMAPINFOHEADER), &wrote, NULL)) w = FALSE;
                        if (w && bitsLen && !WriteFile(hf, bits, bitsLen, &wrote, NULL)) w = FALSE;
                        CloseHandle(hf);
                        if (w) { bytes = 14 + (long long)sizeof(BITMAPINFOHEADER) + bitsLen; ok = 1; }
                    }
                }
                if (bits) free(bits);
            }
        }
    }

    CloseClipboard();

    TbColl* d = H->dict_new(ctx);
    H->dict_set_int(ctx, d, "ok", ok);
    H->dict_set_int(ctx, d, "width", W);
    H->dict_set_int(ctx, d, "height", Hh);
    H->dict_set_int(ctx, d, "bytes", bytes);
    // Neutral contract: `ext` reports the on-disk image format so the watcher can
    // name the blob accordingly. The Win32 backend always writes BMP.
    H->dict_set_string(ctx, d, "ext", 3, "bmp", 3);
    H->ret_coll(ctx, d);
#else
    save_image_fail(ctx, 0);
#endif
}

// clipz_clip_write_image(path) -> int
// Reads a BMP file and puts it back on the clipboard as CF_DIB (+ CF_BITMAP).
// Returns 1 on success, negative Win32/step code on failure.
static void clipz_clip_write_image(TbCtx* ctx)
{
#ifdef _WIN32
    int len = 0;
    const char* pathU = H->arg_string(ctx, 0, &len);
    if (!pathU || len <= 0) { H->ret_int(ctx, -1); return; }
    wchar_t wpath[1024];
    int wn = MultiByteToWideChar(CP_UTF8, 0, pathU, len, wpath, 1023);
    if (wn <= 0) { H->ret_int(ctx, -2); return; }
    wpath[wn] = L'\0';

    HANDLE hf = CreateFileW(wpath, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                            FILE_ATTRIBUTE_NORMAL, NULL);
    if (hf == INVALID_HANDLE_VALUE) { H->ret_int(ctx, -3); return; }
    DWORD fsize = GetFileSize(hf, NULL);
    if (fsize == INVALID_FILE_SIZE || fsize < 14 + sizeof(BITMAPINFOHEADER)) {
        CloseHandle(hf); H->ret_int(ctx, -4); return;
    }
    BYTE* buf = (BYTE*)malloc(fsize);
    DWORD rd = 0;
    if (!buf || !ReadFile(hf, buf, fsize, &rd, NULL) || rd != fsize) {
        if (buf) free(buf); CloseHandle(hf); H->ret_int(ctx, -5); return;
    }
    CloseHandle(hf);
    if (buf[0] != 'B' || buf[1] != 'M') { free(buf); H->ret_int(ctx, -6); return; }

    DWORD dibLen = fsize - 14;
    BYTE* dib = buf + 14;

    if (open_clipboard_retry(NULL) != 0) {
        HWND h = ensure_clip_window();
        if (open_clipboard_retry(h) != 0) { free(buf); H->ret_int(ctx, -7); return; }
    }
    EmptyClipboard();

    HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, dibLen);
    if (!hMem) { CloseClipboard(); free(buf); H->ret_int(ctx, -8); return; }
    void* pm = GlobalLock(hMem);
    memcpy(pm, dib, dibLen);
    GlobalUnlock(hMem);

    BITMAPINFOHEADER* bih = (BITMAPINFOHEADER*)dib;
    int off = dib_bits_offset(bih);
    HDC hdc = GetDC(NULL);
    HBITMAP hb = hdc ? CreateDIBitmap(hdc, bih, CBM_INIT, dib + off, (BITMAPINFO*)dib, DIB_RGB_COLORS) : NULL;
    if (hdc) ReleaseDC(NULL, hdc);

    BOOL okDib = SetClipboardData(CF_DIB, hMem) != NULL;
    if (!okDib) GlobalFree(hMem);
    if (hb && !SetClipboardData(CF_BITMAP, hb)) DeleteObject(hb);

    CloseClipboard();
    free(buf);
    H->ret_int(ctx, okDib ? 1 : -9);
#else
    H->ret_int(ctx, 0);
#endif
}

// clipz_clip_read_files() -> string
// Reads CF_HDROP; returns the dropped file paths (UTF-8) joined by '\n'.
static void clipz_clip_read_files(TbCtx* ctx)
{
#ifdef _WIN32
    HWND hwnd = ensure_clip_window();
    if (open_clipboard_retry(hwnd) != 0) { H->ret_string(ctx, "", 0); return; }
    HDROP hd = (HDROP)GetClipboardData(CF_HDROP);
    if (!hd) { CloseClipboard(); H->ret_string(ctx, "", 0); return; }

    UINT n = DragQueryFileW(hd, 0xFFFFFFFF, NULL, 0);
    size_t cap = 256, used = 0;
    char* out = (char*)malloc(cap);
    if (!out) { CloseClipboard(); H->ret_string(ctx, "", 0); return; }
    out[0] = '\0';
    for (UINT i = 0; i < n; i++) {
        UINT wl = DragQueryFileW(hd, i, NULL, 0);
        if (wl == 0) continue;
        wchar_t* wp = (wchar_t*)malloc((wl + 1) * sizeof(wchar_t));
        if (!wp) continue;
        UINT got = DragQueryFileW(hd, i, wp, wl + 1);
        int u8 = WideCharToMultiByte(CP_UTF8, 0, wp, got, NULL, 0, NULL, NULL);
        if (u8 > 0) {
            size_t need = used + (used > 0 ? 1 : 0) + (size_t)u8 + 1;
            if (need > cap) {
                while (cap < need) cap *= 2;
                char* no = (char*)realloc(out, cap);
                if (!no) { free(wp); break; }
                out = no;
            }
            if (used > 0) out[used++] = '\n';
            WideCharToMultiByte(CP_UTF8, 0, wp, got, out + used, u8, NULL, NULL);
            used += (size_t)u8;
            out[used] = '\0';
        }
        free(wp);
    }
    CloseClipboard();
    H->ret_string(ctx, out, (int)used);
    free(out);
#else
    H->ret_string(ctx, "", 0);
#endif
}

// clipz_clip_write_files(paths) -> int
// `paths` is a UTF-8 list of file paths joined by '\n'. Builds a DROPFILES
// (CF_HDROP) payload and places it on the clipboard. 1 on success.
static void clipz_clip_write_files(TbCtx* ctx)
{
#ifdef _WIN32
    int len = 0;
    const char* paths = H->arg_string(ctx, 0, &len);
    if (!paths || len <= 0) { H->ret_int(ctx, -1); return; }

    size_t wcap = 256, wused = 0;
    wchar_t* wl = (wchar_t*)malloc(wcap * sizeof(wchar_t));
    if (!wl) { H->ret_int(ctx, -2); return; }
    int segStart = 0;
    for (int k = 0; k <= len; k++) {
        if (k == len || paths[k] == '\n') {
            int segLen = k - segStart;
            if (segLen > 0) {
                int wn = MultiByteToWideChar(CP_UTF8, 0, paths + segStart, segLen, NULL, 0);
                if (wn > 0) {
                    if (wused + (size_t)wn + 2 > wcap) {
                        while (wcap < wused + (size_t)wn + 2) wcap *= 2;
                        wchar_t* nw = (wchar_t*)realloc(wl, wcap * sizeof(wchar_t));
                        if (!nw) break;
                        wl = nw;
                    }
                    MultiByteToWideChar(CP_UTF8, 0, paths + segStart, segLen, wl + wused, wn);
                    wused += (size_t)wn;
                    wl[wused++] = L'\0';
                }
            }
            segStart = k + 1;
        }
    }
    if (wused == 0) { free(wl); H->ret_int(ctx, -3); return; }
    wl[wused++] = L'\0';   // double-NUL terminates the file list

    TB_DROPFILES df; ZeroMemory(&df, sizeof(df));
    df.pFiles = sizeof(TB_DROPFILES);
    df.fWide = TRUE;
    size_t total = sizeof(TB_DROPFILES) + wused * sizeof(wchar_t);
    HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, total);
    if (!hMem) { free(wl); H->ret_int(ctx, -4); return; }
    BYTE* pm = (BYTE*)GlobalLock(hMem);
    memcpy(pm, &df, sizeof(df));
    memcpy(pm + sizeof(TB_DROPFILES), wl, wused * sizeof(wchar_t));
    GlobalUnlock(hMem);
    free(wl);

    if (open_clipboard_retry(NULL) != 0) {
        HWND h = ensure_clip_window();
        if (open_clipboard_retry(h) != 0) { GlobalFree(hMem); H->ret_int(ctx, -5); return; }
    }
    EmptyClipboard();
    if (!SetClipboardData(CF_HDROP, hMem)) {
        GlobalFree(hMem); CloseClipboard(); H->ret_int(ctx, -6); return;
    }
    CloseClipboard();
    H->ret_int(ctx, 1);
#else
    H->ret_int(ctx, 0);
#endif
}

// ---------------------------------------------------------------------------
// Window information
// ---------------------------------------------------------------------------

// Helper: get window title as UTF-8
static char* get_window_title_utf8(HWND hwnd)
{
    if (!hwnd) return NULL;
    
    int wlen = GetWindowTextLengthW(hwnd);
    if (wlen <= 0) return NULL;
    
    wchar_t* wbuf = (wchar_t*)malloc((wlen + 1) * sizeof(wchar_t));
    if (!wbuf) return NULL;
    
    GetWindowTextW(hwnd, wbuf, wlen + 1);
    
    int utf8len = WideCharToMultiByte(CP_UTF8, 0, wbuf, -1, NULL, 0, NULL, NULL);
    char* utf8buf = (char*)malloc(utf8len);
    WideCharToMultiByte(CP_UTF8, 0, wbuf, -1, utf8buf, utf8len, NULL, NULL);
    
    free(wbuf);
    return utf8buf;  // Caller must free
}

// clipz_owner_title() -> string
// Returns clipboard owner window title, or foreground window title as fallback.
static void clipz_owner_title(TbCtx* ctx)
{
#ifdef _WIN32
    HWND hwnd = GetClipboardOwner();
    if (!hwnd) {
        hwnd = GetForegroundWindow();
    }
    
    char* title = get_window_title_utf8(hwnd);
    if (title) {
        int len = strlen(title);
        H->ret_string(ctx, title, len);
        free(title);
    } else {
        H->ret_string(ctx, "", 0);
    }
#else
    H->ret_string(ctx, "", 0);
#endif
}

// clipz_owner_proc() -> string
// Returns process executable name of clipboard owner window.
static void clipz_owner_proc(TbCtx* ctx)
{
#ifdef _WIN32
    HWND hwnd = GetClipboardOwner();
    if (!hwnd) {
        hwnd = GetForegroundWindow();
    }
    
    if (!hwnd) {
        H->ret_string(ctx, "", 0);
        return;
    }
    
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (!pid) {
        H->ret_string(ctx, "", 0);
        return;
    }
    
    HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!hProc) {
        H->ret_string(ctx, "", 0);
        return;
    }
    
    wchar_t path[MAX_PATH] = {0};
    DWORD size = MAX_PATH;
    if (!QueryFullProcessImageNameW(hProc, 0, path, &size)) {
        CloseHandle(hProc);
        H->ret_string(ctx, "", 0);
        return;
    }
    CloseHandle(hProc);
    
    // Extract filename from full path
    wchar_t* fname = wcsrchr(path, L'\\');
    if (fname) fname++; else fname = path;
    
    // Convert to UTF-8
    int utf8len = WideCharToMultiByte(CP_UTF8, 0, fname, -1, NULL, 0, NULL, NULL);
    char* utf8buf = (char*)H->alloc(utf8len);
    WideCharToMultiByte(CP_UTF8, 0, fname, -1, utf8buf, utf8len, NULL, NULL);
    
    H->ret_string(ctx, utf8buf, utf8len - 1);  // Exclude null terminator
    H->free_(utf8buf);
#else
    H->ret_string(ctx, "", 0);
#endif
}

// ---------------------------------------------------------------------------
// Global hotkey operations
// ---------------------------------------------------------------------------

#define HOTKEY_ID 1
static BOOL hotkey_registered = FALSE;

// clipz_hotkey_register_str(combo) -> int
// Registers a global hotkey from a platform-neutral combo string such as
// "ctrl+shift+c". Modifier tokens precede a single-character main key, joined by
// '+'. Returns 1 on success, 0 on failure (unparsable combo, or RegisterHotKey
// refused it because the combination is already taken).
// This is the ONLY hotkey-registration entry in the neutral contract: mapping the
// combo text to platform key codes (here Win32 MOD_* + virtual-key codes) lives
// inside the backend, so upper layers never see platform-specific key constants.
static void clipz_hotkey_register_str(TbCtx* ctx)
{
#ifdef _WIN32
    int len = 0;
    const char* combo = H->arg_string(ctx, 0, &len);
    if (!combo || len <= 0) { H->ret_int(ctx, 0); return; }

    // Work on a NUL-terminated, lower-cased copy (combos are short).
    char buf[64];
    if (len > (int)sizeof(buf) - 1) len = (int)sizeof(buf) - 1;
    memcpy(buf, combo, len);
    buf[len] = '\0';
    for (int i = 0; i < len; i++) {
        if (buf[i] >= 'A' && buf[i] <= 'Z') buf[i] = (char)(buf[i] - 'A' + 'a');
    }

    // Split at the last '+': the tail is the main key, the head the modifiers.
    // A combo with no '+' is a bare key (no modifiers).
    UINT mods = 0, vk = 0;
    char* lastplus = strrchr(buf, '+');
    char* mainkey = lastplus ? lastplus + 1 : buf;
    if (strlen(mainkey) == 1) {
        char c = mainkey[0];
        if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');  // VK uses upper-case
        vk = (UINT)(unsigned char)c;
    }
    if (lastplus) {
        *lastplus = '\0';
        char* save = NULL;
        for (char* t = strtok_s(buf, "+", &save); t; t = strtok_s(NULL, "+", &save)) {
            if      (!strcmp(t, "win"))                           mods |= MOD_WIN;
            else if (!strcmp(t, "ctrl") || !strcmp(t, "control")) mods |= MOD_CONTROL;
            else if (!strcmp(t, "alt"))                           mods |= MOD_ALT;
            else if (!strcmp(t, "shift"))                         mods |= MOD_SHIFT;
        }
    }
    if (vk == 0) { H->ret_int(ctx, 0); return; }

    // MOD_NOREPEAT prevents repeated notifications while the key is held.
    if (RegisterHotKey(NULL, HOTKEY_ID, mods | MOD_NOREPEAT, vk)) {
        hotkey_registered = TRUE;
        H->ret_int(ctx, 1);
    } else {
        hotkey_registered = FALSE;
        H->ret_int(ctx, 0);
    }
#else
    H->ret_int(ctx, 0);
#endif
}

// clipz_hotkey_unregister() -> int
// Unregisters the hotkey. Returns 1.
static void clipz_hotkey_unregister(TbCtx* ctx)
{
#ifdef _WIN32
    if (hotkey_registered) {
        UnregisterHotKey(NULL, HOTKEY_ID);
        hotkey_registered = FALSE;
    }
#endif
    H->ret_int(ctx, 1);
}

// clipz_hotkey_wait(ms) -> int
// Pumps messages for up to ms milliseconds in a blocking region.
// Returns: 1 = hotkey hit, 0 = timeout, -1 = exit signal
static void clipz_hotkey_wait(TbCtx* ctx)
{
#ifdef _WIN32
    long long ms = 50;
    H->arg_int(ctx, 0, &ms);
    if (ms < 0) ms = 0;
    if (ms > 10000) ms = 10000;  // Cap at 10 seconds
    
    // Enter blocking region (releases interpreter lock)
    int wait_ms = H->blocking_begin(ctx, (int)ms);
    
    int result = 0;
    DWORD deadline = GetTickCount() + (DWORD)wait_ms;
    
    MSG msg;
    while (TRUE) {
        DWORD remaining = deadline - GetTickCount();
        if ((int)remaining <= 0) break;
        
        // Wait for message or timeout
        DWORD waitResult = MsgWaitForMultipleObjects(
            0, NULL, FALSE, remaining, QS_ALLINPUT);
        
        if (waitResult == WAIT_TIMEOUT) {
            break;
        }
        
        // Process all pending messages
        while (PeekMessage(&msg, NULL, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_HOTKEY && msg.wParam == HOTKEY_ID) {
                result = 1;
                goto done;
            }
            if (msg.message == WM_QUIT) {
                result = -1;
                goto done;
            }
            TranslateMessage(&msg);
            DispatchMessage(&msg);
        }
    }
    
done:
    H->blocking_end(ctx);
    H->ret_int(ctx, result);
#else
    H->ret_int(ctx, 0);
#endif
}

// ---------------------------------------------------------------------------
// Single-instance detection (named mutex)
// ---------------------------------------------------------------------------
//
// Windows named pipes allow multiple server instances on the same name, so an
// ipc_listen()-style probe cannot detect a second process. The canonical Win32
// single-instance mechanism is a named mutex: CreateMutexW succeeds for every
// caller, but GetLastError()==ERROR_ALREADY_EXISTS tells the second process
// that a live owner already holds the name. The handle is kept open for the
// process lifetime; the kernel releases it automatically on exit (even crash).

static HANDLE g_singleMutex = NULL;

// clipz_single_instance(name) -> int
// Creates/opens a session-local named mutex derived from `name`.
// Returns: 1 = this is the first (owning) instance, 0 = another live instance
// already holds it, -1 = error (bad arg / CreateMutexW failure).
static void clipz_single_instance(TbCtx* ctx)
{
#ifdef _WIN32
    int len = 0;
    const char* name = H->arg_string(ctx, 0, &len);
    if (!name || len <= 0) {
        H->ret_int(ctx, -1);
        return;
    }

    // Build mutex name: "Local\\ClipZ_" + name  (session-local namespace,
    // no SeCreateGlobalPrivilege required, correct for a desktop app).
    const wchar_t* prefix = L"Local\\ClipZ_";
    int plen = lstrlenW(prefix);
    int wlen = MultiByteToWideChar(CP_UTF8, 0, name, len, NULL, 0);
    if (wlen <= 0) {
        H->ret_int(ctx, -1);
        return;
    }
    wchar_t* wname = (wchar_t*)H->alloc((plen + wlen + 1) * sizeof(wchar_t));
    if (!wname) {
        H->ret_int(ctx, -1);
        return;
    }
    memcpy(wname, prefix, plen * sizeof(wchar_t));
    MultiByteToWideChar(CP_UTF8, 0, name, len, wname + plen, wlen);
    wname[plen + wlen] = L'\0';

    HANDLE h = CreateMutexW(NULL, FALSE, wname);
    H->free_(wname);
    if (!h) {
        H->ret_int(ctx, -1);
        return;
    }
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        // A live instance owns the name; do not hold a reference.
        CloseHandle(h);
        H->ret_int(ctx, 0);
        return;
    }
    // First instance: keep the handle open for the process lifetime.
    if (g_singleMutex) { CloseHandle(g_singleMutex); }
    g_singleMutex = h;
    H->ret_int(ctx, 1);
#else
    H->ret_int(ctx, 1);
#endif
}

// clipz_single_release() -> int
// Releases the single-instance mutex (clean shutdown). Returns 1.
static void clipz_single_release(TbCtx* ctx)
{
#ifdef _WIN32
    if (g_singleMutex) {
        CloseHandle(g_singleMutex);
        g_singleMutex = NULL;
    }
#endif
    H->ret_int(ctx, 1);
}

// ---------------------------------------------------------------------------
// System tray icon (Shell_NotifyIcon) + popup menu
// ---------------------------------------------------------------------------
//
// The tray window and its message pump must live on the SAME thread (the tray
// callback message is delivered to the window's thread queue), exactly like the
// hotkey pump. tray.tb runs an emit task that calls clipz_tray_add() then
// loops clipz_tray_wait(); a menu selection is reported back as an event code
// and the Tabby side dispatches it via gui.post (open panel / quit).

#define WM_TRAYICON      (WM_APP + 1)
#define TRAY_ID          1
#define TRAY_CMD_OPEN    1001
#define TRAY_CMD_EXIT    1002

static HWND          g_trayWnd    = NULL;
static NOTIFYICONDATAW g_nid;
static volatile LONG g_trayEvent  = 0;   // 0=none, 1=open, 2=exit
static wchar_t       g_openText[64] = {0};
static wchar_t       g_exitText[64] = {0};
static const wchar_t* TRAY_WND_CLASS = L"TabbyWinClipTray";

// Convert a UTF-8 (borrowed, byte-length) string into a fixed wide buffer.
static void tray_utf8_to_wide(const char* s, int slen, wchar_t* dst, int dstcap)
{
    if (!s || slen <= 0 || dstcap <= 0) { if (dstcap > 0) dst[0] = L'\0'; return; }
    int n = MultiByteToWideChar(CP_UTF8, 0, s, slen, dst, dstcap - 1);
    if (n < 0) n = 0;
    dst[n] = L'\0';
}

static LRESULT CALLBACK TrayWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (msg == WM_TRAYICON) {
        UINT ev = (UINT)LOWORD(lParam);
        if (ev == WM_RBUTTONUP || ev == WM_CONTEXTMENU) {
            HMENU menu = CreatePopupMenu();
            if (menu) {
                AppendMenuW(menu, MF_STRING,   TRAY_CMD_OPEN, g_openText);
                AppendMenuW(menu, MF_SEPARATOR, 0,            NULL);
                AppendMenuW(menu, MF_STRING,   TRAY_CMD_EXIT, g_exitText);
                POINT pt; GetCursorPos(&pt);
                SetForegroundWindow(hwnd);   // required for proper menu dismissal
                // TPM_RETURNCMD gives the chosen id synchronously; TrackPopupMenu
                // runs its own modal pump (Win32 only, no host calls) inside our
                // blocking region.
                int cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON,
                                         pt.x, pt.y, 0, hwnd, NULL);
                DestroyMenu(menu);
                PostMessage(hwnd, WM_NULL, 0, 0);
                if (cmd == TRAY_CMD_OPEN)      InterlockedExchange(&g_trayEvent, 1);
                else if (cmd == TRAY_CMD_EXIT) InterlockedExchange(&g_trayEvent, 2);
            }
        } else if (ev == WM_LBUTTONDBLCLK || ev == WM_LBUTTONUP) {
            InterlockedExchange(&g_trayEvent, 1);   // left click opens the panel
        }
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

// clipz_tray_add(tooltip, open_text, exit_text) -> int
// Creates the hidden tray window (on the calling thread) and adds the notify
// icon. Returns 1 on success, 0 on failure. All strings are UTF-8.
static void clipz_tray_add(TbCtx* ctx)
{
#ifdef _WIN32
    int len = 0;
    const char* tip    = H->arg_string(ctx, 0, &len);
    int tiplen = len;
    const char* openT  = H->arg_string(ctx, 1, &len);
    int openlen = len;
    const char* exitT  = H->arg_string(ctx, 2, &len);
    int exitlen = len;

    tray_utf8_to_wide(openT, openlen, g_openText, 64);
    tray_utf8_to_wide(exitT, exitlen, g_exitText, 64);
    if (g_openText[0] == L'\0') { wcscpy(g_openText, L"Open"); }
    if (g_exitText[0] == L'\0') { wcscpy(g_exitText, L"Exit"); }

    HINSTANCE hInst = GetModuleHandleW(NULL);
    WNDCLASSW wc = {0};
    wc.lpfnWndProc   = TrayWndProc;
    wc.hInstance     = hInst;
    wc.lpszClassName = TRAY_WND_CLASS;
    if (!RegisterClassW(&wc)) {
        DWORD err = GetLastError();
        if (err != ERROR_CLASS_ALREADY_EXISTS) { H->ret_int(ctx, 0); return; }
    }

    // Regular (never-shown) top-level window: SetForegroundWindow/TrackPopupMenu
    // behave correctly here, unlike a message-only (HWND_MESSAGE) window.
    g_trayWnd = CreateWindowExW(0, TRAY_WND_CLASS, L"TabbyWinClipTray", 0,
                                0, 0, 0, 0, NULL, NULL, hInst, NULL);
    if (!g_trayWnd) { H->ret_int(ctx, 0); return; }

    ZeroMemory(&g_nid, sizeof(g_nid));
    g_nid.cbSize          = sizeof(g_nid);
    g_nid.hWnd            = g_trayWnd;
    g_nid.uID             = TRAY_ID;
    g_nid.uFlags          = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    g_nid.uCallbackMessage= WM_TRAYICON;
    g_nid.hIcon           = LoadIconW(NULL, IDI_APPLICATION);
    tray_utf8_to_wide(tip, tiplen, g_nid.szTip, 128);
    if (g_nid.szTip[0] == L'\0') { wcscpy(g_nid.szTip, L"ClipZ"); }

    if (!Shell_NotifyIconW(NIM_ADD, &g_nid)) {
        DestroyWindow(g_trayWnd);
        g_trayWnd = NULL;
        H->ret_int(ctx, 0);
        return;
    }
    H->ret_int(ctx, 1);
#else
    H->ret_int(ctx, 0);
#endif
}

// clipz_tray_wait(ms) -> int
// Pumps the tray window's messages for up to ms milliseconds in a blocking
// region. Returns: 1 = open panel, 2 = exit, 0 = timeout, -1 = WM_QUIT.
static void clipz_tray_wait(TbCtx* ctx)
{
#ifdef _WIN32
    long long ms = 50;
    H->arg_int(ctx, 0, &ms);
    if (ms < 0) ms = 0;
    if (ms > 10000) ms = 10000;

    int wait_ms = H->blocking_begin(ctx, (int)ms);
    int result = 0;
    DWORD deadline = GetTickCount() + (DWORD)wait_ms;
    MSG msg;
    while (TRUE) {
        LONG e = InterlockedExchange(&g_trayEvent, 0);
        if (e != 0) { result = (int)e; break; }
        DWORD remaining = deadline - GetTickCount();
        if ((int)remaining <= 0) break;
        DWORD wr = MsgWaitForMultipleObjects(0, NULL, FALSE, remaining, QS_ALLINPUT);
        if (wr == WAIT_TIMEOUT) break;
        while (PeekMessage(&msg, NULL, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) { result = -1; goto tray_done; }
            TranslateMessage(&msg);
            DispatchMessage(&msg);
        }
    }
tray_done:
    H->blocking_end(ctx);
    H->ret_int(ctx, result);
#else
    H->ret_int(ctx, 0);
#endif
}

// clipz_tray_remove() -> int
// Removes the notify icon and destroys the tray window. MUST be called on the
// same thread that created the window (tray.run() body does this). Returns 1.
static void clipz_tray_remove(TbCtx* ctx)
{
#ifdef _WIN32
    if (g_trayWnd) {
        Shell_NotifyIconW(NIM_DELETE, &g_nid);
        DestroyWindow(g_trayWnd);
        g_trayWnd = NULL;
    }
#endif
    H->ret_int(ctx, 1);
}

// ---------------------------------------------------------------------------
// Plugin descriptor
// ---------------------------------------------------------------------------

#define CLIPZ_ENTRIES(X)                    \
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

// "" capability: pure Win32 API, no sandbox gating needed
TABBY_PLUGIN_DEFINE("winclip", "", CLIPZ_ENTRIES);

TABBY_EXPORT const TabbyPluginDesc* tabby_plugin_init(const TabbyHostApi* host)
{
    if (!host || host->abi_version != TABBY_PLUGIN_ABI) return NULL;
    H = host;
    return TABBY_PLUGIN_DESC;
}
