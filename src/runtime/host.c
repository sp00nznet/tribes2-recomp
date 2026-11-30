/*
 * Tribes 2 (25034) - static recompilation host.
 *
 * A 32-bit host on pcrecomp's runtime/native32 (the native bridge, callbacks,
 * machine lock) and its shared module loader (modules32.c). The game is one
 * executable, Tribes2.exe (Torque: the TorqueScript VM, the OpenGL renderer),
 * mapped at its own base 0x00400000 and lifted whole; its DLLs (Miles mss32,
 * Immersion IFC22) and opengl32 load natively.
 *
 * Linked at /BASE:0x60000000 (CMakeLists.txt) so 0x00400000..0x009F8000 is
 * free. docs/bringup.md has what each option is for.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <math.h>

#include "native32.h"
#include "recomp_trace.h"
#include "present/present.h"
#include "present/present_int.h"   /* PRESENT_WM_PAD_*: the mapper's stick and buttons */

#define EXE_BASE 0x00400000u
#define ARG(n) MEM32(g_esp + 4 + 4 * (n))

static native32_module_t g_mods[] = { { "Tribes2.exe", EXE_BASE } };
static char g_game_dir[MAX_PATH];
static DWORD g_watchdog_s;
static int g_classic;            /* --classic: the original 800x600 window, nothing of the remaster */
static int g_headless;           /* the --headless child: on a desktop of its own */
static int g_gltrace;            /* --gltrace: the engine's windows and GL contexts */
static void record_close(void);

present_hooks present_title = { .name = "Tribes 2", .section = "display" };

static void shim_MessageBoxA(void) {
    fprintf(stderr, "[messagebox] %s: %s\n", (char*)(uintptr_t)ARG(2), (char*)(uintptr_t)ARG(1));
    g_eax = IDOK;
    g_esp += 4 + 4 * 4;
}

static void shim_MessageBoxW(void) {
    fprintf(stderr, "[messagebox] %ls: %ls\n", (wchar_t*)(uintptr_t)ARG(2), (wchar_t*)(uintptr_t)ARG(1));
    recomp_dump_trace("messagebox");
    g_eax = IDOK;
    g_esp += 4 + 4 * 4;
}

/* The guest's command line: "Tribes2.exe" and whatever follows "--" on
 * the host's (console_start.cs reads -nologin, -mission, -w ...). */
static char g_cmdline[2048] = "Tribes2.exe";
static void shim_GetCommandLineA(void) {
    g_eax = (uint32_t)(uintptr_t)g_cmdline;
    g_esp += 4;
}

/* The engine starts programs in two places (0x00561BBD, 0x005620DC): its
 * own restart and Sierra's updater. Neither is run: "Tribes2.exe" there
 * would be the original game (or this host, by its name). */
static void shim_CreateProcessA(void) {
    const char* app = (const char*)(uintptr_t)ARG(0);
    const char* cmd = (const char*)(uintptr_t)ARG(1);
    printf("[host] CreateProcessA \"%s\" \"%s\" from sub_%08X: refused\n", app ? app : "", cmd ? cmd : "", g_cur_func);
    SetLastError(ERROR_ACCESS_DENIED);
    g_eax = 0;
    g_esp += 4 + 10 * 4;
}

static void shim_ExitProcess(void) {
    printf("[host] ExitProcess(%u) from sub_%08X\n", ARG(0), g_cur_func);
    record_close();
    ExitProcess(ARG(0));
}

static native32_shim_t g_shims[] = {
    { "ExitProcess", shim_ExitProcess },
    { "CreateProcessA", shim_CreateProcessA },
    { "GetCommandLineA", shim_GetCommandLineA },
    { "MessageBoxA", shim_MessageBoxA },
    { "MessageBoxW", shim_MessageBoxW },
};

/* ---- diagnostics ---------------------------------------------------------- */

void recomp_not_lifted(uint32_t va) {
    fprintf(stderr, "\n[not-lifted] sub_%08X  (called from 0x%08X)\n", va, g_cur_func);
    recomp_dump_trace("not-lifted");
    native32_dump_icalls(8);
    fflush(stderr);
    TerminateProcess(GetCurrentProcess(), 2);
}

/* --conlog (a -DT2_TRACE build): the engine's console echoed to stdout.
 * Every Con::printf/warnf/errorf (and the script's echo) goes through
 * Con::_printf(level, type, fmt, va_list) at 0x00425D30, cdecl. The guest's
 * va_list is 32-bit stack slots, the same layout as this x86 host's. */
#define CON_PRINTF 0x00425D30u
static void conlog(uint32_t va) {
    if (va != CON_PRINTF) return;
    char buf[1024];
    _vsnprintf(buf, sizeof buf - 1, (const char*)(uintptr_t)MEM32(g_esp + 12), (va_list)(uintptr_t)MEM32(g_esp + 16));
    buf[sizeof buf - 1] = 0;
    printf("[con] %s\n", buf);
}

recomp_func_t recomp_lookup_manual(uint32_t va) { (void)va; return NULL; }

static LONG CALLBACK crash(EXCEPTION_POINTERS* ep) {
    static volatile LONG once;
    EXCEPTION_RECORD* r = ep->ExceptionRecord;
    HMODULE hm;
    if ((r->ExceptionCode & 0xF0000000u) != 0xC0000000u) return EXCEPTION_CONTINUE_SEARCH;
    /* A fault inside a Windows DLL is its own business first (ddraw probes
     * with __try); only the host (lifted code) and code outside any module. */
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           (LPCSTR)r->ExceptionAddress, &hm) && hm != GetModuleHandleA(NULL))
        return EXCEPTION_CONTINUE_SEARCH;
    if (InterlockedExchange(&once, 1)) { Sleep(5000); TerminateProcess(GetCurrentProcess(), 3); }
    fprintf(stderr, "\n=== fault 0x%08lX at %p, thread %lu ===\n", r->ExceptionCode, r->ExceptionAddress,
            GetCurrentThreadId());
    if (r->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && r->NumberParameters >= 2)
        fprintf(stderr, "  %s of 0x%08X\n", r->ExceptionInformation[0] == 0 ? "read" :
                r->ExceptionInformation[0] == 1 ? "write" : "execute", (uint32_t)r->ExceptionInformation[1]);
    fprintf(stderr, "  in lifted sub_%08X, last native call %s\n", g_cur_func, g_cur_import);
    fprintf(stderr, "  eax=%08X ecx=%08X edx=%08X ebx=%08X esp=%08X ebp=%08X esi=%08X edi=%08X\n",
            g_eax, g_ecx, g_edx, g_ebx, g_esp, g_ebp, g_esi, g_edi);
    native32_dump_icalls(12);
    recomp_dump_trace("fault");
    recomp_trace_flush();
    TerminateProcess(GetCurrentProcess(), 3);
    return EXCEPTION_CONTINUE_SEARCH;
}

static DWORD WINAPI watchdog(LPVOID unused) {
    (void)unused;
    Sleep(g_watchdog_s * 1000);
    fprintf(stderr, "\n[watchdog] %lu s: in sub_%08X, last native call %s, %u indirect calls\n",
            g_watchdog_s, g_cur_func, g_cur_import, g_icall_count);
    native32_dump_icalls(8);
    recomp_trace_flush();
    fflush(stderr);
    record_close();
    TerminateProcess(GetCurrentProcess(), 4);
    return 0;
}

/* ---- the remaster: the window, its size, Hor+ and the pad -----------------
 * The game draws its own OpenGL into its own window, so the presenter takes
 * the window over without drawing (present_attach): its place, F10's menu,
 * F11 and Alt+Enter, the ini, the pad. The size the window is given becomes
 * the engine's: at the next turn of its message loop the host runs
 * setScreenMode at the client size, through the engine's own Con::evaluate
 * (the call its `eval` console function makes), so the canvas, the GUIs and
 * the GL viewport follow. The horizontal FOV is widened with the shape
 * (Hor+: the vertical view of the base FOV at 4:3 is kept). */
#define CON_EVALUATE 0x00426690u   /* Con::evaluate(text, echo, fileName, 1), cdecl */

static HWND g_wnd;               /* the game's window, once the presenter has it */
static int g_sizing, g_res_w, g_res_h;
static double g_fov = 90;        /* the FOV at 4:3 ([display] fov, --fov) */
static volatile LONG g_want_w, g_want_h, g_look_x, g_look_y, g_fire = -1, g_jet = -1;
static int g_have_w, g_have_h;
static DWORD g_t0;
static struct { DWORD at; const char* text; } g_evals[16];
static int g_nevals;

/* Script run on the game's thread, from inside a call the game made (its
 * message loop's PeekMessageA): the registers are the game's, kept. */
static void t2_eval(const char* text) {
    uint32_t r[8] = { g_eax, g_ecx, g_edx, g_ebx, g_esp, g_ebp, g_esi, g_edi };
    uint32_t a[4] = { (uint32_t)(uintptr_t)text, 0, 0, 1 };
    native32_call_guest(CON_EVALUATE, 4, a);
    g_eax = r[0]; g_ecx = r[1]; g_edx = r[2]; g_ebx = r[3];
    g_esp = r[4]; g_ebp = r[5]; g_esi = r[6]; g_edi = r[7];
}

static void size_changed(HWND w, int force) {
    RECT r;
    if (!GetClientRect(w, &r) || r.right < 64 || r.bottom < 64) return;
    if (!force && r.right == g_have_w && r.bottom == g_have_h) return;
    InterlockedExchange(&g_want_h, r.bottom);
    InterlockedExchange(&g_want_w, r.right);
}

static void apply_size(void) {
    char s[512];
    int w = (int)InterlockedExchange(&g_want_w, 0), h = (int)g_want_h;
    if (w <= 0 || h <= 0) return;
    double f = 2 * atan(tan(g_fov * 3.14159265358979 / 360) * w / h * 0.75) * 180 / 3.14159265358979;
    if (f > 179) f = 179;     /* setDefaultFov's own limit; the armor's camera stops at 120 */
    _snprintf(s, sizeof s - 1, "setScreenMode(%d, %d, 32, false); setDefaultFov(%.2f); "
              "$pref::Player::defaultFov = %.2f; if (!$ZoomOn) setFov(%.2f);", w, h, f, f, f);
    s[sizeof s - 1] = 0;
    printf("[host] %dx%d, FOV %.1f\n", w, h, f);
    t2_eval(s);
    g_have_w = w; g_have_h = h;
}

/* The pad's right stick and triggers (the presenter's mapper: pointer =
 * right_stick, rt = MOUSE1, lt = MOUSE2) as the mouse's look and buttons:
 * the variables and functions the game's own mouse bindings use. */
static void apply_pad(void) {
    char s[160];
    LONG x = InterlockedExchange(&g_look_x, 0), y = InterlockedExchange(&g_look_y, 0);
    LONG fire = InterlockedExchange(&g_fire, -1), jet = InterlockedExchange(&g_jet, -1);
    if (x || y) {
        _snprintf(s, sizeof s - 1, "$mvYaw += %.5f; $mvPitch += %.5f;", x * 4e-6, y * 4e-6);
        s[sizeof s - 1] = 0;
        t2_eval(s);
    }
    if (fire >= 0) t2_eval(fire ? "mouseFire(1);" : "mouseFire(0);");
    if (jet >= 0) t2_eval(jet ? "mouseJet(1);" : "mouseJet(0);");
}

/* Under the presenter's procedure, on each of the engine's top-level windows
 * from its creation (host_CreateWindowExA): the window is always the active
 * one, and the presenter's window's size is followed by the engine's, with
 * the pad's stick and triggers. Believing itself full screen (the remaster
 * accepts the mode change), the engine shuts its OpenGL device down when its
 * window is not the active one, as it is not on a desktop of its own
 * (--headless), and then tried the Direct3D wrapper; behind another window
 * or Alt+Tabbed it minimized itself. */
static LRESULT CALLBACK host_wndproc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    WNDPROC game = (WNDPROC)GetPropA(h, "t2.proc");
    switch (m) {
    case WM_ACTIVATEAPP: case WM_NCACTIVATE: wp = TRUE; break;
    case WM_ACTIVATE: wp = MAKEWPARAM(WA_ACTIVE, 0); break;
    case WM_KILLFOCUS: return 0;
    }
    if (h != g_wnd) return CallWindowProcA(game, h, m, wp, lp);
    switch (m) {
    case WM_GETMINMAXINFO: {   /* the GUIs are laid out for 640x480 and up */
        RECT r = { 0, 0, 640, 480 };
        AdjustWindowRect(&r, (DWORD)GetWindowLongA(h, GWL_STYLE), FALSE);
        ((MINMAXINFO*)lp)->ptMinTrackSize.x = r.right - r.left;
        ((MINMAXINFO*)lp)->ptMinTrackSize.y = r.bottom - r.top;
        if (g_headless) {   /* --res larger than the desktop nobody sees (session 0's is 1024x768) */
            ((MINMAXINFO*)lp)->ptMaxTrackSize.x = 8192;
            ((MINMAXINFO*)lp)->ptMaxTrackSize.y = 8192;
        }
        return 0;
    }
    case WM_ENTERSIZEMOVE: g_sizing = 1; break;
    case WM_EXITSIZEMOVE: g_sizing = 0; size_changed(h, 0); break;
    case WM_SIZE: if (wp != SIZE_MINIMIZED && !g_sizing) size_changed(h, 0); break;
    case PRESENT_WM_PAD_POINTER:
        InterlockedExchangeAdd(&g_look_x, (LONG)(int)wp);
        InterlockedExchangeAdd(&g_look_y, (LONG)(int)lp);
        return 0;
    case PRESENT_WM_PAD_BUTTON:
        if (wp == 1) InterlockedExchange(&g_fire, lp != 0);
        if (wp == 2) InterlockedExchange(&g_jet, lp != 0);
        return 0;
    }
    return CallWindowProcA(game, h, m, wp, lp);
}

/* At the game's first frame in a window (and again if it makes another). */
static void attach(HWND w) {
    if (g_classic || !w || w == g_wnd) return;
    g_wnd = w;
    present_attach(w);
    if (g_res_w) {   /* --res: the client size (present_resize would show a --headless window) */
        RECT r = { 0, 0, g_res_w, g_res_h };
        /* A headless run's desktop is small (session 0's is 1024x768) and Windows
         * holds a framed window to it; a borderless one may be larger. */
        if (g_headless) SetWindowLongA(w, GWL_STYLE, (GetWindowLongA(w, GWL_STYLE) & ~WS_OVERLAPPEDWINDOW) | WS_POPUP);
        AdjustWindowRect(&r, (DWORD)GetWindowLongA(w, GWL_STYLE), FALSE);
        SetWindowPos(w, NULL, 0, 0, r.right - r.left, r.bottom - r.top, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
    size_changed(w, !g_have_w);   /* the first window; a window the engine makes again keeps the size */
}

/* The window's style and place are the presenter's once it has it: the
 * engine's setScreenMode would put back its own. */
static BOOL WINAPI host_SetWindowPos(HWND w, HWND after, int x, int y, int cx, int cy, UINT f) {
    if (w && w == g_wnd) return TRUE;
    return SetWindowPos(w, after, x, y, cx, cy, f);
}
static LONG WINAPI host_SetWindowLongA(HWND w, int i, LONG v) {
    if (w && w == g_wnd && (i == GWL_STYLE || i == GWL_EXSTYLE)) return GetWindowLongA(w, i);
    return SetWindowLongA(w, i, v);
}

/* The engine's message loop: the size and the pad applied between its
 * frames, --eval's script at its time, and the presenter's keys its own. */
static BOOL WINAPI host_PeekMessageA(LPMSG m, HWND h, UINT lo, UINT hi, UINT flags) {
    if (g_want_w) apply_size();
    if (g_look_x || g_look_y || g_fire >= 0 || g_jet >= 0) apply_pad();
    for (int i = 0; i < g_nevals; i++)
        if (g_evals[i].text && GetTickCount() - g_t0 >= g_evals[i].at) {
            const char* t = g_evals[i].text;
            g_evals[i].text = NULL;
            printf("[eval] %s\n", t);
            t2_eval(t);
        }
    for (;;) {
        BOOL r = PeekMessageA(m, h, lo, hi, flags);
        if (r && (flags & PM_REMOVE) && g_wnd && present_takes_message(m)) {
            TranslateMessage(m);
            DispatchMessageA(m);
            continue;
        }
        return r;
    }
}

static const char k_pad_defaults[] =
    "; Tribes 2's Xbox controller: each input presses a key, through the game's own\n"
    "; bindings (ESDF by default). The right stick looks; the triggers fire and jet.\n"
    "stick_up = E\nstick_down = D\nstick_left = S\nstick_right = F\n"
    "pointer = right_stick\nrt = MOUSE1\nlt = MOUSE2\n"
    "a = SPACE\nb = Q\nx = G\ny = W\nlb = A\nrb = R\n"
    "back = TAB\nstart = ESCAPE\ndpad_up = C\ndpad_down = B\ndpad_left = 1\ndpad_right = 2\n";

/* ---- --shot S FILE and --record FILE.mp4: the frames the game presents ---
 * Read from the GL back buffer at SwapBuffers (grab_frame): on the private
 * desktop of --headless a GDI copy of the window is black. */
static DWORD g_shot_s[16];
static char g_shot_file[16][MAX_PATH];
static int g_shots;
static volatile LONG g_shot_due = -1;
static char g_record[MAX_PATH];
static FILE* g_rec;
static int g_rec_w, g_rec_h;

static BOOL CALLBACK find_window(HWND w, LPARAM out) {
    DWORD pid;
    GetWindowThreadProcessId(w, &pid);
    if (pid == GetCurrentProcessId() && IsWindowVisible(w)) { *(HWND*)out = w; return FALSE; }
    return TRUE;
}

/* The engine's own top-level window: the last it made and has not destroyed
 * (it makes a test window or two while it probes the display devices). */
static volatile HWND g_top;
static void t2_eval(const char* text);
static HWND WINAPI host_CreateWindowExA(DWORD ex, LPCSTR cls, LPCSTR name, DWORD style, int x, int y, int w,
                                        int h, HWND parent, HMENU menu, HINSTANCE inst, LPVOID param) {
    static int probed;
    /* The display devices' first probe window: after the prefs, before the
     * device is activated. The remaster's engine runs in a window (the
     * presenter's; F11 makes that fullscreen) and on OpenGL. The engine would
     * otherwise profile a card it has not seen before (the prefs name
     * another), run that card's profile script, which turns full screen on
     * (GeForce.cs), and go full screen; and a change of size there makes the
     * window and the GL context again. */
    if (!g_classic && !probed && (style & WS_POPUP)) {
        probed = 1;
        t2_eval("$DisableSystemProfiling = 1; $pref::Video::fullScreen = 0; $pref::Video::displayDevice = \"OpenGL\";");
    }
    /* --headless: the windows are never shown. A maximized one (the engine's
     * full-screen window) refuses wglMakeCurrent in session 0 (error 6), where
     * a run over SSH finds the RX 6700's OpenGL driver; the engine then gave
     * up on OpenGL for its Direct3D wrapper. */
    if (g_headless) style &= ~(WS_VISIBLE | WS_MAXIMIZE);
    HWND r = CreateWindowExA(ex, cls, name, style, x, y, w, h, parent, menu, inst, param);
    if (r && !parent) {
        g_top = r;
        if (!g_classic) {
            SetPropA(r, "t2.proc", (HANDLE)SetWindowLongPtrA(r, GWLP_WNDPROC, (LONG_PTR)host_wndproc));
            PostMessageA(r, WM_ACTIVATEAPP, TRUE, 0);
        }
    }
    if (g_gltrace) printf("[host] CreateWindowExA \"%s\" %dx%d style %08lX parent %p -> %p\n", name && (uintptr_t)name > 0xFFFF ? name : "",
           w, h, (unsigned long)style, (void*)parent, (void*)r);
    return r;
}
/* The engine refuses a window as large as the desktop or larger
 * ("can't switch to resolution larger than desktop in windowed mode"),
 * from the desktop's size read once at start-up (0x00560CD0). The
 * presenter's window may be the whole monitor (F11), or larger than a
 * headless run's desktop: the remaster's desktop is as large as any window. */
static int WINAPI host_GetDeviceCaps(HDC dc, int what) {
    if (!g_classic && (what == HORZRES || what == VERTRES)) return 16384;   /* its only use (three calls) */
    return GetDeviceCaps(dc, what);
}

static BOOL WINAPI host_ShowWindow(HWND w, int how) {
    if (g_headless && how != SW_HIDE) return IsWindowVisible(w);
    return ShowWindow(w, how);
}
static BOOL WINAPI host_DestroyWindow(HWND w) {
    if (w == g_top) g_top = NULL;
    if (g_gltrace) printf("[host] DestroyWindow %p\n", (void*)w);
    return DestroyWindow(w);
}

static HWND game_window(void) {
    HWND w = g_top;
    if (!w) EnumWindows(find_window, (LPARAM)&w);
    return w;
}

static void write_bmp(const char* file, int w, int h, const uint8_t* bgr, DWORD stride) {
    BITMAPINFOHEADER bh = { sizeof bh, w, h, 1, 24, BI_RGB };
    BITMAPFILEHEADER fh = { 0x4D42, sizeof fh + sizeof bh + stride * h, 0, 0, sizeof fh + sizeof bh };
    FILE* f = fopen(file, "wb");
    if (!f) return;
    fwrite(&fh, sizeof fh, 1, f);
    fwrite(&bh, sizeof bh, 1, f);
    fwrite(bgr, stride * h, 1, f);
    fclose(f);
    printf("[shot] %dx%d -> %s\n", w, h, file);
}

/* The frames the game presents: SwapBuffers (gdi32, or opengl32's
 * wglSwapBuffers, which Torque looks up itself) is redirected here and reads
 * the back buffer with glReadPixels before the swap. */
typedef void (WINAPI *glReadPixels_t)(int, int, int, int, unsigned, unsigned, void*);
typedef void (WINAPI *glReadBuffer_t)(unsigned);
static void grab_frame(HWND w) {
    LONG due = g_shot_due;
    if (due < 0 && !g_record[0]) return;
    static glReadPixels_t rp;
    static glReadBuffer_t rb;
    if (!rp) {
        HMODULE gl = GetModuleHandleA("opengl32.dll");
        if (!gl) return;
        rp = (glReadPixels_t)GetProcAddress(gl, "glReadPixels");
        rb = (glReadBuffer_t)GetProcAddress(gl, "glReadBuffer");
    }
    RECT r;
    if (!w || !GetClientRect(w, &r)) return;
    int wd = r.right & ~3, h = r.bottom;
    if (wd <= 0 || h <= 0) return;
    uint8_t* px = (uint8_t*)malloc((size_t)wd * h * 3);
    rb(0x0405 /* GL_BACK */);
    rp(0, 0, wd, h, 0x80E0 /* GL_BGR */, 0x1401 /* GL_UNSIGNED_BYTE */, px);
    if (due >= 0) {
        write_bmp(g_shot_file[due], wd, h, px, (DWORD)wd * 3);
        InterlockedExchange(&g_shot_due, -1);
    }
    if (g_record[0]) {
        if (!g_rec) {
            char cmd[MAX_PATH + 256];
            _snprintf(cmd, sizeof cmd - 1, "ffmpeg -hide_banner -loglevel error -y -f rawvideo -pix_fmt bgr24 -s %dx%d "
                      "-use_wallclock_as_timestamps 1 -i - -vf vflip,format=yuv420p -fps_mode vfr \"%s\"", wd, h, g_record);
            cmd[sizeof cmd - 1] = 0;
            g_rec = _popen(cmd, "wb");
            g_rec_w = wd; g_rec_h = h;
            if (!g_rec) { fprintf(stderr, "[record] cannot start ffmpeg\n"); g_record[0] = 0; }
        }
        if (g_rec && wd == g_rec_w && h == g_rec_h) fwrite(px, (size_t)wd * h * 3, 1, g_rec);
    }
    free(px);
}

/* --fps: the frames presented, every 5 seconds. */
static volatile LONG g_frames;
static DWORD WINAPI fps_thread(LPVOID unused) {
    (void)unused;
    for (LONG last = 0;;) {
        Sleep(5000);
        LONG n = g_frames;
        printf("[fps] %.1f (%ld frames, %lux%lu)\n", (n - last) / 5.0, n, (unsigned long)g_have_w, (unsigned long)g_have_h);
        last = n;
    }
}

static void frame_done(HDC dc) {
    /* In session 0 (a run over SSH) the GL driver's DC is no window's. */
    HWND w = WindowFromDC(dc);
    if (!w) w = g_wnd ? g_wnd : game_window();
    if (InterlockedIncrement(&g_frames) == 1) printf("[host] the first frame, window %p\n", (void*)w);
    attach(w);
    grab_frame(w);
}

/* --gltrace: the context calls and what Windows said. */
typedef BOOL (WINAPI *wglMakeCurrent_t)(HDC, HGLRC);
static BOOL WINAPI host_wglMakeCurrent(HDC dc, HGLRC rc) {
    static wglMakeCurrent_t real;
    if (!real) real = (wglMakeCurrent_t)GetProcAddress(LoadLibraryA("opengl32.dll"), "wglMakeCurrent");
    BOOL r = real(dc, rc);
    if (g_gltrace) printf("[gl] wglMakeCurrent(%p, %p) = %d (error %lu), window %p, format %d\n", (void*)dc, (void*)rc, r,
                          r ? 0 : GetLastError(), (void*)WindowFromDC(dc), dc ? GetPixelFormat(dc) : 0);
    if (!r && dc && rc && g_gltrace) {
        HWND w = WindowFromDC(dc);
        HDC d2 = GetDC(w);
        BOOL r2 = real(d2, rc);
        printf("[gl]   again on a new DC %p: %d (error %lu), format %d\n", (void*)d2, r2, r2 ? 0 : GetLastError(),
               GetPixelFormat(d2));
        if (r2) real(NULL, NULL);
        ReleaseDC(w, d2);
    }
    return r;
}
static BOOL WINAPI host_SetPixelFormat(HDC dc, int fmt, const PIXELFORMATDESCRIPTOR* want) {
    PIXELFORMATDESCRIPTOR d = { sizeof d };
    int n = DescribePixelFormat(dc, fmt, sizeof d, &d);
    if (g_gltrace) printf("[gl] SetPixelFormat(%p, %d of %d): flags %08lX color %d depth %d stencil %d\n", (void*)dc, fmt,
                          n, (unsigned long)d.dwFlags, d.cColorBits, d.cDepthBits, d.cStencilBits);
    BOOL r = SetPixelFormat(dc, fmt, want);
    if (g_gltrace) printf("[gl]   = %d (error %lu)\n", r, r ? 0 : GetLastError());
    return r;
}
typedef HGLRC (WINAPI *wglCreateContext_t)(HDC);
static HGLRC WINAPI host_wglCreateContext(HDC dc) {
    static wglCreateContext_t real;
    if (!real) real = (wglCreateContext_t)GetProcAddress(LoadLibraryA("opengl32.dll"), "wglCreateContext");
    HGLRC r = real(dc);
    if (g_gltrace) printf("[gl] wglCreateContext(%p) = %p (error %lu)\n", (void*)dc, (void*)r, r ? 0 : GetLastError());
    return r;
}

static BOOL WINAPI host_SwapBuffers(HDC dc) {
    frame_done(dc);
    return SwapBuffers(dc);
}

typedef BOOL (WINAPI *wglSwapBuffers_t)(HDC);
static BOOL WINAPI host_wglSwapBuffers(HDC dc) {
    static wglSwapBuffers_t real;
    if (!real) real = (wglSwapBuffers_t)GetProcAddress(LoadLibraryA("opengl32.dll"), "wglSwapBuffers");
    frame_done(dc);
    return real(dc);
}

/* The card profile (GeForce.cs) turns full screen on whatever -w said.
 * --classic refuses the mode change, and the engine falls back to an 800x600
 * window (accepting it without changing the mode gave a desktop-sized popup
 * with the 800x600 picture in one corner). The remaster's engine runs in a
 * window (host_CreateWindowExA) and asks for no mode; if the player picks
 * full screen in the game's options, the change is accepted and not made.
 * --classic --fullscreen makes the change. */
static int g_real_fullscreen;
static LONG WINAPI host_ChangeDisplaySettingsA(DEVMODEA* dm, DWORD flags) {
    if (g_real_fullscreen) return ChangeDisplaySettingsA(dm, flags);
    if (g_classic) return DISP_CHANGE_FAILED;
    return DISP_CHANGE_SUCCESSFUL;
}


/* ponytail: a 200 ms grace for the frame in flight, not a lock. */
static void record_close(void) {
    if (!g_rec) return;
    g_record[0] = 0;
    Sleep(200);
    _pclose(g_rec);
    g_rec = NULL;
}

static DWORD WINAPI shot_thread(LPVOID unused) {
    (void)unused;
    DWORD t0 = GetTickCount();
    for (int i = 0; i < g_shots; i++) {
        DWORD at = t0 + g_shot_s[i] * 1000, now = GetTickCount();
        if (at > now) Sleep(at - now);
        InterlockedExchange(&g_shot_due, i);
        for (int k = 0; k < 150 && g_shot_due >= 0; k++) Sleep(20);
        if (InterlockedExchange(&g_shot_due, -1) >= 0) printf("[shot] no frame presented in 3 s\n");
    }
    return 0;
}

/* ---- --key VK@S[+MS], --click X,Y@S, --padlook DX,DY@S[+MS], --padbutton B@S[+MS]
 * Input posted to the game window, each at its time (one thread each, so a
 * held key and a click can overlap). Posted, not SendInput: under --headless
 * the window is on a desktop of its own, and SendInput would type into the
 * user's session. --padlook and --padbutton post what the presenter's pad
 * mapper posts for the right stick (every 8 ms) and a trigger (1 fire, 2 jet). */
enum { IN_KEY, IN_CLICK, IN_LOOK, IN_BUTTON };
static struct { int kind, x, y; WORD vk; DWORD at, ms; } g_input[64];
static int g_ninput;
static DWORD g_input_t0;

static DWORD WINAPI input_one(LPVOID arg) {
    int i = (int)(intptr_t)arg;
    DWORD at = g_input_t0 + g_input[i].at, now = GetTickCount(), ms = g_input[i].ms;
    if (at > now) Sleep(at - now);
    HWND w = game_window();
    if (!w) { printf("[input] no window\n"); return 0; }
    /* Both ways in: DirectInput (native32's synthetic devices under
     * --headless) and window messages. The mouse is relative, so a click
     * first pins it to the top-left corner and then moves it by X,Y. */
    switch (g_input[i].kind) {
    case IN_KEY: {
        UINT sc = MapVirtualKeyA(g_input[i].vk, 0);
        LPARAM lp = 1 | ((LPARAM)sc << 16);
        native32_input_key((int)sc, 1);
        PostMessageA(w, WM_KEYDOWN, g_input[i].vk, lp);
        Sleep(ms);
        native32_input_key((int)sc, 0);
        PostMessageA(w, WM_KEYUP, g_input[i].vk, lp | 0xC0000000);
        printf("[key] 0x%02X for %lu ms at %lu ms\n", g_input[i].vk, ms, GetTickCount() - g_input_t0);
        break;
    }
    case IN_CLICK: {
        native32_input_mouse(-4000, -4000, 0);
        Sleep(150);
        native32_input_mouse(g_input[i].x, g_input[i].y, 0);
        LPARAM xy = MAKELPARAM(g_input[i].x, g_input[i].y);
        PostMessageA(w, WM_MOUSEMOVE, 0, xy);
        Sleep(250);
        native32_input_button(0, 1);
        PostMessageA(w, WM_LBUTTONDOWN, MK_LBUTTON, xy);
        Sleep(200);
        native32_input_button(0, 0);
        PostMessageA(w, WM_LBUTTONUP, 0, xy);
        printf("[click] %d,%d at %lu ms\n", g_input[i].x, g_input[i].y, GetTickCount() - g_input_t0);
        break;
    }
    case IN_LOOK:
        for (DWORD t = 0; t < ms; t += 8, Sleep(8))
            PostMessageA(w, PRESENT_WM_PAD_POINTER, (WPARAM)(INT_PTR)g_input[i].x, (LPARAM)g_input[i].y);
        printf("[padlook] %d,%d for %lu ms\n", g_input[i].x, g_input[i].y, ms);
        break;
    case IN_BUTTON:
        PostMessageA(w, PRESENT_WM_PAD_BUTTON, (WPARAM)g_input[i].x, 1);
        Sleep(ms);
        PostMessageA(w, PRESENT_WM_PAD_BUTTON, (WPARAM)g_input[i].x, 0);
        printf("[padbutton] %d for %lu ms\n", g_input[i].x, ms);
        break;
    }
    return 0;
}

static int add_input(const char* spec, int kind) {
    const char* at = strchr(spec, '@');
    const char* plus = at ? strchr(at, '+') : NULL;
    if (!at || g_ninput >= 64) return 0;
    g_input[g_ninput].kind = kind;
    if (kind == IN_KEY) g_input[g_ninput].vk = (WORD)strtoul(spec, NULL, 0);
    else if (kind == IN_BUTTON) g_input[g_ninput].x = atoi(spec);
    else if (sscanf(spec, "%d,%d", &g_input[g_ninput].x, &g_input[g_ninput].y) != 2) return 0;
    g_input[g_ninput].at = (DWORD)(atof(at + 1) * 1000);
    g_input[g_ninput++].ms = plus ? (DWORD)atoi(plus + 1) : kind == IN_KEY ? 150 : 1000;
    return 1;
}

static int host_main(int argc, char** argv) {
    const char* game = "game";
    int run = 0;
    setvbuf(stderr, NULL, _IONBF, 0);
    setvbuf(stdout, NULL, _IONBF, 0);
    /* Silent test runs: --mute, and --headless unless PCRECOMP_MUTE says
     * otherwise (native32_init mutes the audio session; PCRECOMP_MUTE=0
     * restores it). Set before the relaunches, which inherit it. */
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "--mute") ||
            (!strcmp(argv[i], "--headless") && !GetEnvironmentVariableA("PCRECOMP_MUTE", NULL, 0)))
            SetEnvironmentVariableA("PCRECOMP_MUTE", "1");
    for (int i = 1; i < argc; i++) {
        int rc;
        if (!strcmp(argv[i], "--headless") && (rc = native32_headless()) >= 0) return rc;
    }
    for (int i = 1; i < argc && strcmp(argv[i], "--"); i++)
        if (!strcmp(argv[i], "--classic")) g_classic = 1;
    if (!g_classic) {
        present_load_settings();                    /* tribes2.ini beside the program */
        g_fov = present_ini_int("display", "fov", 90);
    }
    for (int i = 1; i < argc; i++) {
        int n = recomp_trace_arg(argc, argv, i);
        if (n) { i += n - 1; continue; }
        if (!strcmp(argv[i], "--")) {
            while (++i < argc) {
                strncat(g_cmdline, " ", sizeof g_cmdline - strlen(g_cmdline) - 1);
                strncat(g_cmdline, argv[i], sizeof g_cmdline - strlen(g_cmdline) - 1);
            }
            break;
        }
        if (!strcmp(argv[i], "--run")) run = 1;
        else if (!strcmp(argv[i], "--headless") || !strcmp(argv[i], "--mute") || !strcmp(argv[i], "--classic")) ;
        else if (!g_classic && present_arg(argc, argv, &i)) ;   /* --fullscreen, --windowed, ... */
        else if (!strcmp(argv[i], "--res") && i + 1 < argc) {
            if (sscanf(argv[++i], "%dx%d", &g_res_w, &g_res_h) != 2 || g_res_w < 640 || g_res_h < 480) return 1;
        }
        else if (!strcmp(argv[i], "--fov") && i + 1 < argc) g_fov = atof(argv[++i]);
        else if (!strcmp(argv[i], "--eval") && i + 1 < argc && g_nevals < 16) {
            char* at = strrchr(argv[++i], '@');
            if (!at) return 1;
            *at = 0;
            g_evals[g_nevals].text = argv[i];
            g_evals[g_nevals++].at = (DWORD)(atof(at + 1) * 1000);
        }
        else if (!strcmp(argv[i], "--evalfile") && i + 1 < argc && g_nevals < 16) {   /* the same, from a file */
            char* at = strrchr(argv[++i], '@');
            FILE* f;
            static char text[16][8192];
            if (!at) return 1;
            *at = 0;
            if (!(f = fopen(argv[i], "rb"))) { fprintf(stderr, "cannot read %s\n", argv[i]); return 1; }
            text[g_nevals][fread(text[g_nevals], 1, sizeof text[0] - 1, f)] = 0;
            fclose(f);
            g_evals[g_nevals].text = text[g_nevals];
            g_evals[g_nevals++].at = (DWORD)(atof(at + 1) * 1000);
        }
        else if (!strcmp(argv[i], "--padlook") && i + 1 < argc) { if (!add_input(argv[++i], IN_LOOK)) return 1; }
        else if (!strcmp(argv[i], "--padbutton") && i + 1 < argc) { if (!add_input(argv[++i], IN_BUTTON)) return 1; }
        else if (!strcmp(argv[i], "--game") && i + 1 < argc) game = argv[++i];
        else if (!strcmp(argv[i], "--watchdog") && i + 1 < argc) g_watchdog_s = strtoul(argv[++i], NULL, 0);
        else if (!strcmp(argv[i], "--shot") && i + 2 < argc && g_shots < 16) {
            g_shot_s[g_shots] = strtoul(argv[++i], NULL, 0);
            GetFullPathNameA(argv[++i], MAX_PATH, g_shot_file[g_shots++], NULL);
        }
        else if (!strcmp(argv[i], "--key") && i + 1 < argc) { if (!add_input(argv[++i], IN_KEY)) return 1; }
        else if (!strcmp(argv[i], "--click") && i + 1 < argc) { if (!add_input(argv[++i], IN_CLICK)) return 1; }
        else if (!strcmp(argv[i], "--record") && i + 1 < argc) GetFullPathNameA(argv[++i], MAX_PATH, g_record, NULL);
        else if (!strcmp(argv[i], "--fullscreen")) g_real_fullscreen = 1;
        else if (!strcmp(argv[i], "--conlog")) recomp_trace_extra = conlog;
        else if (!strcmp(argv[i], "--gltrace")) g_gltrace = 1;
        else if (!strcmp(argv[i], "--fps")) CloseHandle(CreateThread(NULL, 0, fps_thread, NULL, 0, NULL));
        else if (!strcmp(argv[i], "--native-trace")) native32_trace_native = 1;
        else if (!strcmp(argv[i], "--callbacks")) native32_trace_callbacks = 1;
        else {
            printf("usage: tribes2 [--run] [--headless] [--game DIR] [--watchdog S] [--classic]\n"
                   "               [--res WxH] [--fov DEG] [--fullscreen] [--windowed]\n"
                   "               [--shot S FILE.bmp] [--record FILE.mp4] [--key VK@S[+MS]] [--click X,Y@S]\n"
                   "               [--padlook DX,DY@S[+MS]] [--padbutton 1|2@S[+MS]] [--eval SCRIPT@S] [--evalfile F@S]\n"
                   "               [--conlog] [--fps] [--gltrace] [--native-trace] [--callbacks] [-- GAME ARGS]\n");
            recomp_trace_help();
            return argv[i][1] == 'h' || argv[i][2] == 'h' ? 0 : 1;
        }
    }
    g_headless = GetEnvironmentVariableA("NATIVE32_HEADLESS", NULL, 0) != 0;
    GetFullPathNameA(game, MAX_PATH, g_game_dir, NULL);
    {
        char exe[MAX_PATH];
        _snprintf(exe, sizeof exe - 1, "%s\\Tribes2.exe", g_game_dir);
        exe[MAX_PATH - 1] = 0;
        native32_hold_image(exe, EXE_BASE);
    }
    SetDllDirectoryA(g_game_dir);     /* mss32.dll, IFC21.dll */

    native32_init();
    native32_allow_heap_code();
    native32_redirect("SwapBuffers", (void*)host_SwapBuffers);
    native32_redirect("wglSwapBuffers", (void*)host_wglSwapBuffers);
    native32_redirect("wglMakeCurrent", (void*)host_wglMakeCurrent);
    native32_redirect("SetPixelFormat", (void*)host_SetPixelFormat);
    native32_redirect("wglCreateContext", (void*)host_wglCreateContext);
    native32_redirect("ChangeDisplaySettingsA", (void*)host_ChangeDisplaySettingsA);
    native32_redirect("PeekMessageA", (void*)host_PeekMessageA);
    native32_redirect("CreateWindowExA", (void*)host_CreateWindowExA);
    native32_redirect("DestroyWindow", (void*)host_DestroyWindow);
    native32_redirect("ShowWindow", (void*)host_ShowWindow);
    native32_redirect("GetDeviceCaps", (void*)host_GetDeviceCaps);
    if (!g_classic) {
        present_dpi_aware();   /* the window's real pixels: the engine draws at them */
        native32_redirect("SetWindowPos", (void*)host_SetWindowPos);
        native32_redirect("SetWindowLongA", (void*)host_SetWindowLongA);
    }
    AddVectoredExceptionHandler(0, crash);
    printf("Tribes 2 recomp host (process %lu)\n  lifted functions in dispatch: %u\n", GetCurrentProcessId(),
           recomp_dispatch_count);
    if (native32_modules_map(g_game_dir, g_game_dir, g_mods, 1) != 1) {
        fprintf(stderr, "cannot map %s\\Tribes2.exe at 0x%08X\n", g_game_dir, EXE_BASE);
        return 1;
    }
    int missing = native32_modules_bind(g_shims, (int)(sizeof g_shims / sizeof g_shims[0]));
    if (missing) fprintf(stderr, "warning: %d imports unresolved\n", missing);
    IMAGE_NT_HEADERS32* nt = (IMAGE_NT_HEADERS32*)(uintptr_t)(EXE_BASE + MEM32(EXE_BASE + 0x3C));
    uint32_t entry = EXE_BASE + nt->OptionalHeader.AddressOfEntryPoint;
    if (!run) {
        printf("\n(dry run: mapped and bound; --run enters 0x%08X)\n", entry);
        return missing ? 1 : 0;
    }
    if (!SetCurrentDirectoryA(g_game_dir)) { fprintf(stderr, "cannot enter %s\n", g_game_dir); return 1; }
    if (g_watchdog_s) CloseHandle(CreateThread(NULL, 0, watchdog, NULL, 0, NULL));
    if (g_shots) CloseHandle(CreateThread(NULL, 0, shot_thread, NULL, 0, NULL));
    g_t0 = g_input_t0 = GetTickCount();
    for (int i = 0; i < g_ninput; i++)
        CloseHandle(CreateThread(NULL, 0, input_one, (LPVOID)(intptr_t)i, 0, NULL));
    if (!g_classic) present_pad_keys(k_pad_defaults);
    if (!native32_attach_imports(EXE_BASE)) return 1;
    printf("  entering 0x%08X\n\n", entry);
    native32_call_guest(entry, 0, NULL);
    record_close();
    printf("\nentry returned eax=%08X\n", g_eax);
    return (int)g_eax;
}

/* Lifted code runs on the host's C stack and nests deeply, so it gets 16 MB on
 * a thread of its own; the first thread is linked with 256 KB (CMakeLists.txt)
 * so its stack fits below Tribes2.exe (native32_hold_image). */
static int g_argc;
static char** g_argv;
static DWORD WINAPI host_thread(LPVOID unused) { (void)unused; return (DWORD)host_main(g_argc, g_argv); }

int main(int argc, char** argv) {
    DWORD code = 1;
    g_argc = argc;
    g_argv = argv;
    HANDLE t = CreateThread(NULL, 16u << 20, host_thread, NULL, STACK_SIZE_PARAM_IS_A_RESERVATION, NULL);
    if (!t) return 1;
    WaitForSingleObject(t, INFINITE);
    GetExitCodeThread(t, &code);
    return (int)code;
}
