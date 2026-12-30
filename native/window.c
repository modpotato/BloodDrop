// Single-window Win32 host. Blood owns the layout, commands and player state.
#define WIN32_LEAN_AND_MEAN
#define UNICODE
#define _UNICODE
#include <windows.h>
#include <objbase.h>
#include <windowsx.h>
#include <commdlg.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <stdlib.h>
#include <wchar.h>

void bd_refresh(HDC dc);

static HWND window;
static HCURSOR cursor;
static int dpi = 96, width, height;
static RECT logo, history[2];
static BOOL dirty, tracking, pressed;
void bd_web_wake(void) { if (window) PostMessageW(window,WM_APP+17,0,0); }

HWND bd_window(void) { return window; }
float bd_scale(void) { return dpi / 96.0f; }
static int logical(int px) { return MulDiv(px, 96, dpi); }
static int pixels(int units) { return MulDiv(units, dpi, 96); }

// A dialog, a drop or a paste can deliver several events before bd_next
// regains control. Keep the returned event alive until the next poll.
enum { CLOSED, REDRAW, HOVER, DOWN, UP, WHEEL, KEY, CHARACTER, TICK, FILE_READY, CONTEXT_MENU, NAVIGATE };
typedef struct Event {
    struct Event *next;
    int kind, a, b;
    wchar_t path[];
} Event;
static Event *head, *tail, *current;

static void enqueue(int kind, int a, int b, const wchar_t *path) {
    if (kind == WHEEL && tail && tail->kind == WHEEL && (a < 0) == (tail->a < 0)) {
        tail->a += a;
        return;
    }
    if (kind == HOVER && tail && tail->kind == HOVER) {
        tail->a = a;
        tail->b = b;
        return;
    }
    size_t len = path ? wcslen(path) + 1 : 0;
    Event *e = malloc(sizeof(*e) + len * sizeof(wchar_t));
    if (!e) return;
    e->kind = kind;
    e->a = a;
    e->b = b;
    e->next = NULL;
    if (path) wmemcpy(e->path, path, len);
    if (tail) tail->next = e;
    else head = e;
    tail = e;
}

static void queue_file(const wchar_t *path) {
    const wchar_t *ext = wcsrchr(path, L'.');
    if (ext && (!_wcsicmp(ext, L".mp3") || !_wcsicmp(ext, L".wav")))
        enqueue(FILE_READY, 0, 0, path);
}

int bd_file(wchar_t *out, int capacity) {
    if (!out || capacity < 1) return 0;
    *out = 0;
    if (!current || current->kind != FILE_READY) return 0;
    size_t len = wcslen(current->path);
    if (len >= (size_t)capacity) return 0;
    wmemcpy(out, current->path, len + 1);
    return (int)len;
}

static void pick_audio(void) {
    const DWORD count = 65536;
    wchar_t *buf = calloc(count, sizeof(*buf));
    if (!buf) return;
    OPENFILENAMEW picker = {0};
    picker.lStructSize = sizeof(picker);
    picker.hwndOwner = window;
    picker.lpstrTitle = L"Open local audio";
    picker.lpstrFilter = L"Audio files (*.mp3, *.wav)\0*.mp3;*.wav\0";
    picker.lpstrFile = buf;
    picker.nMaxFile = count;
    picker.Flags = OFN_ALLOWMULTISELECT | OFN_EXPLORER | OFN_FILEMUSTEXIST |
        OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_HIDEREADONLY | OFN_DONTADDTORECENT;
    if (GetOpenFileNameW(&picker)) {
        size_t n = wcslen(buf);
        wchar_t *name = buf + n + 1;
        if (name >= buf + count || !*name) {
            queue_file(buf);
        } else {
            // Explorer returns a directory followed by NUL-separated names.
            wchar_t *full = malloc(count * sizeof(*full));
            if (full) {
                wmemcpy(full, buf, n);
                if (n && full[n - 1] != L'\\') full[n++] = L'\\';
                for (; name < buf + count && *name; name += wcslen(name) + 1) {
                    wmemcpy(full + n, name, wcslen(name) + 1);
                    queue_file(full);
                }
                free(full);
            }
        }
    }
    free(buf);
}

static void drop_audio(HDROP drop) {
    UINT count = DragQueryFileW(drop, 0xffffffff, NULL, 0);
    wchar_t *path = malloc(32768 * sizeof(*path));
    if (path) {
        for (UINT i = 0; i < count; ++i) {
            if (DragQueryFileW(drop, i, NULL, 0) < 32768 &&
                DragQueryFileW(drop, i, path, 32768)) queue_file(path);
        }
        free(path);
    }
    DragFinish(drop);
}

static void character(unsigned unit, unsigned *high, int ctrl) {
    if (unit >= 0xd800 && unit <= 0xdbff) {
        *high = unit;
        return;
    }
    if (unit >= 0xdc00 && unit <= 0xdfff) {
        if (!*high) return;
        unit = 0x10000 + ((*high - 0xd800) << 10) + unit - 0xdc00;
    }
    *high = 0;
    if (unit >= 32 && unit != 127 && unit <= 0x10ffff)
        enqueue(CHARACTER, (int)unit, ctrl, NULL);
}

static void paste(void) {
    if (!OpenClipboard(window)) return;
    HANDLE data = GetClipboardData(CF_UNICODETEXT);
    const wchar_t *text = data ? GlobalLock(data) : NULL;
    if (text) {
        unsigned high = 0;
        size_t n = GlobalSize(data) / sizeof(*text);
        // Bound the number of queued input events for very large clipboards.
        for (size_t i = 0; i < n && i < 4096 && text[i]; ++i)
            character(text[i], &high, 0);
        GlobalUnlock(data);
    }
    CloseClipboard();
}

void bd_action(int n) {
    switch (n) {
    case 1: ShowWindow(window, SW_MINIMIZE); break;
    case 2: ShowWindow(window, IsZoomed(window) ? SW_RESTORE : SW_MAXIMIZE); break;
    case 3: PostMessageW(window, WM_CLOSE, 0, 0); break;
    case 4: pick_audio(); break;
    case 5: case 6: case 7: case 9:
        cursor = LoadCursorW(NULL, n == 6 ? IDC_HAND : n == 7 ? IDC_IBEAM : n == 9 ? IDC_SIZENS : IDC_ARROW);
        SetCursor(cursor);
        break;
    case 8: paste(); break;
    }
}

// Blood lays out these controls in logical pixels, including custom sidebar widths.
void bd_header(int left, int top, int w, int back, int forward) {
    SetRect(&logo, left, top, left + w, 31);
    if (back) SetRect(&history[0], back - 16, 1, back + 16, 31);
    else SetRectEmpty(&history[0]);
    if (forward) SetRect(&history[1], forward - 16, 1, forward + 16, 31);
    else SetRectEmpty(&history[1]);
}

static LRESULT hit_test(HWND hwnd, LPARAM lp) {
    POINT point = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
    ScreenToClient(hwnd, &point);
    int x = logical(point.x), y = logical(point.y);
    if (!IsZoomed(hwnd)) {
        BOOL left = x < 6, right = x >= width - 6;
        if (y < 6) return left ? HTTOPLEFT : right ? HTTOPRIGHT : HTTOP;
        if (y >= height - 6) return left ? HTBOTTOMLEFT : right ? HTBOTTOMRIGHT : HTBOTTOM;
        if (left) return HTLEFT;
        if (right) return HTRIGHT;
    }
    if (y < 31 && x < width - 122) {
        POINT logical_point = {x, y};
        if (!PtInRect(&logo, logical_point) && !PtInRect(&history[0], logical_point) &&
            !PtInRect(&history[1], logical_point)) return HTCAPTION;
    }
    return HTCLIENT;
}

static void window_limits(HWND hwnd, MINMAXINFO *limits) {
    MONITORINFO m = {0};
    m.cbSize = sizeof(m);
    if (!GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &m)) return;
    int w = m.rcWork.right - m.rcWork.left, h = m.rcWork.bottom - m.rcWork.top;
    limits->ptMaxPosition.x = m.rcWork.left - m.rcMonitor.left;
    limits->ptMaxPosition.y = m.rcWork.top - m.rcMonitor.top;
    limits->ptMaxSize.x = w;
    limits->ptMaxSize.y = h;
    limits->ptMinTrackSize.x = min(w, pixels(960));
    limits->ptMinTrackSize.y = min(h, pixels(640));
}

static LRESULT CALLBACK window_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    static unsigned high;
    switch (msg) {
    case WM_APP+17: dirty=TRUE; return 0;
    case WM_NCCALCSIZE: return 0;
    case WM_NCHITTEST: return hit_test(hwnd, lp);
    case WM_NCLBUTTONDBLCLK:
        if (wp == HTCAPTION) { bd_action(2); return 0; }
        break;
    case WM_GETMINMAXINFO: window_limits(hwnd, (MINMAXINFO *)lp); return 0;
    case WM_DPICHANGED: {
        RECT *r = (RECT *)lp;
        dpi = LOWORD(wp);
        SetWindowPos(hwnd, NULL, r->left, r->top, r->right - r->left, r->bottom - r->top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        dirty = TRUE;
        return 0;
    }
    case WM_SIZE:
        if (wp != SIZE_MINIMIZED) {
            width = logical(LOWORD(lp));
            height = logical(HIWORD(lp));
            dirty = TRUE;
        }
        return 0;
    case WM_ERASEBKGND: return 1;
    case WM_PRINTCLIENT: bd_refresh((HDC)wp); return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        bd_refresh(dc);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT) { SetCursor(cursor); return TRUE; }
        break;
    case WM_MOUSEMOVE:
        if (!tracking) {
            TRACKMOUSEEVENT leave = {sizeof(leave), TME_LEAVE, hwnd, 0};
            tracking = TrackMouseEvent(&leave);
        }
        enqueue(HOVER, logical(GET_X_LPARAM(lp)), logical(GET_Y_LPARAM(lp)), NULL);
        return 0;
    case WM_MOUSELEAVE:
        tracking = FALSE;
        if (!pressed) enqueue(HOVER, -1, -1, NULL);
        return 0;
    case WM_RBUTTONUP:
        if(!pressed)enqueue(CONTEXT_MENU,logical(GET_X_LPARAM(lp)),logical(GET_Y_LPARAM(lp)),NULL);
        return 0;
    case WM_XBUTTONUP:
        if(!pressed)enqueue(NAVIGATE,GET_XBUTTON_WPARAM(wp)==XBUTTON1 ? -1:1,0,NULL);
        return TRUE;
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK:
        SetCapture(hwnd);
        pressed = TRUE;
        enqueue(DOWN, logical(GET_X_LPARAM(lp)), logical(GET_Y_LPARAM(lp)), NULL);
        return 0;
    case WM_LBUTTONUP:
        pressed = FALSE;
        if (GetCapture() == hwnd) ReleaseCapture();
        enqueue(UP, logical(GET_X_LPARAM(lp)), logical(GET_Y_LPARAM(lp)), NULL);
        return 0;
    case WM_CAPTURECHANGED:
        if (pressed) enqueue(UP, -1, -1, NULL);
        pressed = FALSE;
        return 0;
    case WM_MOUSEWHEEL: enqueue(WHEEL, GET_WHEEL_DELTA_WPARAM(wp), 0, NULL); return 0;
    case WM_KEYDOWN: enqueue(KEY, (int)wp, GetKeyState(VK_CONTROL) < 0, NULL); return 0;
    case WM_CHAR: case WM_UNICHAR:
        if (msg == WM_UNICHAR && wp == UNICODE_NOCHAR) return TRUE;
        character((unsigned)wp, &high, GetKeyState(VK_CONTROL) < 0);
        return 0;
    case WM_KILLFOCUS: high = 0; break;
    case WM_DROPFILES: drop_audio((HDROP)wp); return 0;
    case WM_DESTROY: window = NULL; PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

int bd_open(void) {
    if (FAILED(CoInitializeEx(NULL, COINIT_APARTMENTTHREADED))) return 0;
    SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    dpi = (int)GetDpiForSystem();
    cursor = LoadCursorW(NULL, IDC_ARROW);
    WNDCLASSW wc = {0};
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = window_proc;
    wc.hInstance = GetModuleHandleW(NULL);
    wc.lpszClassName = L"BloodDropWindow";
    if (!RegisterClassW(&wc)) return 0;
    RECT r;
    if (!SystemParametersInfoW(SPI_GETWORKAREA, 0, &r, 0)) return 0;
    int w = r.right - r.left, h = r.bottom - r.top;
    int cw = min(w, max(pixels(960), min(pixels(1440), w - pixels(64))));
    int ch = min(h, max(pixels(640), min(pixels(900), h - pixels(64))));
    window = CreateWindowExW(WS_EX_APPWINDOW | WS_EX_ACCEPTFILES, wc.lpszClassName,
        L"BloodDrop", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, r.left + (w - cw) / 2, r.top + (h - ch) / 2,
        cw, ch, NULL, NULL, wc.hInstance, NULL);
    if (!window) return 0;
    BOOL dark = TRUE;
    DwmSetWindowAttribute(window, 20, &dark, sizeof(dark));
    MARGINS shadow = {1, 1, 1, 1};
    DwmExtendFrameIntoClientArea(window, &shadow);
    SetWindowPos(window, NULL, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER |
                 SWP_NOACTIVATE | SWP_FRAMECHANGED);
    ShowWindow(window, SW_SHOWNORMAL);
    dirty = TRUE;
    return 1;
}

// A paste or a burst of IME input produces many characters. Drain just
// that run in one frame, without looking past keys, clicks or navigation.
int bd_more_char(int *code) {
    MSG msg;
    if (!head && PeekMessageW(&msg, NULL, 0, 0, PM_NOREMOVE) && msg.hwnd == window &&
        (msg.message == WM_CHAR || msg.message == WM_UNICHAR) &&
        PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) {
        DispatchMessageW(&msg);
    }
    if (!head || head->kind != CHARACTER || head->b != 0) return 0;
    Event *e = head;
    *code = e->a;
    head = head->next;
    if (!head) tail = NULL;
    free(e);
    return 1;
}

int bd_next(int *a, int *b, int *w, int *h, int wait_ms) {
    free(current);
    current = NULL;
    *a = *b = 0;
    ULONGLONG deadline = GetTickCount64() + (wait_ms < 0 ? 0 : wait_ms);
    for (;;) {
        *w = width;
        *h = height;
        if (!window) {
            while (head) { Event *e = head; head = e->next; free(e); }
            tail = NULL;
            return CLOSED;
        }
        if (dirty) { dirty = FALSE; return REDRAW; }
        if (head) {
            current = head;
            head = head->next;
            if (!head) tail = NULL;
            *a = current->a;
            *b = current->b;
            return current->kind;
        }
        MSG msg;
        if (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) { window = NULL; continue; }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            // Process contiguous pointer events together. Never cross a
            // click, key or direction change, and keep the final position.
            if (head && (head->kind == HOVER || head->kind == WHEEL)) {
                for (int i=0;i<128;i++) {
                    if (!PeekMessageW(&msg,NULL,0,0,PM_NOREMOVE) || msg.hwnd!=window) break;
                    if (head->kind==HOVER && msg.message!=WM_MOUSEMOVE) break;
                    if (head->kind==WHEEL && (msg.message!=WM_MOUSEWHEEL ||
                        (GET_WHEEL_DELTA_WPARAM(msg.wParam)<0)!=(head->a<0))) break;
                    if (!PeekMessageW(&msg,NULL,0,0,PM_REMOVE)) break;
                    DispatchMessageW(&msg);
                    if(head!=tail)break;
                }
            }
            continue;
        }
        // PeekMessage may have synchronously delivered a sent message.
        if (head || dirty || !window) continue;
        ULONGLONG now = GetTickCount64();
        if (wait_ms >= 0 && now >= deadline) return TICK;
        DWORD timeout = wait_ms < 0 ? INFINITE : (DWORD)(deadline - now);
        if (MsgWaitForMultipleObjectsEx(0, NULL, timeout, QS_ALLINPUT, MWMO_INPUTAVAILABLE)
                == WAIT_FAILED) return CLOSED;
    }
}
