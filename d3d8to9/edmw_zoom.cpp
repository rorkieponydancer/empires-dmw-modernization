// Camera zoom for Empires. The slider changes the game zoom constant, the
// same value EmpiresDMWZoomChanger.exe writes. Lower (more negative) is
// farther. The mouse wheel's pan distance is not modified.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <d3d9.h>
#include "edmw_log.h"
#include "edmw_zoom_art.h"

static const unsigned kApply = 0x0057EBDF;
static const unsigned kOptionsUpdate = 0x005E376B;
static const unsigned kCam = 0x0099FA60;
static const unsigned kZoomT = 0x0099FB60;
// The wheel pans t from 1 down toward 0. Camera height is
// (zoomConstant - closeFloor) * t + closeFloor. The exe's closeFloor is
// 0.1, so a full pan-in puts the camera in the ground and the scene goes
// dark. -5 stays above the ground. t = 1 is still exactly zoomConstant.
static const unsigned kCloseFloor = 0x007EE870;
static const unsigned kCloseFloorAlt = 0x007EE874;
static const float kCloseFloorHeight = -5.f;
// EmpiresDMWZoomChanger.exe: game zoom default -10.54, rear clip 26.29.
// This exe already uses -28 and 40. 500 keeps that picture. 0 is closer
// (-8) and 1000 is farther (-56). Lower means farther, matching the tool.
static const float kDefaultZoom = -28.f;
static const float kDefaultClip = 40.f;
// 53 is the rear clip that reaches the ground at the default zoom (-28)
// with the close floor at -5. Farther zoom lengthens that ground ray.
static const float kHorizonClip = 53.f;
static const float kCloseZoom = -8.f;
static const float kFarZoom = -56.f;

static const int kSliderDefault = 500;
static const int kSliderMax = 1000;
static const float kCloseT = 0.07f;
static const float kClipCap = 2.4f;
static float g_default_t = 0.5f;
static int g_have_default = 0;
static float g_stock_clip = 100.f;

static volatile int g_slider = kSliderDefault;
static volatile int g_committed = kSliderDefault;
static int g_video_now = 0;
static volatile int g_options_frame = -1000;
static volatile int g_frame = 0;
static volatile int g_dirty = 1;
static volatile int g_force_apply = 0;
static HWND g_hwnd = NULL;
static WNDPROC g_old_proc = NULL;
static unsigned char *g_tramp = NULL;
static int g_hooked = 0;

static float far_t(void) {
    float zoom = g_default_t * 4.5f;
    if (zoom < 2.2f)
        zoom = 2.2f;
    if (zoom > 3.2f)
        zoom = 3.2f;
    return zoom;
}

static float clip_for_zoom(float zoom) {
    float base = kCloseFloorHeight - kDefaultZoom;
    float dist = kCloseFloorHeight - zoom;
    float clip;
    if (base < 1.f)
        base = 1.f;
    if (dist < base)
        dist = base;
    clip = kHorizonClip * (dist / base);
    if (clip > 160.f)
        clip = 160.f;
    return clip;
}

static float slider_to_zoom(int s) {
    float u;
    if (s < 0)
        s = 0;
    if (s > kSliderMax)
        s = kSliderMax;
    if (s <= kSliderDefault) {
        u = (float)s / (float)kSliderDefault;
        return kCloseZoom + u * (kDefaultZoom - kCloseZoom);
    }
    u = (float)(s - kSliderDefault) / (float)kSliderDefault;
    return kDefaultZoom + u * (kFarZoom - kDefaultZoom);
}

static int t_to_slider(float t) {
    float u;
    int s;
    if (t >= g_default_t) {
        float span = far_t() - g_default_t;
        u = span > 0.001f ? (t - g_default_t) / span : 0.f;
        if (u > 1.f)
            u = 1.f;
        s = kSliderDefault + (int)(u * kSliderDefault + 0.5f);
    } else {
        if (t < kCloseT)
            t = kCloseT;
        u = (g_default_t - t) / (g_default_t - kCloseT);
        if (u < 0.f)
            u = 0.f;
        if (u > 1.f)
            u = 1.f;
        s = kSliderDefault - (int)(u * kSliderDefault + 0.5f);
    }
    if (s < 0)
        s = 0;
    if (s > kSliderMax)
        s = kSliderMax;
    return s;
}

static volatile int g_marks = 0;

static void zlog(const char *line) {
    edmw_log_always("%s", line);
}

extern "C" void edmw_zoom_mark_options(void *dialog) {
    (void)dialog;
    g_options_frame = g_frame;
    int n = ++g_marks;
    if (n <= 5 || (n % 120) == 0) {
        char line[64];
        wsprintfA(line, "mark %d frame %d\r\n", n, g_frame);
        zlog(line);
    }
}

static int options_visible(void) {
    int age = g_frame - g_options_frame;
    return age >= 0 && age <= 30;
}

static void call_apply(void *cam, float t) {
    unsigned addr = kApply;
    __asm__ __volatile__(
        "pushl %[tz]\n\t"
        "movl %[cam], %%ecx\n\t"
        "call *%[fn]\n\t"
        :
        : [fn] "r"(addr), [tz] "m"(t), [cam] "r"(cam)
        : "ecx", "eax", "edx", "cc", "memory");
}

static int camera_ready(unsigned char *cam);

static void note_default_zoom(void) {
    float t;
    unsigned char *cam = (unsigned char *)kCam;
    if (g_have_default || !camera_ready(cam))
        return;
    t = *(float *)kZoomT;
    // A match camera starts near 1. The menu camera sits near 0.5, and
    // taking that as the default makes the middle of the slider zoom in.
    if (t > 0.85f && t < 1.15f) {
        g_default_t = t;
        g_have_default = 1;
    }
}

static int camera_ready(unsigned char *cam) {
    float zoom;
    unsigned prefix;
    memcpy(&prefix, (void *)kApply, 4);
    if (prefix != 0x81EC8B55u)
        return 0;
    memcpy(&zoom, cam + 0x24, 4);
    if (!(zoom < -1.f && zoom > -200.f))
        return 0;
    if (cam[0x13a] != 0)
        return 0;
    return 1;
}

/* The update at 0x57DF39 reloads camera zoom and clip from 0x7EE8A0 and
   0x7EE8A4. Those constants stay stock. After that reload, a committed
   slider replaces the camera fields the view formula actually reads. */
extern "C" void zoom_after_copy(unsigned char *cam) {
    float zoom, clip;
    if (!cam)
        return;
    if (g_committed == kSliderDefault)
        return;
    zoom = slider_to_zoom(g_committed);
    clip = clip_for_zoom(zoom);
    memcpy(cam + 0x24, &zoom, 4);
    memcpy(cam + 0x1c, &clip, 4);
}

static int apply_zoom(int force) {
    float zoom = slider_to_zoom(g_committed);
    float clip = (g_committed == kSliderDefault) ? g_stock_clip : clip_for_zoom(zoom);
    (void)force;
    g_dirty = 0;
    g_force_apply = 0;
    {
        static int logs = 0;
        if (logs < 12) {
            char line[96];
            wsprintfA(line, "zoom slider=%d z10=%d clip10=%d\r\n",
                      g_committed, (int)(zoom * -10.f), (int)(clip * 10.f));
            zlog(line);
            logs++;
        }
    }
    return 1;
}

static void request_apply(void) {
    g_dirty = 1;
    if (g_hwnd)
        PostMessageW(g_hwnd, WM_APP + 7, 0, 0);
}

static BOOL CALLBACK hook_game_windows(HWND hwnd, LPARAM lp);

extern "C" void edmw_zoom_before_present(void) {
    note_default_zoom();
    if ((g_frame % 60) == 0)
        EnumWindows(hook_game_windows, 0);
    if (g_force_apply && !g_video_now && g_hwnd && (g_frame % 15) == 0)
        PostMessageW(g_hwnd, WM_APP + 7, 0, 0);
}

// Green tab marks on the 3840x2160 settings page. Video is the left one.
// Audio uses the same mark further right. The slider is only for Video.
// Grass at these pixels during a camera move used to pass the test, so
// the color check runs only while the options form is actually open.
static const int kVideoMarkX = 726;
static const int kVideoMarkY = 148;
static const int kAudioMarkX = 1552;
static const int kAudioMarkY = 148;

static int sample_green(IDirect3DDevice9 *dev9, IDirect3DSurface9 *back,
                         IDirect3DSurface9 *rt, IDirect3DSurface9 *sys,
                         int left, int top) {
    RECT src;
    D3DLOCKED_RECT lock;
    int green = 0;
    src.left = left;
    src.top = top;
    src.right = left + 8;
    src.bottom = top + 8;
    if (FAILED(dev9->StretchRect(back, &src, rt, NULL, D3DTEXF_NONE)))
        return -1;
    if (FAILED(dev9->GetRenderTargetData(rt, sys)))
        return -1;
    if (FAILED(sys->LockRect(&lock, NULL, D3DLOCK_READONLY)))
        return -1;
    for (int y = 0; y < 8; y += 2) {
        unsigned char *row = (unsigned char *)lock.pBits + y * lock.Pitch;
        for (int x = 0; x < 8; x += 2) {
            unsigned char b = row[x * 4 + 0];
            unsigned char gch = row[x * 4 + 1];
            unsigned char r = row[x * 4 + 2];
            if (gch > 160 && r < 120 && b < 80)
                green++;
        }
    }
    sys->UnlockRect();
    return green;
}

/* UIManager at 0x99FCD0. The form stack is the vector at +0x3c
   (begin +0x40, finish +0x44). Visible forms are the vector at +0x6c
   (begin +0x70, finish +0x74). UIForm::GetFormID is the dword at +0x358.
   Game Settings (exe 0x693CFE) pushes form 5, and the Video tab handler
   (exe 0x67DCCB) edits that same form. It is not on either list in a match. */
static const unsigned kUiManager = 0x0099FCD0u;
static const unsigned kOptionsFormId = 5u;

static int mem_ok(unsigned addr, unsigned len) {
    MEMORY_BASIC_INFORMATION info;
    if (addr < 0x10000u || len == 0 || addr + len < addr)
        return 0;
    if (!VirtualQuery((void *)addr, &info, sizeof info))
        return 0;
    if (info.State != MEM_COMMIT)
        return 0;
    if (info.Protect & (PAGE_NOACCESS | PAGE_GUARD))
        return 0;
    if ((unsigned char *)addr + len > (unsigned char *)info.BaseAddress + info.RegionSize)
        return 0;
    return 1;
}

static unsigned peek_u(unsigned addr) {
    unsigned value = 0;
    if (!mem_ok(addr, 4))
        return 0;
    memcpy(&value, (void *)addr, 4);
    return value;
}

static int form_id_listed(unsigned begin, unsigned finish, unsigned want) {
    unsigned count, i, form;
    if (!begin || !finish || finish < begin)
        return 0;
    count = (finish - begin) >> 2;
    if (count == 0 || count > 48 || !mem_ok(begin, count * 4))
        return 0;
    for (i = 0; i < count; i++) {
        form = peek_u(begin + i * 4);
        if (form && peek_u(form + 0x358) == want)
            return 1;
    }
    return 0;
}

/* 1 only while the options screen is on the UI stack or the visible list. */
static int options_form_up(void) {
    unsigned mgr = peek_u(kUiManager);
    int up;
    static int last = -1;
    if (!mgr)
        up = 0;
    else
        up = form_id_listed(peek_u(mgr + 0x70), peek_u(mgr + 0x74), kOptionsFormId) ||
             form_id_listed(peek_u(mgr + 0x40), peek_u(mgr + 0x44), kOptionsFormId);
    if (up != last) {
        zlog(up ? "zoom page on\r\n" : "zoom page off\r\n");
        last = up;
    }
    return up;
}

static int video_tab_open(void *device8) {
    IDirect3DDevice9 *dev9;
    IDirect3DSurface9 *back = NULL;
    unsigned ptr;
    HRESULT hr;
    int video_green;
    int audio_green;
    static IDirect3DSurface9 *kept_rt = NULL;
    static IDirect3DSurface9 *kept_sys = NULL;
    static int last_video = -2;
    static int last_audio = -2;
    if (!device8)
        return 0;
    ptr = *(unsigned *)((unsigned char *)device8 + 12);
    if (ptr < 0x10000)
        return 0;
    dev9 = (IDirect3DDevice9 *)ptr;
    if (!kept_rt) {
        if (FAILED(dev9->CreateRenderTarget(8, 8, D3DFMT_X8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE, &kept_rt, NULL)))
            return 0;
        if (FAILED(dev9->CreateOffscreenPlainSurface(8, 8, D3DFMT_X8R8G8B8, D3DPOOL_SYSTEMMEM, &kept_sys, NULL))) {
            kept_rt->Release();
            kept_rt = NULL;
            return 0;
        }
    }
    hr = dev9->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &back);
    if (FAILED(hr) || !back)
        return 0;
    video_green = sample_green(dev9, back, kept_rt, kept_sys, kVideoMarkX, kVideoMarkY);
    audio_green = sample_green(dev9, back, kept_rt, kept_sys, kAudioMarkX, kAudioMarkY);
    back->Release();
    if (video_green < 0 || audio_green < 0) {
        if (kept_rt) {
            kept_rt->Release();
            kept_rt = NULL;
        }
        if (kept_sys) {
            kept_sys->Release();
            kept_sys = NULL;
        }
        return 0;
    }
    if (video_green != last_video || audio_green != last_audio) {
        char line[64];
        wsprintfA(line, "tab video=%d audio=%d\r\n", video_green, audio_green);
        zlog(line);
        last_video = video_green;
        last_audio = audio_green;
    }
    return video_green >= 4 && audio_green < 4;
}

static void nudge(int dir) {
    int next = g_slider + dir;
    if (next < 0)
        next = 0;
    if (next > kSliderMax)
        next = kSliderMax;
    if (next == g_slider)
        return;
    g_slider = next;
}

static int video_tab_open(void *device8);
static void *g_dev8 = NULL;

static LRESULT CALLBACK zoom_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);

struct ZoomHook {
    HWND hwnd;
    WNDPROC old_proc;
};
static ZoomHook g_hooks[4];

static WNDPROC old_proc_for(HWND hwnd) {
    for (int i = 0; i < 4; i++) {
        if (g_hooks[i].hwnd == hwnd)
            return g_hooks[i].old_proc;
    }
    return g_old_proc;
}

static void hook_window(HWND window) {
    int slot = -1;
    WNDPROC current;
    WNDPROC old;
    if (!window)
        return;
    current = (WNDPROC)GetWindowLongPtrW(window, GWLP_WNDPROC);
    if (current == zoom_proc)
        return;
    for (int i = 0; i < 4; i++) {
        if (g_hooks[i].hwnd == window || !g_hooks[i].hwnd) {
            slot = i;
            break;
        }
    }
    if (slot < 0)
        return;
    old = (WNDPROC)SetWindowLongPtrW(window, GWLP_WNDPROC, (LONG_PTR)zoom_proc);
    if (!old || old == zoom_proc)
        return;
    g_hooks[slot].hwnd = window;
    g_hooks[slot].old_proc = old;
    if (!g_hwnd)
        g_hwnd = window;
    if (!g_old_proc)
        g_old_proc = old;
    {
        char line[64];
        wsprintfA(line, "hook hwnd %p\r\n", window);
        zlog(line);
    }
}

static BOOL CALLBACK hook_game_windows(HWND hwnd, LPARAM) {
    DWORD pid = 0;
    wchar_t cls[64];
    RECT rc;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid != GetCurrentProcessId())
        return TRUE;
    GetClassNameW(hwnd, cls, 64);
    GetWindowRect(hwnd, &rc);
    if (wcsstr(cls, L"D3DProxy") != NULL || wcsstr(cls, L"SSSI") != NULL)
        hook_window(hwnd);
    return TRUE;
}

static LRESULT CALLBACK zoom_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_APP + 7) {
        apply_zoom(1);
        return 0;
    }
    return CallWindowProcW(old_proc_for(hwnd), hwnd, msg, wp, lp);
}

extern "C" void edmw_zoom_hwnd(void *hwnd) {
    hook_window((HWND)hwnd);
    EnumWindows(hook_game_windows, 0);
    if (g_dirty && g_hwnd)
        PostMessageW(g_hwnd, WM_APP + 7, 0, 0);
}

// 5-wide glyphs, bit 0x10 is the left column. "Zoom Close Far".
static const unsigned char *glyph_for(char c) {
    static const unsigned char blank[7] = {0, 0, 0, 0, 0, 0, 0};
    static const unsigned char Z[7] = {0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F};
    static const unsigned char o[7] = {0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E};
    static const unsigned char m[7] = {0x1B, 0x15, 0x15, 0x15, 0x15, 0x15, 0x15};
    static const unsigned char C[7] = {0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E};
    static const unsigned char l[7] = {0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x06};
    static const unsigned char s[7] = {0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E};
    static const unsigned char e[7] = {0x0E, 0x11, 0x11, 0x1F, 0x10, 0x11, 0x0E};
    static const unsigned char F[7] = {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10};
    static const unsigned char a[7] = {0x00, 0x00, 0x0E, 0x01, 0x0F, 0x11, 0x0F};
    static const unsigned char r[7] = {0x00, 0x00, 0x1E, 0x11, 0x10, 0x10, 0x10};
    switch (c) {
    case 'Z': return Z;
    case 'o': return o;
    case 'm': return m;
    case 'C': return C;
    case 'l': return l;
    case 's': return s;
    case 'e': return e;
    case 'F': return F;
    case 'a': return a;
    case 'r': return r;
    default: return blank;
    }
}

struct ZoomVert {
    float x, y, z, rhw;
    unsigned color;
};

static void push_quad(ZoomVert *v, int *n, float x, float y, float w, float h, unsigned color) {
    float x1 = x + w;
    float y1 = y + h;
    ZoomVert q[6];
    int i;
    q[0] = {x, y, 0.f, 1.f, color};
    q[1] = {x1, y, 0.f, 1.f, color};
    q[2] = {x, y1, 0.f, 1.f, color};
    q[3] = {x, y1, 0.f, 1.f, color};
    q[4] = {x1, y, 0.f, 1.f, color};
    q[5] = {x1, y1, 0.f, 1.f, color};
    for (i = 0; i < 6; i++)
        v[(*n)++] = q[i];
}

static void push_text(ZoomVert *v, int *n, float x, float y, float scale, unsigned color, const char *text) {
    float pen = x;
    for (int i = 0; text[i]; i++) {
        const unsigned char *g = glyph_for(text[i]);
        for (int row = 0; row < 7; row++) {
            for (int col = 0; col < 5; col++) {
                if (g[row] & (0x10 >> col))
                    push_quad(v, n, pen + (float)col * scale, y + (float)row * scale, scale, scale, color);
            }
        }
        pen += 6.f * scale;
    }
}

// Empty parchment on the 3840x2160 Video page: Bright labels end at y=968
// and the Model Detail title starts at y=1032. The whole control stays
// inside that gap so it does not cover either.
static const float kBarX = 2094.f / 3840.f;
static const float kBarY = 974.f / 2160.f;
static const float kBarW = 1022.f / 3840.f;
static const float kBarH = 54.f / 2160.f;
static const float kOkX = 2100.f / 3840.f;
static const float kOkY = 1956.f / 2160.f;
static const float kOkW = 620.f / 3840.f;
static const float kOkH = 100.f / 2160.f;
static const float kCancelX = 3000.f / 3840.f;
static const float kCancelY = 1956.f / 2160.f;
static const float kCancelW = 520.f / 3840.f;
static const float kCancelH = 100.f / 2160.f;

static int cursor_norm(float *u, float *v) {
    POINT p;
    RECT rc;
    HWND best = NULL;
    int best_area = 0;
    int w, h;
    for (int i = 0; i < 4; i++) {
        RECT one;
        int area;
        if (!g_hooks[i].hwnd || !GetClientRect(g_hooks[i].hwnd, &one))
            continue;
        area = (one.right - one.left) * (one.bottom - one.top);
        if (area > best_area) {
            best_area = area;
            best = g_hooks[i].hwnd;
        }
    }
    if (!best)
        best = g_hwnd;
    if (!best || !GetClientRect(best, &rc))
        return 0;
    w = rc.right - rc.left;
    h = rc.bottom - rc.top;
    if (w < 2 || h < 2 || !GetCursorPos(&p) || !ScreenToClient(best, &p))
        return 0;
    *u = (float)p.x / (float)w;
    *v = (float)p.y / (float)h;
    return 1;
}

static int in_box(float u, float v, float x, float y, float w, float h) {
    return u >= x && v >= y && u <= x + w && v <= y + h;
}

static void drag_slider(void) {
    float u, v;
    float along;
    static int was_down = 0;
    int down = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) ? 1 : 0;
    if (!g_video_now || !cursor_norm(&u, &v)) {
        was_down = down;
        return;
    }
    if (down && !was_down && in_box(u, v, kOkX, kOkY, kOkW, kOkH)) {
        g_committed = g_slider;
        g_dirty = 1;
        g_force_apply = 1;
        zlog("zoom ok\r\n");
    } else if (down && !was_down && in_box(u, v, kCancelX, kCancelY, kCancelW, kCancelH)) {
        g_slider = g_committed;
        zlog("zoom cancel\r\n");
    } else if (down &&
               v >= kBarY - 0.01f && v <= kBarY + kBarH + 0.01f &&
               u >= kBarX && u <= kBarX + kBarW) {
        along = (u - kBarX) / kBarW;
        if (along < 0.f)
            along = 0.f;
        if (along > 1.f)
            along = 1.f;
        nudge((int)(along * kSliderMax + 0.5f) - g_slider);
    }
    was_down = down;
}

struct SpriteVert {
    float x, y, z, rhw;
    unsigned color;
    float u, v;
};

static void push_sprite(SpriteVert *v, int *n, float x, float y, float w, float h) {
    float x1 = x + w;
    float y1 = y + h;
    unsigned color = 0xFFFFFFFFu;
    SpriteVert q[6];
    int i;
    q[0] = {x, y, 0.f, 1.f, color, 0.f, 0.f};
    q[1] = {x1, y, 0.f, 1.f, color, 1.f, 0.f};
    q[2] = {x, y1, 0.f, 1.f, color, 0.f, 1.f};
    q[3] = {x, y1, 0.f, 1.f, color, 0.f, 1.f};
    q[4] = {x1, y, 0.f, 1.f, color, 1.f, 0.f};
    q[5] = {x1, y1, 0.f, 1.f, color, 1.f, 1.f};
    for (i = 0; i < 6; i++)
        v[(*n)++] = q[i];
}

static IDirect3DTexture9 *g_frame_tex = NULL;
static IDirect3DTexture9 *g_knob_tex = NULL;
static IDirect3DTexture9 *g_title_tex = NULL;
static IDirect3DTexture9 *g_close_tex = NULL;
static IDirect3DTexture9 *g_far_tex = NULL;
static void *g_art_dev = NULL;

static IDirect3DTexture9 *upload_art(IDirect3DDevice9 *dev, const unsigned char *bgra, int w, int h) {
    IDirect3DTexture9 *tex = NULL;
    D3DLOCKED_RECT lock;
    int y;
    if (FAILED(dev->CreateTexture((UINT)w, (UINT)h, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &tex, NULL)))
        return NULL;
    if (FAILED(tex->LockRect(0, &lock, NULL, 0))) {
        tex->Release();
        return NULL;
    }
    for (y = 0; y < h; y++)
        memcpy((unsigned char *)lock.pBits + y * lock.Pitch, bgra + y * w * 4, (size_t)w * 4);
    tex->UnlockRect(0);
    return tex;
}

static void release_art(void) {
    if (g_frame_tex) {
        g_frame_tex->Release();
        g_frame_tex = NULL;
    }
    if (g_knob_tex) {
        g_knob_tex->Release();
        g_knob_tex = NULL;
    }
    if (g_title_tex) {
        g_title_tex->Release();
        g_title_tex = NULL;
    }
    if (g_close_tex) {
        g_close_tex->Release();
        g_close_tex = NULL;
    }
    if (g_far_tex) {
        g_far_tex->Release();
        g_far_tex = NULL;
    }
    g_art_dev = NULL;
}

static int ensure_zoom_art(void *device8) {
    IDirect3DDevice9 *dev9;
    unsigned ptr;
    if (!device8)
        return 0;
    ptr = *(unsigned *)((unsigned char *)device8 + 12);
    if (ptr < 0x10000)
        return 0;
    dev9 = (IDirect3DDevice9 *)ptr;
    if (g_art_dev == dev9 && g_frame_tex && g_knob_tex && g_title_tex && g_close_tex && g_far_tex)
        return 1;
    release_art();
    g_frame_tex = upload_art(dev9, kFramePix, kArtFrameW, kArtFrameH);
    g_knob_tex = upload_art(dev9, kKnobPix, kArtKnobW, kArtKnobH);
    g_title_tex = upload_art(dev9, kTitlePix, kArtTitleW, kArtTitleH);
    g_close_tex = upload_art(dev9, kClosePix, kArtCloseW, kArtCloseH);
    g_far_tex = upload_art(dev9, kFarPix, kArtFarW, kArtFarH);
    if (!g_frame_tex || !g_knob_tex || !g_title_tex || !g_close_tex || !g_far_tex) {
        release_art();
        zlog("zoom art failed\r\n");
        return 0;
    }
    g_art_dev = dev9;
    return 1;
}

extern "C" void edmw_zoom_end_scene(void *device) {
    typedef HRESULT(__stdcall * GetOne)(void *, void **);
    typedef HRESULT(__stdcall * GetBB)(void *, unsigned, unsigned, void **);
    typedef ULONG(__stdcall * RelFn)(void *);
    typedef HRESULT(__stdcall * GetDw)(void *, unsigned, unsigned *);
    typedef HRESULT(__stdcall * SetDw)(void *, unsigned, unsigned);
    typedef HRESULT(__stdcall * GetTSS)(void *, unsigned, unsigned, unsigned *);
    typedef HRESULT(__stdcall * SetTSS)(void *, unsigned, unsigned, unsigned);
    typedef HRESULT(__stdcall * SetTex)(void *, unsigned, void *);
    typedef HRESULT(__stdcall * GetTex)(void *, unsigned, void **);
    typedef HRESULT(__stdcall * SetVS)(void *, unsigned);
    typedef HRESULT(__stdcall * GetVS)(void *, unsigned *);
    typedef HRESULT(__stdcall * SetVP)(void *, const void *);
    typedef HRESULT(__stdcall * GetVP)(void *, void *);
    typedef HRESULT(__stdcall * DrawUP)(void *, unsigned, unsigned, const void *, unsigned);
    void *real = device;
    void **vt;
    void *rt = NULL;
    void *bb = NULL;
    unsigned saved_rs[12];
    unsigned saved_tss[3];
    unsigned saved_vs = 0;
    unsigned saved_ps = 0;
    void *saved_tex = NULL;
    struct {
        unsigned x, y, w, h;
        float minz, maxz;
    } saved_vp;
    struct {
        unsigned x, y, w, h;
        float minz, maxz;
    } vp;
    static const unsigned rs_id[12] = {7, 14, 15, 19, 20, 22, 27, 28, 52, 136, 137, 168};
    static const unsigned rs_val[12] = {0, 0, 0, 5, 6, 1, 1, 0, 0, 1, 0, 0x0F};
    static const unsigned tss_id[3] = {1, 2, 4};
    static const unsigned tss_val[3] = {2, 0, 1};
    ZoomVert verts[2048];
    int count = 0;
    int i;
    float bw, bh, x, y, w, h, knob;
    g_frame++;
    g_dev8 = device;
    note_default_zoom();
    /* The camera hook keeps the confirmed zoom on its own. This overlay
       is created and drawn only while the options form is open and the
       video tab's green mark is the one on screen. */
    g_video_now = device && options_form_up() && video_tab_open(device);
    drag_slider();
    // OK commits the zoom constant. Do this off the video page so a drag
    // does not move the camera until the player confirms it.
    if (!g_video_now && g_force_apply)
        apply_zoom(1);
    if (g_frame == 30) {
        char line[80];
        wsprintfA(line, "frame 30 marks=%d hooked=%d slider=%d\r\n", g_marks, g_hooked, g_slider);
        zlog(line);
    }
    if (!g_video_now || !real)
        return;
    vt = *(void ***)real;
    if (!vt)
        return;
    ((GetOne)vt[32])(real, &rt);
    ((GetBB)vt[16])(real, 0, 0, &bb);
    if (!rt || !bb || rt != bb) {
        if (rt)
            ((RelFn)(*(void ***)rt)[2])(rt);
        if (bb)
            ((RelFn)(*(void ***)bb)[2])(bb);
        return;
    }
    ((RelFn)(*(void ***)rt)[2])(rt);
    ((RelFn)(*(void ***)bb)[2])(bb);
    for (i = 0; i < 12; i++) {
        saved_rs[i] = 0;
        ((GetDw)vt[51])(real, rs_id[i], &saved_rs[i]);
    }
    for (i = 0; i < 3; i++) {
        saved_tss[i] = 0;
        ((GetTSS)vt[62])(real, 0, tss_id[i], &saved_tss[i]);
    }
    if (FAILED(((GetVS)vt[77])(real, &saved_vs)) || FAILED(((GetVS)vt[89])(real, &saved_ps)) ||
        FAILED(((GetVP)vt[41])(real, &saved_vp)))
        return;
    ((GetTex)vt[60])(real, 0, &saved_tex);
    for (i = 0; i < 12; i++)
        ((SetDw)vt[50])(real, rs_id[i], rs_val[i]);
    for (i = 0; i < 3; i++)
        ((SetTSS)vt[63])(real, 0, tss_id[i], tss_val[i]);
    ((SetTex)vt[61])(real, 0, 0);
    ((SetVS)vt[76])(real, 0x0044);
    ((SetVS)vt[88])(real, 0);
    vp.x = 0;
    vp.y = 0;
    vp.w = saved_vp.w;
    vp.h = saved_vp.h;
    vp.minz = 0.f;
    vp.maxz = 1.f;
    ((SetVP)vt[40])(real, &vp);
    bw = (float)saved_vp.w;
    bh = (float)saved_vp.h;
    x = kBarX * bw;
    y = kBarY * bh;
    w = kBarW * bw;
    h = kBarH * bh;
    push_quad(verts, &count, x + 8.f * bw / 3840.f, y + 6.f * bh / 2160.f,
              w - 16.f * bw / 3840.f, h - 12.f * bh / 2160.f, 0xFF3A3024u);
    if (count)
        ((DrawUP)vt[72])(real, 4, (unsigned)(count / 3), verts, sizeof(ZoomVert));
    if (ensure_zoom_art(real)) {
        unsigned saved_aarg = 0;
        SpriteVert spr[6];
        int sn = 0;
        float sy = bh / 2160.f;
        float sx = bw / 3840.f;
        float text_h = 18.f * sy;
        float close_w = (float)kArtCloseW * text_h / (float)kArtCloseH;
        float far_w = (float)kArtFarW * text_h / (float)kArtFarH;
        float title_w = (float)kArtTitleW * text_h / (float)kArtTitleH;
        float kw = (float)kArtKnobW * h / 96.f;
        float kh = (float)kArtKnobH * h / 96.f;
        float along = (float)g_slider / (float)kSliderMax;
        float text_y = y + (h - text_h) * 0.5f;
        float travel0 = x + close_w + title_w + 28.f * sx;
        float travel1 = x + w - far_w - 16.f * sx - kw;
        knob = travel0 + (travel1 - travel0) * along;
        ((GetTSS)vt[62])(real, 0, 5, &saved_aarg);
        ((SetTSS)vt[63])(real, 0, 1, 4);
        ((SetTSS)vt[63])(real, 0, 2, 2);
        ((SetTSS)vt[63])(real, 0, 4, 2);
        ((SetTSS)vt[63])(real, 0, 5, 2);
        IDirect3DDevice9 *dev9 = (IDirect3DDevice9 *)g_art_dev;
        ((SetVS)vt[76])(real, 0x0144);
        dev9->SetTexture(0, g_frame_tex);
        sn = 0;
        push_sprite(spr, &sn, x, y, w, h);
        ((DrawUP)vt[72])(real, 4, (unsigned)(sn / 3), spr, sizeof(SpriteVert));
        dev9->SetTexture(0, g_close_tex);
        sn = 0;
        push_sprite(spr, &sn, x + 12.f * sx, text_y, close_w, text_h);
        ((DrawUP)vt[72])(real, 4, (unsigned)(sn / 3), spr, sizeof(SpriteVert));
        dev9->SetTexture(0, g_title_tex);
        sn = 0;
        push_sprite(spr, &sn, x + close_w + 18.f * sx, text_y, title_w, text_h);
        ((DrawUP)vt[72])(real, 4, (unsigned)(sn / 3), spr, sizeof(SpriteVert));
        dev9->SetTexture(0, g_far_tex);
        sn = 0;
        push_sprite(spr, &sn, x + w - far_w - 12.f * sx, text_y, far_w, text_h);
        ((DrawUP)vt[72])(real, 4, (unsigned)(sn / 3), spr, sizeof(SpriteVert));
        dev9->SetTexture(0, g_knob_tex);
        sn = 0;
        push_sprite(spr, &sn, knob, y + (h - kh) * 0.5f, kw, kh);
        ((DrawUP)vt[72])(real, 4, (unsigned)(sn / 3), spr, sizeof(SpriteVert));
        dev9->SetTexture(0, NULL);
        ((SetTSS)vt[63])(real, 0, 5, saved_aarg);
    }
    ((SetVP)vt[40])(real, &saved_vp);
    ((SetVS)vt[76])(real, saved_vs);
    ((SetVS)vt[88])(real, saved_ps);
    ((SetTex)vt[61])(real, 0, saved_tex);
    if (saved_tex)
        ((RelFn)(*(void ***)saved_tex)[2])(saved_tex);
    for (i = 0; i < 3; i++)
        ((SetTSS)vt[63])(real, 0, tss_id[i], saved_tss[i]);
    for (i = 0; i < 12; i++)
        ((SetDw)vt[50])(real, rs_id[i], saved_rs[i]);
}

__attribute__((naked)) static void options_hook(void) {
    __asm__ __volatile__(
        "pushal\n\t"
        "pushl 4(%esp)\n\t"
        "call _edmw_zoom_mark_options\n\t"
        "addl $4, %esp\n\t"
        "popal\n\t"
        "jmp *_edmw_zoom_tramp\n\t");
}

extern "C" void *edmw_zoom_tramp = NULL;
extern "C" void *edmw_zoom_tramp_open = NULL;

__attribute__((naked)) static void options_open_hook(void) {
    __asm__ __volatile__(
        "pushal\n\t"
        "pushl 4(%esp)\n\t"
        "call _edmw_zoom_mark_options\n\t"
        "addl $4, %esp\n\t"
        "popal\n\t"
        "jmp *_edmw_zoom_tramp_open\n\t");
}

static int hook_plain(unsigned site, const unsigned char *expect, int n, void *fn, void **tramp_out) {
    unsigned char *p = (unsigned char *)site;
    DWORD old = 0;
    unsigned char *tramp;
    if (n < 5 || memcmp(p, expect, n) != 0)
        return 0;
    tramp = (unsigned char *)VirtualAlloc(NULL, 32, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!tramp)
        return 0;
    memcpy(tramp, p, n);
    tramp[n] = 0xE9;
    *(int *)(tramp + n) = (int)((p + n) - (tramp + n + 5));
    *tramp_out = tramp;
    if (!VirtualProtect(p, n, PAGE_EXECUTE_READWRITE, &old))
        return 0;
    p[0] = 0xE9;
    *(int *)(p + 1) = (int)((unsigned char *)fn - (p + 5));
    if (n > 5)
        memset(p + 5, 0x90, n - 5);
    VirtualProtect(p, n, old, &old);
    FlushInstructionCache(GetCurrentProcess(), p, n);
    return 1;
}

static void install_options_hook(void) {
    // The old dialog hooks crash the first time the game actually calls them.
    // The slider is drawn from the video-tab color check instead.
    return;
    unsigned char *site = (unsigned char *)kOptionsUpdate;
    unsigned char expect[11] = {0x56, 0x57, 0x8B, 0xF1, 0xE8, 0x1C, 0xFE, 0xFF, 0xFF, 0x33, 0xFF};
    DWORD old = 0;
    int rel;
    unsigned char *call_site;
    int new_rel;
    if (memcmp(site, expect, 11) != 0)
        return;
    g_tramp = (unsigned char *)VirtualAlloc(NULL, 32, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!g_tramp)
        return;
    memcpy(g_tramp, site, 11);
    rel = *(int *)(site + 5);
    call_site = g_tramp + 4;
    new_rel = (int)(((site + 9) + rel) - (call_site + 5));
    *(int *)(g_tramp + 5) = new_rel;
    g_tramp[11] = 0xE9;
    *(int *)(g_tramp + 12) = (int)((site + 11) - (g_tramp + 16));
    edmw_zoom_tramp = g_tramp;
    if (!VirtualProtect(site, 11, PAGE_EXECUTE_READWRITE, &old))
        return;
    site[0] = 0xE9;
    *(int *)(site + 1) = (int)((unsigned char *)options_hook - (site + 5));
    memset(site + 5, 0x90, 6);
    VirtualProtect(site, 11, old, &old);
    FlushInstructionCache(GetCurrentProcess(), site, 11);
    g_hooked = 1;
    {
        const unsigned char open_bytes[6] = {0x83, 0xEC, 0x54, 0x53, 0x55, 0x56};
        if (hook_plain(0x00693DE6, open_bytes, 6, (void *)options_open_hook, &edmw_zoom_tramp_open))
            g_hooked |= 2;
    }
}

extern "C" void *zoom_copy_resume = NULL;

extern "C" __attribute__((naked)) void zoom_copy_tramp(void) {
    __asm__ __volatile__(
        "xorl %ebx, %ebx\n\t"
        "movl %esi, %ecx\n\t"
        "movl %ebx, 0x124(%esi)\n\t"
        "jmp *_zoom_copy_resume\n\t");
}

__attribute__((naked)) static void zoom_copy_hook(void) {
    __asm__ __volatile__(
        "pushal\n\t"
        "pushl %esi\n\t"
        "call _zoom_after_copy\n\t"
        "addl $4, %esp\n\t"
        "popal\n\t"
        "jmp _zoom_copy_tramp\n\t");
}

static void install_zoom_copy_hook(void) {
    unsigned char *site = (unsigned char *)0x57DF3E;
    const unsigned char expect[10] = {
        0x33, 0xDB, 0x8B, 0xCE, 0x89, 0x9E, 0x24, 0x01, 0x00, 0x00
    };
    DWORD old = 0;
    if (memcmp(site, expect, 10) != 0) {
        edmw_log_always("zoom copy bytes differ %02X%02X%02X%02X%02X\r\n",
                        site[0], site[1], site[2], site[3], site[4]);
        return;
    }
    zoom_copy_resume = site + 10;
    if (!VirtualProtect(site, 10, PAGE_EXECUTE_READWRITE, &old))
        return;
    site[0] = 0xE9;
    *(int *)(site + 1) = (int)((unsigned char *)zoom_copy_hook - (site + 5));
    memset(site + 5, 0x90, 5);
    VirtualProtect(site, 10, old, &old);
    FlushInstructionCache(GetCurrentProcess(), site, 10);
    edmw_log_always("zoom copy hook on\r\n");
}

static void patch_float(unsigned addr, const unsigned char expect[4], float value,
                        const char *name) {
    unsigned char *p = (unsigned char *)addr;
    DWORD old_prot = 0;
    if (memcmp(p, expect, 4) != 0) {
        edmw_log_always("zoom %s bytes differ %02X%02X%02X%02X\r\n",
                        name, p[0], p[1], p[2], p[3]);
        return;
    }
    if (!VirtualProtect(p, 4, PAGE_READWRITE, &old_prot))
        return;
    memcpy(p, &value, 4);
    VirtualProtect(p, 4, old_prot, &old_prot);
    FlushInstructionCache(GetCurrentProcess(), p, 4);
    edmw_log_always("zoom %s on\r\n", name);
}

extern "C" void edmw_zoom_init(void) {
    const unsigned char floor_b[4] = {0xCD, 0xCC, 0xCC, 0x3D};
    const unsigned char alt_b[4] = {0x00, 0x00, 0x00, 0x00};
    /* Full pan-in uses these floors. 0.1 puts the camera in the ground.
       These are not the zoom or clip constants. */
    patch_float(kCloseFloor, floor_b, kCloseFloorHeight, "floor");
    patch_float(kCloseFloorAlt, alt_b, kCloseFloorHeight, "floor alt");
    install_zoom_copy_hook();
    install_options_hook();
    {
        char line[64];
        wsprintfA(line, "init hooked=%d slider=%d\r\n", g_hooked, g_slider);
        zlog(line);
    }
    g_dirty = g_slider != kSliderDefault;
    g_force_apply = g_dirty;
}
