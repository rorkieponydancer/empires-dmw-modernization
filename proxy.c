/* 32-bit pass-through proxy for DX8HRTnLDisplay.
   The asm forwarder reads the real interface at byte 8 of this object. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <tlhelp32.h>
#include <stdint.h>
#include <string.h>
#include "installer/edmw_verify.c"

#include "names.inc"

void edmw_set_log_diag(int on);
void edmw_set_vsync(int mode);
void edmw_set_water_pale(int on);
void edmw_set_keep_stage1(int on);
void edmw_set_water_close_keep(int on);
void edmw_set_wide_rt_fix(int on);
void edmw_set_wide_refl_fix(int on);
void edmw_set_validate_d3d8(int on);
void edmw_set_caller_log(int on);
void edmw_set_water_no_bump(int on);
void edmw_set_mipaniso_fix(int on);
void edmw_note_tex256(unsigned fmt, unsigned levels, unsigned pool, void *ra, const unsigned *sp);
void edmw_set_texture_depth_32(int on);
void edmw_hd_set_root(const wchar_t *dir);
void edmw_hd_set_enabled(int on);
void edmw_set_snowhill_adjust(int on);
void edmw_set_snowhill_plains(int on);
void edmw_set_snowhill_match(int on);
void edmw_hd_set_which(int which);
void edmw_hd_set_aniso16(int on);
void edmw_hd_set_msaa(int samples);
void edmw_hd_set_collect(int on);
void edmw_set_window_fix(int on);
void edmw_set_win_modes(int on);
void edmw_set_win_inject(int on);
void edmw_set_win_borderless(int on);
void edmw_set_win_parsec(int on);
void edmw_set_win_adapter(int on);
void edmw_set_win_checkfmt(int on);
void edmw_set_win_devretry(int on);
void edmw_set_mode_log(int on);
void edmw_set_menu_res_fix(int on);
void edmw_prof_take(unsigned *merge_n, unsigned *merge_us, unsigned *draws, unsigned *copies, unsigned *vlocks, unsigned *dstrip);

#define WRAP_MAGIC 0x44583344u

enum {
    KIND_D3D = 0,
    KIND_DEV,
    KIND_SURF,
    KIND_VOL,
    KIND_SWAP,
    KIND_RES,
    KIND_VB,
    KIND_IB,
    KIND_BASE,
    KIND_CUBE,
    KIND_TEX,
    KIND_VOLTEX,
    KIND_COUNT
};

struct Wrap {
    void** vtbl;
    unsigned magic;
    void* real;
    unsigned kind;
};

extern void* fwd_table[];
extern void getdevice_hook(void);
void* getdevice_trampoline = 0;
int g_log_getdevice = 0;

static HMODULE g_orig;
static wchar_t g_dir[MAX_PATH];
static wchar_t g_orig_path[MAX_PATH];
void* orig_ptrs[EXPORT_COUNT];
static CRITICAL_SECTION g_cs;
static CRITICAL_SECTION g_log_cs;
static int g_show_fps;
static int g_log_frames;
static int g_obj_log = 0;
static void resfog_tick(void);
static void resfog_diag_tick(void);
static void resfog_frame_tick(void);
static int g_resfog_log;
static int g_resfog_fix_on;
static int g_resfog_diag;
static int resfog_diag_shroud(int x, int y);
static HANDLE g_gd_log = INVALID_HANDLE_VALUE;
static HANDLE g_ft_log = INVALID_HANDLE_VALUE;
static volatile LONG g_wraps[KIND_COUNT];
static volatile LONG g_unknown_qi;
static volatile LONG g_snapped;
static unsigned g_fps;
static char g_pim[128];
static int g_iat_ok;

static void* vt_d3d[16];
static void* vt_dev[97];
static void* vt_surf[11];
static void* vt_vol[11];
static void* vt_swap[5];
static void* vt_res[11];
static void* vt_vb[14];
static void* vt_ib[14];
static void* vt_base[14];
static void* vt_cube[19];
static void* vt_tex[19];
static void* vt_voltex[19];

static const GUID IID_D3D8 = {0x1DD9E8DA, 0x1C77, 0x4D40, {0xB0, 0xCF, 0x98, 0xFE, 0xFD, 0xFF, 0x95, 0x12}};
static const GUID IID_DEV = {0x7385E5DF, 0x8FE8, 0x41D5, {0x86, 0xB6, 0xD7, 0xB4, 0x85, 0x47, 0xB6, 0xCF}};
static const GUID IID_RES = {0x1B36BB7B, 0x09B7, 0x410A, {0xB4, 0x45, 0x7D, 0x14, 0x30, 0xD7, 0xB3, 0x3F}};
static const GUID IID_VB = {0x8AEEEAC7, 0x05F9, 0x44D4, {0xB5, 0x91, 0x00, 0x0B, 0x0D, 0xF1, 0xCB, 0x95}};
static const GUID IID_IB = {0x0E689C9A, 0x053D, 0x44A0, {0x9D, 0x92, 0xDB, 0x0E, 0x3D, 0x75, 0x0F, 0x86}};
static const GUID IID_BASE = {0xB4211CFA, 0x51B9, 0x4A9F, {0xAB, 0x78, 0xDB, 0x99, 0xB2, 0xBB, 0x67, 0x8E}};
static const GUID IID_CUBE = {0x3EE5B968, 0x2ACA, 0x4C34, {0x8B, 0xB5, 0x7E, 0x0C, 0x3D, 0x19, 0xB7, 0x50}};
static const GUID IID_TEX = {0xE4CDD575, 0x2866, 0x4F01, {0xB1, 0x2E, 0x7E, 0xEC, 0xE1, 0xEC, 0x93, 0x58}};
static const GUID IID_VOLTEX = {0x4B8AAAFA, 0x140F, 0x42BA, {0x91, 0x31, 0x59, 0x7E, 0xAF, 0xAA, 0x2E, 0xAD}};
static const GUID IID_SURF = {0xB96EEBCA, 0xB326, 0x4EA5, {0x88, 0x2F, 0x2F, 0xF5, 0xBA, 0xE0, 0x21, 0xDD}};
static const GUID IID_VOL = {0xBD7349F5, 0x14F1, 0x42E4, {0x9C, 0x79, 0x97, 0x23, 0x80, 0xDB, 0x40, 0xC0}};
static const GUID IID_SWAP = {0x928C088B, 0x76B9, 0x4C6B, {0xA5, 0x36, 0xA5, 0x90, 0x85, 0x38, 0x76, 0xCD}};
static const GUID IID_UNK = {0, 0, 0, {0xC0, 0, 0, 0, 0, 0, 0, 0x46}};

static void* known_vt[KIND_COUNT];

static int guid_eq(const GUID* a, const GUID* b) {
    return memcmp(a, b, sizeof(GUID)) == 0;
}

static int readable(const void* p, unsigned n) {
    MEMORY_BASIC_INFORMATION m;
    unsigned char* base;
    if (!p || !VirtualQuery(p, &m, sizeof m))
        return 0;
    if (m.State != MEM_COMMIT)
        return 0;
    if (m.Protect & (PAGE_GUARD | PAGE_NOACCESS))
        return 0;
    base = (unsigned char*)m.BaseAddress;
    return (unsigned char*)p + n <= base + m.RegionSize;
}

static void* real_fn(struct Wrap* w, unsigned slot) {
    void** vt = *(void***)w->real;
    return vt[slot];
}

static int is_wrap(void* p) {
    struct Wrap* w;
    unsigned i;
    if (!readable(p, sizeof(struct Wrap)))
        return 0;
    w = (struct Wrap*)p;
    for (i = 0; i < KIND_COUNT; i++) {
        if (w->vtbl == known_vt[i] && w->magic == WRAP_MAGIC)
            return 1;
    }
    return 0;
}

static void* unwrap(void* p) {
    if (!is_wrap(p))
        return p;
    return ((struct Wrap*)p)->real;
}

enum { MAP_EMPTY = 0, MAP_TOMB = 1, MAP_LIVE = 2 };

struct Ent {
    void* real;
    struct Wrap* wrap;
    unsigned state;
};

static struct Ent* g_map;
static unsigned g_map_cap;
static unsigned g_map_live;

static unsigned mix_ptr(void* p) {
    unsigned x = (unsigned)(uintptr_t)p >> 4;
    x *= 0x9E3779B1u;
    return x;
}

static int map_grow(void) {
    unsigned cap = g_map_cap ? g_map_cap * 2 : 4096;
    struct Ent* next = (struct Ent*)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, cap * sizeof(struct Ent));
    unsigned i;
    if (!next)
        return 0;
    if (g_map) {
        for (i = 0; i < g_map_cap; i++) {
            unsigned slot, n;
            if (g_map[i].state != MAP_LIVE)
                continue;
            slot = mix_ptr(g_map[i].real) & (cap - 1);
            for (n = 0; n < cap; n++) {
                if (next[slot].state == MAP_EMPTY) {
                    next[slot] = g_map[i];
                    break;
                }
                slot = (slot + 1) & (cap - 1);
            }
        }
        HeapFree(GetProcessHeap(), 0, g_map);
    }
    g_map = next;
    g_map_cap = cap;
    return 1;
}

static struct Wrap* map_find_locked(void* real) {
    unsigned i, n;
    if (!g_map || !real)
        return 0;
    i = mix_ptr(real) & (g_map_cap - 1);
    for (n = 0; n < g_map_cap; n++) {
        struct Ent* e = &g_map[i];
        if (e->state == MAP_EMPTY)
            return 0;
        if (e->state == MAP_LIVE && e->real == real)
            return e->wrap;
        i = (i + 1) & (g_map_cap - 1);
    }
    return 0;
}

static struct Wrap* map_add_locked(void* real, unsigned kind) {
    unsigned i, n;
    unsigned tomb = 0xFFFFFFFFu;
    struct Wrap* w;
    if (g_map_cap == 0 || g_map_live * 10 > g_map_cap * 7) {
        if (!map_grow())
            return 0;
    }
    i = mix_ptr(real) & (g_map_cap - 1);
    for (n = 0; n < g_map_cap; n++) {
        struct Ent* e = &g_map[i];
        if (e->state == MAP_LIVE && e->real == real)
            return e->wrap;
        if (e->state == MAP_TOMB && tomb == 0xFFFFFFFFu)
            tomb = i;
        if (e->state == MAP_EMPTY) {
            if (tomb != 0xFFFFFFFFu)
                i = tomb;
            tomb = i;
            break;
        }
        i = (i + 1) & (g_map_cap - 1);
    }
    if (tomb == 0xFFFFFFFFu)
        return 0;
    i = tomb;
    w = (struct Wrap*)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(struct Wrap));
    if (!w)
        return 0;
    w->vtbl = known_vt[kind];
    w->magic = WRAP_MAGIC;
    w->real = real;
    w->kind = kind;
    g_map[i].real = real;
    g_map[i].wrap = w;
    g_map[i].state = MAP_LIVE;
    g_map_live++;
    InterlockedIncrement(&g_wraps[kind]);
    return w;
}

static void map_remove_locked(struct Wrap* w) {
    unsigned i, n;
    if (!g_map || !w)
        return;
    i = mix_ptr(w->real) & (g_map_cap - 1);
    for (n = 0; n < g_map_cap; n++) {
        struct Ent* e = &g_map[i];
        if (e->state == MAP_EMPTY)
            return;
        if (e->state == MAP_LIVE && e->wrap == w) {
            e->state = MAP_TOMB;
            e->real = 0;
            e->wrap = 0;
            if (g_map_live)
                g_map_live--;
            return;
        }
        i = (i + 1) & (g_map_cap - 1);
    }
}

static void* wrap_ptr(void* raw, unsigned kind) {
    struct Wrap* w;
    if (!raw || kind >= KIND_COUNT)
        return raw;
    EnterCriticalSection(&g_cs);
    w = map_find_locked(raw);
    if (!w)
        w = map_add_locked(raw, kind);
    LeaveCriticalSection(&g_cs);
    return w ? (void*)w : raw;
}

static void* wrap_existing_or_raw(void* raw) {
    struct Wrap* w;
    if (!raw)
        return 0;
    EnterCriticalSection(&g_cs);
    w = map_find_locked(raw);
    LeaveCriticalSection(&g_cs);
    return w ? (void*)w : raw;
}

static int kind_from_gettype(void* raw) {
    typedef unsigned(__stdcall * Fn)(void*);
    void** vt;
    unsigned t;
    if (!readable(raw, 4))
        return KIND_BASE;
    vt = *(void***)raw;
    if (!readable(vt, 11 * sizeof(void*)))
        return KIND_BASE;
    t = ((Fn)vt[10])(raw);
    if (t == 3)
        return KIND_TEX;
    if (t == 4)
        return KIND_VOLTEX;
    if (t == 5)
        return KIND_CUBE;
    if (t == 6)
        return KIND_VB;
    if (t == 7)
        return KIND_IB;
    return KIND_BASE;
}

static void* wrap_for_iid(void* raw, const GUID* iid) {
    unsigned kind;
    if (!raw)
        return 0;
    if (guid_eq(iid, &IID_D3D8))
        kind = KIND_D3D;
    else if (guid_eq(iid, &IID_DEV))
        kind = KIND_DEV;
    else if (guid_eq(iid, &IID_SURF))
        kind = KIND_SURF;
    else if (guid_eq(iid, &IID_VOL))
        kind = KIND_VOL;
    else if (guid_eq(iid, &IID_SWAP))
        kind = KIND_SWAP;
    else if (guid_eq(iid, &IID_TEX) || guid_eq(iid, &IID_CUBE) || guid_eq(iid, &IID_VOLTEX) ||
             guid_eq(iid, &IID_BASE) || guid_eq(iid, &IID_RES) || guid_eq(iid, &IID_VB) ||
             guid_eq(iid, &IID_IB))
        kind = (unsigned)kind_from_gettype(raw);
    else {
        InterlockedIncrement(&g_unknown_qi);
        return wrap_existing_or_raw(raw);
    }
    (void)IID_UNK;
    return wrap_ptr(raw, kind);
}

static HRESULT __stdcall wrap_QI(void* self, const GUID* iid, void** out) {
    struct Wrap* w = (struct Wrap*)self;
    typedef HRESULT(__stdcall * Fn)(void*, const GUID*, void**);
    void* raw = 0;
    HRESULT hr = ((Fn)real_fn(w, 0))(w->real, iid, out ? &raw : 0);
    if (!out)
        return hr;
    if (FAILED(hr) || !raw) {
        *out = 0;
        return hr;
    }
    *out = wrap_for_iid(raw, iid);
    return hr;
}

static ULONG __stdcall wrap_AddRef(void* self) {
    struct Wrap* w = (struct Wrap*)self;
    typedef ULONG(__stdcall * Fn)(void*);
    return ((Fn)real_fn(w, 1))(w->real);
}

static ULONG __stdcall wrap_Release(void* self) {
    struct Wrap* w = (struct Wrap*)self;
    typedef ULONG(__stdcall * Fn)(void*);
    void* real = w->real;
    ULONG n = ((Fn)real_fn(w, 2))(real);
    if (n == 0) {
        EnterCriticalSection(&g_cs);
        map_remove_locked(w);
        LeaveCriticalSection(&g_cs);
        w->magic = 0;
        HeapFree(GetProcessHeap(), 0, w);
    }
    return n;
}

static HRESULT __stdcall res_GetDevice(void* self, void** out) {
    struct Wrap* w = (struct Wrap*)self;
    typedef HRESULT(__stdcall * Fn)(void*, void**);
    void* raw = 0;
    HRESULT hr = ((Fn)real_fn(w, 3))(w->real, out ? &raw : 0);
    if (out)
        *out = (SUCCEEDED(hr) && raw) ? wrap_ptr(raw, KIND_DEV) : 0;
    return hr;
}

static HRESULT __stdcall obj_GetContainer(void* self, const GUID* iid, void** out) {
    struct Wrap* w = (struct Wrap*)self;
    typedef HRESULT(__stdcall * Fn)(void*, const GUID*, void**);
    void* raw = 0;
    HRESULT hr = ((Fn)real_fn(w, 7))(w->real, iid, out ? &raw : 0);
    if (out)
        *out = (SUCCEEDED(hr) && raw) ? wrap_for_iid(raw, iid) : 0;
    return hr;
}

static HRESULT __stdcall tex_GetSurfaceLevel(void* self, unsigned level, void** out) {
    struct Wrap* w = (struct Wrap*)self;
    typedef HRESULT(__stdcall * Fn)(void*, unsigned, void**);
    void* raw = 0;
    HRESULT hr = ((Fn)real_fn(w, 15))(w->real, level, out ? &raw : 0);
    if (out)
        *out = (SUCCEEDED(hr) && raw) ? wrap_ptr(raw, KIND_SURF) : 0;
    return hr;
}

static HRESULT __stdcall cube_GetSurface(void* self, unsigned face, unsigned level, void** out) {
    struct Wrap* w = (struct Wrap*)self;
    typedef HRESULT(__stdcall * Fn)(void*, unsigned, unsigned, void**);
    void* raw = 0;
    HRESULT hr = ((Fn)real_fn(w, 15))(w->real, face, level, out ? &raw : 0);
    if (out)
        *out = (SUCCEEDED(hr) && raw) ? wrap_ptr(raw, KIND_SURF) : 0;
    return hr;
}

static HRESULT __stdcall voltex_GetVolume(void* self, unsigned level, void** out) {
    struct Wrap* w = (struct Wrap*)self;
    typedef HRESULT(__stdcall * Fn)(void*, unsigned, void**);
    void* raw = 0;
    HRESULT hr = ((Fn)real_fn(w, 15))(w->real, level, out ? &raw : 0);
    if (out)
        *out = (SUCCEEDED(hr) && raw) ? wrap_ptr(raw, KIND_VOL) : 0;
    return hr;
}

static HRESULT __stdcall swap_GetBackBuffer(void* self, unsigned index, unsigned type, void** out) {
    struct Wrap* w = (struct Wrap*)self;
    typedef HRESULT(__stdcall * Fn)(void*, unsigned, unsigned, void**);
    void* raw = 0;
    HRESULT hr = ((Fn)real_fn(w, 4))(w->real, index, type, out ? &raw : 0);
    if (out)
        *out = (SUCCEEDED(hr) && raw) ? wrap_ptr(raw, KIND_SURF) : 0;
    return hr;
}

typedef void* (__stdcall * Create8Fn)(unsigned sdk);
static Create8Fn g_real_create;

extern void* __stdcall edmw_Direct3DCreate8(unsigned sdk);

static void* __stdcall hooked_Direct3DCreate8(unsigned sdk) {
    void* raw = edmw_Direct3DCreate8(sdk);
    return wrap_ptr(raw, KIND_D3D);
}

static int g_zoom_slider;
void edmw_zoom_init(void);
void edmw_zoom_hwnd(void *hwnd);
void edmw_zoom_end_scene(void *device);
void edmw_zoom_before_present(void);

static HRESULT __stdcall d3d_CreateDevice(void* self, unsigned adapter, unsigned devtype, HWND focus,
                                          unsigned flags, void* present, void** out) {
    struct Wrap* w = (struct Wrap*)self;
    typedef HRESULT(__stdcall * Fn)(void*, unsigned, unsigned, HWND, unsigned, void*, void**);
    void* raw = 0;
    HRESULT hr = ((Fn)real_fn(w, 15))(w->real, adapter, devtype, focus, flags, present, out ? &raw : 0);
    if (out)
        *out = (SUCCEEDED(hr) && raw) ? wrap_ptr(raw, KIND_DEV) : 0;
    if (SUCCEEDED(hr) && g_zoom_slider)
        edmw_zoom_hwnd(focus);
    return hr;
}

static HRESULT __stdcall dev_GetDirect3D(void* self, void** out) {
    struct Wrap* w = (struct Wrap*)self;
    typedef HRESULT(__stdcall * Fn)(void*, void**);
    void* raw = 0;
    HRESULT hr = ((Fn)real_fn(w, 6))(w->real, out ? &raw : 0);
    if (out)
        *out = (SUCCEEDED(hr) && raw) ? wrap_ptr(raw, KIND_D3D) : 0;
    return hr;
}

static HRESULT __stdcall dev_SetCursorProperties(void* self, unsigned x, unsigned y, void* surf) {
    struct Wrap* w = (struct Wrap*)self;
    typedef HRESULT(__stdcall * Fn)(void*, unsigned, unsigned, void*);
    return ((Fn)real_fn(w, 10))(w->real, x, y, unwrap(surf));
}

static HRESULT __stdcall dev_CreateSwap(void* self, void* present, void** out) {
    struct Wrap* w = (struct Wrap*)self;
    typedef HRESULT(__stdcall * Fn)(void*, void*, void**);
    void* raw = 0;
    HRESULT hr = ((Fn)real_fn(w, 13))(w->real, present, out ? &raw : 0);
    if (out)
        *out = (SUCCEEDED(hr) && raw) ? wrap_ptr(raw, KIND_SWAP) : 0;
    return hr;
}

static HRESULT __stdcall dev_GetBackBuffer(void* self, unsigned index, unsigned type, void** out) {
    struct Wrap* w = (struct Wrap*)self;
    typedef HRESULT(__stdcall * Fn)(void*, unsigned, unsigned, void**);
    void* raw = 0;
    HRESULT hr = ((Fn)real_fn(w, 16))(w->real, index, type, out ? &raw : 0);
    if (out)
        *out = (SUCCEEDED(hr) && raw) ? wrap_ptr(raw, KIND_SURF) : 0;
    return hr;
}

static HRESULT __stdcall dev_CreateTexture(void* self, unsigned width, unsigned height, unsigned levels,
                                           unsigned usage, unsigned format, unsigned pool, void** out) {
    struct Wrap* w = (struct Wrap*)self;
    typedef HRESULT(__stdcall * Fn)(void*, unsigned, unsigned, unsigned, unsigned, unsigned, unsigned, void**);
    void* raw = 0;
    /* The C++ method's return address is this stub. The game's call site is here. */
    if (width == 256 && height == 256 && (format == 25 || format == 60)) {
        unsigned *sp;
        __asm__ __volatile__("movl %%esp, %0" : "=r"(sp));
        edmw_note_tex256(format, levels, pool, __builtin_return_address(0), sp);
    }
    HRESULT hr = ((Fn)real_fn(w, 20))(w->real, width, height, levels, usage, format, pool, out ? &raw : 0);
    if (out)
        *out = (SUCCEEDED(hr) && raw) ? wrap_ptr(raw, KIND_TEX) : 0;
    return hr;
}

static HRESULT __stdcall dev_CreateVolumeTexture(void* self, unsigned width, unsigned height, unsigned depth,
                                                 unsigned levels, unsigned usage, unsigned format, unsigned pool, void** out) {
    struct Wrap* w = (struct Wrap*)self;
    typedef HRESULT(__stdcall * Fn)(void*, unsigned, unsigned, unsigned, unsigned, unsigned, unsigned, unsigned, void**);
    void* raw = 0;
    HRESULT hr = ((Fn)real_fn(w, 21))(w->real, width, height, depth, levels, usage, format, pool, out ? &raw : 0);
    if (out)
        *out = (SUCCEEDED(hr) && raw) ? wrap_ptr(raw, KIND_VOLTEX) : 0;
    return hr;
}

static HRESULT __stdcall dev_CreateCube(void* self, unsigned edge, unsigned levels, unsigned usage,
                                        unsigned format, unsigned pool, void** out) {
    struct Wrap* w = (struct Wrap*)self;
    typedef HRESULT(__stdcall * Fn)(void*, unsigned, unsigned, unsigned, unsigned, unsigned, void**);
    void* raw = 0;
    HRESULT hr = ((Fn)real_fn(w, 22))(w->real, edge, levels, usage, format, pool, out ? &raw : 0);
    if (out)
        *out = (SUCCEEDED(hr) && raw) ? wrap_ptr(raw, KIND_CUBE) : 0;
    return hr;
}

static HRESULT __stdcall dev_CreateVB(void* self, unsigned length, unsigned usage, unsigned fvf,
                                      unsigned pool, void** out) {
    struct Wrap* w = (struct Wrap*)self;
    typedef HRESULT(__stdcall * Fn)(void*, unsigned, unsigned, unsigned, unsigned, void**);
    void* raw = 0;
    HRESULT hr = ((Fn)real_fn(w, 23))(w->real, length, usage, fvf, pool, out ? &raw : 0);
    if (out)
        *out = (SUCCEEDED(hr) && raw) ? wrap_ptr(raw, KIND_VB) : 0;
    return hr;
}

static HRESULT __stdcall dev_CreateIB(void* self, unsigned length, unsigned usage, unsigned format,
                                      unsigned pool, void** out) {
    struct Wrap* w = (struct Wrap*)self;
    typedef HRESULT(__stdcall * Fn)(void*, unsigned, unsigned, unsigned, unsigned, void**);
    void* raw = 0;
    HRESULT hr = ((Fn)real_fn(w, 24))(w->real, length, usage, format, pool, out ? &raw : 0);
    if (out)
        *out = (SUCCEEDED(hr) && raw) ? wrap_ptr(raw, KIND_IB) : 0;
    return hr;
}

static HRESULT __stdcall dev_CreateTarget(void* self, unsigned width, unsigned height, unsigned format,
                                          unsigned samples, int lockable, void** out) {
    struct Wrap* w = (struct Wrap*)self;
    typedef HRESULT(__stdcall * Fn)(void*, unsigned, unsigned, unsigned, unsigned, int, void**);
    void* raw = 0;
    HRESULT hr = ((Fn)real_fn(w, 25))(w->real, width, height, format, samples, lockable, out ? &raw : 0);
    if (out)
        *out = (SUCCEEDED(hr) && raw) ? wrap_ptr(raw, KIND_SURF) : 0;
    return hr;
}

static HRESULT __stdcall dev_CreateDepth(void* self, unsigned width, unsigned height, unsigned format,
                                         unsigned samples, void** out) {
    struct Wrap* w = (struct Wrap*)self;
    typedef HRESULT(__stdcall * Fn)(void*, unsigned, unsigned, unsigned, unsigned, void**);
    void* raw = 0;
    HRESULT hr = ((Fn)real_fn(w, 26))(w->real, width, height, format, samples, out ? &raw : 0);
    if (out)
        *out = (SUCCEEDED(hr) && raw) ? wrap_ptr(raw, KIND_SURF) : 0;
    return hr;
}

static HRESULT __stdcall dev_CreateImage(void* self, unsigned width, unsigned height, unsigned format, void** out) {
    struct Wrap* w = (struct Wrap*)self;
    typedef HRESULT(__stdcall * Fn)(void*, unsigned, unsigned, unsigned, void**);
    void* raw = 0;
    HRESULT hr = ((Fn)real_fn(w, 27))(w->real, width, height, format, out ? &raw : 0);
    if (out)
        *out = (SUCCEEDED(hr) && raw) ? wrap_ptr(raw, KIND_SURF) : 0;
    return hr;
}

static HRESULT __stdcall dev_CopyRects(void* self, void* src, const RECT* rects, unsigned count,
                                       void* dst, const POINT* points) {
    struct Wrap* w = (struct Wrap*)self;
    typedef HRESULT(__stdcall * Fn)(void*, void*, const RECT*, unsigned, void*, const POINT*);
    return ((Fn)real_fn(w, 28))(w->real, unwrap(src), rects, count, unwrap(dst), points);
}

static HRESULT __stdcall dev_UpdateTexture(void* self, void* src, void* dst) {
    struct Wrap* w = (struct Wrap*)self;
    typedef HRESULT(__stdcall * Fn)(void*, void*, void*);
    return ((Fn)real_fn(w, 29))(w->real, unwrap(src), unwrap(dst));
}

static HRESULT __stdcall dev_GetFrontBuffer(void* self, void* dst) {
    struct Wrap* w = (struct Wrap*)self;
    typedef HRESULT(__stdcall * Fn)(void*, void*);
    return ((Fn)real_fn(w, 30))(w->real, unwrap(dst));
}

static HRESULT __stdcall dev_SetRenderTarget(void* self, void* color, void* depth) {
    struct Wrap* w = (struct Wrap*)self;
    typedef HRESULT(__stdcall * Fn)(void*, void*, void*);
    return ((Fn)real_fn(w, 31))(w->real, unwrap(color), unwrap(depth));
}

static HRESULT __stdcall dev_GetRenderTarget(void* self, void** out) {
    struct Wrap* w = (struct Wrap*)self;
    typedef HRESULT(__stdcall * Fn)(void*, void**);
    void* raw = 0;
    HRESULT hr = ((Fn)real_fn(w, 32))(w->real, out ? &raw : 0);
    if (out)
        *out = (SUCCEEDED(hr) && raw) ? wrap_ptr(raw, KIND_SURF) : 0;
    return hr;
}

static HRESULT __stdcall dev_GetDepth(void* self, void** out) {
    struct Wrap* w = (struct Wrap*)self;
    typedef HRESULT(__stdcall * Fn)(void*, void**);
    void* raw = 0;
    HRESULT hr = ((Fn)real_fn(w, 33))(w->real, out ? &raw : 0);
    if (out)
        *out = (SUCCEEDED(hr) && raw) ? wrap_ptr(raw, KIND_SURF) : 0;
    return hr;
}

static HRESULT __stdcall dev_GetTexture(void* self, unsigned stage, void** out) {
    struct Wrap* w = (struct Wrap*)self;
    typedef HRESULT(__stdcall * Fn)(void*, unsigned, void**);
    void* raw = 0;
    HRESULT hr = ((Fn)real_fn(w, 60))(w->real, stage, out ? &raw : 0);
    if (out)
        *out = (SUCCEEDED(hr) && raw) ? wrap_ptr(raw, (unsigned)kind_from_gettype(raw)) : 0;
    return hr;
}

static HRESULT __stdcall dev_SetTexture(void* self, unsigned stage, void* tex) {
    struct Wrap* w = (struct Wrap*)self;
    typedef HRESULT(__stdcall * Fn)(void*, unsigned, void*);
    return ((Fn)real_fn(w, 61))(w->real, stage, unwrap(tex));
}

static HRESULT __stdcall dev_ProcessVertices(void* self, unsigned src, unsigned dst, unsigned count,
                                             void* vb, unsigned flags) {
    struct Wrap* w = (struct Wrap*)self;
    typedef HRESULT(__stdcall * Fn)(void*, unsigned, unsigned, unsigned, void*, unsigned);
    return ((Fn)real_fn(w, 74))(w->real, src, dst, count, unwrap(vb), flags);
}

static HRESULT __stdcall dev_SetStream(void* self, unsigned stream, void* vb, unsigned stride) {
    struct Wrap* w = (struct Wrap*)self;
    typedef HRESULT(__stdcall * Fn)(void*, unsigned, void*, unsigned);
    return ((Fn)real_fn(w, 83))(w->real, stream, unwrap(vb), stride);
}

static HRESULT __stdcall dev_GetStream(void* self, unsigned stream, void** out, unsigned* stride) {
    struct Wrap* w = (struct Wrap*)self;
    typedef HRESULT(__stdcall * Fn)(void*, unsigned, void**, unsigned*);
    void* raw = 0;
    HRESULT hr = ((Fn)real_fn(w, 84))(w->real, stream, out ? &raw : 0, stride);
    if (out)
        *out = (SUCCEEDED(hr) && raw) ? wrap_ptr(raw, KIND_VB) : 0;
    return hr;
}

static HRESULT __stdcall dev_SetIndices(void* self, void* ib, unsigned base) {
    struct Wrap* w = (struct Wrap*)self;
    typedef HRESULT(__stdcall * Fn)(void*, void*, unsigned);
    return ((Fn)real_fn(w, 85))(w->real, unwrap(ib), base);
}

static HRESULT __stdcall dev_GetIndices(void* self, void** out, unsigned* base) {
    struct Wrap* w = (struct Wrap*)self;
    typedef HRESULT(__stdcall * Fn)(void*, void**, unsigned*);
    void* raw = 0;
    HRESULT hr = ((Fn)real_fn(w, 86))(w->real, out ? &raw : 0, base);
    if (out)
        *out = (SUCCEEDED(hr) && raw) ? wrap_ptr(raw, KIND_IB) : 0;
    return hr;
}

static void log_line(HANDLE h, const char* s) {
    DWORD n = 0;
    if (!h || h == INVALID_HANDLE_VALUE || !s)
        return;
    WriteFile(h, s, (DWORD)lstrlenA(s), &n, NULL);
}

static HANDLE log_open(const wchar_t* name) {
    wchar_t path[MAX_PATH];
    lstrcpyW(path, g_dir);
    lstrcatW(path, name);
    return CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, CREATE_ALWAYS,
                       FILE_ATTRIBUTE_NORMAL | FILE_FLAG_WRITE_THROUGH, NULL);
}

static void log_modules(void) {
    HANDLE snap;
    MODULEENTRY32W me;
    char line[MAX_PATH * 2];
    int tnl = 0;
    int orig = 0;
    int hr = 0;
    if (InterlockedCompareExchange(&g_snapped, 1, 0) != 0)
        return;
    snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, GetCurrentProcessId());
    if (snap == INVALID_HANDLE_VALUE)
        return;
    me.dwSize = sizeof me;
    EnterCriticalSection(&g_log_cs);
    if (Module32FirstW(snap, &me)) {
        do {
            char path[MAX_PATH];
            WideCharToMultiByte(CP_UTF8, 0, me.szExePath, -1, path, MAX_PATH, NULL, NULL);
            if (strstr(path, "DX8") || strstr(path, "d3d") || strstr(path, "Direct") ||
                strstr(path, "Low-Level") || strstr(path, "Empires")) {
                wsprintfA(line, "module %s\r\n", path);
                log_line(g_gd_log, line);
                log_line(g_ft_log, line);
            }
            if (strstr(path, "DX8HRTnLDisplay.dll"))
                tnl++;
            if (strstr(path, "DX8HRTnLDisplay.orig"))
                orig++;
            if (strstr(path, "DX8HRDisplay.dll"))
                hr++;
        } while (Module32NextW(snap, &me));
    }
    wsprintfA(line, "raster tnldll=%d orig=%d hrdll=%d unknown_qi=%ld\r\n", tnl, orig, hr, g_unknown_qi);
    log_line(g_gd_log, line);
    log_line(g_ft_log, line);
    LeaveCriticalSection(&g_log_cs);
    CloseHandle(snap);
}

static const unsigned char kGlyph[][7] = {
    {0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E},
    {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E},
    {0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F},
    {0x1E, 0x01, 0x01, 0x0E, 0x01, 0x01, 0x1E},
    {0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02},
    {0x1F, 0x10, 0x10, 0x1E, 0x01, 0x01, 0x1E},
    {0x0E, 0x10, 0x10, 0x1E, 0x11, 0x11, 0x0E},
    {0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08},
    {0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E},
    {0x0E, 0x11, 0x11, 0x0F, 0x01, 0x01, 0x0E},
    {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10},
    {0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10},
    {0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E},
};

struct Vert {
    float x, y, z, rhw;
    unsigned color;
};

static const unsigned char* glyph_for(char c) {
    static const unsigned char blank[7] = {0, 0, 0, 0, 0, 0, 0};
    if (c >= '0' && c <= '9')
        return kGlyph[c - '0'];
    if (c == 'F')
        return kGlyph[10];
    if (c == 'P')
        return kGlyph[11];
    if (c == 'S')
        return kGlyph[12];
    return blank;
}

static void push_quad(struct Vert* v, int* n, float x, float y, float s, unsigned color) {
    float x1 = x + s;
    float y1 = y + s;
    struct Vert q[6];
    int i;
    q[0] = (struct Vert){x, y, 0.f, 1.f, color};
    q[1] = (struct Vert){x1, y, 0.f, 1.f, color};
    q[2] = (struct Vert){x, y1, 0.f, 1.f, color};
    q[3] = (struct Vert){x, y1, 0.f, 1.f, color};
    q[4] = (struct Vert){x1, y, 0.f, 1.f, color};
    q[5] = (struct Vert){x1, y1, 0.f, 1.f, color};
    for (i = 0; i < 6; i++)
        v[(*n)++] = q[i];
}

static void draw_fps(struct Wrap* w) {
    typedef HRESULT(__stdcall * GetOne)(void*, void**);
    typedef HRESULT(__stdcall * GetBB)(void*, unsigned, unsigned, void**);
    typedef ULONG(__stdcall * RelFn)(void*);
    typedef HRESULT(__stdcall * GetDw)(void*, unsigned, unsigned*);
    typedef HRESULT(__stdcall * SetDw)(void*, unsigned, unsigned);
    typedef HRESULT(__stdcall * GetTSS)(void*, unsigned, unsigned, unsigned*);
    typedef HRESULT(__stdcall * SetTSS)(void*, unsigned, unsigned, unsigned);
    typedef HRESULT(__stdcall * SetTex)(void*, unsigned, void*);
    typedef HRESULT(__stdcall * GetTex)(void*, unsigned, void**);
    typedef HRESULT(__stdcall * Hr0)(void*);
    typedef HRESULT(__stdcall * SetVS)(void*, unsigned);
    typedef HRESULT(__stdcall * GetVS)(void*, unsigned*);
    typedef HRESULT(__stdcall * SetVP)(void*, const void*);
    typedef HRESULT(__stdcall * GetVP)(void*, void*);
    typedef HRESULT(__stdcall * GetMode)(void*, void*);
    typedef HRESULT(__stdcall * DrawUP)(void*, unsigned, unsigned, const void*, unsigned);
    void* real = w->real;
    void** vt = *(void***)real;
    void* rt = 0;
    void* bb = 0;
    unsigned saved_rs[12];
    unsigned saved_tss[3];
    unsigned saved_vs = 0;
    unsigned saved_ps = 0;
    void* saved_tex = 0;
    struct {
        unsigned x, y, w, h;
        float minz, maxz;
    } saved_vp;
    struct {
        unsigned w, h, refresh, format;
    } mode;
    static const unsigned rs_id[12] = {7, 14, 15, 19, 20, 22, 27, 28, 52, 136, 137, 168};
    static const unsigned rs_val[12] = {0, 0, 0, 5, 6, 1, 0, 0, 0, 1, 0, 0x0F};
    static const unsigned tss_id[3] = {1, 2, 4};
    static const unsigned tss_val[3] = {2, 0, 1};
    char text[16];
    struct Vert* verts;
    int count = 0;
    int i;
    float pen;
    if (!readable(vt, 97 * sizeof(void*)))
        return;
    ((GetOne)vt[32])(real, &rt);
    ((GetBB)vt[16])(real, 0, 0, &bb);
    if (!rt || !bb || rt != bb) {
        if (rt)
            ((RelFn)(*(void***)rt)[2])(rt);
        if (bb)
            ((RelFn)(*(void***)bb)[2])(bb);
        return;
    }
    ((RelFn)(*(void***)rt)[2])(rt);
    ((RelFn)(*(void***)bb)[2])(bb);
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
    mode.w = saved_vp.w;
    mode.h = saved_vp.h;
    if (FAILED(((GetMode)vt[8])(real, &mode))) {
        mode.w = saved_vp.w;
        mode.h = saved_vp.h;
    }
    for (i = 0; i < 12; i++)
        ((SetDw)vt[50])(real, rs_id[i], rs_val[i]);
    for (i = 0; i < 3; i++)
        ((SetTSS)vt[63])(real, 0, tss_id[i], tss_val[i]);
    ((SetTex)vt[61])(real, 0, 0);
    ((SetVS)vt[76])(real, 0x0044);
    ((SetVS)vt[88])(real, 0);
    {
        struct {
            unsigned x, y, w, h;
            float minz, maxz;
        } vp;
        vp.x = 0;
        vp.y = 0;
        vp.w = mode.w ? mode.w : saved_vp.w;
        vp.h = mode.h ? mode.h : saved_vp.h;
        vp.minz = 0.f;
        vp.maxz = 1.f;
        ((SetVP)vt[40])(real, &vp);
    }
    wsprintfA(text, "FPS %u", g_fps);
    verts = (struct Vert*)HeapAlloc(GetProcessHeap(), 0, 16 * 35 * 2 * 6 * sizeof(struct Vert));
    if (verts) {
        for (int pass = 0; pass < 2; pass++) {
            float ox = pass ? 12.f : 15.f;
            float oy = pass ? 12.f : 15.f;
            unsigned color = pass ? 0xFFFFFFFFu : 0xFF000000u;
            pen = ox;
            for (i = 0; text[i]; i++) {
                const unsigned char* g = glyph_for(text[i]);
                int row, col;
                for (row = 0; row < 7; row++) {
                    for (col = 0; col < 5; col++) {
                        if (g[row] & (0x10 >> col))
                            push_quad(verts, &count, pen + (float)col * 3.f, oy + (float)row * 3.f, 3.f, color);
                    }
                }
                pen += 18.f;
            }
        }
        if (count)
            ((DrawUP)vt[72])(real, 4, (unsigned)(count / 3), verts, sizeof(struct Vert));
        HeapFree(GetProcessHeap(), 0, verts);
    }
    ((SetVP)vt[40])(real, &saved_vp);
    ((SetVS)vt[76])(real, saved_vs);
    ((SetVS)vt[88])(real, saved_ps);
    ((SetTex)vt[61])(real, 0, saved_tex);
    if (saved_tex)
        ((RelFn)(*(void***)saved_tex)[2])(saved_tex);
    for (i = 0; i < 3; i++)
        ((SetTSS)vt[63])(real, 0, tss_id[i], saved_tss[i]);
    for (i = 0; i < 12; i++)
        ((SetDw)vt[50])(real, rs_id[i], saved_rs[i]);
}

extern void edmw_snowhill_tick(void);
static void vicar_swap_tick(void);
static void vicar_abil_tick(void);
static void snowtree_install(void);
static void snowtree_names_tick(void);
static void climate_ls_install(void);
static void wasd_cam_install(void);

static HRESULT __stdcall dev_EndScene(void* self) {
    struct Wrap* w = (struct Wrap*)self;
    typedef HRESULT(__stdcall * Fn)(void*);
    vicar_swap_tick();
    vicar_abil_tick();
    edmw_snowhill_tick();
    snowtree_install();
    snowtree_names_tick();
    climate_ls_install();
    wasd_cam_install();
    if (g_zoom_slider)
        edmw_zoom_end_scene(w->real);
    if (g_show_fps)
        draw_fps(w);
    if (g_obj_log)
        resfog_tick();
    if (g_resfog_fix_on || g_resfog_log)
        resfog_frame_tick();
    if (g_resfog_diag)
        resfog_diag_tick();
    return ((Fn)real_fn(w, 35))(w->real);
}

static unsigned long long g_qpc_freq;
static unsigned long long g_last_qpc;
static unsigned long long g_sum_us;
static unsigned g_frames;
static unsigned g_min_us;
static unsigned g_max_us;

static void note_frame(void) {
    LARGE_INTEGER now;
    unsigned us = 0;
    unsigned merge_n = 0, merge_us = 0, draws = 0, copies = 0, vlocks = 0, dstrip = 0;
    char line[256];
    edmw_prof_take(&merge_n, &merge_us, &draws, &copies, &vlocks, &dstrip);
    if (!g_log_frames && !g_show_fps)
        return;
    EnterCriticalSection(&g_log_cs);
    if (!g_qpc_freq) {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        g_qpc_freq = (unsigned long long)f.QuadPart;
    }
    QueryPerformanceCounter(&now);
    if (g_last_qpc && g_qpc_freq) {
        us = (unsigned)(((unsigned long long)now.QuadPart - g_last_qpc) * 1000000ull / g_qpc_freq);
        if (us > 0 && us < 10000000u) {
            if (g_frames == 0 || us < g_min_us)
                g_min_us = us;
            if (us > g_max_us)
                g_max_us = us;
            g_sum_us += us;
            g_frames++;
            if (g_sum_us)
                g_fps = (unsigned)((unsigned long long)g_frames * 1000000ull / g_sum_us);
        }
    }
    g_last_qpc = (unsigned long long)now.QuadPart;
    if (g_log_frames && us) {
        wsprintfA(line, "frame us=%u merge=%u merge_us=%u draws=%u copies=%u vlocks=%u dstrip=%u\r\n",
                  us, merge_n, merge_us, draws, copies, vlocks, dstrip);
        log_line(g_ft_log, line);
        if ((g_frames % 30u) == 0u) {
            unsigned mean = g_frames ? (unsigned)(g_sum_us / g_frames) : 0;
            unsigned fps = mean ? 1000000u / mean : 0;
            wsprintfA(line, "stats frames=%u mean_us=%u min_us=%u max_us=%u fps=%u\r\n",
                      g_frames, mean, g_min_us, g_max_us, fps);
            log_line(g_ft_log, line);
        }
    }
    LeaveCriticalSection(&g_log_cs);
}

void edmw_log_always(const char *fmt, ...);
void edmw_objlog_start(const char *ini_text);
void edmw_objlog_line(const char *fmt, ...);
void edmw_objlog_mod(unsigned addr, char *out, int cap);
int edmw_objlog_on(void);
void edmw_objlog_set_tech(unsigned tech);

static int g_mem = 0;
static int g_zoom = 0;
static int g_sea = 0;
static int g_quality = 0;
static int g_select = 0;
static int g_water_diag = 0;
static int sea_qual_done = 0;

int edmw_water_diag(void) { return g_water_diag; }
void *edmw_select_vd_hook;

int edmw_zoom_on(void) { return g_zoom; }
int edmw_sea_on(void) { return g_sea; }
static int g_select_fix = 0;
int edmw_select_on(void) { return g_select; }
int edmw_select_fix(void) { return g_select_fix; }
static int g_vd_log = 0;
static int g_vd_fix = 0;
int edmw_vd_on(void) { return g_vd_log; }
int edmw_vd_fix(void) { return g_vd_fix; }
static int g_nowater_log = 0;
static int g_nowater_fix = 0;
int edmw_nowater_on(void) { return g_nowater_log; }
int edmw_nowater_fix(void) { return g_nowater_fix; }
static int g_traf_log = 0;
static int g_traf_fix = 0;
int edmw_traf_on(void) { return g_traf_log; }
int edmw_traf_fix(void) { return g_traf_fix; }
static int g_nofog_log = 0;
static int g_nofog_fix = 0;
int edmw_nofog_on(void) { return g_nofog_log; }
int edmw_nofog_fix(void) { return g_nofog_fix; }
static int g_offmap_log = 0;
int edmw_offmap_log(void) { return g_offmap_log; }
static int g_offmap_brown = 1;
int edmw_offmap_brown(void) { return g_offmap_brown; }
static int g_fow_fix = 1;
int edmw_fow_fix(void) { return g_fow_fix; }
static int g_fow_probe = 0;
int edmw_fow_probe(void) { return g_fow_probe; }
static int g_fow_vis = 0;
static int g_fow_vis_water = 0;
int edmw_fow_vis(void) { return g_fow_vis; }
int edmw_fow_vis_water(void) { return g_fow_vis_water; }
static int g_waterlod = 1;
int edmw_waterlod(void) { return g_waterlod; }
static int g_tex_life = 0;
static int g_menu_tex_fix = 1;
int edmw_tex_life(void) { return g_tex_life; }
int edmw_menu_tex_fix(void) { return g_menu_tex_fix; }
static int g_logobj = 0;
int edmw_logobj(void) { return g_logobj; }
static int g_fogtex = 0;
int edmw_fogtex(void) { return g_fogtex; }
static int g_snowlog = 0;
int edmw_snowlog(void) { return g_snowlog; }
static int g_fogtex_fix = 1;
int edmw_fogtex_fix(void) { return g_fogtex_fix; }
static int g_log_tex_fix = 1;
int edmw_log_tex_fix(void) { return g_log_tex_fix; }
static int g_farwater_log = 0;
static int g_farwater_fix = 0;
int edmw_farwater_on(void) { return g_farwater_log; }
int edmw_farwater_fix(void) { return g_farwater_fix; }
unsigned edmw_vd_tech, edmw_vd_quality, edmw_vd_class;
unsigned edmw_draw_tech, edmw_draw_quality, edmw_draw_class, edmw_draw_objclass;
unsigned edmw_kept_tech, edmw_kept_quality, edmw_kept_class;
unsigned edmw_mat_slot, edmw_mat_enum, edmw_mat_stage, edmw_mat_tex;

/* Load-time sea notes. Hook sites, each checked before a launch:
   orig+0x2A369 is 8B 06 83 F8 13 (mov eax,[esi]; cmp eax,13), five bytes,
   no branch target inside the patch. The following je stays in place.
   LLE+0x582C8 is 8B 4F 24 E8 rel32 (mov ecx,[edi+24]; call), eight bytes,
   no branch target inside. Jumps that join the loader land on the first byte.
   LLE+0x5F6BE is 8B 45 F4 C9 C3 (mov eax,[ebp-0xc]; leave; ret). The null
   cleanup je lands on the first byte.
   LLE+0x9834E is E8 rel32, the call that returns the texture this caller
   then stores. A byte scan named 0x98350, which is the displacement of
   push [ebp+8] (FF 75 08), not a branch. No instruction starts there. */
static int ptr_ok(unsigned a);
static unsigned peek32(unsigned a);
static void peek_str(unsigned obj, char *out, int cap);
static int g_flat2;

void *sea_mat_back = 0;
void *sea_load_fn = 0;
void *sea_unlock_fn = 0;
void *sea_loader_back = 0;
void *sea_store_back = 0;
void *sea_qual_back = 0;
void *sea_flat_back = 0;
void *sea_rip_back = 0;
static unsigned sea_water_ptr[8];
static int sea_water_n = 0;

static int sea_water_text(const char *s) {
    char tmp[80];
    int i, n = 0;
    if (!s || !s[0])
        return 0;
    for (i = 0; s[i] && n < 79; i++) {
        char c = s[i];
        if (c >= 'A' && c <= 'Z')
            c = (char)(c - 'A' + 'a');
        tmp[n++] = c;
    }
    tmp[n] = 0;
    return strstr(tmp, "water") != 0;
}

static void sea_copy_utf16(unsigned addr, char *out, int cap) {
    int i, n = 0;
    out[0] = 0;
    if (cap < 2)
        return;
    for (i = 0; i < 72 && n < cap - 1; i++) {
        unsigned char lo, hi;
        unsigned at = addr + (unsigned)i * 2u;
        if (!ptr_ok(at) || !ptr_ok(at + 1u))
            break;
        lo = *(volatile unsigned char *)(uintptr_t)at;
        hi = *(volatile unsigned char *)(uintptr_t)(at + 1u);
        if (hi == 0 && lo >= 32 && lo < 127) {
            out[n++] = (char)lo;
        } else if (n >= 5) {
            break;
        } else {
            n = 0;
        }
    }
    out[n] = 0;
}

static void sea_pick_name(unsigned obj, char *out, int cap) {
    char tmp[80];
    unsigned i;
    out[0] = 0;
    if (!ptr_ok(obj) || cap < 2)
        return;
    peek_str(obj, tmp, 80);
    if (sea_water_text(tmp)) {
        lstrcpynA(out, tmp, cap);
        return;
    }
    sea_copy_utf16(obj, tmp, 80);
    if (sea_water_text(tmp)) {
        lstrcpynA(out, tmp, cap);
        return;
    }
    for (i = 0; i < 6; i++) {
        unsigned p = peek32(obj + i * 4u);
        if (!ptr_ok(p))
            continue;
        peek_str(p, tmp, 80);
        if (sea_water_text(tmp)) {
            lstrcpynA(out, tmp, cap);
            return;
        }
        sea_copy_utf16(p, tmp, 80);
        if (sea_water_text(tmp)) {
            lstrcpynA(out, tmp, cap);
            return;
        }
    }
}

static void sea_remember(unsigned p) {
    int i;
    if (!p)
        return;
    for (i = 0; i < sea_water_n; i++) {
        if (sea_water_ptr[i] == p)
            return;
    }
    if (sea_water_n < 8)
        sea_water_ptr[sea_water_n++] = p;
}

static int sea_known(unsigned p) {
    int i;
    if (!p)
        return 0;
    for (i = 0; i < sea_water_n; i++) {
        if (sea_water_ptr[i] == p)
            return 1;
    }
    return 0;
}

void sea_note_load(unsigned result, unsigned frame) {
    char name[80];
    static int n = 0;
    unsigned arg;
    if (!g_sea || n >= 32 || !ptr_ok(frame))
        return;
    name[0] = 0;
    arg = ptr_ok(frame + 8u) ? peek32(frame + 8u) : 0;
    sea_pick_name(arg, name, 80);
    if (!name[0])
        sea_pick_name(frame - 0x24u, name, 80);
    if (!name[0])
        return;
    n++;
    sea_remember(result);
    edmw_log_always("sea load n=%d result=%08X name=%s\r\n", n, result, name);
}

void sea_note_store(unsigned frame, unsigned val) {
    char name[80];
    static int n = 0;
    unsigned slot, arg;
    if (!g_sea || n >= 40 || !ptr_ok(frame))
        return;
    name[0] = 0;
    arg = ptr_ok(frame + 8u) ? peek32(frame + 8u) : 0;
    sea_pick_name(arg, name, 80);
    if (!name[0])
        return;
    slot = ptr_ok(frame + 0xcu) ? peek32(frame + 0xcu) : 0;
    n++;
    sea_remember(val);
    edmw_log_always("sea store n=%d slot=%08X val=%08X name=%s\r\n", n, slot, val, name);
}

void sea_note_q75(unsigned ret, unsigned a, unsigned b) {
    static int n = 0;
    if (!g_sea || n >= 16)
        return;
    n++;
    edmw_log_always("sea q75 n=%d ret=%u a=%08X b=%08X\r\n", n, ret, a, b);
}

void sea_note_mat(unsigned esi, unsigned stage, unsigned en, unsigned tex) {
    static unsigned keys[256];
    static int n = 0;
    static int nterm = 0;
    unsigned slot, key;
    int i;
    int empty_end;
    if (!g_sea)
        return;
    edmw_mat_slot = esi - 8u;
    edmw_mat_enum = en;
    edmw_mat_stage = stage;
    edmw_mat_tex = tex;
    if (sea_known(tex)) {
        static unsigned wkeys[40];
        static int wn = 0;
        unsigned wkey = (esi - 8u) ^ (en << 16) ^ stage;
        int wi;
        for (wi = 0; wi < wn; wi++) {
            if (wkeys[wi] == wkey)
                return;
        }
        if (wn >= 40)
            return;
        wkeys[wn++] = wkey;
        edmw_log_always("sea mat n=%d stage=%u enum=%u slot=%08X tex=%08X water=1\r\n",
            wn, stage, en, esi - 8u, tex);
        return;
    }
    if (stage > 1 && !sea_known(tex))
        return;
    empty_end = (en == 13 && tex == 0);
    if (empty_end && nterm >= 24)
        return;
    slot = esi - 8u;
    key = slot ^ (tex * 2u) ^ (en << 16) ^ stage;
    for (i = 0; i < n; i++) {
        if (keys[i] == key)
            return;
    }
    if (n >= 256)
        return;
    if (empty_end)
        nterm++;
    keys[n++] = key;
    edmw_log_always("sea mat n=%d stage=%u enum=%u slot=%08X tex=%08X\r\n",
        n, stage, en, slot, tex);
}

__attribute__((naked)) static void sea_mat_hook(void) {
    __asm__ __volatile__(
        "movl (%esi), %eax\n\t"
        "pushal\n\t"
        "pushl -8(%esi)\n\t"
        "pushl %eax\n\t"
        "pushl -4(%ebp)\n\t"
        "pushl %esi\n\t"
        "call _sea_note_mat\n\t"
        "addl $16, %esp\n\t"
        "popal\n\t"
        "movl (%esi), %eax\n\t"
        "cmpl $0x13, %eax\n\t"
        "jmp *sea_mat_back\n\t");
}

__attribute__((naked)) static void sea_loader_hook(void) {
    __asm__ __volatile__(
        "pushal\n\t"
        "pushl %ebp\n\t"
        "pushl %esi\n\t"
        "call _sea_note_load\n\t"
        "addl $8, %esp\n\t"
        "popal\n\t"
        "movl 0x24(%edi), %ecx\n\t"
        "call *sea_unlock_fn\n\t"
        "jmp *sea_loader_back\n\t");
}

__attribute__((naked)) static void sea_store_hook(void) {
    __asm__ __volatile__(
        "pushl $1f\n\t"
        "jmp *sea_load_fn\n\t"
        "1:\n\t"
        "pushal\n\t"
        "pushl %eax\n\t"
        "pushl %ebp\n\t"
        "call _sea_note_store\n\t"
        "addl $8, %esp\n\t"
        "popal\n\t"
        "jmp *sea_store_back\n\t");
}

__attribute__((naked)) static void sea_q75_hook(void) {
    __asm__ __volatile__(
        "movl -12(%ebp), %eax\n\t"
        "pushal\n\t"
        "pushl -4(%ebp)\n\t"
        "pushl -8(%ebp)\n\t"
        "pushl %eax\n\t"
        "call _sea_note_q75\n\t"
        "addl $12, %esp\n\t"
        "popal\n\t"
        "movl -12(%ebp), %eax\n\t"
        "leave\n\t"
        "ret\n\t");
}

static void sea_install_orig(void) {
    unsigned char *mat;
    const unsigned char expect[5] = {0x8B, 0x06, 0x83, 0xF8, 0x13};
    DWORD old = 0;
    if (!g_orig || g_flat2)
        return;
    mat = (unsigned char *)g_orig + 0x2A369;
    if (memcmp(mat, expect, 5) != 0 || !VirtualProtect(mat, 5, PAGE_EXECUTE_READWRITE, &old)) {
        edmw_log_always("sea mat bytes differ\r\n");
        return;
    }
    sea_mat_back = mat + 5;
    mat[0] = 0xE9;
    *(int *)(mat + 1) = (int)((unsigned char *)sea_mat_hook - (mat + 5));
    VirtualProtect(mat, 5, old, &old);
    FlushInstructionCache(GetCurrentProcess(), mat, 5);
    edmw_log_always("sea mat hook on\r\n");
}

/* Quality switch at LLE+0x5EFAB. 75 (0x4B) and 90 (0x5A) take their own
   writers. Every other value, including Graphics Quality 0, falls through. */
void sea_note_qual(unsigned self, unsigned retaddr, unsigned quality) {
    static int n = 0;
    const char *branch = "other";
    unsigned regv, tier;
    if ((!g_sea && !g_quality) || n >= 16)
        return;
    n++;
    if (quality == 0x4Bu)
        branch = "75";
    else if (quality == 0x5Au)
        branch = "90";
    regv = peek32(0x99EA34u);
    tier = peek32(0x99E9CCu);
    edmw_log_always("sea qual n=%d self=%08X quality=%u (0x%X) branch=%s ra=%08X reg=%u (0x%X) tier=%u\r\n",
        n, self, quality, quality, branch, retaddr, regv, regv, tier);
}

/* LLE+0x5FB6D writes stage 0 only: enum 2 (0x02), texture = the object.
   Stage 1 stays at the constructor sentinel, enum 19 (0x13), texture = self. */
void sea_note_flat(unsigned mat, unsigned retaddr) {
    static int n = 0;
    if (!g_sea || n >= 12 || !ptr_ok(mat))
        return;
    n++;
    edmw_log_always("sea flat n=%d mat=%08X slot78=%08X tex78=%08X enum80=%u (0x%X) write_stage0_enum=2 (0x02) ra=%08X reg=%u (0x%X) tier=%u\r\n",
        n, mat, mat + 0x78u, peek32(mat + 0x78u), peek32(mat + 0x80u), peek32(mat + 0x80u), retaddr,
        peek32(0x99EA34u), peek32(0x99EA34u), peek32(0x99E9CCu));
}

/* LLE+0x5F6D8 writes stage 0 enum 2 (0x02) and stage 1 enum 13 (0x0D).
   Stage 1's texture is the second argument. */
void sea_note_rip(unsigned retaddr, unsigned tex0, unsigned tex1) {
    static int n = 0;
    if (!g_sea || n >= 12)
        return;
    n++;
    edmw_log_always("sea rip n=%d mat=%08X slot78=%08X enum80=13 (0x0D) tex0=%08X tex1=%08X ra=%08X reg=%u (0x%X) tier=%u\r\n",
        n, tex0, tex0 + 0x78u, tex0, tex1, retaddr,
        peek32(0x99EA34u), peek32(0x99EA34u), peek32(0x99E9CCu));
}

__attribute__((naked)) static void sea_qual_hook(void) {
    __asm__ __volatile__(
        "pushal\n\t"
        "movl 36(%esp), %eax\n\t"
        "movl 32(%esp), %edx\n\t"
        "pushl %eax\n\t"
        "pushl %edx\n\t"
        "pushl %ecx\n\t"
        "call _sea_note_qual\n\t"
        "addl $12, %esp\n\t"
        "popal\n\t"
        "movl %ecx, %eax\n\t"
        "movl 4(%esp), %ecx\n\t"
        "jmp *sea_qual_back\n\t");
}

__attribute__((naked)) static void sea_flat_hook(void) {
    __asm__ __volatile__(
        "pushal\n\t"
        "movl 36(%esp), %eax\n\t"
        "movl 32(%esp), %edx\n\t"
        "pushl %edx\n\t"
        "pushl %eax\n\t"
        "call _sea_note_flat\n\t"
        "addl $8, %esp\n\t"
        "popal\n\t"
        "pushl %esi\n\t"
        "movl 8(%esp), %esi\n\t"
        "jmp *sea_flat_back\n\t");
}

__attribute__((naked)) static void sea_rip_hook(void) {
    __asm__ __volatile__(
        "pushal\n\t"
        "movl 32(%esp), %edx\n\t"
        "movl 36(%esp), %eax\n\t"
        "movl 40(%esp), %ecx\n\t"
        "pushl %ecx\n\t"
        "pushl %eax\n\t"
        "pushl %edx\n\t"
        "call _sea_note_rip\n\t"
        "addl $12, %esp\n\t"
        "popal\n\t"
        "pushl %ebx\n\t"
        "pushl %ebp\n\t"
        "pushl %esi\n\t"
        "movl 16(%esp), %esi\n\t"
        "jmp *sea_rip_back\n\t");
}

/* Armed from DllMain, while Low-Level Engine is already loaded and before
   it returns to the game. +0x5EFAB is 8B C1 8B 4C 24 04, six bytes, two
   whole instructions. No branch target lands inside them. */
static void sea_install_qual(void) {
    HMODULE lle;
    unsigned char *qual;
    const unsigned char qe[6] = {0x8B, 0xC1, 0x8B, 0x4C, 0x24, 0x04};
    DWORD old = 0;
    if (sea_qual_done || (!g_sea && !g_quality))
        return;
    lle = GetModuleHandleA("Low-Level Engine.dll");
    if (!lle)
        return;
    qual = (unsigned char *)lle + 0x5EFAB;
    if (memcmp(qual, qe, 6) != 0 || !VirtualProtect(qual, 6, PAGE_EXECUTE_READWRITE, &old)) {
        edmw_log_always("sea qual bytes differ\r\n");
        sea_qual_done = 1;
        return;
    }
    sea_qual_back = qual + 6;
    qual[0] = 0xE9;
    *(int *)(qual + 1) = (int)((unsigned char *)sea_qual_hook - (qual + 5));
    qual[5] = 0x90;
    VirtualProtect(qual, 6, old, &old);
    FlushInstructionCache(GetCurrentProcess(), qual, 6);
    sea_qual_done = 1;
    edmw_log_always("sea qual hook on load=1\r\n");
}

static void select_install(void);

void edmw_sea_arm(void) {
    static int armed = 0;
    HMODULE lle;
    DWORD old = 0;
    unsigned char *load, *q75, *store;
    const unsigned char lexpect[8] = {0x8B, 0x4F, 0x24, 0xE8, 0xFB, 0xEB, 0x01, 0x00};
    const unsigned char qexpect[5] = {0x8B, 0x45, 0xF4, 0xC9, 0xC3};
    const unsigned char sexpect[5] = {0xE8, 0xF6, 0xFC, 0xFB, 0xFF};
    if (!g_sea || armed)
        return;
    lle = GetModuleHandleA("Low-Level Engine.dll");
    if (!lle)
        return;
    armed = 1;
    sea_load_fn = (unsigned char *)lle + 0x58049;
    sea_unlock_fn = (unsigned char *)lle + 0x76ECB;
    load = (unsigned char *)lle + 0x582C8;
    if (memcmp(load, lexpect, 8) == 0 && VirtualProtect(load, 8, PAGE_EXECUTE_READWRITE, &old)) {
        sea_loader_back = load + 8;
        load[0] = 0xE9;
        *(int *)(load + 1) = (int)((unsigned char *)sea_loader_hook - (load + 5));
        load[5] = 0x90;
        load[6] = 0x90;
        load[7] = 0x90;
        VirtualProtect(load, 8, old, &old);
        FlushInstructionCache(GetCurrentProcess(), load, 8);
        edmw_log_always("sea load hook on\r\n");
    } else {
        edmw_log_always("sea load bytes differ\r\n");
    }
    q75 = (unsigned char *)lle + 0x5F6BE;
    if (!g_flat2 && memcmp(q75, qexpect, 5) == 0 && VirtualProtect(q75, 5, PAGE_EXECUTE_READWRITE, &old)) {
        q75[0] = 0xE9;
        *(int *)(q75 + 1) = (int)((unsigned char *)sea_q75_hook - (q75 + 5));
        VirtualProtect(q75, 5, old, &old);
        FlushInstructionCache(GetCurrentProcess(), q75, 5);
        edmw_log_always("sea q75 hook on\r\n");
    } else {
        edmw_log_always("sea q75 bytes differ\r\n");
    }
    store = (unsigned char *)lle + 0x9834E;
    if (memcmp(store, sexpect, 5) == 0 && VirtualProtect(store, 5, PAGE_EXECUTE_READWRITE, &old)) {
        sea_store_back = store + 5;
        store[0] = 0xE9;
        *(int *)(store + 1) = (int)((unsigned char *)sea_store_hook - (store + 5));
        VirtualProtect(store, 5, old, &old);
        FlushInstructionCache(GetCurrentProcess(), store, 5);
        edmw_log_always("sea store hook on\r\n");
    } else {
        edmw_log_always("sea store bytes differ\r\n");
    }
    {
        unsigned char *flat = (unsigned char *)lle + 0x5FB6D;
        unsigned char *rip = (unsigned char *)lle + 0x5F6D8;
        const unsigned char fe[5] = {0x56, 0x8B, 0x74, 0x24, 0x08};
        const unsigned char re[7] = {0x53, 0x55, 0x56, 0x8B, 0x74, 0x24, 0x10};
        sea_install_qual();
        if (memcmp(flat, fe, 5) == 0 && VirtualProtect(flat, 5, PAGE_EXECUTE_READWRITE, &old)) {
            sea_flat_back = flat + 5;
            flat[0] = 0xE9;
            *(int *)(flat + 1) = (int)((unsigned char *)sea_flat_hook - (flat + 5));
            VirtualProtect(flat, 5, old, &old);
            FlushInstructionCache(GetCurrentProcess(), flat, 5);
            edmw_log_always("sea flat hook on\r\n");
        } else {
            edmw_log_always("sea flat bytes differ\r\n");
        }
        if (memcmp(rip, re, 7) == 0 && VirtualProtect(rip, 7, PAGE_EXECUTE_READWRITE, &old)) {
            sea_rip_back = rip + 7;
            rip[0] = 0xE9;
            *(int *)(rip + 1) = (int)((unsigned char *)sea_rip_hook - (rip + 5));
            rip[5] = 0x90;
            rip[6] = 0x90;
            VirtualProtect(rip, 7, old, &old);
            FlushInstructionCache(GetCurrentProcess(), rip, 7);
            edmw_log_always("sea rip hook on\r\n");
        } else {
            edmw_log_always("sea rip bytes differ\r\n");
        }
    }
    select_install();
}

/* ValidateTechniques (LLE+0x49716) calls Validate and keeps the technique
   only when eax is 0. Quality100Validate is xor eax,eax; ret. Quality90Validate
   returns 0 only after both texture lookups and rasterizer+0x20 (ValidateDevice)
   succeed; otherwise it returns 9. These hooks record that choice. */
static unsigned sel_out1, sel_out2, sel_tex1, sel_tex2;
static unsigned sel_vd_hr, sel_vd_passes;
static int sel_vd90;

void select_note_enter(unsigned tech) {
    edmw_vd_tech = tech;
    edmw_vd_quality = 0;
    edmw_vd_class = 0;
    if (!ptr_ok(tech))
        return;
    edmw_vd_quality = peek32(tech + 0xCu);
    edmw_vd_class = peek32(tech + 4u);
}
void *select_outs_back;
void *select_outs_fail;
void *select_tex_back;
void *select_tex_fail;
void *select_vd_back;
unsigned edmw_vd_cop0, edmw_vd_cop1, edmw_vd_ca1, edmw_vd_ca2;
unsigned edmw_vd_aop, edmw_vd_aa1, edmw_vd_aa2;
unsigned edmw_vd_min0, edmw_vd_mag0, edmw_vd_min1, edmw_vd_mag1;

static unsigned select_quality(unsigned tech) {
    if (!ptr_ok(tech))
        return 0;
    return peek32(tech + 0xCu);
}

void select_note_val(unsigned tech, unsigned hr) {
    static int water_n = 0;
    static int other_n = 0;
    unsigned q;
    unsigned cls;
    q = select_quality(tech);
    cls = ptr_ok(tech) ? peek32(tech + 4u) : 0;
    if (g_water_diag && (q == 0x5Au || q == 0x64u))
        edmw_log_always("waterdiag tech val quality=%u hr=%08X class=%u tech=%08X\r\n",
            q, hr, cls, tech);
    if (!g_select)
        return;
    if ((q == 0x4Bu || q == 0x5Au || q == 0x64u) && hr == 0) {
        edmw_kept_tech = tech;
        edmw_kept_quality = q;
        edmw_kept_class = cls;
    }
    if (q == 0x4Bu || q == 0x5Au || q == 0x64u) {
        if (water_n >= 48)
            return;
        water_n++;
    } else {
        if (other_n >= 80)
            return;
        other_n++;
    }
    edmw_log_always("select val tech=%08X quality=%u (0x%X) class=%u (0x%X) hr=%08X\r\n",
        tech, q, q, cls, cls, hr);
}

void select_note_prep(unsigned tech, unsigned hr) {
    static int n = 0;
    unsigned q;
    if (!g_select)
        return;
    q = select_quality(tech);
    if (q != 0x4Bu && q != 0x5Au && q != 0x64u)
        return;
    if (n >= 12)
        return;
    n++;
    edmw_log_always("select prep tech=%08X quality=%u (0x%X) hr=%08X\r\n",
        tech, q, q, hr);
}

void select_note_get(unsigned tech, unsigned requested, unsigned classid, unsigned key2) {
    static int n = 0;
    unsigned q;
    q = select_quality(tech);
    if (q == 0x4Bu || q == 0x5Au || q == 0x64u) {
        edmw_draw_tech = tech;
        edmw_draw_quality = q;
        edmw_draw_class = classid;
        edmw_draw_objclass = ptr_ok(tech) ? peek32(tech + 4u) : 0;
    }
    if (g_water_diag && (q == 0x5Au || q == 0x64u))
        edmw_log_always("waterdiag tech get quality=%u req=%u class=%u tech=%08X\r\n",
            q, requested, classid, tech);
    if (!g_select)
        return;
    if (q != 0x4Bu && q != 0x5Au && q != 0x64u)
        return;
    if (n >= 24)
        return;
    n++;
    edmw_log_always("select get tech=%08X quality=%u (0x%X) req=%u (0x%X) class=%u (0x%X) key=%u (0x%X)\r\n",
        tech, q, q, requested, requested, classid, classid, key2, key2);
}

void select_note_outs(unsigned out1, unsigned out2) {
    static int n = 0;
    if (!g_select)
        return;
    sel_out1 = out1;
    sel_out2 = out2;
    sel_tex1 = 0;
    sel_tex2 = 0;
    sel_vd90 = 0;
    sel_vd_hr = 0;
    sel_vd_passes = 0;
    if (n >= 8)
        return;
    n++;
    edmw_log_always("select 90 outs n=%d out1=%08X out2=%08X\r\n", n, out1, out2);
}

void select_note_tex(unsigned tex1, unsigned tex2) {
    static int n = 0;
    if (!g_select)
        return;
    sel_tex1 = tex1;
    sel_tex2 = tex2;
    if (n >= 8)
        return;
    n++;
    edmw_log_always("select 90 tex n=%d tex1=%08X tex2=%08X\r\n", n, tex1, tex2);
}

void select_note_vd(unsigned hr, unsigned ra, unsigned passes) {
    static int n = 0;
    HMODULE lle;
    unsigned off = ra;
    if (!g_select)
        return;
    lle = GetModuleHandleA("Low-Level Engine.dll");
    if (lle && ra >= (unsigned)(uintptr_t)lle)
        off = ra - (unsigned)(uintptr_t)lle;
    if (off == 0x5F8FBu || off == 0x5F657u) {
        if (off == 0x5F8FBu) {
            sel_vd90 = 1;
            sel_vd_hr = hr;
            sel_vd_passes = passes;
        }
        edmw_log_always("select vdwater off=%08X hr=%08X passes=%u cop0=%u cop1=%u ca1=%u ca2=%u aop=%u aa1=%u aa2=%u min0=%u mag0=%u min1=%u mag1=%u\r\n",
            off, hr, passes,
            edmw_vd_cop0, edmw_vd_cop1, edmw_vd_ca1, edmw_vd_ca2,
            edmw_vd_aop, edmw_vd_aa1, edmw_vd_aa2,
            edmw_vd_min0, edmw_vd_mag0, edmw_vd_min1, edmw_vd_mag1);
    }
    if (n >= 24)
        return;
    n++;
    edmw_log_always("select vd n=%d hr=%08X passes=%u ra=%08X off=%08X tech=%08X q=%u (0x%X) class=%u (0x%X)\r\n",
        n, hr, passes, ra, off, edmw_vd_tech, edmw_vd_quality, edmw_vd_quality,
        edmw_vd_class, edmw_vd_class);
}

void select_note_ret(unsigned retv) {
    static int n = 0;
    const char *why = "pass";
    if (!g_select)
        return;
    if (retv != 0) {
        if (!sel_out1 || !sel_out2)
            why = "texture_out";
        else if (!sel_tex1 || !sel_tex2)
            why = "texture_resolve";
        else if (sel_vd90 && (sel_vd_hr & 0x80000000u))
            why = "validate_device";
        else
            why = "other";
    }
    if (n >= 8)
        return;
    n++;
    edmw_log_always("select 90 ret n=%d ret=%u (0x%X) why=%s out1=%08X out2=%08X tex1=%08X tex2=%08X vd90=%d hr=%08X passes=%u\r\n",
        n, retv, retv, why, sel_out1, sel_out2, sel_tex1, sel_tex2,
        sel_vd90, sel_vd_hr, sel_vd_passes);
}

__attribute__((naked)) static void select_val_hook(void) {
    __asm__ __volatile__(
        "pushl %ecx\n\t"
        "pushl 12(%esp)\n\t"
        "pushl 12(%esp)\n\t"
        "movl 8(%esp), %ecx\n\t"
        "pushl %ecx\n\t"
        "call _select_note_enter\n\t"
        "addl $4, %esp\n\t"
        "movl 8(%esp), %ecx\n\t"
        "call *0x18(%ecx)\n\t"
        "addl $8, %esp\n\t"
        "pushal\n\t"
        "movl 28(%esp), %eax\n\t"
        "movl 32(%esp), %ecx\n\t"
        "pushl %eax\n\t"
        "pushl %ecx\n\t"
        "call _select_note_val\n\t"
        "addl $8, %esp\n\t"
        "popal\n\t"
        "popl %ecx\n\t"
        "ret $8\n\t");
}

__attribute__((naked)) static void select_prep_hook(void) {
    __asm__ __volatile__(
        "pushl %ecx\n\t"
        "pushl 16(%esp)\n\t"
        "pushl 16(%esp)\n\t"
        "pushl 16(%esp)\n\t"
        "movl 12(%esp), %ecx\n\t"
        "call *0x14(%ecx)\n\t"
        "addl $12, %esp\n\t"
        "pushal\n\t"
        "movl 28(%esp), %eax\n\t"
        "movl 32(%esp), %ecx\n\t"
        "pushl %eax\n\t"
        "pushl %ecx\n\t"
        "call _select_note_prep\n\t"
        "addl $8, %esp\n\t"
        "popal\n\t"
        "popl %ecx\n\t"
        "ret $12\n\t");
}

__attribute__((naked)) static void select_get_hook(void) {
    __asm__ __volatile__(
        "popl %edi\n\t"
        "popl %esi\n\t"
        "movl %ebx, %eax\n\t"
        "pushl %eax\n\t"
        "pushl 0x0C(%ebp)\n\t"
        "pushl 0x10(%ebp)\n\t"
        "pushl 0x14(%ebp)\n\t"
        "pushl 12(%esp)\n\t"
        "call _select_note_get\n\t"
        "addl $16, %esp\n\t"
        "popl %eax\n\t"
        "popl %ebx\n\t"
        "leave\n\t"
        "ret $16\n\t");
}

__attribute__((naked)) static void select_outs_hook(void) {
    __asm__ __volatile__(
        "pushal\n\t"
        "pushl 8(%ebp)\n\t"
        "pushl -4(%ebp)\n\t"
        "call _select_note_outs\n\t"
        "addl $8, %esp\n\t"
        "popal\n\t"
        "cmpl $0, -4(%ebp)\n\t"
        "je 1f\n\t"
        "jmp *select_outs_back\n\t"
        "1:\n\t"
        "jmp *select_outs_fail\n\t");
}

__attribute__((naked)) static void select_tex_hook(void) {
    __asm__ __volatile__(
        "pushal\n\t"
        "pushl %eax\n\t"
        "pushl %edi\n\t"
        "call _select_note_tex\n\t"
        "addl $8, %esp\n\t"
        "popal\n\t"
        "testl %edi, %edi\n\t"
        "movl %eax, %ebx\n\t"
        "je 1f\n\t"
        "jmp *select_tex_back\n\t"
        "1:\n\t"
        "jmp *select_tex_fail\n\t");
}

__attribute__((naked)) static void select_ret_hook(void) {
    __asm__ __volatile__(
        "movl -12(%ebp), %eax\n\t"
        "pushl %eax\n\t"
        "pushal\n\t"
        "movl 32(%esp), %eax\n\t"
        "pushl %eax\n\t"
        "call _select_note_ret\n\t"
        "addl $4, %esp\n\t"
        "popal\n\t"
        "popl %eax\n\t"
        "popl %edi\n\t"
        "popl %esi\n\t"
        "popl %ebx\n\t"
        "leave\n\t"
        "ret\n\t");
}

__attribute__((naked)) static void select_vd_hook(void) {
    __asm__ __volatile__(
        "pushl %edx\n\t"
        "pushl %eax\n\t"
        "call *0x100(%ecx)\n\t"
        "pushl %eax\n\t"
        "pushl 8(%ebp)\n\t"
        "pushl 4(%ebp)\n\t"
        "pushl 8(%esp)\n\t"
        "call _select_note_vd\n\t"
        "addl $12, %esp\n\t"
        "popl %eax\n\t"
        "jmp *select_vd_back\n\t");
}

static int select_patch(unsigned char *site, int n, const unsigned char *expect,
                        void *hook, void **back, const char *name) {
    DWORD old = 0;
    int i;
    if (memcmp(site, expect, (size_t)n) != 0 || !VirtualProtect(site, (size_t)n, PAGE_EXECUTE_READWRITE, &old)) {
        edmw_log_always("select %s bytes differ\r\n", name);
        return 0;
    }
    if (back)
        *back = site + n;
    site[0] = 0xE9;
    *(int *)(site + 1) = (int)((unsigned char *)hook - (site + 5));
    for (i = 5; i < n; i++)
        site[i] = 0x90;
    VirtualProtect(site, (size_t)n, old, &old);
    FlushInstructionCache(GetCurrentProcess(), site, (size_t)n);
    edmw_log_always("select %s hook on\r\n", name);
    return 1;
}

static void select_install(void) {
    static int done = 0;
    HMODULE lle;
    unsigned char *p;
    const unsigned char valb[8] = {0xFF, 0x74, 0x24, 0x08, 0xFF, 0x74, 0x24, 0x08};
    const unsigned char prepb[12] = {
        0xFF, 0x74, 0x24, 0x0C, 0xFF, 0x74, 0x24, 0x0C, 0xFF, 0x74, 0x24, 0x0C};
    const unsigned char getb[6] = {0x5F, 0x5E, 0x8B, 0xC3, 0x5B, 0xC9};
    const unsigned char outb[10] = {0x83, 0x7D, 0xFC, 0x00, 0x0F, 0x84, 0xDA, 0x00, 0x00, 0x00};
    const unsigned char texb[10] = {0x85, 0xFF, 0x8B, 0xD8, 0x0F, 0x84, 0xA0, 0x00, 0x00, 0x00};
    const unsigned char retb[6] = {0x8B, 0x45, 0xF4, 0x5F, 0x5E, 0x5B};
    const unsigned char vdb[8] = {0x52, 0x50, 0xFF, 0x91, 0x00, 0x01, 0x00, 0x00};
    if (done || (!g_select && !g_water_diag))
        return;
    lle = GetModuleHandleA("Low-Level Engine.dll");
    if (!lle || !g_orig)
        return;
    done = 1;
    p = (unsigned char *)lle;
    select_patch(p + 0x2D1C0, 8, valb, select_val_hook, 0, "val");
    select_patch(p + 0x2D24B, 12, prepb, select_prep_hook, 0, "prep");
    select_patch(p + 0x496F4, 6, getb, select_get_hook, 0, "get");
    select_outs_fail = p + 0x5F947;
    select_tex_fail = p + 0x5F937;
    select_patch(p + 0x5F863, 10, outb, select_outs_hook, &select_outs_back, "outs");
    select_patch(p + 0x5F88D, 10, texb, select_tex_hook, &select_tex_back, "tex");
    select_patch(p + 0x5F947, 6, retb, select_ret_hook, 0, "ret");
    edmw_select_vd_hook = (void *)select_vd_hook;
    select_patch((unsigned char *)g_orig + 0x23728, 8, vdb, select_vd_hook, &select_vd_back, "vd");
}

void slot_store_note(unsigned *sp) {
    static int n = 0;
    if (n >= 12 || sp == 0)
        return;
    n++;
    edmw_log_always("slot0 n=%d site=541F21 vt=007EDBCC arg=19 sp=%08X %08X %08X %08X %08X %08X\r\n",
        n, sp[0], sp[1], sp[2], sp[3], sp[4], sp[5]);
}

/* The success path jumps to 0x541F23, so that byte must stay. Hook the
   test/pop/je at 0x541F0E. On failure, clear esi and join the push at 0x541F23. */
__attribute__((naked)) static void slot_store_hook(void) {
    __asm__ __volatile__(
        "testl %esi, %esi\n\t"
        "popl %ecx\n\t"
        "jnz 1f\n\t"
        "pushal\n\t"
        "leal 32(%esp), %eax\n\t"
        "pushl %eax\n\t"
        "call _slot_store_note\n\t"
        "addl $4, %esp\n\t"
        "popal\n\t"
        "xorl %esi, %esi\n\t"
        "pushl $0x541F23\n\t"
        "ret\n\t"
        "1:\n\t"
        "pushl $0x541F13\n\t"
        "ret\n\t");
}

static void slot_install(void) {
    unsigned char *site = (unsigned char *)0x541F0E;
    const unsigned char expect[5] = {0x85, 0xF6, 0x59, 0x74, 0x0E};
    DWORD old = 0;
    if (memcmp(site, expect, 5) != 0) {
        edmw_log_always("slot log bytes differ\r\n");
        return;
    }
    if (!VirtualProtect(site, 5, PAGE_EXECUTE_READWRITE, &old))
        return;
    site[0] = 0xE9;
    *(int *)(site + 1) = (int)((unsigned char *)slot_store_hook - (site + 5));
    VirtualProtect(site, 5, old, &old);
    FlushInstructionCache(GetCurrentProcess(), site, 5);
    edmw_log_always("slot log on\r\n");
}

int edmw_mem_on(void) { return g_mem; }

typedef struct {
    DWORD cb;
    DWORD PageFaultCount;
    SIZE_T PeakWorkingSetSize;
    SIZE_T WorkingSetSize;
    SIZE_T QuotaPeakPagedPoolUsage;
    SIZE_T QuotaPagedPoolUsage;
    SIZE_T QuotaPeakNonPagedPoolUsage;
    SIZE_T QuotaNonPagedPoolUsage;
    SIZE_T PagefileUsage;
    SIZE_T PeakPagefileUsage;
} EDMW_MEMCNT;

__declspec(dllimport) BOOL __stdcall GetProcessMemoryInfo(HANDLE, EDMW_MEMCNT *, DWORD);

static void edmw_mem_tick(void) {
    static DWORD last = 0;
    static int n = 0;
    DWORD now;
    unsigned char *p;
    unsigned commit = 0, reserve = 0, freeb = 0, largest = 0;
    MEMORY_BASIC_INFORMATION m;
    EDMW_MEMCNT c;
    if (!g_mem || n >= 16)
        return;
    now = GetTickCount();
    if (n && now - last < 5000)
        return;
    last = now;
    n++;
    p = 0;
    while (p < (unsigned char *)0x80000000u) {
        if (!VirtualQuery(p, &m, sizeof m))
            break;
        if (m.State == 0x1000u)
            commit += (unsigned)m.RegionSize;
        else if (m.State == 0x2000u)
            reserve += (unsigned)m.RegionSize;
        else if (m.State == 0x10000u) {
            freeb += (unsigned)m.RegionSize;
            if ((unsigned)m.RegionSize > largest)
                largest = (unsigned)m.RegionSize;
        }
        if ((unsigned char *)m.BaseAddress + m.RegionSize <= p)
            break;
        p = (unsigned char *)m.BaseAddress + m.RegionSize;
    }
    memset(&c, 0, sizeof c);
    c.cb = sizeof c;
    GetProcessMemoryInfo(GetCurrentProcess(), &c, sizeof c);
    edmw_log_always("mem n=%d commit=%uMB reserve=%uMB free=%uMB largest=%uMB page=%uMB ws=%uMB\r\n",
        n, commit >> 20, reserve >> 20, freeb >> 20, largest >> 20,
        (unsigned)(c.PagefileUsage >> 20), (unsigned)(c.WorkingSetSize >> 20));
}

void *mem_new_ptr = 0;

void mem_new_note(unsigned size, unsigned retaddr) {
    static int n = 0;
    if (!g_mem || n >= 20)
        return;
    n++;
    edmw_log_always("newfail n=%d size=%u ra=%08X\r\n", n, size, retaddr);
}

/* Exe operator new is a jmp thunk and returns with ret 4. */
__attribute__((naked)) static void mem_new_hook(void) {
    __asm__ __volatile__(
        "movl 4(%esp), %edx\n\t"
        "pushl %edx\n\t"
        "call *mem_new_ptr\n\t"
        "addl $4, %esp\n\t"
        "movl 4(%esp), %edx\n\t"
        "testl %eax, %eax\n\t"
        "jnz 1f\n\t"
        "pushal\n\t"
        "pushl 32(%esp)\n\t"
        "pushl %edx\n\t"
        "call _mem_new_note\n\t"
        "addl $8, %esp\n\t"
        "popal\n\t"
        "1:\n\t"
        "ret\n\t");
}

void *mem_stage_back = 0;

static unsigned peek32(unsigned a);

void mem_note_stage(unsigned tex, unsigned en, unsigned stage) {
    static int n = 0;
    unsigned a = 0, b = 0, d3d = 0, vt = 0;
    if (!g_mem || n >= 12)
        return;
    if (en != 13)
        return;
    n++;
    if (tex) {
        vt = peek32(tex);
        a = peek32(tex + 0x374);
        if (a)
            b = peek32(a + 0x370);
        if (b)
            d3d = peek32(b + 0x40);
    }
    edmw_log_always("stagetex n=%d stage=%u enum=%u obj=%08X vt=%08X a=%08X b=%08X d3d=%08X\r\n",
        n, stage, en, tex, vt, a, b, d3d);
}

__attribute__((naked)) static void mem_stage_hook(void) {
    __asm__ __volatile__(
        "movl -8(%esi), %eax\n\t"
        "pushal\n\t"
        "pushl -4(%ebp)\n\t"
        "pushl (%esi)\n\t"
        "pushl %eax\n\t"
        "call _mem_note_stage\n\t"
        "addl $12, %esp\n\t"
        "popal\n\t"
        "movl -8(%esi), %eax\n\t"
        "testl %eax, %eax\n\t"
        "jmp *mem_stage_back\n\t");
}

static void mem_install_new(void) {
    unsigned char *site = (unsigned char *)0x7D49B6;
    const unsigned char expect[6] = {0xFF, 0x25, 0xDC, 0x49, 0x7E, 0x00};
    DWORD old = 0;
    if (memcmp(site, expect, 6) != 0) {
        edmw_log_always("mem new bytes differ\r\n");
        return;
    }
    mem_new_ptr = *(void **)0x7E49DC;
    if (!mem_new_ptr || !VirtualProtect(site, 6, PAGE_EXECUTE_READWRITE, &old))
        return;
    site[0] = 0xE9;
    *(int *)(site + 1) = (int)((unsigned char *)mem_new_hook - (site + 5));
    site[5] = 0x90;
    VirtualProtect(site, 6, old, &old);
    FlushInstructionCache(GetCurrentProcess(), site, 6);
    edmw_log_always("mem new log on ptr=%p\r\n", mem_new_ptr);
    if (g_orig) {
        unsigned char *st = (unsigned char *)g_orig + 0x2A4E1;
        const unsigned char sexpect[5] = {0x8B, 0x46, 0xF8, 0x85, 0xC0};
        if (memcmp(st, sexpect, 5) == 0 &&
            VirtualProtect(st, 5, PAGE_EXECUTE_READWRITE, &old)) {
            mem_stage_back = st + 5;
            st[0] = 0xE9;
            *(int *)(st + 1) = (int)((unsigned char *)mem_stage_hook - (st + 5));
            VirtualProtect(st, 5, old, &old);
            FlushInstructionCache(GetCurrentProcess(), st, 5);
            edmw_log_always("mem stage log on\r\n");
        } else {
            edmw_log_always("mem stage bytes differ\r\n");
        }
    }
}

static HRESULT __stdcall dev_Present(void* self, const RECT* src, const RECT* dst, HWND window, const void* dirty) {
    struct Wrap* w = (struct Wrap*)self;
    typedef HRESULT(__stdcall * Fn)(void*, const RECT*, const RECT*, HWND, const void*);
    log_modules();
    note_frame();
    edmw_mem_tick();
    if (g_zoom_slider)
        edmw_zoom_before_present();
    return ((Fn)real_fn(w, 15))(w->real, src, dst, window, dirty);
}

static void fill_vt(void** vt, unsigned n) {
    unsigned i;
    for (i = 0; i < n; i++)
        vt[i] = fwd_table[i];
    vt[0] = (void*)wrap_QI;
    vt[1] = (void*)wrap_AddRef;
    vt[2] = (void*)wrap_Release;
}

static void init_vt(void) {
    fill_vt(vt_d3d, 16);
    fill_vt(vt_dev, 97);
    fill_vt(vt_surf, 11);
    fill_vt(vt_vol, 11);
    fill_vt(vt_swap, 5);
    fill_vt(vt_res, 11);
    fill_vt(vt_vb, 14);
    fill_vt(vt_ib, 14);
    fill_vt(vt_base, 14);
    fill_vt(vt_cube, 19);
    fill_vt(vt_tex, 19);
    fill_vt(vt_voltex, 19);
    vt_d3d[15] = (void*)d3d_CreateDevice;
    vt_dev[6] = (void*)dev_GetDirect3D;
    vt_dev[10] = (void*)dev_SetCursorProperties;
    vt_dev[13] = (void*)dev_CreateSwap;
    vt_dev[15] = (void*)dev_Present;
    vt_dev[16] = (void*)dev_GetBackBuffer;
    vt_dev[20] = (void*)dev_CreateTexture;
    vt_dev[21] = (void*)dev_CreateVolumeTexture;
    vt_dev[22] = (void*)dev_CreateCube;
    vt_dev[23] = (void*)dev_CreateVB;
    vt_dev[24] = (void*)dev_CreateIB;
    vt_dev[25] = (void*)dev_CreateTarget;
    vt_dev[26] = (void*)dev_CreateDepth;
    vt_dev[27] = (void*)dev_CreateImage;
    vt_dev[28] = (void*)dev_CopyRects;
    vt_dev[29] = (void*)dev_UpdateTexture;
    vt_dev[30] = (void*)dev_GetFrontBuffer;
    vt_dev[31] = (void*)dev_SetRenderTarget;
    vt_dev[32] = (void*)dev_GetRenderTarget;
    vt_dev[33] = (void*)dev_GetDepth;
    vt_dev[35] = (void*)dev_EndScene;
    vt_dev[60] = (void*)dev_GetTexture;
    vt_dev[61] = (void*)dev_SetTexture;
    vt_dev[74] = (void*)dev_ProcessVertices;
    vt_dev[83] = (void*)dev_SetStream;
    vt_dev[84] = (void*)dev_GetStream;
    vt_dev[85] = (void*)dev_SetIndices;
    vt_dev[86] = (void*)dev_GetIndices;
    vt_surf[3] = vt_vol[3] = vt_res[3] = vt_vb[3] = vt_ib[3] = vt_base[3] = (void*)res_GetDevice;
    vt_cube[3] = vt_tex[3] = vt_voltex[3] = (void*)res_GetDevice;
    vt_surf[7] = vt_vol[7] = (void*)obj_GetContainer;
    vt_tex[15] = (void*)tex_GetSurfaceLevel;
    vt_cube[15] = (void*)cube_GetSurface;
    vt_voltex[15] = (void*)voltex_GetVolume;
    vt_swap[4] = (void*)swap_GetBackBuffer;
    known_vt[KIND_D3D] = vt_d3d;
    known_vt[KIND_DEV] = vt_dev;
    known_vt[KIND_SURF] = vt_surf;
    known_vt[KIND_VOL] = vt_vol;
    known_vt[KIND_SWAP] = vt_swap;
    known_vt[KIND_RES] = vt_res;
    known_vt[KIND_VB] = vt_vb;
    known_vt[KIND_IB] = vt_ib;
    known_vt[KIND_BASE] = vt_base;
    known_vt[KIND_CUBE] = vt_cube;
    known_vt[KIND_TEX] = vt_tex;
    known_vt[KIND_VOLTEX] = vt_voltex;
}

static int patch_create8(HMODULE mod) {
    unsigned char* base = (unsigned char*)mod;
    IMAGE_DOS_HEADER* dos = (IMAGE_DOS_HEADER*)base;
    IMAGE_NT_HEADERS* nt = (IMAGE_NT_HEADERS*)(base + dos->e_lfanew);
    IMAGE_DATA_DIRECTORY* dir = &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    IMAGE_IMPORT_DESCRIPTOR* imp;
    HMODULE d3d;
    void* resolved = 0;
    if (!dir->VirtualAddress)
        return 0;
    d3d = GetModuleHandleA("d3d8.dll");
    if (d3d)
        resolved = (void*)GetProcAddress(d3d, "Direct3DCreate8");
    imp = (IMAGE_IMPORT_DESCRIPTOR*)(base + dir->VirtualAddress);
    for (; imp->Name; imp++) {
        const char* dll = (const char*)(base + imp->Name);
        IMAGE_THUNK_DATA* ft;
        IMAGE_THUNK_DATA* oft;
        if (lstrcmpiA(dll, "d3d8.dll") != 0)
            continue;
        ft = (IMAGE_THUNK_DATA*)(base + imp->FirstThunk);
        oft = imp->OriginalFirstThunk ? (IMAGE_THUNK_DATA*)(base + imp->OriginalFirstThunk) : 0;
        for (; ft->u1.Function; ft++, oft = oft ? oft + 1 : 0) {
            int match = 0;
            if (oft && !IMAGE_SNAP_BY_ORDINAL(oft->u1.Ordinal)) {
                IMAGE_IMPORT_BY_NAME* ibn = (IMAGE_IMPORT_BY_NAME*)(base + oft->u1.AddressOfData);
                if (lstrcmpA((char*)ibn->Name, "Direct3DCreate8") == 0)
                    match = 1;
            } else if (resolved && (void*)ft->u1.Function == resolved) {
                match = 1;
            }
            if (!match)
                continue;
            {
                DWORD old = 0;
                VirtualProtect(&ft->u1.Function, sizeof(void*), PAGE_READWRITE, &old);
                g_real_create = (Create8Fn)ft->u1.Function;
                ft->u1.Function = (ULONG_PTR)hooked_Direct3DCreate8;
                VirtualProtect(&ft->u1.Function, sizeof(void*), old, &old);
            }
            return g_real_create != 0;
        }
    }
    return 0;
}

static void install_getdevice(void) {
    static const unsigned char expect[9] = {0x8B, 0x44, 0x24, 0x04, 0x3B, 0x41, 0x6C, 0x75, 0x08};
    unsigned char* target = (unsigned char*)GetProcAddress(g_orig, "?GetDevice@DX8Rasterizer@@UAEPAXK@Z");
    unsigned char* tramp;
    unsigned char* eq;
    unsigned char* ne;
    int at;
    int jne_at;
    int je_at;
    int jn_at;
    int unequal;
    DWORD old = 0;
    if (!target || memcmp(target, expect, 9) != 0)
        return;
    tramp = (unsigned char*)VirtualAlloc(NULL, 64, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!tramp)
        return;
    memcpy(tramp, target, 7);
    at = 7;
    tramp[at++] = 0x0F;
    tramp[at++] = 0x85;
    jne_at = at;
    at += 4;
    tramp[at++] = 0xE9;
    je_at = at;
    at += 4;
    unequal = at;
    tramp[at++] = 0xE9;
    jn_at = at;
    at += 4;
    eq = target + 9;
    ne = target + 17;
    *(int*)(tramp + jne_at) = (int)(tramp + unequal) - (int)(tramp + jne_at + 4);
    *(int*)(tramp + je_at) = (int)eq - (int)(tramp + je_at + 4);
    *(int*)(tramp + jn_at) = (int)ne - (int)(tramp + jn_at + 4);
    getdevice_trampoline = tramp;
    VirtualProtect(target, 9, PAGE_EXECUTE_READWRITE, &old);
    target[0] = 0xE9;
    *(int*)(target + 1) = (int)(unsigned char*)getdevice_hook - (int)(target + 5);
    target[5] = target[6] = target[7] = target[8] = 0x90;
    VirtualProtect(target, 9, old, &old);
    FlushInstructionCache(GetCurrentProcess(), target, 9);
}

static int env_is_1(const char* name) {
    char buf[8];
    DWORD n = GetEnvironmentVariableA(name, buf, sizeof buf);
    return n == 1 && buf[0] == '1';
}

static int ini_value_found(const char* text, const char* key, int* found) {
    size_t klen = lstrlenA(key);
    const char* p = text;
    if (found)
        *found = 0;
    while (*p) {
        const char* end = strchr(p, '\n');
        const char* line = p;
        int value = 0;
        if (!end)
            end = p + lstrlenA(p);
        while (line < end && (*line == ' ' || *line == '\t' || *line == '\r'))
            line++;
        if ((size_t)(end - line) > klen && memcmp(line, key, klen) == 0 && line[klen] == '=') {
            line += klen + 1;
            while (line < end && (*line == ' ' || *line == '\t'))
                line++;
            while (line < end && *line >= '0' && *line <= '9') {
                value = value * 10 + (*line - '0');
                line++;
            }
            if (found)
                *found = 1;
            return value;
        }
        if (*end == 0)
            break;
        p = end + 1;
    }
    return 0;
}

static int ini_value(const char* text, const char* key) {
    size_t klen = lstrlenA(key);
    const char* p = text;
    while (*p) {
        const char* end = strchr(p, '\n');
        const char* line = p;
        int value = 0;
        if (!end)
            end = p + lstrlenA(p);
        while (line < end && (*line == ' ' || *line == '\t' || *line == '\r'))
            line++;
        if ((size_t)(end - line) > klen && memcmp(line, key, klen) == 0 && line[klen] == '=') {
            line += klen + 1;
            while (line < end && (*line == ' ' || *line == '\t'))
                line++;
            while (line < end && *line >= '0' && *line <= '9') {
                value = value * 10 + (*line - '0');
                line++;
            }
            return value;
        }
        if (*end == 0)
            break;
        p = end + 1;
    }
    return 0;
}

void edmw_log_always(const char *fmt, ...);

static int patch_imm(void *base, unsigned imm_rva) {
    unsigned char *p;
    unsigned cur = 0;
    DWORD old = 0;
    if (!base)
        return 0;
    p = (unsigned char *)base + imm_rva;
    memcpy(&cur, p, 4);
    if (cur != 0x4800u)
        return 0;
    if (!VirtualProtect(p, 4, PAGE_EXECUTE_READWRITE, &old))
        return 0;
    cur = 0x8000u;
    memcpy(p, &cur, 4);
    VirtualProtect(p, 4, old, &old);
    FlushInstructionCache(GetCurrentProcess(), p, 4);
    return 1;
}

static void patch_module(void *base, const unsigned *rvas, int n, int *done) {
    int i;
    for (i = 0; i < n; i++)
        *done += patch_imm(base, rvas[i]);
}

/* The far-view water batch is one list entry of 7875 vertices and 18900
   indices. The index buffer and its checks are 18432 (0x4800), so the draw
   is rejected. 32768 (0x8000) covers that batch and stays under the separate
   9000-vertex cap. The same immediate is the allocator, the space check, and
   the reject compare. */
static int ptr_ok(unsigned a)
{
    MEMORY_BASIC_INFORMATION m;
    if (a < 0x10000u)
        return 0;
    if (!VirtualQuery((void *)(uintptr_t)a, &m, sizeof m))
        return 0;
    if (m.State != MEM_COMMIT)
        return 0;
    if (m.Protect & (PAGE_NOACCESS | PAGE_GUARD))
        return 0;
    return 1;
}

static unsigned peek32(unsigned a)
{
    if (!ptr_ok(a))
        return 0;
    return *(volatile unsigned *)(uintptr_t)a;
}

/* Both ends readable is not enough: a hole between them faults the compare. */
static int span_ok(unsigned a, unsigned n)
{
    MEMORY_BASIC_INFORMATION m;
    unsigned end, region_end;
    if (n == 0 || a < 0x10000u)
        return 0;
    end = a + n - 1u;
    if (end < a)
        return 0;
    if (!VirtualQuery((void *)(uintptr_t)a, &m, sizeof m))
        return 0;
    if (m.State != MEM_COMMIT)
        return 0;
    if (m.Protect & (PAGE_NOACCESS | PAGE_GUARD))
        return 0;
    region_end = (unsigned)(uintptr_t)m.BaseAddress + (unsigned)m.RegionSize;
    if (end >= region_end)
        return 0;
    return 1;
}

static int mem_has(unsigned addr, const char *lit, int nbytes)
{
    const char *p;
    int i, n;
    if (!span_ok(addr, (unsigned)nbytes))
        return 0;
    p = (const char *)(uintptr_t)addr;
    n = lstrlenA(lit);
    for (i = 0; i + n <= nbytes; i++) {
        if (p[i] == lit[0] && memcmp(p + i, lit, (size_t)n) == 0)
            return 1;
    }
    return 0;
}

/* Last lobby climate written onto EERandomMap+0x4A0. 100 is Snow.
   A one-frame map was consuming that 100 before the cliff sheets
   uploaded, so the map that stays up never became winter. */
static int g_roll_seq;
static int g_roll_wrote = -1;
static int g_roll_taken;
static int g_roll_logged = -1;
static unsigned g_sh_db_b, g_sh_db_e;
static int g_sh_db_n = -1;
static int g_sh_db_why = 1;
static unsigned g_sh_w, g_sh_t0, g_sh_t1, g_sh_t2;
static int g_sh_idx = -1;
static int g_sh_hits;
static int g_sh_climate;
static int g_snowhill_diag;
static int g_snowhill_edge;
static int g_snowtree_fix;
static int g_snowtree_mask;
static int g_snowtree_name;
static int g_tree_match;
static int g_tree_retarget;
static int g_tree_tex;
static int g_tree_noted[3];
static char g_tree_note[3][96];

/* Byte search that does not stop on an interior NUL (UTF-16 names). */
static int mem_has_bin(unsigned addr, const unsigned char *lit, int nlit, int nbytes)
{
    const unsigned char *p;
    int i;
    if (nlit <= 0 || nbytes < nlit || !span_ok(addr, (unsigned)nbytes))
        return 0;
    p = (const unsigned char *)(uintptr_t)addr;
    for (i = 0; i + nlit <= nbytes; i++) {
        if (p[i] == lit[0] && memcmp(p + i, lit, (size_t)nlit) == 0)
            return 1;
    }
    return 0;
}

/* A database record, or one pointer inside it, names this terrain. */
static int rec_has(unsigned rec, const char *ascii, const unsigned char *wide, int nwide)
{
    unsigned off, p;
    int w;
    if (!rec)
        return 0;
    for (w = 0; w < 4; w++) {
        unsigned a = rec + (unsigned)w * 80u;
        if (ascii && mem_has(a, ascii, 100))
            return 1;
        if (wide && mem_has_bin(a, wide, nwide, 100))
            return 1;
    }
    for (off = 0; off <= 0x60; off += 4) {
        p = peek32(rec + off);
        if (p < 0x10000u)
            continue;
        if (ascii && mem_has(p, ascii, 160))
            return 1;
        if (wide && mem_has_bin(p, wide, nwide, 160))
            return 1;
    }
    return 0;
}

/* EEDatabaseTableNode list is 0x8799D0. Terrain file enum is 12.
   Records hang off node+0x2C (begin at +4, end at +8). EETile+4 is the
   record index (setter at 0x573E37). Snow Base is that row, not a loaded file. */
static int snow_terrain_index(void)
{
    static int ready, index = -1;
    unsigned begin, end, n, i, node, vec, rb, re, count, j, rec, first;
    static const unsigned char kSnowW[] = {
        'S', 0, 'n', 0, 'o', 0, 'w', 0, ' ', 0, 'B', 0, 'a', 0, 's', 0, 'e', 0
    };
    static const unsigned char kSandW[] = {
        'B', 0, 'a', 0, 's', 0, 'e', 0, 'S', 0, 'a', 0, 'n', 0, 'd', 0
    };
    if (ready)
        return index;
    begin = peek32(0x8799D4u);
    end = peek32(0x8799D8u);
    g_sh_db_b = begin;
    g_sh_db_e = end;
    if (!begin || end <= begin || ((end - begin) % 4u) != 0) {
        g_sh_db_n = -1;
        g_sh_db_why = 1;
        return -1;
    }
    n = (end - begin) / 4u;
    g_sh_db_n = (int)n;
    if (n < 4 || n > 80) {
        g_sh_db_why = 2;
        edmw_log_always("snowhill db miss b=%08X e=%08X n=%u\r\n", begin, end, n);
        ready = 1;
        return -1;
    }
    g_sh_db_why = 3;
    for (i = 0; i < n; i++) {
        node = peek32(begin + i * 4u);
        if (peek32(node + 0x20) != 12u)
            continue;
        vec = peek32(node + 0x2C);
        rb = peek32(vec + 4);
        re = peek32(vec + 8);
        if (!rb || re <= rb || ((re - rb) % 4u) != 0) {
            g_sh_db_why = 4;
            break;
        }
        count = (re - rb) / 4u;
        if (count < 40 || count > 100) {
            g_sh_db_why = 4;
            break;
        }
        first = peek32(rb);
        if (!rec_has(first, "BaseSand", kSandW, (int)sizeof kSandW)) {
            g_sh_db_why = 5;
            edmw_log_always("snowhill db row0 not sand count=%u rec=%08X\r\n", count, first);
            ready = 1;
            return -1;
        }
        for (j = 0; j < count; j++) {
            rec = peek32(rb + j * 4u);
            if (rec_has(rec, "Snow Base", kSnowW, (int)sizeof kSnowW) ||
                rec_has(rec, "SnowGround", 0, 0)) {
                index = (int)j;
                ready = 1;
                g_sh_db_why = 0;
                edmw_log_always("snowhill db index=%d count=%u\r\n", index, count);
                return index;
            }
        }
        g_sh_db_why = 6;
        edmw_log_always("snowhill db no snow row count=%u\r\n", count);
        ready = 1;
        return -1;
    }
    return -1;
}

/* Winter is this map's climate or its terrain set. A matched
   snowground.dds does not count: the terrain DB loads that file on
   every climate, before 0x99EF20 is set. */
int edmw_snowground_on_map(unsigned map);
int edmw_map_is_winter(void)
{
    unsigned map, cells, w, x, y, tile, t0 = 0, t1 = 0, t2 = 0;
    int idx, hits = 0, seen = 0, climate = 0, nonzero = 0;
    static unsigned logged_map;
    static int logged_scan, spins;
    map = peek32(0x99EF20u);
    if (!map)
        return 0;
    /* Hold a snow roll across a map that dies within a few checks.
       Desert and plains still consume on the first look. */
    if (g_roll_seq != g_roll_taken) {
        climate = (g_roll_wrote == 100);
        if (g_roll_logged != g_roll_seq) {
            g_roll_logged = g_roll_seq;
            edmw_log_always("snowhill climate wrote=%d winter=%d map=%08X\r\n",
                            g_roll_wrote, climate, map);
        }
    }
    idx = snow_terrain_index();
    cells = peek32(map + 0x138);
    w = peek32(map + 0xFC);
    if (cells && w >= 8 && w <= 512) {
        for (y = w / 8; y < w; y += w / 4) {
            for (x = w / 8; x < w; x += w / 4) {
                unsigned tv;
                tile = peek32(cells + (y * w + x) * 4u);
                if (!tile)
                    continue;
                tv = peek32(tile + 4);
                if (seen == 0)
                    t0 = tv;
                else if (seen == 1)
                    t1 = tv;
                else if (seen == 2)
                    t2 = tv;
                seen++;
                if (tv != 0)
                    nonzero = 1;
                if (idx >= 0 && tv == (unsigned)idx)
                    hits++;
            }
        }
    }
    if (logged_map != map) {
        logged_map = map;
        logged_scan = 0;
        spins = 0;
    }
    spins++;
    if (g_roll_seq != g_roll_taken && (g_roll_wrote != 100 || spins >= 30))
        g_roll_taken = g_roll_seq;
    if (!logged_scan && (nonzero || spins >= 40)) {
        logged_scan = 1;
        edmw_log_always("snowhill scan map=%08X w=%u idx=%d hits=%d t=%u,%u,%u\r\n",
                        map, w, idx, hits, t0, t1, t2);
    }
    g_sh_w = w;
    g_sh_t0 = t0;
    g_sh_t1 = t1;
    g_sh_t2 = t2;
    g_sh_idx = idx;
    g_sh_hits = hits;
    g_sh_climate = climate;
    if (climate)
        return 1;
    if (idx >= 0 && hits >= 2)
        return 1;
    /* Random leaves the roll at -1, and Snow Base is not in the terrain
       index, so the tile test stays dark. A snowground bind after this
       map exists is the ground actually in use. Desert and plains do not
       bind that sheet once their own ground is up, and the preload runs
       while the map pointer is still 0. */
    if (g_roll_wrote == -1 && edmw_snowground_on_map(map))
        return 1;
    return 0;
}

void edmw_snowhill_diag(unsigned map, int winter, int snowdds,
                        int seen, int matched, int retargeted,
                        const char *n0, const char *n1, const char *n2,
                        const char *n3, const char *n4) {
    const char *a = (n0 && n0[0]) ? n0 : "-";
    const char *b = (n1 && n1[0]) ? n1 : "-";
    const char *c = (n2 && n2[0]) ? n2 : "-";
    const char *d = (n3 && n3[0]) ? n3 : "-";
    const char *e = (n4 && n4[0]) ? n4 : "-";
    const char *ta = g_tree_note[0][0] ? g_tree_note[0] : "-";
    const char *tb = g_tree_note[1][0] ? g_tree_note[1] : "-";
    const char *tc = g_tree_note[2][0] ? g_tree_note[2] : "-";
    if (!g_snowhill_diag)
        return;
    edmw_log_always(
        "snowhill diag map=%08X winter=%d wrote=%d climate=%d idx=%d hits=%d "
        "w=%u t=%u,%u,%u db=%08X-%08X n=%d why=%d snowdds=%d "
        "seen=%d match=%d retarget=%d names=%s|%s|%s|%s|%s "
        "tmatch=%d tretarget=%d ttex=%d trees=%s|%s|%s\r\n",
        map, winter, g_roll_wrote, g_sh_climate, g_sh_idx, g_sh_hits,
        g_sh_w, g_sh_t0, g_sh_t1, g_sh_t2, g_sh_db_b, g_sh_db_e, g_sh_db_n,
        g_sh_db_why, snowdds, seen, matched, retargeted, a, b, c, d, e,
        g_tree_match, g_tree_retarget, g_tree_tex, ta, tb, tc);
}

/* Terrain load at exe 0x52049D appends " Border" and " Bump" to the
   color path. Snow Base used to be Grass Mist (textures\Base Grass), which
   has a border. textures\SnowGround Border is not in the archives or the
   HD set, so that strip is an empty square. */
static char g_edge_fail[8][96];
static int g_edge_nfail;
void *snow_texload_resume;

static const char *snow_ws_cstr(void *str) {
    const char *s;
    if (!str)
        return 0;
    s = *(const char **)((unsigned char *)str + 4);
    return s;
}

static int snow_edge_name(const char *s) {
    char buf[160];
    int i;
    if (!s || !s[0])
        return 0;
    for (i = 0; s[i] && i < 159; i++) {
        char c = s[i];
        if (c >= 'A' && c <= 'Z')
            c = (char)(c - 'A' + 'a');
        buf[i] = c;
    }
    buf[i] = 0;
    if (!strstr(buf, "snowground"))
        return 0;
    return strstr(buf, "border") || strstr(buf, "bump") ? 1 : 0;
}

static void snow_edge_note(const char *s) {
    int i;
    if (!s || !s[0] || g_edge_nfail >= 8)
        return;
    for (i = 0; i < g_edge_nfail; i++) {
        if (lstrcmpiA(g_edge_fail[i], s) == 0)
            return;
    }
    lstrcpynA(g_edge_fail[g_edge_nfail], s, 96);
    g_edge_nfail++;
}

static void snow_ws_assign(void *str, const char *text) {
    HMODULE lle;
    void *fn;
    if (!str || !text)
        return;
    lle = GetModuleHandleA("Low-Level Engine.dll");
    if (!lle)
        return;
    fn = (unsigned char *)lle + 0xA509C;
    __asm__ __volatile__(
        "movl %0, %%ecx\n\t"
        "pushl %1\n\t"
        "call *%2\n\t"
        :
        : "r"(str), "r"(text), "r"(fn)
        : "eax", "ecx", "edx", "memory");
}

void edmw_snowhill_edge_loading(int on);
void edmw_snowhill_border_begin(const char *name);
void edmw_snowhill_border_end(void);

/* The load at 0x52049D uploads before it returns. The slot is the
   CliffRock border name for that call only, including a preload that
   happens while winter is still off. */
void snowhill_border_arm(void *str) {
    edmw_snowhill_border_begin(snow_ws_cstr(str));
}

void snowhill_border_disarm(void) {
    edmw_snowhill_border_end();
}

void snowhill_edge_fix(void *str) {
    const char *s;
    if (!g_snowhill_edge)
        return;
    s = snow_ws_cstr(str);
    if (!snow_edge_name(s))
        return;
    snow_edge_note(s);
    /* The upload inside the load is the edge sheet. snowhill_match
       restyles that draw with the ground; the name still has to resolve
       or the game falls through to StandinSmile. */
    edmw_snowhill_edge_loading(1);
    snow_ws_assign(str, "textures\\SnowGround");
}

int edmw_snowhill_is_winter(void);

void snowhill_edge_result(void *str, void *out_a) {
    const char *s;
    void *tex;
    edmw_snowhill_edge_loading(0);
    if (!edmw_snowhill_is_winter())
        return;
    s = snow_ws_cstr(str);
    tex = out_a ? *(void **)out_a : 0;
    if (!tex && s && s[0])
        snow_edge_note(s);
}

void edmw_snowhill_edge_log(unsigned map, int winter) {
    char buf[512];
    int i, n = 0;
    if (!g_snowhill_diag || !winter)
        return;
    if (g_edge_nfail == 0) {
        edmw_log_always("snowhill diag edge map=%08X winter=%d fail=-\r\n",
                        map, winter);
        return;
    }
    buf[0] = 0;
    for (i = 0; i < g_edge_nfail && n < (int)sizeof buf - 2; i++) {
        int k;
        if (i && n < (int)sizeof buf - 2)
            buf[n++] = '|';
        for (k = 0; g_edge_fail[i][k] && n < (int)sizeof buf - 1; k++)
            buf[n++] = g_edge_fail[i][k];
    }
    buf[n] = 0;
    edmw_log_always("snowhill diag edge map=%08X winter=%d fail=%s\r\n",
                    map, winter, buf);
}

__attribute__((naked)) void snow_texload_tramp(void) {
    __asm__ __volatile__(
        "pushl %ebp\n\t"
        "movl %esp, %ebp\n\t"
        "subl $0x2c, %esp\n\t"
        "pushl %ebx\n\t"
        "pushl %esi\n\t"
        "jmp *snow_texload_resume\n\t");
}

__attribute__((naked)) static void snow_texload_hook(void) {
    __asm__ __volatile__(
        "pushl %ebp\n\t"
        "movl %esp, %ebp\n\t"
        "pushl 8(%ebp)\n\t"
        "call _snowhill_border_arm\n\t"
        "addl $4, %esp\n\t"
        "pushl 8(%ebp)\n\t"
        "call _snowhill_edge_fix\n\t"
        "addl $4, %esp\n\t"
        "pushl 20(%ebp)\n\t"
        "pushl 16(%ebp)\n\t"
        "pushl 12(%ebp)\n\t"
        "pushl 8(%ebp)\n\t"
        "call _snow_texload_tramp\n\t"
        "pushl %eax\n\t"
        "call _snowhill_border_disarm\n\t"
        "pushl 16(%ebp)\n\t"
        "pushl 8(%ebp)\n\t"
        "call _snowhill_edge_result\n\t"
        "addl $8, %esp\n\t"
        "popl %eax\n\t"
        "leave\n\t"
        "ret $0x10\n\t");
}

static void snowhill_edge_install(void) {
    unsigned char *site = (unsigned char *)0x52049D;
    const unsigned char expect[8] = {
        0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x2C, 0x53, 0x56
    };
    DWORD old = 0;
    static int done;
    if (done)
        return;
    if (memcmp(site, expect, 8) != 0) {
        edmw_log_always("snowhill edge bytes differ\r\n");
        return;
    }
    snow_texload_resume = site + 8;
    if (!VirtualProtect(site, 8, PAGE_EXECUTE_READWRITE, &old))
        return;
    site[0] = 0xE9;
    *(int *)(site + 1) = (int)((unsigned char *)snow_texload_hook - (site + 5));
    site[5] = site[6] = site[7] = 0x90;
    VirtualProtect(site, 8, old, &old);
    FlushInstructionCache(GetCurrentProcess(), site, 8);
    done = 1;
    edmw_log_always("snowhill edge hook on\r\n");
}

/* Dead Tree 1/2/3 share res_deadtree_01. That sheet is empty where their
   UVs sit, so the trunks draw black. On a winter map, load the leafless
   plains model instead and point the color texture at that tree's bark.
   Do not call edmw_map_is_winter here: it consumes the snow roll. */
static const char *const k_tree_dead[3] = {
    "res_deadelm01", "res_deadmaple01", "res_deadpine01"
};
static const char *const k_tree_bare[3] = {
    "res_snowelm01", "res_snowmaple01", "res_snowoak01"
};
static const char *const k_tree_bark[3] = {
    "res_elm12T", "res_maple_12T", "res_whiteoak_12T"
};
/* Object rows in dbobjects.dat. The click label is this text, shown as
   "Tree - Dead" for every Dead Tree row. */
static const char *const k_obj_dead[3] = {
    "Res - Tree [Dead Tree 1]",
    "Res - Tree [Dead Tree 2]",
    "Res - Tree [Dead Tree 3]"
};
static const char *const k_obj_live[3] = {
    "Res - Tree [Elm 1]",
    "Res - Tree [Maple 1]",
    "Res - Tree [White Oak 1]"
};
static struct { DWORD tid; int kind; } g_tree_slot[8];
void *snow_loadmodel_resume;
void *snow_loadtex_resume;

static int snowtree_name_at(const char *s, const char *name) {
    int n, i;
    const char *p;
    if (!s || !name)
        return -1;
    n = lstrlenA(name);
    for (p = s; *p; p++) {
        char prev = (p == s) ? 0 : p[-1];
        char next;
        if (p != s && prev != '\\' && prev != '/')
            continue;
        for (i = 0; i < n; i++) {
            char c = p[i];
            char d = name[i];
            if (c >= 'A' && c <= 'Z')
                c = (char)(c - 'A' + 'a');
            if (d >= 'A' && d <= 'Z')
                d = (char)(d - 'A' + 'a');
            if (c != d)
                break;
        }
        if (i != n)
            continue;
        next = p[n];
        if (next == 0 || next == '.' || next == '\\' || next == '/')
            return (int)(p - s);
    }
    return -1;
}

static int snowtree_winter(void) {
    unsigned map, cells, w, x, y, hits = 0;
    int idx;
    if (edmw_snowhill_is_winter())
        return 1;
    if (g_roll_seq != g_roll_taken && g_roll_wrote == 100)
        return 1;
    map = peek32(0x99EF20u);
    if (!map)
        return 0;
    idx = snow_terrain_index();
    if (idx < 0)
        return 0;
    cells = peek32(map + 0x138);
    w = peek32(map + 0xFC);
    if (!cells || w < 8 || w > 512)
        return 0;
    for (y = w / 8; y < w; y += w / 4) {
        for (x = w / 8; x < w; x += w / 4) {
            unsigned tile = peek32(cells + (y * w + x) * 4u);
            if (tile && peek32(tile + 4) == (unsigned)idx)
                hits++;
        }
    }
    return hits >= 2;
}

static void snowtree_slot_set(int kind) {
    DWORD tid = GetCurrentThreadId();
    int i, free_i = -1;
    for (i = 0; i < 8; i++) {
        if (g_tree_slot[i].tid == tid) {
            g_tree_slot[i].kind = kind;
            return;
        }
        if (free_i < 0 && g_tree_slot[i].tid == 0)
            free_i = i;
    }
    if (free_i < 0)
        free_i = 0;
    g_tree_slot[free_i].tid = tid;
    g_tree_slot[free_i].kind = kind;
}

static int snowtree_slot_get(void) {
    DWORD tid = GetCurrentThreadId();
    int i;
    for (i = 0; i < 8; i++) {
        if (g_tree_slot[i].tid == tid)
            return g_tree_slot[i].kind;
    }
    return 0;
}

static int snowtree_rewrite(void *str, const char *oldn, const char *neu) {
    const char *s = snow_ws_cstr(str);
    char buf[520];
    int at, ol, nl, sl, i;
    if (!s)
        return 0;
    at = snowtree_name_at(s, oldn);
    if (at < 0)
        return 0;
    ol = lstrlenA(oldn);
    nl = lstrlenA(neu);
    sl = lstrlenA(s);
    if (at > sl || sl - ol + nl >= (int)sizeof buf)
        return 0;
    for (i = 0; i < at; i++)
        buf[i] = s[i];
    for (i = 0; i < nl; i++)
        buf[at + i] = neu[i];
    for (i = 0; i <= sl - (at + ol); i++)
        buf[at + nl + i] = s[at + ol + i];
    snow_ws_assign(str, buf);
    return 1;
}

void snowtree_model_fix(void *str) {
    const char *s;
    int i, at;
    if (!g_snowtree_fix || !str)
        return;
    s = snow_ws_cstr(str);
    if (!s)
        return;
    for (i = 0; i < 3; i++) {
        at = snowtree_name_at(s, k_tree_dead[i]);
        if (at < 0)
            continue;
        /* bit 1 elm, bit 2 maple, bit 4 pine. A missing mask is 7. */
        if ((g_snowtree_mask & (1 << i)) == 0)
            return;
        g_tree_match++;
        /* wrote 100 is the Snow dropdown. A random roll stays -1 and the
           terrain-db index never resolves, so the tile scan cannot see it.
           Those three dead-tree models are the winter forest either way.
           Plains writes 0 and Desert writes 2, and those maps do not load them. */
        if (!snowtree_winter() && g_roll_wrote != 100 && g_roll_wrote >= 0) {
            snowtree_slot_set(0);
            return;
        }
        if (!snowtree_rewrite(str, k_tree_dead[i], k_tree_bare[i]))
            return;
        g_tree_retarget++;
        snowtree_slot_set(i + 1);
        if (!g_tree_noted[i]) {
            int n = 0, k;
            const char *parts[5];
            parts[0] = k_tree_dead[i];
            parts[1] = ">";
            parts[2] = k_tree_bare[i];
            parts[3] = "+";
            parts[4] = k_tree_bark[i];
            g_tree_note[i][0] = 0;
            for (k = 0; k < 5; k++) {
                int c;
                for (c = 0; parts[k][c] && n < 95; c++)
                    g_tree_note[i][n++] = parts[k][c];
            }
            g_tree_note[i][n] = 0;
            g_tree_noted[i] = 1;
            edmw_log_always("snowtree %s -> %s tex %s\r\n",
                            k_tree_dead[i], k_tree_bare[i], k_tree_bark[i]);
        }
        return;
    }
}

void snowtree_tex_fix(void *str) {
    int kind;
    if (!g_snowtree_fix || !str)
        return;
    kind = snowtree_slot_get();
    if (kind < 1 || kind > 3)
        return;
    if (!snow_ws_cstr(str) || snowtree_name_at(snow_ws_cstr(str), "res_deadtree_01") < 0)
        return;
    if (!snowtree_winter() && g_roll_wrote != 100 && g_roll_wrote >= 0)
        return;
    if (!snowtree_rewrite(str, "res_deadtree_01", k_tree_bark[kind - 1]))
        return;
    g_tree_tex++;
    snowtree_slot_set(0);
}

void edmw_snowtree_reset_counts(void) {
    int i;
    g_tree_match = 0;
    g_tree_retarget = 0;
    g_tree_tex = 0;
    for (i = 0; i < 3; i++) {
        g_tree_note[i][0] = 0;
        g_tree_noted[i] = 0;
    }
}

__attribute__((naked)) void snow_loadmodel_tramp(void) {
    __asm__ __volatile__(
        "pushl %ebp\n\t"
        "movl %esp, %ebp\n\t"
        "subl $0x18, %esp\n\t"
        "pushl %esi\n\t"
        "pushl %edi\n\t"
        "jmp *snow_loadmodel_resume\n\t");
}

__attribute__((naked)) static void snow_loadmodel_hook(void) {
    __asm__ __volatile__(
        "pushl %ebp\n\t"
        "movl %esp, %ebp\n\t"
        "pushl %ecx\n\t"
        "pushl 8(%ebp)\n\t"
        "call _snowtree_model_fix\n\t"
        "addl $4, %esp\n\t"
        "popl %ecx\n\t"
        "pushl 28(%ebp)\n\t"
        "pushl 24(%ebp)\n\t"
        "pushl 20(%ebp)\n\t"
        "pushl 16(%ebp)\n\t"
        "pushl 12(%ebp)\n\t"
        "pushl 8(%ebp)\n\t"
        "call _snow_loadmodel_tramp\n\t"
        "leave\n\t"
        "ret $0x18\n\t");
}

__attribute__((naked)) void snow_loadtex_tramp(void) {
    __asm__ __volatile__(
        "pushl %ebp\n\t"
        "movl %esp, %ebp\n\t"
        "subl $0x44, %esp\n\t"
        "pushl %ebx\n\t"
        "pushl %esi\n\t"
        "pushl %edi\n\t"
        "jmp *snow_loadtex_resume\n\t");
}

__attribute__((naked)) static void snow_loadtex_hook(void) {
    __asm__ __volatile__(
        "pushl %ebp\n\t"
        "movl %esp, %ebp\n\t"
        "pushl %ecx\n\t"
        "pushl 8(%ebp)\n\t"
        "call _snowtree_tex_fix\n\t"
        "addl $4, %esp\n\t"
        "popl %ecx\n\t"
        "pushl 32(%ebp)\n\t"
        "pushl 28(%ebp)\n\t"
        "pushl 24(%ebp)\n\t"
        "pushl 20(%ebp)\n\t"
        "pushl 16(%ebp)\n\t"
        "pushl 12(%ebp)\n\t"
        "pushl 8(%ebp)\n\t"
        "call _snow_loadtex_tramp\n\t"
        "leave\n\t"
        "ret $0x1c\n\t");
}

static int snowtree_patch(unsigned char *site, const unsigned char *expect, int n,
                          void *hook, void **resume, const char *what) {
    DWORD old = 0;
    int i;
    if (memcmp(site, expect, (size_t)n) != 0) {
        edmw_log_always("snowtree %s bytes differ\r\n", what);
        return 0;
    }
    *resume = site + n;
    if (!VirtualProtect(site, (SIZE_T)n, PAGE_EXECUTE_READWRITE, &old))
        return 0;
    site[0] = 0xE9;
    *(int *)(site + 1) = (int)((unsigned char *)hook - (site + 5));
    for (i = 5; i < n; i++)
        site[i] = 0x90;
    VirtualProtect(site, (SIZE_T)n, old, &old);
    FlushInstructionCache(GetCurrentProcess(), site, (SIZE_T)n);
    edmw_log_always("snowtree %s hook on\r\n", what);
    return 1;
}

struct snow_name_hit {
    unsigned char *p;
    unsigned char old[48];
    int n;
    int slot;
};
static struct snow_name_hit g_name_hit[24];
static int g_name_nhit;
static int g_name_scanned;
static unsigned g_name_map;
static int g_name_on;

static void snowtree_name_note(unsigned char *p, int n, int slot) {
    int i;
    if (n <= 0 || n > 48 || g_name_nhit >= 24)
        return;
    for (i = 0; i < g_name_nhit; i++) {
        if (g_name_hit[i].p == p)
            return;
    }
    g_name_hit[g_name_nhit].p = p;
    g_name_hit[g_name_nhit].n = n;
    g_name_hit[g_name_nhit].slot = slot;
    memcpy(g_name_hit[g_name_nhit].old, p, (size_t)n);
    g_name_nhit++;
}

static void snowtree_name_scan_region(unsigned char *base, size_t len) {
    size_t i;
    int s;
    for (s = 0; s < 3; s++) {
        const char *dead = k_obj_dead[s];
        int n = lstrlenA(dead);
        wchar_t wide[32];
        int w;
        if ((g_snowtree_mask & (1 << s)) == 0 || n > 24)
            continue;
        for (i = 0; i + (size_t)n <= len; i++) {
            if (base[i] == (unsigned char)dead[0] &&
                memcmp(base + i, dead, (size_t)n) == 0)
                snowtree_name_note(base + i, n, s);
        }
        for (w = 0; w < n; w++)
            wide[w] = (wchar_t)(unsigned char)dead[w];
        for (i = 0; i + (size_t)n * 2 <= len; i++) {
            if (memcmp(base + i, wide, (size_t)n * 2) == 0)
                snowtree_name_note(base + i, n * 2, s);
        }
    }
}

static void snowtree_name_scan(void) {
    unsigned char *addr = 0;
    MEMORY_BASIC_INFORMATION info;
    if (g_name_scanned)
        return;
    g_name_scanned = 1;
    while (VirtualQuery(addr, &info, sizeof info) == sizeof info) {
        DWORD prot = info.Protect & 0xFF;
        unsigned char *next;
        if (info.State == MEM_COMMIT && info.Type == MEM_PRIVATE &&
            (info.Protect & (PAGE_GUARD | PAGE_NOACCESS)) == 0 &&
            (prot == PAGE_READWRITE || prot == PAGE_EXECUTE_READWRITE ||
             prot == PAGE_WRITECOPY))
            snowtree_name_scan_region((unsigned char *)info.BaseAddress, info.RegionSize);
        next = (unsigned char *)info.BaseAddress + info.RegionSize;
        if (next <= addr)
            break;
        addr = next;
    }
    edmw_log_always("snowtree name copies=%d\r\n", g_name_nhit);
}

static void snowtree_name_write(int plains) {
    int i;
    snowtree_name_scan();
    for (i = 0; i < g_name_nhit; i++) {
        struct snow_name_hit *h = &g_name_hit[i];
        const char *live = k_obj_live[h->slot];
        int ln = lstrlenA(live);
        int wide = (h->n >= 2 && h->old[1] == 0);
        int k;
        if (!plains || (g_snowtree_mask & (1 << h->slot)) == 0) {
            memcpy(h->p, h->old, (size_t)h->n);
            continue;
        }
        if (wide) {
            for (k = 0; k < ln; k++) {
                h->p[k * 2] = (unsigned char)live[k];
                h->p[k * 2 + 1] = 0;
            }
            for (; k * 2 < h->n; k++) {
                h->p[k * 2] = 0;
                h->p[k * 2 + 1] = 0;
            }
        } else {
            for (k = 0; k < ln && k < h->n; k++)
                h->p[k] = (unsigned char)live[k];
            for (; k < h->n; k++)
                h->p[k] = 0;
        }
    }
}

static void snowtree_names_tick(void) {
    unsigned map;
    int want;
    if (!g_snowtree_fix || !g_snowtree_name)
        return;
    map = peek32(0x99EF20u);
    want = (map && snowtree_winter()) ? 1 : 0;
    if (map == g_name_map && want == g_name_on)
        return;
    g_name_map = map;
    g_name_on = want;
    snowtree_name_write(want);
}

static void snowtree_install(void) {
    static int done;
    HMODULE lle;
    unsigned char *base;
    static const unsigned char modelb[8] = {
        0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x18, 0x56, 0x57
    };
    static const unsigned char texb[9] = {
        0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x44, 0x53, 0x56, 0x57
    };
    if (done || !g_snowtree_fix)
        return;
    lle = GetModuleHandleA("Low-Level Engine.dll");
    if (!lle)
        return;
    base = (unsigned char *)lle;
    if (!snowtree_patch(base + 0x3F59F, modelb, 8, snow_loadmodel_hook,
                        &snow_loadmodel_resume, "model"))
        done = 1;
    else if (!snowtree_patch(base + 0x58049, texb, 9, snow_loadtex_hook,
                             &snow_loadtex_resume, "tex"))
        done = 1;
    else
        done = 1;
}

unsigned edmw_live_map(void)
{
    return peek32(0x99EF20u);
}

/* vicar_swap=1 makes China, Korea and the Franks train England's Vicar.
   The offer is not the registration list at 0x8799D0 (its record vector
   stays empty). Two live tables are patched, and nothing else:
   - civ-specific rows at [0x87767C]. A slot is 0x20 bytes. The unit id
     is at +0x1C and the cached record pointer at +0x18. Prophet is row
     13: China is civ 3 (901 at +0x7C), Korea is civ 4 (928 at +0x9C).
     France's prophet slot is -1, so the Cardinal is not in this row.
   - tech nodes. The global tree is the static object at 0x99CC38
     (vtable 0x7F550C). Each player copy is [player+0xD58], cloned from
     the global at map start and restored from a save. Epoch slots are
     0x198 bytes from +8. The child map is at slot+0x44 (head at +0x48,
     count at +0x4C). A map node holds the tech id at +0x0C and the tech
     object at +0x10. That object keeps the trained unit id at
     [object+8]+0x11C and the button record pointer at object+0x28.
     Medieval priests are tech 6149/6170/6189/6208 (units 827/872/901/928,
     buttons 1499/1558/1592/1626). The command card looks the tech up in
     the player's tree and shows object+0x28.
   Missing or 0 leaves the stock priests. Object-record ids stay put. */
static int g_vicar_swap;
static int g_vicar_abilities;
static int g_vicar_live;
static void peek_str(unsigned obj, char *out, int cap);

static unsigned vicar_span_at(unsigned begin_addr, unsigned end_addr, unsigned *nrec)
{
    unsigned b, e, n;
    b = peek32(begin_addr);
    e = peek32(end_addr);
    if (!b || e <= b || ((e - b) & 3u))
        return 0;
    n = (e - b) / 4u;
    if (n < 1 || n > 4000)
        return 0;
    *nrec = n;
    return b;
}

static unsigned vicar_obj_at(unsigned index, unsigned *nrec)
{
    unsigned box, b, n;
    box = peek32(0x99E334u);
    b = vicar_span_at(box + 4, box + 8, &n);
    if (!b || index >= n)
        return 0;
    if (nrec)
        *nrec = n;
    return peek32(b + index * 4u);
}

static int vicar_write32(unsigned addr, unsigned value)
{
    DWORD old = 0;
    if (!span_ok(addr, 4))
        return 0;
    if (!VirtualProtect((void *)(uintptr_t)addr, 4, PAGE_READWRITE, &old))
        return 0;
    *(volatile unsigned *)(uintptr_t)addr = value;
    VirtualProtect((void *)(uintptr_t)addr, 4, old, &old);
    return 1;
}

static int vicar_priest_id(unsigned id)
{
    return id == 872u || id == 901u || id == 928u;
}

static void vicar_log_rec(const char *tag, unsigned rec)
{
    char name[48];
    unsigned blob, id, btn;
    name[0] = 0;
    if (!rec) {
        edmw_log_always("vicar %s rec=0\r\n", tag);
        return;
    }
    blob = rec + 4;
    id = peek32(blob + 0x74);
    btn = peek32(blob + 0x12C);
    peek_str(blob, name, (int)sizeof name);
    edmw_log_always("vicar %s rec=%08X blob=%08X id=%u btn=%u name=%s\r\n",
                    tag, rec, blob, id, btn, name[0] ? name : "-");
}

static unsigned g_vicar_b1499, g_vicar_b1558, g_vicar_b1592, g_vicar_b1626;
static int g_vicar_btn_lines;

static int vicar_nil(unsigned node)
{
    if (!span_ok(node, 0x16))
        return 1;
    return *(volatile unsigned char *)(uintptr_t)(node + 0x15) != 0;
}

/* MSVC map iterator++. head is the sentinel. A nil child stops the walk. */
static unsigned vicar_map_next(unsigned cur, unsigned head)
{
    unsigned right, left, parent;
    int guard;
    if (vicar_nil(cur))
        return head;
    right = peek32(cur + 8);
    if (!vicar_nil(right)) {
        cur = right;
        for (guard = 0; guard < 64; guard++) {
            left = peek32(cur);
            if (vicar_nil(left))
                break;
            cur = left;
        }
        return cur;
    }
    parent = peek32(cur + 4);
    for (guard = 0; guard < 64; guard++) {
        if (vicar_nil(parent))
            break;
        if (cur != peek32(parent + 8))
            break;
        cur = parent;
        parent = peek32(parent + 4);
    }
    return parent;
}

static unsigned vicar_button_id(unsigned ptr)
{
    if (!ptr)
        return 0;
    if (ptr == g_vicar_b1499)
        return 1499u;
    if (ptr == g_vicar_b1558)
        return 1558u;
    if (ptr == g_vicar_b1592)
        return 1592u;
    if (ptr == g_vicar_b1626)
        return 1626u;
    return 0;
}

static void vicar_cache_buttons(void)
{
    unsigned b, e, n;
    b = peek32(0x877654u);
    e = peek32(0x877658u);
    if (!b || e <= b || ((e - b) & 3u))
        return;
    n = (e - b) / 4u;
    if (n <= 1626u)
        return;
    g_vicar_b1499 = peek32(b + 1499u * 4u);
    g_vicar_b1558 = peek32(b + 1558u * 4u);
    g_vicar_b1592 = peek32(b + 1592u * 4u);
    g_vicar_b1626 = peek32(b + 1626u * 4u);
    edmw_log_always("vicar buttons n=%u 1499=%08X 1558=%08X 1592=%08X 1626=%08X\r\n",
                    n, g_vicar_b1499, g_vicar_b1558, g_vicar_b1592, g_vicar_b1626);
}

/* Any civ slot whose unit id is a priest becomes the Vicar. The cached
   record pointer at slot+0x18 stays as the game left it. Writing the
   English object record there makes startup call 0x438377 on that
   record and fault. */
static int vicar_patch_civ(void)
{
    unsigned begin, n = 0, ri, rec, slot, addr, id;
    int writes = 0;
    begin = vicar_span_at(0x87767Cu, 0x877680u, &n);
    if (!begin)
        return 0;
    for (ri = 0; ri < n; ri++) {
        rec = peek32(begin + ri * 4u);
        if (!span_ok(rec, 0x1A0))
            continue;
        for (slot = 0; slot < 13u; slot++) {
            addr = rec + slot * 0x20u + 0x1Cu;
            id = peek32(addr);
            if (!vicar_priest_id(id))
                continue;
            if (!vicar_write32(addr, 827u))
                continue;
            writes++;
            edmw_log_always("vicar write addr=%08X row=%u slot=%u %u -> 827\r\n",
                            addr, ri, slot, id);
        }
    }
    return writes;
}

/* Epoch 5 is Medieval. Count is trusted only when the sentinel's
   isnil byte (+0x15) is 1, the same test as 0x6CB351. */
static unsigned vicar_epoch_count(unsigned tree, unsigned epoch)
{
    unsigned slot, head, n;
    if (!ptr_ok(tree) || peek32(tree) != 0x7F550Cu || epoch >= 14u)
        return 0;
    slot = tree + 8u + epoch * 0x198u;
    head = peek32(slot + 0x48u);
    if (!span_ok(head, 0x16))
        return 0;
    if (*(volatile unsigned char *)(uintptr_t)(head + 0x15) == 0)
        return 0;
    n = peek32(slot + 0x4Cu);
    if (n > 2000u)
        return 0;
    return n;
}

/* Same links 0x67081E uses: map head at slot+0x48, key at node+0x0C
   (the tech id), tech object at node+0x10. Unit id is [object+8]+0x11C.
   Priest techs are 6149, 6170, 6189, 6208. */
static int vicar_patch_tree(unsigned tree, const char *tag, int *nodes, int *oldleft, int *now827, int *btn1499)
{
    unsigned epoch, slot, head, cur, limit, steps, key, node, inner, id, btn, bid;
    int writes = 0;
    int saw6149 = 0, saw6170 = 0, saw6189 = 0, saw6208 = 0;
    if (peek32(tree) != 0x7F550Cu)
        return 0;
    for (epoch = 0; epoch < 14u; epoch++) {
        slot = tree + 8u + epoch * 0x198u;
        head = peek32(slot + 0x48u);
        /* The sentinel's isnil byte is 1. That marks the end, not a bad head. */
        if (!span_ok(head, 0x16))
            continue;
        cur = peek32(head);
        if (!cur || cur == head)
            continue;
        limit = peek32(slot + 0x4Cu);
        if (limit == 0 || limit > 2000u)
            limit = 2000u;
        for (steps = 0; steps < limit && cur && cur != head; steps++) {
            if (vicar_nil(cur))
                break;
            key = peek32(cur + 0x0Cu);
            if (key == 6149u)
                saw6149 = 1;
            else if (key == 6170u)
                saw6170 = 1;
            else if (key == 6189u)
                saw6189 = 1;
            else if (key == 6208u)
                saw6208 = 1;
            node = peek32(cur + 0x10u);
            if (span_ok(node, 0x2C)) {
                inner = peek32(node + 8u);
                if (span_ok(inner, 0x120u)) {
                    id = peek32(inner + 0x11Cu);
                    btn = peek32(node + 0x28u);
                    bid = vicar_button_id(btn);
                    if (nodes)
                        (*nodes)++;
                    if (id == 827u && now827)
                        (*now827)++;
                    if (vicar_priest_id(id) && oldleft)
                        (*oldleft)++;
                    if (bid == 1499u && btn1499)
                        (*btn1499)++;
                    if (vicar_priest_id(id) && vicar_write32(inner + 0x11Cu, 827u)) {
                        writes++;
                        edmw_log_always(
                            "vicar write addr=%08X tech=%u %s unit %u -> 827\r\n",
                            inner + 0x11Cu, key, tag, id);
                    }
                    if ((btn == g_vicar_b1558 || btn == g_vicar_b1592 || btn == g_vicar_b1626) &&
                        g_vicar_b1499 && vicar_write32(node + 0x28u, g_vicar_b1499)) {
                        writes++;
                        edmw_log_always(
                            "vicar write addr=%08X tech=%u %s btn %u -> 1499 ptr %08X -> %08X\r\n",
                            node + 0x28u, key, tag, bid, btn, g_vicar_b1499);
                    }
                }
            }
            cur = vicar_map_next(cur, head);
        }
    }
    if (saw6149 || saw6170 || saw6189 || saw6208)
        edmw_log_always("vicar priests %s 6149=%d 6170=%d 6189=%d 6208=%d\r\n",
                        tag, saw6149, saw6170, saw6189, saw6208);
    return writes;
}

/* 0x5CD7BE stores the clone at player+0xD58. 0x773A3E and 0x771BD5
   both read that pointer. Log every new copy, and any later copy
   that still needed a write. */
static unsigned g_vicar_seen_tree[16];

static int vicar_patch_players(int force_log)
{
    unsigned i, player, tech, civ;
    int nodes, oldleft, now827, btn1499, changed, nplayers = 0;
    for (i = 0; i < 16u; i++) {
        player = peek32(0x99EED8u + i * 4u);
        if (!ptr_ok(player))
            continue;
        tech = peek32(player + 0xD58u);
        if (!tech || tech == g_vicar_seen_tree[i]) {
            if (!force_log || !tech)
                continue;
        }
        nodes = 0;
        oldleft = 0;
        now827 = 0;
        btn1499 = 0;
        changed = vicar_patch_tree(tech, "player", &nodes, &oldleft, &now827, &btn1499);
        if (peek32(tech) != 0x7F550Cu && vicar_epoch_count(tech, 5u) == 0 && !changed)
            continue;
        if (!changed && tech == g_vicar_seen_tree[i] && !force_log)
            continue;
        if (changed || tech != g_vicar_seen_tree[i]) {
            civ = peek32(tech + 0x16D4u);
            edmw_log_always(
                "vicar player i=%u civ=%u tree=%08X vt=%08X changed=%d nodes=%d old=%d\r\n",
                i, civ, tech, peek32(tech), changed, nodes, oldleft);
            nplayers++;
        }
        g_vicar_seen_tree[i] = tech;
    }
    return nplayers;
}

/* 0x773A3E places one tech's button on the command card. The argument
   is the tech id. Priest and temple techs are logged with the local
   player's civ and the unit id that tech now trains. */
void vicar_note_tech(unsigned tech)
{
    unsigned idx, player, tree, civ, epoch, slot, head, cur, limit, steps;
    unsigned node, inner, id, btn, bid;
    if (!g_vicar_swap || !g_vicar_live || g_vicar_btn_lines >= 40)
        return;
    if (tech != 6149u && tech != 6170u && tech != 6189u && tech != 6208u &&
        tech != 6144u && tech != 6164u && tech != 6202u)
        return;
    idx = peek32(0x99FC68u);
    player = idx < 16u ? peek32(0x99EED8u + idx * 4u) : 0;
    tree = player ? peek32(player + 0xD58u) : 0;
    civ = peek32(tree + 0x16D4u);
    id = 0;
    bid = 0;
    node = 0;
    if (peek32(tree) == 0x7F550Cu && tech >= 1000u) {
        epoch = tech / 1000u - 1u;
        if (epoch < 14u) {
            slot = tree + 8u + epoch * 0x198u;
            head = peek32(slot + 0x48u);
            cur = head ? peek32(head) : 0;
            limit = peek32(slot + 0x4Cu);
            if (limit == 0 || limit > 2000u)
                limit = 2000u;
            for (steps = 0; head && steps < limit && cur && cur != head; steps++) {
                if (vicar_nil(cur))
                    break;
                if (peek32(cur + 0x0Cu) == tech) {
                    node = peek32(cur + 0x10u);
                    break;
                }
                cur = vicar_map_next(cur, head);
            }
        }
    }
    if (span_ok(node, 0x2C)) {
        inner = peek32(node + 8u);
        if (span_ok(inner, 0x120u))
            id = peek32(inner + 0x11Cu);
        btn = peek32(node + 0x28u);
        bid = vicar_button_id(btn);
    }
    g_vicar_btn_lines++;
    edmw_log_always("vicar btn player=%u civ=%u tech=%u unit=%u button=%u node=%08X\r\n",
                    idx, civ, tech, id, bid, node);
}

void *vicar_card_back;
__attribute__((naked)) static void vicar_card_hook(void) {
    __asm__ __volatile__(
        "pushal\n\t"
        "pushl 36(%esp)\n\t"
        "call _vicar_note_tech\n\t"
        "addl $4, %esp\n\t"
        "popal\n\t"
        "movl 0x99FC68, %eax\n\t"
        "jmp *vicar_card_back\n\t");
}

/* A menu can leave 0x99EF20 set. A match also has a player whose tech
   copy at +0xD58 has vtable 0x7F550C and a non-empty epoch map. */
static int vicar_match_ready(void)
{
    unsigned map, w, cells, i, player, tech;
    map = peek32(0x99EF20u);
    if (!ptr_ok(map))
        return 0;
    w = peek32(map + 0xFCu);
    cells = peek32(map + 0x138u);
    if (w < 8u || w > 512u || !ptr_ok(cells))
        return 0;
    for (i = 0; i < 8u; i++) {
        player = peek32(0x99EED8u + i * 4u);
        if (!ptr_ok(player))
            continue;
        tech = peek32(player + 0xD58u);
        if (peek32(tech) == 0x7F550Cu && vicar_epoch_count(tech, 5u) > 0)
            return 1;
    }
    return 0;
}

static void vicar_swap_tick(void)
{
    static int announced, held, map_ticks;
    static unsigned last_map;
    unsigned map, vt, e5;
    int nodes, oldleft, now827, btn1499, changed, i;
    if (!g_vicar_swap)
        return;
    if (!announced) {
        announced = 1;
        edmw_log_always("vicar state swap=1\r\n");
    }
    if (!vicar_match_ready()) {
        held = 0;
        g_vicar_live = 0;
        return;
    }
    if (held < 30) {
        held++;
        return;
    }
    g_vicar_live = 1;
    map = peek32(0x99EF20u);
    if (map != last_map) {
        last_map = map;
        map_ticks = 0;
        for (i = 0; i < 16; i++)
            g_vicar_seen_tree[i] = 0;
        edmw_log_always("vicar state map=%08X\r\n", map);
    }
    map_ticks++;
    if (map_ticks != 1 && map_ticks != 60 && map_ticks != 180 && (map_ticks % 120) != 0)
        return;
    if (!g_vicar_b1499)
        vicar_cache_buttons();
    vicar_patch_civ();
    vt = peek32(0x99CC38u);
    e5 = vicar_epoch_count(0x99CC38u, 5u);
    nodes = 0;
    oldleft = 0;
    now827 = 0;
    btn1499 = 0;
    changed = vicar_patch_tree(0x99CC38u, "global", &nodes, &oldleft, &now827, &btn1499);
    if (map_ticks == 1 || changed)
        edmw_log_always(
            "vicar global vt=%08X e5=%u changed=%d nodes=%d old=%d now827=%d btn1499=%d\r\n",
            vt, e5, changed, nodes, oldleft, now827, btn1499);
    vicar_patch_players(map_ticks == 1 || map_ticks == 180);
    if (map_ticks == 1 || map_ticks == 180) {
        unsigned begin, n = 0, rec, s3, s4;
        begin = vicar_span_at(0x87767Cu, 0x877680u, &n);
        rec = (begin && n > 13u) ? peek32(begin + 13u * 4u) : 0;
        s3 = rec ? peek32(rec + 0x7Cu) : 0;
        s4 = rec ? peek32(rec + 0x9Cu) : 0;
        edmw_log_always("vicar recheck map=%08X tick=%d slot3=%u slot4=%u e5=%u\r\n",
                        map, map_ticks, s3, s4, e5);
    }
}

/* vicar_abilities=1 copies the Vicar's gameplay numbers onto the Franks'
   Cardinal (872), China's Sorcerer (901) and Korea's Monk (928). Names,
   models, icons, buttons, sounds and the unit id stay theirs.
   The database builder at 0x708908 is the one call of the type-object
   constructor. It reads each blob, then stores the live type at
   [id*4+0x9D1BF8] (id from blob+0x74 into object+0x1AC). Ability slots
   are nine inline dwords, blob 0x170..0x190, copied by that constructor
   into the type's own array at +0x80. Match start then clones a stat
   block per player from that type: 0x5CD743, vector at player+0xAC4,
   element begin at +4, built by 0x71195B. Patching the blob before
   0x708908 fills the type and, later, those player blocks. The EndScene
   pass writes the type and the player blocks only where a value is still
   the old one, which is the path if the builder already ran. */
static const unsigned k_vicar_src = 827u;
static const unsigned k_vicar_dst[3] = {872u, 901u, 928u};

enum {
    VF_DWORD = 0,
    VF_BYTE = 1,
    VF_OWN = 2,
    VF_SCALED = 3,
    VF_BLOB = 4
};

struct VicarField {
    unsigned blob;
    unsigned dest;
    unsigned kind;
};

static const struct VicarField k_vicar_fields[] = {
    {0x078, 0x254, VF_DWORD},
    {0x08C, 0x204, VF_DWORD},
    {0x0A8, 0x188, VF_DWORD},
    {0x0B8, 0x128, VF_DWORD},
    {0x0E4, 0x1BC, VF_DWORD},
    {0x0EC, 0x0F8, VF_DWORD},
    {0x124, 0x1A8, VF_DWORD},
    {0x170, 0x080, VF_DWORD},
    {0x174, 0x084, VF_DWORD},
    {0x178, 0x088, VF_DWORD},
    {0x17C, 0x08C, VF_DWORD},
    {0x180, 0x090, VF_DWORD},
    {0x184, 0x094, VF_DWORD},
    {0x188, 0x098, VF_DWORD},
    {0x18C, 0x09C, VF_DWORD},
    {0x190, 0x0A0, VF_DWORD},
    {0x1B0, 0x24C, VF_DWORD},
    {0x1E4, 0x26C, VF_DWORD},
    {0x224, 0x31D, VF_BYTE},
    {0x248, 0x150, VF_SCALED},
    {0x2D8, 0x184, VF_DWORD},
    {0x31C, 0x2E4, VF_DWORD},
    {0x35C, 0x2DC, VF_DWORD},
    {0x37C, 0x238, VF_DWORD},
    {0x394, 0x278, VF_DWORD},
    {0x398, 0x274, VF_DWORD},
    {0x39C, 0x000, VF_BLOB},
    {0x3A0, 0x2E0, VF_DWORD},
    {0x3A4, 0x170, VF_DWORD},
    {0x3A8, 0x16C, VF_DWORD},
    {0x3AC, 0x168, VF_DWORD},
    {0x3B8, 0x313, VF_BYTE},
    {0x448, 0x000, VF_OWN},
    {0x454, 0x000, VF_OWN},
    {0x460, 0x000, VF_OWN},
    {0x464, 0x000, VF_OWN},
    {0x468, 0x000, VF_OWN},
};

/* Player-stat offsets filled from a def field we change. 0x71195B. */
static const unsigned k_vicar_stat[] = {
    0x184, 0x178, 0x0D8, 0x190, 0x14C, 0x16C
};

static int vicar_write8(unsigned addr, unsigned value)
{
    DWORD old = 0;
    if (!span_ok(addr, 1))
        return 0;
    if (!VirtualProtect((void *)(uintptr_t)addr, 1, PAGE_READWRITE, &old))
        return 0;
    *(volatile unsigned char *)(uintptr_t)addr = (unsigned char)value;
    VirtualProtect((void *)(uintptr_t)addr, 1, old, &old);
    return 1;
}

static int vicar_abil_blob_rec(unsigned id, unsigned *rec_out)
{
    unsigned rec;
    rec = vicar_obj_at(id, 0);
    if (!span_ok(rec, 0x800u))
        return 0;
    if (peek32(rec + 4u + 0x74u) != id)
        return 0;
    *rec_out = rec;
    return 1;
}

static unsigned vicar_abil_type(unsigned id)
{
    unsigned obj;
    if (id >= 0x801u)
        return 0;
    obj = peek32(0x9D1BF8u + id * 4u);
    if (!span_ok(obj, 0x348u))
        return 0;
    if (peek32(obj + 0x1ACu) != id)
        return 0;
    return obj;
}

static void vicar_abil_log(unsigned id, unsigned off, unsigned oldv, unsigned newv,
                           int *copied)
{
    edmw_log_always("vicar abil id=%u off=%03X %08X -> %08X\r\n",
                    id, off, oldv, newv);
    if (copied)
        (*copied)++;
}

void vicar_abil_on_db(void)
{
    unsigned src = 0, dst = 0, i, f, nfound = 0;
    int copied = 0, skipped = 0;
    static int done = 0;
    if (!g_vicar_abilities || done)
        return;
    done = 1;
    if (vicar_abil_blob_rec(k_vicar_src, &src))
        nfound++;
    for (i = 0; i < 3u; i++) {
        if (vicar_abil_blob_rec(k_vicar_dst[i], &dst))
            nfound++;
    }
    edmw_log_always("vicar abil found records=%u\r\n", nfound);
    if (!src) {
        edmw_log_always("vicar abil records=%u copied=0 skipped=0\r\n", nfound);
        return;
    }
    for (i = 0; i < 3u; i++) {
        unsigned blob_s, blob_d, id;
        if (!vicar_abil_blob_rec(k_vicar_dst[i], &dst))
            continue;
        id = k_vicar_dst[i];
        blob_s = src + 4u;
        blob_d = dst + 4u;
        for (f = 0; f < sizeof k_vicar_fields / sizeof k_vicar_fields[0]; f++) {
            unsigned off = k_vicar_fields[f].blob;
            unsigned oldv = peek32(blob_d + off);
            unsigned newv = peek32(blob_s + off);
            if (oldv == newv) {
                skipped++;
                continue;
            }
            if (!vicar_write32(blob_d + off, newv)) {
                skipped++;
                continue;
            }
            vicar_abil_log(id, off, oldv, newv, &copied);
        }
    }
    edmw_log_always("vicar abil records=%u copied=%d skipped=%d\r\n",
                    nfound, copied, skipped);
}

void *vicar_abil_db_back;
__attribute__((naked)) static void vicar_abil_db_hook(void) {
    __asm__ __volatile__(
        "pushal\n\t"
        "call _vicar_abil_on_db\n\t"
        "popal\n\t"
        "pushl %ebp\n\t"
        "movl %esp, %ebp\n\t"
        "subl $0xB0, %esp\n\t"
        "jmp *vicar_abil_db_back\n\t");
}

void vicar_abil_on_unit(unsigned obj)
{
    unsigned def, id, player, tech, civ, i, slot;
    static int lines = 0;
    if (!g_vicar_abilities || lines >= 48)
        return;
    if (!span_ok(obj, 0x70u))
        return;
    def = peek32(obj + 0x64u);
    if (!span_ok(def, 0x1B0u))
        return;
    id = peek32(def + 0x1ACu);
    if (id != 827u && id != 872u && id != 901u && id != 928u)
        return;
    player = peek32(obj + 0x18u);
    slot = 99u;
    for (i = 0; i < 16u; i++) {
        if (player && peek32(0x99EED8u + i * 4u) == player) {
            slot = i;
            break;
        }
    }
    tech = player ? peek32(player + 0xD58u) : 0;
    civ = (span_ok(tech, 0x16D8u) && peek32(tech) == 0x7F550Cu)
              ? peek32(tech + 0x16D4u) : 0;
    lines++;
    edmw_log_always("vicar train player=%u civ=%u unit=%u\r\n", slot, civ, id);
}

void *vicar_abil_unit_back;
__attribute__((naked)) static void vicar_abil_unit_hook(void) {
    __asm__ __volatile__(
        "pushal\n\t"
        "pushl %esi\n\t"
        "call _vicar_abil_on_unit\n\t"
        "addl $4, %esp\n\t"
        "popal\n\t"
        "movl %ebx, 0x94(%esi)\n\t"
        "jmp *vicar_abil_unit_back\n\t");
}

static unsigned vicar_abil_own(unsigned type, unsigned blob_off)
{
    unsigned buf;
    if (blob_off < 0x3DCu || blob_off >= 0x470u)
        return 0;
    buf = peek32(type + 0xD8u);
    if (!span_ok(buf, 0x94u))
        return 0;
    return buf + (blob_off - 0x3DCu);
}

static void vicar_abil_runtime(void)
{
    unsigned src, dst, i, f, nfound;
    int copied = 0, skipped = 0;
    static int done = 0;
    if (done)
        return;
    src = vicar_abil_type(k_vicar_src);
    if (!src)
        return;
    nfound = 1;
    for (i = 0; i < 3u; i++) {
        if (!vicar_abil_type(k_vicar_dst[i]))
            return;
        nfound++;
    }
    done = 1;
    edmw_log_always("vicar abil runtime found records=%u\r\n", nfound);
    for (i = 0; i < 3u; i++) {
        unsigned id = k_vicar_dst[i];
        dst = vicar_abil_type(id);
        if (!dst)
            continue;
        if (id == 901u && peek32(dst) == 0x7F70CCu && peek32(src) == 0x7F6FACu) {
            unsigned oldv = peek32(dst);
            if (vicar_write32(dst, 0x7F6FACu))
                vicar_abil_log(id, 0, oldv, 0x7F6FACu, &copied);
        }
        if ((peek32(dst + 0x33Eu) & 0xFFu) != (peek32(src + 0x33Eu) & 0xFFu)) {
            unsigned oldv = peek32(dst + 0x33Eu) & 0xFFu;
            unsigned newv = peek32(src + 0x33Eu) & 0xFFu;
            if (vicar_write8(dst + 0x33Eu, newv))
                vicar_abil_log(id, 0x33E, oldv, newv, &copied);
            else
                skipped++;
        } else {
            skipped++;
        }
        for (f = 0; f < sizeof k_vicar_fields / sizeof k_vicar_fields[0]; f++) {
            const struct VicarField *field = &k_vicar_fields[f];
            unsigned addr_s, addr_d, oldv, newv;
            if (field->kind == VF_BLOB) {
                skipped++;
                continue;
            }
            if (field->kind == VF_OWN) {
                addr_s = vicar_abil_own(src, field->blob);
                addr_d = vicar_abil_own(dst, field->blob);
                if (!addr_s || !addr_d || addr_s == addr_d) {
                    skipped++;
                    continue;
                }
            } else if (field->kind == VF_BYTE) {
                addr_s = src + field->dest;
                addr_d = dst + field->dest;
            } else {
                addr_s = src + field->dest;
                addr_d = dst + field->dest;
            }
            if (field->kind == VF_BYTE) {
                oldv = peek32(addr_d) & 0xFFu;
                newv = peek32(addr_s) & 0xFFu;
                if (oldv == newv) {
                    skipped++;
                    continue;
                }
                if (!vicar_write8(addr_d, newv)) {
                    skipped++;
                    continue;
                }
            } else {
                oldv = peek32(addr_d);
                newv = peek32(addr_s);
                if (oldv == newv) {
                    skipped++;
                    continue;
                }
                if (!vicar_write32(addr_d, newv)) {
                    skipped++;
                    continue;
                }
            }
            vicar_abil_log(id, field->kind == VF_OWN ? field->blob : field->dest,
                           oldv, newv, &copied);
        }
    }
    edmw_log_always("vicar abil runtime records=%u copied=%d skipped=%d\r\n",
                    nfound, copied, skipped);
}

static unsigned vicar_abil_stat(unsigned player, unsigned id)
{
    unsigned begin, stat, def;
    if (!span_ok(player, 0xAD0u))
        return 0;
    begin = peek32(player + 0xAC4u + 4u);
    if (!ptr_ok(begin))
        return 0;
    stat = peek32(begin + id * 4u);
    if (!span_ok(stat, 0x1C0u))
        return 0;
    def = peek32(stat + 0xB4u);
    if (!span_ok(def, 0x1B0u) || peek32(def + 0x1ACu) != id)
        return 0;
    return stat;
}

static void vicar_abil_players(void)
{
    unsigned map, i, d, f, src, dst, nfound = 0;
    int copied = 0, skipped = 0;
    static unsigned last_map;
    static int logged_map;
    if (!vicar_match_ready())
        return;
    map = peek32(0x99EF20u);
    if (map == last_map && logged_map)
        return;
    src = 0;
    for (i = 0; i < 8u; i++) {
        unsigned player = peek32(0x99EED8u + i * 4u);
        unsigned stat = vicar_abil_stat(player, k_vicar_src);
        if (stat) {
            src = stat;
            break;
        }
    }
    if (!src)
        return;
    for (i = 0; i < 8u; i++) {
        unsigned player = peek32(0x99EED8u + i * 4u);
        if (!player)
            continue;
        for (d = 0; d < 3u; d++) {
            if (vicar_abil_stat(player, k_vicar_dst[d]))
                nfound++;
        }
    }
    if (!nfound)
        return;
    edmw_log_always("vicar abil player found records=%u\r\n", nfound);
    for (i = 0; i < 8u; i++) {
        unsigned player = peek32(0x99EED8u + i * 4u);
        if (!player)
            continue;
        for (d = 0; d < 3u; d++) {
            unsigned id = k_vicar_dst[d];
            dst = vicar_abil_stat(player, id);
            if (!dst)
                continue;
            for (f = 0; f < sizeof k_vicar_stat / sizeof k_vicar_stat[0]; f++) {
                unsigned off = k_vicar_stat[f];
                unsigned oldv = peek32(dst + off);
                unsigned newv = peek32(src + off);
                if (oldv == newv) {
                    skipped++;
                    continue;
                }
                if (!vicar_write32(dst + off, newv)) {
                    skipped++;
                    continue;
                }
                vicar_abil_log(id, off, oldv, newv, &copied);
            }
        }
    }
    edmw_log_always("vicar abil player records=%u copied=%d skipped=%d\r\n",
                    nfound, copied, skipped);
    last_map = map;
    logged_map = 1;
}

static void vicar_abil_tick(void)
{
    if (!g_vicar_abilities)
        return;
    vicar_abil_runtime();
    vicar_abil_players();
}

static void peek_str(unsigned obj, char *out, int cap)
{
    int i, n = 0;
    out[0] = 0;
    if (!ptr_ok(obj) || cap < 2)
        return;
    for (i = 0; i < 96 && n < cap - 1; i++) {
        unsigned char c;
        if (!ptr_ok(obj + (unsigned)i))
            break;
        c = *(volatile unsigned char *)(uintptr_t)(obj + (unsigned)i);
        if (c >= 32 && c < 127) {
            out[n++] = (char)c;
        } else if (n >= 4) {
            break;
        } else {
            n = 0;
        }
    }
    out[n] = 0;
}

/* 0x168F60 reads [arg2+4]. The load crash is arg2 == NULL, a missing
   list entry. Skip the call. The only caller ignores the return.
   self is ecx. listobj is the first stack argument (the object whose
   vector at +0x154 was indexed). retaddr is the caller. */
void crash_load_note(unsigned self, unsigned listobj, unsigned retaddr) {
    static int n = 0;
    char sself[48], slist[48];
    unsigned begin, end, slot;
    if (n >= 32)
        return;
    n++;
    peek_str(self, sself, (int)sizeof sself);
    peek_str(listobj, slist, (int)sizeof slist);
    begin = peek32(listobj + 0x158);
    end = peek32(listobj + 0x15c);
    slot = peek32(begin);
    edmw_log_always("loadskip n=%d self=%08X vt=%08X list=%08X lvt=%08X begin=%08X end=%08X slot0=%08X ret=%08X selfs=%s lists=%s\r\n",
        n, self, peek32(self), listobj, peek32(listobj), begin, end, slot, retaddr,
        sself[0] ? sself : "-", slist[0] ? slist : "-");
    {
        char mod[96];
        edmw_objlog_mod(retaddr, mod, (int)sizeof mod);
        edmw_objlog_line("crash load_null n=%d self=%08X list=%08X ret=%s\r\n", n, self, listobj, mod);
    }
}

__attribute__((naked)) static void crash_load_hook(void) {
    __asm__ __volatile__(
        "movl 8(%esp), %eax\n\t"
        "testl %eax, %eax\n\t"
        "jz 1f\n\t"
        "movl 4(%eax), %eax\n\t"
        "pushl $0x568F67\n\t"
        "ret\n\t"
        "1:\n\t"
        /* pushal is 32 bytes. Saved ecx is at 4(%esp), the real return
           address at 32(%esp), arg1 at 36(%esp). Clean only the three
           cdecl args. addl $16 also drops the return address and ret
           then jumps into the list object. */
        "pushal\n\t"
        "pushl 32(%esp)\n\t"
        "pushl 40(%esp)\n\t"
        "pushl 12(%esp)\n\t"
        "call _crash_load_note\n\t"
        "addl $12, %esp\n\t"
        "popal\n\t"
        "ret $0x10\n\t");
}

/* 0x342C17 reads the vtable of a null entry in the boot object's list.
   container is esi. The vector sits at esi+0x1e4 (begin at +0x1e8). */
void crash_boot_note(unsigned container, unsigned index, unsigned retaddr) {
    static int n = 0;
    char text[48];
    unsigned begin, end;
    if (n >= 32)
        return;
    n++;
    peek_str(container, text, (int)sizeof text);
    begin = peek32(container + 0x1e8);
    end = peek32(container + 0x1ec);
    edmw_log_always("bootskip n=%d obj=%08X vt=%08X idx=%u begin=%08X end=%08X ret=%08X s=%s\r\n",
        n, container, peek32(container), index, begin, end, retaddr,
        text[0] ? text : "-");
    {
        char mod[96];
        edmw_objlog_mod(retaddr, mod, (int)sizeof mod);
        edmw_objlog_line("crash boot_null n=%d obj=%08X idx=%u ret=%s\r\n", n, container, index, mod);
    }
}

__attribute__((naked)) static void crash_boot_hook(void) {
    __asm__ __volatile__(
        "movl (%eax), %eax\n\t"
        "testl %eax, %eax\n\t"
        "jz 1f\n\t"
        "movl (%eax), %edx\n\t"
        "pushl %edi\n\t"
        "pushl $0x742C1A\n\t"
        "ret\n\t"
        "1:\n\t"
        "pushl 4(%ebp)\n\t"
        "pushl -4(%ebp)\n\t"
        "pushl %esi\n\t"
        "call _crash_boot_note\n\t"
        "addl $12, %esp\n\t"
        "pushl $0x742C2B\n\t"
        "ret\n\t");
}

static void patch_crash_boot_null(void) {
    unsigned char *site = (unsigned char *)0x742C15;
    const unsigned char expect[5] = {0x8B, 0x00, 0x8B, 0x10, 0x57};
    DWORD old = 0;
    if (memcmp(site, expect, 5) != 0) {
        edmw_log_always("crash boot null bytes differ\r\n");
        return;
    }
    if (!VirtualProtect(site, 5, PAGE_EXECUTE_READWRITE, &old))
        return;
    site[0] = 0xE9;
    *(int *)(site + 1) = (int)((unsigned char *)crash_boot_hook - (site + 5));
    VirtualProtect(site, 5, old, &old);
    FlushInstructionCache(GetCurrentProcess(), site, 5);
    edmw_log_always("crash boot null on\r\n");
}

static int g_flat2 = 0;

int edmw_flat2(void) { return g_flat2; }

/* Element 0 of the vector at EEROUnit+0x154. The camera writes byte +0x20.
   A created object is RTSUnitReflectionTechnique (vt 0x7EE394, id 0x4C) or
   an earlier technique such as GETerrainTechnique (vt 0x7EDBCC). */
void flat2_note_slot(unsigned unit, unsigned elem) {
    static int n = 0;
    unsigned vt = 0, id = 0, fl = 0;
    if (!g_flat2 || n >= 6)
        return;
    n++;
    if (elem) {
        vt = peek32(elem);
        id = peek32(elem + 4);
        fl = peek32(elem + 0x20) & 0xffu;
    }
    edmw_log_always("slot n=%d unit=%08X uvt=%08X elem=%08X evt=%08X id=%08X fl=%02X\r\n",
        n, unit, peek32(unit), elem, vt, id, fl);
}

void flat2_note_mat(unsigned en, unsigned stage) {
    static int n = 0;
    if (!g_flat2)
        return;
    if (n >= 12 && en != 13 && en != 14)
        return;
    if (n >= 24)
        return;
    n++;
    edmw_log_always("mat n=%d enum=%u stage=%u\r\n", n, en, stage);
}

void *flat2_drop_back = 0;

void flat2_note_drop(unsigned mat, unsigned id, unsigned passid) {
    static int n = 0;
    if (!g_flat2 || n >= 8)
        return;
    n++;
    edmw_log_always("drop n=%d mat=%08X id=%08X pass=%08X\r\n", n, mat, id, passid);
}

__attribute__((naked)) static void flat2_drop_hook(void) {
    __asm__ __volatile__(
        "pushal\n\t"
        "pushl 0x298(%eax)\n\t"
        "pushl %ecx\n\t"
        "pushl %esi\n\t"
        "call _flat2_note_drop\n\t"
        "addl $12, %esp\n\t"
        "popal\n\t"
        "xorl %esi, %esi\n\t"
        "movl %esi, 8(%ebp)\n\t"
        "jmp *flat2_drop_back\n\t");
}

void flat2_note_q75(unsigned v) {
    static int n = 0;
    if (!g_flat2 || n >= 4)
        return;
    n++;
    edmw_log_always("q75 n=%d ret=%u\r\n", n, v);
}

/* Replaces the call at 0x52B28D. The jmp does not push a return address,
   so this stub pushes 0x52B292 and then enters 0x568F60. */
__attribute__((naked)) static void flat2_slot_hook(void) {
    __asm__ __volatile__(
        "pushl $0x52B292\n\t"
        "pushal\n\t"
        "pushl 40(%esp)\n\t"
        "pushl 36(%esp)\n\t"
        "call _flat2_note_slot\n\t"
        "addl $8, %esp\n\t"
        "popal\n\t"
        "pushl $0x568F60\n\t"
        "ret\n\t");
}

void *flat2_mat_back = 0;

__attribute__((naked)) static void flat2_mat_hook(void) {
    __asm__ __volatile__(
        "movl (%esi), %eax\n\t"
        "pushal\n\t"
        "pushl -4(%ebp)\n\t"
        "pushl %eax\n\t"
        "call _flat2_note_mat\n\t"
        "addl $8, %esp\n\t"
        "popal\n\t"
        "movl (%esi), %eax\n\t"
        "cmpl $0x13, %eax\n\t"
        "jmp *_flat2_mat_back\n\t");
}

__attribute__((naked)) static void flat2_q75_hook(void) {
    __asm__ __volatile__(
        "movl -12(%ebp), %eax\n\t"
        "pushal\n\t"
        "pushl %eax\n\t"
        "call _flat2_note_q75\n\t"
        "addl $4, %esp\n\t"
        "popal\n\t"
        "movl -12(%ebp), %eax\n\t"
        "leave\n\t"
        "ret\n\t");
}

static void flat2_install_fixed(void) {
    unsigned char *slot = (unsigned char *)0x52B28D;
    const unsigned char sexpect[5] = {0xE8, 0xCE, 0xDC, 0x03, 0x00};
    DWORD old = 0;
    if (memcmp(slot, sexpect, 5) == 0 &&
        VirtualProtect(slot, 5, PAGE_EXECUTE_READWRITE, &old)) {
        slot[0] = 0xE9;
        *(int *)(slot + 1) = (int)((unsigned char *)flat2_slot_hook - (slot + 5));
        VirtualProtect(slot, 5, old, &old);
        FlushInstructionCache(GetCurrentProcess(), slot, 5);
        edmw_log_always("flat2 slot log on\r\n");
    } else {
        edmw_log_always("flat2 slot bytes differ\r\n");
    }
    if (g_orig) {
        unsigned char *mat = (unsigned char *)g_orig + 0x2A369;
        const unsigned char mexpect[5] = {0x8B, 0x06, 0x83, 0xF8, 0x13};
        if (memcmp(mat, mexpect, 5) == 0 &&
            VirtualProtect(mat, 5, PAGE_EXECUTE_READWRITE, &old)) {
            flat2_mat_back = mat + 5;
            mat[0] = 0xE9;
            *(int *)(mat + 1) = (int)((unsigned char *)flat2_mat_hook - (mat + 5));
            VirtualProtect(mat, 5, old, &old);
            FlushInstructionCache(GetCurrentProcess(), mat, 5);
            edmw_log_always("flat2 mat log on\r\n");
        } else {
            edmw_log_always("flat2 mat bytes differ\r\n");
        }
        {
            unsigned char *drop = (unsigned char *)g_orig + 0x2A27E;
            const unsigned char dexpect[5] = {0x33, 0xF6, 0x89, 0x75, 0x08};
            if (memcmp(drop, dexpect, 5) == 0 &&
                VirtualProtect(drop, 5, PAGE_EXECUTE_READWRITE, &old)) {
                flat2_drop_back = drop + 5;
                drop[0] = 0xE9;
                *(int *)(drop + 1) = (int)((unsigned char *)flat2_drop_hook - (drop + 5));
                VirtualProtect(drop, 5, old, &old);
                FlushInstructionCache(GetCurrentProcess(), drop, 5);
                edmw_log_always("flat2 drop log on\r\n");
            } else {
                edmw_log_always("flat2 drop bytes differ\r\n");
            }
        }
    }
}

void edmw_flat2_arm(void) {
    static int armed = 0;
    HMODULE lle;
    unsigned char *site;
    const unsigned char expect[5] = {0x8B, 0x45, 0xF4, 0xC9, 0xC3};
    DWORD old = 0;
    if (!g_flat2 || armed)
        return;
    lle = GetModuleHandleA("Low-Level Engine.dll");
    if (!lle)
        return;
    site = (unsigned char *)lle + 0x5F6BE;
    if (memcmp(site, expect, 5) != 0) {
        edmw_log_always("flat2 q75 bytes differ\r\n");
        armed = 1;
        return;
    }
    if (!VirtualProtect(site, 5, PAGE_EXECUTE_READWRITE, &old))
        return;
    site[0] = 0xE9;
    *(int *)(site + 1) = (int)((unsigned char *)flat2_q75_hook - (site + 5));
    VirtualProtect(site, 5, old, &old);
    FlushInstructionCache(GetCurrentProcess(), site, 5);
    armed = 1;
    edmw_log_always("flat2 q75 log on\r\n");
}

void crash_cam_note(unsigned slot) {
    static int n = 0;
    if (n >= 8)
        return;
    n++;
    edmw_log_always("camnull n=%d slot=%08X val=%08X\r\n", n, slot, peek32(slot));
    if (!ptr_ok(slot))
        edmw_objlog_line("crash cam_null n=%d slot=%08X val=unavailable\r\n", n, slot);
    else
        edmw_objlog_line("crash cam_null n=%d slot=%08X val=%08X\r\n", n, slot, peek32(slot));
}

/* 0x53F082 loads element 0 and writes byte +0x20. A null element is the
   camera crash. Skip the write and continue at 0x53F088. */
__attribute__((naked)) static void crash_cam_hook(void) {
    __asm__ __volatile__(
        "movl (%eax), %ecx\n\t"
        "testl %ecx, %ecx\n\t"
        "jz 1f\n\t"
        "movb $1, 0x20(%ecx)\n\t"
        "pushl $0x53F088\n\t"
        "ret\n\t"
        "1:\n\t"
        "pushal\n\t"
        "pushl %eax\n\t"
        "call _crash_cam_note\n\t"
        "addl $4, %esp\n\t"
        "popal\n\t"
        /* 0x53F088 reads the same null again at 0x53F0BF and 0x53F113. */
        "pushl $0x53F117\n\t"
        "ret\n\t");
}

static void patch_crash_cam_null(void) {
    unsigned char *site = (unsigned char *)0x53F082;
    const unsigned char expect[6] = {0x8B, 0x00, 0xC6, 0x40, 0x20, 0x01};
    DWORD old = 0;
    if (memcmp(site, expect, 6) != 0) {
        edmw_log_always("crash cam null bytes differ\r\n");
        return;
    }
    if (!VirtualProtect(site, 6, PAGE_EXECUTE_READWRITE, &old))
        return;
    site[0] = 0xE9;
    *(int *)(site + 1) = (int)((unsigned char *)crash_cam_hook - (site + 5));
    site[5] = 0x90;
    VirtualProtect(site, 6, old, &old);
    FlushInstructionCache(GetCurrentProcess(), site, 6);
    edmw_log_always("crash cam null on\r\n");
}

static void patch_crash_load_null(void) {
    unsigned char *site = (unsigned char *)0x568F60;
    const unsigned char expect[7] = {0x8B, 0x44, 0x24, 0x08, 0x8B, 0x40, 0x04};
    DWORD old = 0;
    if (memcmp(site, expect, 7) != 0) {
        edmw_log_always("crash load null bytes differ\r\n");
        return;
    }
    if (!VirtualProtect(site, 7, PAGE_EXECUTE_READWRITE, &old))
        return;
    site[0] = 0xE9;
    *(int *)(site + 1) = (int)((unsigned char *)crash_load_hook - (site + 5));
    site[5] = 0x90;
    site[6] = 0x90;
    VirtualProtect(site, 7, old, &old);
    FlushInstructionCache(GetCurrentProcess(), site, 7);
    edmw_log_always("crash load null on\r\n");
}

static void patch_nowater_caps(void);

static int g_water_far_indices = 0;
static int g_water_cap_fix = 1;
static int g_landcap_fix = 1;

void patch_water_index_cap(void) {
    static const unsigned orig_imm[] = {
        0x1d943, 0x1dc7e, 0x1deff, 0x1e15d, 0x1e3ac, 0x1e5e1, 0x1e816,
        0x2539c, 0x2c3a9, 0x2400f
    };
    static const unsigned disp_imm[] = {
        0x1daf2, 0x1de2d, 0x1e0ae, 0x1e30c, 0x1e55b, 0x1e790, 0x1e9c5,
        0x2527c, 0x2c289, 0x23eef
    };
    HMODULE disp;
    int done = 0;
    if (!g_water_far_indices)
        return;
    patch_module(g_orig, orig_imm, (int)(sizeof orig_imm / sizeof orig_imm[0]), &done);
    disp = GetModuleHandleA("DX8HRDisplay.dll");
    if (disp)
        patch_module(disp, disp_imm, (int)(sizeof disp_imm / sizeof disp_imm[0]), &done);
    edmw_log_always("water index cap 32768 sites=%d\r\n", done);
    patch_nowater_caps();
}

/* The zoomed-out bay never reaches DrawIndexedPrimitive. The same walker
   that draws the foam sheet (orig+0x1E396) drops a list entry when the
   vertex count is above 9000 (0x2328) or the index count is above the
   patched 32768. 16384 vertices and 65536 indices cover that entry.
   The 0x2328 immediate is also the vertex-buffer count at orig+0x24361,
   so the buffer grows with the check. */
static int patch_imm_to(void *base, unsigned imm_rva, unsigned from_a, unsigned from_b, unsigned to) {
    unsigned char *p;
    unsigned cur = 0;
    DWORD old = 0;
    if (!base)
        return 0;
    p = (unsigned char *)base + imm_rva;
    memcpy(&cur, p, 4);
    if (cur != from_a && cur != from_b)
        return 0;
    if (!VirtualProtect(p, 4, PAGE_EXECUTE_READWRITE, &old))
        return 0;
    cur = to;
    memcpy(p, &cur, 4);
    VirtualProtect(p, 4, old, &old);
    FlushInstructionCache(GetCurrentProcess(), p, 4);
    return 1;
}

static void patch_nowater_caps(void) {
    static const unsigned vert[] = {
        0x1D930, 0x1DC6B, 0x1DEEC, 0x1E14A, 0x1E399, 0x1E5CE, 0x1E803,
        0x24361, 0x2564B, 0x2C4E4, 0x2C735, 0x2C907
    };
    static const unsigned idx[] = {
        0x1d943, 0x1dc7e, 0x1deff, 0x1e15d, 0x1e3ac, 0x1e5e1, 0x1e816,
        0x2539c, 0x2c3a9, 0x2400f
    };
    int i, done = 0;
    if (!g_nowater_fix || !g_orig)
        return;
    for (i = 0; i < (int)(sizeof vert / sizeof vert[0]); i++)
        done += patch_imm_to(g_orig, vert[i], 0x2328u, 0x2328u, 0x4000u);
    for (i = 0; i < (int)(sizeof idx / sizeof idx[0]); i++)
        done += patch_imm_to(g_orig, idx[i], 0x4800u, 0x8000u, 0x10000u);
    edmw_log_always("nowater cap vert=16384 idx=65536 sites=%d\r\n", done);
}

/* One flag for every water layer. Stock rejects a sheet above 9000 vertices
   or 18432 indices. 65536 vertices is the INDEX16 ceiling (AddVertex returns
   the index in AX). 393216 indices is six per vertex, and the index buffer
   is still D3DFMT_INDEX16. The create counts and the lock fit checks move
   with the compares so a raised check cannot write past its buffer. */
static int patch_cap_imm_who(void *base, unsigned rva, const unsigned *ok, int n,
    unsigned to, const char *who) {
    unsigned char *p;
    unsigned cur = 0;
    DWORD old = 0;
    int i;
    if (!base)
        return 0;
    p = (unsigned char *)base + rva;
    memcpy(&cur, p, 4);
    for (i = 0; i < n; i++) {
        if (cur == ok[i] || cur == to)
            break;
    }
    if (i == n) {
        edmw_log_always("%s miss rva=%05X cur=%08X\r\n", who, rva, cur);
        return 0;
    }
    /* Already at the target. Leave those bytes, including a cap another
       flag raised earlier in this launch. */
    if (cur == to)
        return 1;
    if (!VirtualProtect(p, 4, PAGE_EXECUTE_READWRITE, &old))
        return 0;
    memcpy(p, &to, 4);
    VirtualProtect(p, 4, old, &old);
    FlushInstructionCache(GetCurrentProcess(), p, 4);
    return 1;
}

static int patch_cap_imm(void *base, unsigned rva, const unsigned *ok, int n, unsigned to) {
    return patch_cap_imm_who(base, rva, ok, n, to, "water_cap_fix");
}

static void patch_water_cap_fix(void) {
    static const unsigned vert_ok[] = { 0x2328u, 0x4000u, 0x8000u };
    static const unsigned idx_ok[] = { 0x4800u, 0x8000u, 0x10000u };
    static const unsigned vert[] = {
        0x1E14A, /* DrawTerrainWater verts>9000 */
        0x1E399, /* ShoreLine */
        0x1E5CE, /* ShoreWaves */
        0x1E803, /* Caustic */
        0x2C907, /* VSLockWaterVB cursor + count */
        0x24361  /* CreateVertexBuffers count, stride 44 for the water buffer */
    };
    static const unsigned idx[] = {
        0x1E15D, /* DrawTerrainWater indices>18432 */
        0x1E3AC, /* ShoreLine */
        0x1E5E1, /* ShoreWaves */
        0x1E816, /* Caustic */
        0x2400F, /* CreateIndexBuffers count, bytes = count * 2, format INDEX16 */
        0x2C3A9, /* VSLockIndexBuffer capacity */
        0x2539C  /* FFLockIndexBuffer capacity */
    };
    int i, done = 0;
    if (!g_water_cap_fix || !g_orig)
        return;
    for (i = 0; i < (int)(sizeof vert / sizeof vert[0]); i++)
        done += patch_cap_imm(g_orig, vert[i], vert_ok, 3, 0x10000u);
    for (i = 0; i < (int)(sizeof idx / sizeof idx[0]); i++)
        done += patch_cap_imm(g_orig, idx[i], idx_ok, 3, 0x60000u);
    edmw_log_always("water_cap_fix vert=65536 idx=393216 sites=%d vb=%u ib=%u\r\n",
        done, 65536u * 44u, 393216u * 2u);
}

/* Log-only water-pass trace. Every hook replays the stolen instruction
   and the original flags, so the branch the game takes is unchanged.
   Sheet lines are the vertex/index compares inside the four draw
   functions. Gate lines are the callers that can skip those functions. */
extern int edmw_wd_frame_now(void);
extern int edmw_wd_gen_now(void);
extern int edmw_wd_frame_raw(void);

/* File scope, not static: naked asm names them the same way as fog_entry_back.
   A static is a local symbol and the jmp *name reloc does not resolve. */
void *wd_back_ent[5];
void *wd_back_z[4];
void *wd_skip_z[4];
void *wd_back_v[4];
void *wd_skip_v[4];
void *wd_back_i[4];
void *wd_skip_i[4];
void *wd_back_parent, *wd_skip_parent;
void *wd_back_setup, *wd_skip_setup;
void *wd_back_frame, *wd_skip_frame;
void *wd_back_rect0, *wd_skip_rect0;
void *wd_back_rect1, *wd_skip_rect1;
void *wd_back_width, *wd_skip_width;
void *wd_back_height, *wd_skip_height;
void *wd_back_dib, *wd_skip_dib;
void *wd_q_back[3];
void *wd_vmem_back;
void *wd_floor_back;
void *wd_budget_back;
void *wd_rect_fail_back;
void *wd_back_flag, *wd_skip_flag;
void *wd_back_fcall, *wd_skip_fcall;
void *wd_back_terrain;
void *wd_back_cons, *wd_back_consbr, *wd_skip_consbr;
void *wd_back_x10, *wd_skip_x10;
void *wd11_back_empty[4], *wd11_skip_empty[4];
void *wd11_back_i0[4], *wd11_skip_i0[4];
void *wd11_back_dip[4];
void *wd11_back_ret[4];
void *wd11_back_vc[4];
void *wd_back_dibcall;
void *wd_dib_fn;
static int wd_enter_seen[5];
static int wd_gate_seen[16];
static int wd_sheet_n;
static int wd_query_n;
static int wd_vmem_n;
static int wd_floor_n;
static int wd_budget_n;
static int wd_passin_n, wd_passret_n, wd_cons_n, wd_x10_n, wd_wh_n, wd_dibc_n;
static int wd_dib_keep;
static int wd_cons_keep;
static int wd_gen_seen;

static void wd_gen_sync(void)
{
    int g = edmw_wd_gen_now();
    if (g == wd_gen_seen)
        return;
    wd_gen_seen = g;
    memset(wd_enter_seen, 0, sizeof wd_enter_seen);
    memset(wd_gate_seen, 0, sizeof wd_gate_seen);
    wd_sheet_n = 0;
    wd_query_n = 0;
    wd_vmem_n = 0;
    wd_floor_n = 0;
    wd_budget_n = 0;
    wd_passin_n = 0;
    wd_passret_n = 0;
    wd_cons_n = 0;
    wd_x10_n = 0;
    wd_wh_n = 0;
    wd_dibc_n = 0;
}

static int wd_once(int *slot)
{
    int frame = edmw_wd_frame_now();
    if (!frame)
        return 0;
    if (*slot == frame)
        return 0;
    *slot = frame;
    return frame;
}

void wd_enter_log(int kind)
{
    static const char *name[] = { "DrawTerrainWater", "ShoreLine", "ShoreWaves", "WaterCaustic", "WaterPass" };
    int frame;
    if (kind < 0 || kind > 4)
        return;
    wd_gen_sync();
    frame = wd_once(&wd_enter_seen[kind]);
    if (!frame)
        return;
    edmw_log_always("waterdiag enter f=%d fn=%s\r\n", frame, name[kind]);
}

void wd_cap_log(int kind, unsigned verts, unsigned idxs, unsigned flags)
{
    static const char *fn[] = { "DrawTerrainWater", "ShoreLine", "ShoreWaves", "WaterCaustic" };
    const char *which;
    int taken;
    int fi;
    unsigned tris;
    if (kind < 0 || kind > 11)
        return;
    wd_gen_sync();
    if (!edmw_wd_frame_now() || wd_sheet_n >= 600)
        return;
    wd_sheet_n++;
    fi = kind & 3;
    tris = idxs / 3u;
    if (kind < 4) {
        which = "verts==0";
        taken = (flags & 0x41u) != 0;
    } else if (kind < 8) {
        which = "verts>9000";
        taken = (flags & 0x41u) == 0;
    } else {
        which = "idx>18432";
        taken = (flags & 0x41u) == 0;
    }
    edmw_log_always(
        "waterdiag sheet f=%d fn=%s verts=%u idx=%u tris=%u vcap=9000 icap=18432 tcap=6144 check=%s skip=%d\r\n",
        edmw_wd_frame_now(), fn[fi], verts, idxs, tris, which, taken);
}

void wd_gate_log(int kind, unsigned a, unsigned b, unsigned flags)
{
    static const char *name[] = {
        "pass+0xC", "setup+0x60", "frame+0x60", "rect_arg", "rect_ptr",
        "dib_width", "dib_height", "dib_null", "flag400", "frame_call", "terrain"
    };
    int skip = 0;
    int branch;
    int frame;
    if (kind < 0 || kind > 10)
        return;
    wd_gen_sync();
    frame = wd_once(&wd_gate_seen[kind]);
    if (!frame)
        return;
    /* branch is the conditional itself. skip is the choice that avoids water. */
    if (kind == 0 || kind == 1)
        skip = (flags & 0x40u) == 0;
    else if (kind == 2 || kind == 3 || kind == 4 || kind == 7)
        skip = (flags & 0x40u) != 0;
    else if (kind == 8 || kind == 9)
        skip = (flags & 0x40u) == 0;
    if (kind == 10)
        branch = 0;
    else if (kind == 2 || kind == 5)
        branch = (flags & 0x41u) == 0;
    else if (kind == 6)
        branch = (flags & 0x41u) != 0;
    else if (kind == 7 || kind == 9)
        branch = (flags & 0x40u) == 0;
    else if (kind == 8)
        branch = (flags & 0x40u) != 0;
    else
        branch = (flags & 0x40u) != 0;
    edmw_log_always("waterdiag gate f=%d site=%s a=%u b=%u fl=%08X branch=%d skip=%d\r\n",
        frame, name[kind], a, b, flags, branch, skip);
}

void wd_query_log(unsigned hr, unsigned id, unsigned a, unsigned b)
{
    wd_gen_sync();
    if (wd_query_n >= 24)
        return;
    wd_query_n++;
    edmw_log_always("waterdiag mem query n=%d id=%08X hr=%08X a=%08X b=%08X via=vtable+5C\r\n",
        wd_query_n, id, hr, a, b);
}

void wd_vmem_log(unsigned out0, unsigned out1)
{
    wd_gen_sync();
    if (wd_vmem_n >= 12)
        return;
    wd_vmem_n++;
    edmw_log_always("waterdiag mem GetVideoMemory n=%d out0=%u out1=%u default=16777216\r\n",
        wd_vmem_n, out0, out1);
}

void wd_floor_log(unsigned pre)
{
    wd_gen_sync();
    if (wd_floor_n >= 8)
        return;
    wd_floor_n++;
    edmw_log_always("waterdiag budget floor n=%d pre=%u floor=4000000\r\n", wd_floor_n, pre);
}

void wd_budget_log(unsigned depth, unsigned width, unsigned height, unsigned need, unsigned budget)
{
    wd_gen_sync();
    if (wd_budget_n >= 40)
        return;
    wd_budget_n++;
    edmw_log_always(
        "waterdiag budget cmp n=%d depth=%u w=%u h=%u need=%u budget=%u pass=%d\r\n",
        wd_budget_n, depth, width, height, need, budget, budget >= need);
}

#define WD_ENTER(fn, kind, imm, back) \
__attribute__((naked)) static void fn(void) { \
    __asm__ __volatile__( \
        "pushf\n\t" \
        "pushal\n\t" \
        "pushl $" #kind "\n\t" \
        "call _wd_enter_log\n\t" \
        "addl $4, %esp\n\t" \
        "movl 24(%esp), %eax\n\t" \
        "movl 40(%esp), %ecx\n\t" \
        "movl 44(%esp), %edx\n\t" \
        "pushl %edx\n\t" \
        "pushl %ecx\n\t" \
        "pushl %eax\n\t" \
        "pushl $" #kind "\n\t" \
        "call _wd11_enter_log\n\t" \
        "addl $16, %esp\n\t" \
        "popal\n\t" \
        "popf\n\t" \
        "pushl %ebp\n\t" \
        "movl %esp, %ebp\n\t" \
        "subl $" #imm ", %esp\n\t" \
        "jmp *" #back "\n\t"); \
}

#define WD_CAP(fn, kind, back, skip, jcc) \
__attribute__((naked)) static void fn(void) { \
    __asm__ __volatile__( \
        "pushf\n\t" \
        "pushal\n\t" \
        "movl 28(%esp), %ecx\n\t" \
        "movl 32(%esp), %edx\n\t" \
        "pushl %edx\n\t" \
        "pushl %ecx\n\t" \
        "pushl 8(%ebp)\n\t" \
        "pushl $" #kind "\n\t" \
        "call _wd_cap_log\n\t" \
        "addl $16, %esp\n\t" \
        "movl 28(%esp), %ecx\n\t" \
        "movl 32(%esp), %edx\n\t" \
        "pushl %edx\n\t" \
        "pushl %ecx\n\t" \
        "pushl 8(%ebp)\n\t" \
        "pushl $" #kind "\n\t" \
        "call _wd11_exit_log\n\t" \
        "addl $16, %esp\n\t" \
        "popal\n\t" \
        "popf\n\t" \
        jcc " 1f\n\t" \
        "jmp *" #back "\n\t" \
        "1:\n\t" \
        "jmp *" #skip "\n\t"); \
}

WD_ENTER(wd_ent_w, 0, 0x64, wd_back_ent)
WD_ENTER(wd_ent_s, 1, 0x64, wd_back_ent+4)
WD_ENTER(wd_ent_v, 2, 0x64, wd_back_ent+8)
WD_ENTER(wd_ent_c, 3, 0x68, wd_back_ent+12)

WD_CAP(wd_z0, 0, wd_back_z, wd_skip_z, "jbe")
WD_CAP(wd_z1, 1, wd_back_z+4, wd_skip_z+4, "jbe")
WD_CAP(wd_z2, 2, wd_back_z+8, wd_skip_z+8, "jbe")
WD_CAP(wd_z3, 3, wd_back_z+12, wd_skip_z+12, "jbe")
WD_CAP(wd_v0, 4, wd_back_v, wd_skip_v, "ja")
WD_CAP(wd_v1, 5, wd_back_v+4, wd_skip_v+4, "ja")
WD_CAP(wd_v2, 6, wd_back_v+8, wd_skip_v+8, "ja")
WD_CAP(wd_v3, 7, wd_back_v+12, wd_skip_v+12, "ja")
WD_CAP(wd_i0, 8, wd_back_i, wd_skip_i, "ja")
WD_CAP(wd_i1, 9, wd_back_i+4, wd_skip_i+4, "ja")
WD_CAP(wd_i2, 10, wd_back_i+8, wd_skip_i+8, "ja")
WD_CAP(wd_i3, 11, wd_back_i+12, wd_skip_i+12, "ja")
WD_CAP(wd11_i0_0, 16, wd11_back_i0, wd11_skip_i0, "jbe")
WD_CAP(wd11_i0_1, 17, wd11_back_i0+4, wd11_skip_i0+4, "jbe")
WD_CAP(wd11_i0_2, 18, wd11_back_i0+8, wd11_skip_i0+8, "jbe")
WD_CAP(wd11_i0_3, 19, wd11_back_i0+12, wd11_skip_i0+12, "jbe")

#define WD11_EMPTY(fn, kind, back, skip) \
__attribute__((naked)) static void fn(void) { \
    __asm__ __volatile__( \
        "pushf\n\t" \
        "pushal\n\t" \
        "movl 28(%esp), %eax\n\t" \
        "movl 24(%esp), %ecx\n\t" \
        "movl 32(%esp), %edx\n\t" \
        "pushl %edx\n\t" \
        "pushl %eax\n\t" \
        "pushl %ecx\n\t" \
        "pushl $" #kind "\n\t" \
        "call _wd11_exit_log\n\t" \
        "addl $16, %esp\n\t" \
        "popal\n\t" \
        "popf\n\t" \
        "je 1f\n\t" \
        "jmp *" #back "\n\t" \
        "1:\n\t" \
        "jmp *" #skip "\n\t"); \
}
WD11_EMPTY(wd11_e0, 12, wd11_back_empty, wd11_skip_empty)
WD11_EMPTY(wd11_e1, 13, wd11_back_empty+4, wd11_skip_empty+4)
WD11_EMPTY(wd11_e2, 14, wd11_back_empty+8, wd11_skip_empty+8)
WD11_EMPTY(wd11_e3, 15, wd11_back_empty+12, wd11_skip_empty+12)

#define WD11_DIP(fn, id, back) \
__attribute__((naked)) static void fn(void) { \
    __asm__ __volatile__( \
        "pushf\n\t" \
        "pushal\n\t" \
        "pushl $" #id "\n\t" \
        "call _edmw_wd12_enter\n\t" \
        "addl $4, %esp\n\t" \
        "popal\n\t" \
        "popf\n\t" \
        "call *0x11C(%ecx)\n\t" \
        "pushal\n\t" \
        "pushl 28(%esp)\n\t" \
        "pushl $" #id "\n\t" \
        "call _wd11_dip_log\n\t" \
        "addl $8, %esp\n\t" \
        "pushl $" #id "\n\t" \
        "call _edmw_wd12_leave\n\t" \
        "addl $4, %esp\n\t" \
        "popal\n\t" \
        "jmp *" #back "\n\t"); \
}
WD11_DIP(wd11_dip0, 0, wd11_back_dip)
WD11_DIP(wd11_dip1, 1, wd11_back_dip+4)
WD11_DIP(wd11_dip2, 2, wd11_back_dip+8)
WD11_DIP(wd11_dip3, 3, wd11_back_dip+12)

__attribute__((naked)) static void wd11_ret_water(void) {
    __asm__ __volatile__(
        "pushf\n\t"
        "pushal\n\t"
        "pushl 28(%esp)\n\t"
        "pushl $0\n\t"
        "call _wd11_ret_log\n\t"
        "addl $8, %esp\n\t"
        "popal\n\t"
        "popf\n\t"
        "popl %edi\n\t"
        "popl %esi\n\t"
        "popl %ebx\n\t"
        "leave\n\t"
        "ret $8\n\t");
}
#define WD11_RET0(fn, id) \
__attribute__((naked)) static void fn(void) { \
    __asm__ __volatile__( \
        "xorl %eax, %eax\n\t" \
        "pushal\n\t" \
        "pushl 28(%esp)\n\t" \
        "pushl $" #id "\n\t" \
        "call _wd11_ret_log\n\t" \
        "addl $8, %esp\n\t" \
        "popal\n\t" \
        "popl %ebx\n\t" \
        "leave\n\t" \
        "ret $8\n\t"); \
}
WD11_RET0(wd11_ret_shore, 1)
WD11_RET0(wd11_ret_waves, 2)
WD11_RET0(wd11_ret_caustic, 3)

#define WD11_VCALL(fn, id, disp, voff, reg, back) \
__attribute__((naked)) static void fn(void) { \
    __asm__ __volatile__( \
        "pushf\n\t" \
        "pushal\n\t" \
        "movl %esi, %edi\n\t" \
        "movl 40(%esp), %esi\n\t" \
        "movl 36(%esp), %ebx\n\t" \
        "movl 28(%esp), %eax\n\t" \
        "movl " voff "(%esp), %ecx\n\t" \
        "movl " #disp "(%ecx), %edx\n\t" \
        "pushl 20(%edi)\n\t" \
        "pushl 16(%edi)\n\t" \
        "pushl %esi\n\t" \
        "pushl %ebx\n\t" \
        "pushl %edx\n\t" \
        "pushl %ecx\n\t" \
        "pushl %eax\n\t" \
        "pushl $" #id "\n\t" \
        "call _wd11_vcall_pre\n\t" \
        "addl $32, %esp\n\t" \
        "popal\n\t" \
        "popf\n\t" \
        "call *" #disp "(%" reg ")\n\t" \
        "pushl %eax\n\t" \
        "pushl $" #id "\n\t" \
        "call _wd11_vcall_post\n\t" \
        "addl $8, %esp\n\t" \
        "jmp *" #back "\n\t"); \
}
WD11_VCALL(wd11_vc_d0, 0, 0xD0, "24", "ecx", wd11_back_vc)
WD11_VCALL(wd11_vc_d4, 1, 0xD4, "20", "edx", wd11_back_vc+4)
WD11_VCALL(wd11_vc_dc, 2, 0xDC, "24", "ecx", wd11_back_vc+8)
WD11_VCALL(wd11_vc_d8, 3, 0xD8, "24", "ecx", wd11_back_vc+12)

__attribute__((naked)) static void wd_parent_hook(void) {
    __asm__ __volatile__(
        "pushf\n\t"
        "pushal\n\t"
        "movl 4(%esp), %eax\n\t"
        "movl 32(%esp), %edx\n\t"
        "movl 12(%eax), %ecx\n\t"
        "pushl %edx\n\t"
        "pushl $0\n\t"
        "pushl %ecx\n\t"
        "pushl $0\n\t"
        "call _wd_gate_log\n\t"
        "addl $16, %esp\n\t"
        "popal\n\t"
        "popf\n\t"
        "cmpl $0, 12(%esi)\n\t"
        "je 1f\n\t"
        "jmp *wd_back_parent\n\t"
        "1:\n\t"
        "jmp *wd_skip_parent\n\t");
}

__attribute__((naked)) static void wd_setup_hook(void) {
    __asm__ __volatile__(
        "pushf\n\t"
        "pushal\n\t"
        "movl 4(%esp), %eax\n\t"
        "movl 32(%esp), %edx\n\t"
        "movl 96(%eax), %ecx\n\t"
        "pushl %edx\n\t"
        "pushl $0\n\t"
        "pushl %ecx\n\t"
        "pushl $1\n\t"
        "call _wd_gate_log\n\t"
        "addl $16, %esp\n\t"
        "popal\n\t"
        "popf\n\t"
        "cmpl $0, 96(%esi)\n\t"
        "je 1f\n\t"
        "jmp *wd_back_setup\n\t"
        "1:\n\t"
        "jmp *wd_skip_setup\n\t");
}

__attribute__((naked)) static void wd_frame_hook(void) {
    __asm__ __volatile__(
        "pushf\n\t"
        "pushal\n\t"
        "movl 4(%esp), %eax\n\t"
        "movl 32(%esp), %edx\n\t"
        "movl 96(%eax), %ecx\n\t"
        "pushl %edx\n\t"
        "pushl $0\n\t"
        "pushl %ecx\n\t"
        "pushl $2\n\t"
        "call _wd_gate_log\n\t"
        "addl $16, %esp\n\t"
        "popal\n\t"
        "popf\n\t"
        "cmpl $0, 96(%esi)\n\t"
        "jne 1f\n\t"
        "jmp *wd_back_frame\n\t"
        "1:\n\t"
        "jmp *wd_skip_frame\n\t");
}

__attribute__((naked)) static void wd_rect0_hook(void) {
    __asm__ __volatile__(
        "pushf\n\t"
        "pushal\n\t"
        "movl 32(%esp), %edx\n\t"
        "pushl %edx\n\t"
        "pushl $0\n\t"
        "pushl 104(%ebp)\n\t"
        "pushl $3\n\t"
        "call _wd_gate_log\n\t"
        "addl $16, %esp\n\t"
        "popal\n\t"
        "popf\n\t"
        "je 1f\n\t"
        "jmp *wd_back_rect0\n\t"
        "1:\n\t"
        "jmp *wd_skip_rect0\n\t");
}

__attribute__((naked)) static void wd_rect1_hook(void) {
    __asm__ __volatile__(
        "pushf\n\t"
        "pushal\n\t"
        "movl 0(%esp), %eax\n\t"
        "movl 32(%esp), %edx\n\t"
        "pushl %edx\n\t"
        "pushl $0\n\t"
        "pushl %eax\n\t"
        "pushl $4\n\t"
        "call _wd_gate_log\n\t"
        "addl $16, %esp\n\t"
        "popal\n\t"
        "popf\n\t"
        "je 1f\n\t"
        "jmp *wd_back_rect1\n\t"
        "1:\n\t"
        "jmp *wd_skip_rect1\n\t");
}

__attribute__((naked)) static void wd_width_hook(void) {
    __asm__ __volatile__(
        "pushf\n\t"
        "pushal\n\t"
        "movl 28(%esp), %eax\n\t"
        "movl 32(%esp), %edx\n\t"
        "movl 16(%esp), %ebx\n\t"
        "pushl %edx\n\t"
        "pushl 116(%ebx)\n\t"
        "pushl %eax\n\t"
        "pushl $5\n\t"
        "call _wd_gate_log\n\t"
        "addl $16, %esp\n\t"
        "movl 28(%esp), %eax\n\t"
        "movl 16(%esp), %ebx\n\t"
        "pushl 116(%ebx)\n\t"
        "pushl %eax\n\t"
        "pushl $0\n\t"
        "call _wd_wh_log\n\t"
        "addl $12, %esp\n\t"
        "popal\n\t"
        "popf\n\t"
        "cmpl 116(%ebx), %eax\n\t"
        "ja 1f\n\t"
        "jmp *wd_back_width\n\t"
        "1:\n\t"
        "jmp *wd_skip_width\n\t");
}

__attribute__((naked)) static void wd_height_hook(void) {
    __asm__ __volatile__(
        "pushf\n\t"
        "pushal\n\t"
        "movl 32(%esp), %edx\n\t"
        "movl 16(%esp), %ebx\n\t"
        "pushl %edx\n\t"
        "pushl 120(%ebx)\n\t"
        "pushl 88(%ebp)\n\t"
        "pushl $6\n\t"
        "call _wd_gate_log\n\t"
        "addl $16, %esp\n\t"
        "pushl 120(%ebx)\n\t"
        "pushl 88(%ebp)\n\t"
        "pushl $1\n\t"
        "call _wd_wh_log\n\t"
        "addl $12, %esp\n\t"
        "popal\n\t"
        "popf\n\t"
        "jbe 1f\n\t"
        "jmp *wd_back_height\n\t"
        "1:\n\t"
        "jmp *wd_skip_height\n\t");
}

__attribute__((naked)) static void wd_dib_hook(void) {
    __asm__ __volatile__(
        "pushf\n\t"
        "pushal\n\t"
        "movl 0(%esp), %eax\n\t"
        "movl 32(%esp), %edx\n\t"
        "pushl %edx\n\t"
        "pushl $0\n\t"
        "pushl %eax\n\t"
        "pushl $7\n\t"
        "call _wd_gate_log\n\t"
        "addl $16, %esp\n\t"
        "popal\n\t"
        "popf\n\t"
        "cmpl %esi, %edi\n\t"
        "jne 1f\n\t"
        "xorl %eax, %eax\n\t"
        "jmp *wd_back_dib\n\t"
        "1:\n\t"
        "jmp *wd_skip_dib\n\t");
}

__attribute__((naked)) static void wd_q0_hook(void) {
    __asm__ __volatile__(
        "movl (%esi), %eax\n\t"
        "call *0x5C(%eax)\n\t"
        "pushl %eax\n\t"
        "pushl -4(%ebp)\n\t"
        "pushl 8(%ebp)\n\t"
        "pushl -28(%ebp)\n\t"
        "pushl %eax\n\t"
        "call _wd_query_log\n\t"
        "addl $16, %esp\n\t"
        "popl %eax\n\t"
        "testl %eax, %eax\n\t"
        "jmp *wd_q_back\n\t");
}
__attribute__((naked)) static void wd_q1_hook(void) {
    __asm__ __volatile__(
        "movl (%esi), %eax\n\t"
        "call *0x5C(%eax)\n\t"
        "pushl %eax\n\t"
        "pushl -4(%ebp)\n\t"
        "pushl 8(%ebp)\n\t"
        "pushl -28(%ebp)\n\t"
        "pushl %eax\n\t"
        "call _wd_query_log\n\t"
        "addl $16, %esp\n\t"
        "popl %eax\n\t"
        "testl %eax, %eax\n\t"
        "jmp *wd_q_back+4\n\t");
}
__attribute__((naked)) static void wd_q2_hook(void) {
    __asm__ __volatile__(
        "movl (%esi), %eax\n\t"
        "call *0x5C(%eax)\n\t"
        "pushl %eax\n\t"
        "pushl -4(%ebp)\n\t"
        "pushl 8(%ebp)\n\t"
        "pushl -28(%ebp)\n\t"
        "pushl %eax\n\t"
        "call _wd_query_log\n\t"
        "addl $16, %esp\n\t"
        "popl %eax\n\t"
        "testl %eax, %eax\n\t"
        "jmp *wd_q_back+8\n\t");
}

__attribute__((naked)) static void wd_vmem_hook(void) {
    __asm__ __volatile__(
        "pushal\n\t"
        "movl 16(%ebp), %eax\n\t"
        "movl 12(%ebp), %ecx\n\t"
        "pushl (%eax)\n\t"
        "pushl (%ecx)\n\t"
        "call _wd_vmem_log\n\t"
        "addl $8, %esp\n\t"
        "popal\n\t"
        "popl %edi\n\t"
        "popl %esi\n\t"
        "xorl %eax, %eax\n\t"
        "popl %ebx\n\t"
        "jmp *wd_vmem_back\n\t");
}

/* The two rect je instructions land on the xor at orig+0x44632, which is
   inside the six bytes the DIB hook has to steal. Replay that landing as
   xor eax; jmp 0x44912 so the DIB patch does not change the null-rect path. */
__attribute__((naked)) static void wd_rect_fail(void) {
    __asm__ __volatile__(
        "xorl %eax, %eax\n\t"
        "jmp *wd_rect_fail_back\n\t");
}

__attribute__((naked)) static void wd_flag_hook(void) {
    __asm__ __volatile__(
        "pushf\n\t"
        "pushal\n\t"
        "movl 32(%esp), %edx\n\t"
        "pushl %edx\n\t"
        "pushl $0\n\t"
        "pushl 80(%ebp)\n\t"
        "pushl $8\n\t"
        "call _wd_gate_log\n\t"
        "addl $16, %esp\n\t"
        "popal\n\t"
        "popf\n\t"
        "cmpl $0, 80(%ebp)\n\t"
        "je 1f\n\t"
        "jmp *wd_back_flag\n\t"
        "1:\n\t"
        "jmp *wd_skip_flag\n\t");
}

__attribute__((naked)) static void wd_fcall_hook(void) {
    __asm__ __volatile__(
        "pushf\n\t"
        "pushal\n\t"
        "movl 32(%esp), %edx\n\t"
        "pushl %edx\n\t"
        "pushl $0\n\t"
        "pushl 84(%ebp)\n\t"
        "pushl $9\n\t"
        "call _wd_gate_log\n\t"
        "addl $16, %esp\n\t"
        "popal\n\t"
        "popf\n\t"
        "cmpl $0, 84(%ebp)\n\t"
        "jne 1f\n\t"
        "jmp *wd_back_fcall\n\t"
        "1:\n\t"
        "jmp *wd_skip_fcall\n\t");
}

__attribute__((naked)) static void wd_terrain_hook(void) {
    __asm__ __volatile__(
        "pushf\n\t"
        "pushal\n\t"
        "movl 24(%esp), %eax\n\t"
        "movl 32(%esp), %edx\n\t"
        "pushl %edx\n\t"
        "pushl $0\n\t"
        "pushl %eax\n\t"
        "pushl $10\n\t"
        "call _wd_gate_log\n\t"
        "addl $16, %esp\n\t"
        "popal\n\t"
        "popf\n\t"
        "pushl %ebp\n\t"
        "leal -0x5c(%esp), %ebp\n\t"
        "jmp *wd_back_terrain\n\t");
}

__attribute__((naked)) static void wd_floor_hook(void) {
    __asm__ __volatile__(
        "pushal\n\t"
        "pushl -20(%ebp)\n\t"
        "call _wd_floor_log\n\t"
        "addl $4, %esp\n\t"
        "popal\n\t"
        "movl $0x3E8000, %eax\n\t"
        "jmp *wd_floor_back\n\t");
}

__attribute__((naked)) static void wd_budget_hook(void) {
    __asm__ __volatile__(
        "pushal\n\t"
        "movl 28(%esp), %eax\n\t"
        "movl 24(%esp), %ecx\n\t"
        "movl 20(%esp), %edx\n\t"
        "movl 4(%esp), %esi\n\t"
        "pushl -20(%ebp)\n\t"
        "pushl %eax\n\t"
        "pushl %ecx\n\t"
        "pushl %edx\n\t"
        "pushl %esi\n\t"
        "call _wd_budget_log\n\t"
        "addl $20, %esp\n\t"
        "popal\n\t"
        "cmpl %eax, -20(%ebp)\n\t"
        "sbbb %al, %al\n\t"
        "jmp *wd_budget_back\n\t");
}

static void wd_ra(unsigned ra, char *out)
{
    unsigned base = (unsigned)g_orig;
    unsigned exe = (unsigned)GetModuleHandleA("Empires_DMW.exe");
    if (base && ra >= base && ra - base < 0x80000u)
        wsprintfA(out, "orig+%X", ra - base);
    else if (exe && ra >= exe && ra - exe < 0x800000u)
        wsprintfA(out, "exe+%X", ra - exe);
    else
        wsprintfA(out, "%08X", ra);
}

void wd_passin_log(unsigned caller, unsigned cfield, unsigned x10)
{
    char who[32];
    wd_gen_sync();
    if (wd_passin_n >= 4000)
        return;
    wd_passin_n++;
    wd_ra(caller, who);
    edmw_log_always("waterdiag passin n=%d f=%d caller=%s c=%u x10=%u\r\n",
        wd_passin_n, edmw_wd_frame_raw(), who, cfield, x10);
}

void wd_passret_log(unsigned eax)
{
    wd_gen_sync();
    if (wd_passret_n >= 4000)
        return;
    wd_passret_n++;
    edmw_log_always("waterdiag passret n=%d f=%d eax=%08X\r\n",
        wd_passret_n, edmw_wd_frame_raw(), eax);
}

void wd_cons_log(unsigned caller, unsigned cfield)
{
    char who[32];
    wd_gen_sync();
    if (wd_cons_n >= 4000) {
        wd_cons_keep = 0;
        return;
    }
    wd_cons_n++;
    wd_cons_keep = 1;
    wd_ra(caller, who);
    edmw_log_always("waterdiag cons n=%d f=%d caller=%s c=%u\r\n",
        wd_cons_n, edmw_wd_frame_raw(), who, cfield);
}

void wd_consbr_log(unsigned cfield, unsigned flags)
{
    int skipclear = (flags & 0x40u) != 0;
    if (!wd_cons_keep)
        return;
    edmw_log_always("waterdiag consbr n=%d f=%d c=%u skipclear=%d\r\n",
        wd_cons_n, edmw_wd_frame_raw(), cfield, skipclear);
}

static struct {
    int n, beat, have;
    unsigned s0, s1, s2, s3;
} wd11s[40];
static int wd11_gen;
static struct {
    int on;
    unsigned obj, vt, tgt, a0, a1, m10, m14;
} wd11_vc_save[4];

static void wd11_sync(void)
{
    int g = edmw_wd_gen_now();
    if (g == wd11_gen)
        return;
    wd11_gen = g;
    memset(wd11s, 0, sizeof wd11s);
    memset(wd11_vc_save, 0, sizeof wd11_vc_save);
}

static int wd11_take(int id, unsigned a, unsigned b, unsigned c, unsigned d)
{
    int frame, changed, take;
    wd11_sync();
    if (id < 0 || id >= 40)
        return 0;
    wd11s[id].n++;
    changed = !wd11s[id].have || wd11s[id].s0 != a || wd11s[id].s1 != b
        || wd11s[id].s2 != c || wd11s[id].s3 != d;
    frame = edmw_wd_frame_raw();
    take = wd11s[id].n <= 20 || changed
        || (frame >= 100 && (frame % 100) == 0 && wd11s[id].beat != frame);
    if (!take)
        return 0;
    wd11s[id].s0 = a;
    wd11s[id].s1 = b;
    wd11s[id].s2 = c;
    wd11s[id].s3 = d;
    wd11s[id].have = 1;
    wd11s[id].beat = frame;
    return 1;
}

static const char *wd11_fn(int i)
{
    static const char *fn[] = { "Water", "ShoreLine", "ShoreWaves", "Caustic" };
    if (i < 0 || i > 3)
        return "?";
    return fn[i];
}

void wd11_enter_log(int kind, unsigned self, unsigned a0, unsigned a1)
{
    int n;
    if (kind < 0 || kind > 3)
        return;
    if (!wd11_take(kind, self, a0, a1, 0))
        return;
    n = wd11s[kind].n;
    edmw_log_always("waterdiag ent11 fn=%s n=%d f=%d this=%08X a0=%08X a1=%08X\r\n",
        wd11_fn(kind), n, edmw_wd_frame_raw(), self, a0, a1);
}

void wd11_exit_log(int kind, unsigned a, unsigned b, unsigned flags)
{
    static const char *check[] = {
        "verts==0", "verts>9000", "idx>18432", "empty", "idx==0"
    };
    int fi, ck, take, slot, n;
    if (kind < 0 || kind > 19)
        return;
    fi = kind & 3;
    if (kind < 4)
        ck = 0;
    else if (kind < 8)
        ck = 1;
    else if (kind < 12)
        ck = 2;
    else if (kind < 16)
        ck = 3;
    else
        ck = 4;
    if (ck == 3)
        take = (flags & 0x40u) != 0;
    else if (ck == 1 || ck == 2)
        take = (flags & 0x41u) == 0;
    else
        take = (flags & 0x41u) != 0;
    /* Every rejected water sheet. a is the vertex count at [ebp+8].
       b is eax, the index count (already tripled) at both compares. */
    if ((ck == 1 || ck == 2) && take)
        edmw_log_always("waterdiag cap11 fn=%s f=%d verts=%u idx=%u check=%s take=1\r\n",
            wd11_fn(fi), edmw_wd_frame_raw(), a, b, check[ck]);
    slot = 4 + kind;
    if (!wd11_take(slot, a, b, (unsigned)take, (unsigned)kind))
        return;
    n = wd11s[slot].n;
    edmw_log_always("waterdiag exit11 fn=%s n=%d f=%d check=%s a=%u b=%u take=%d\r\n",
        wd11_fn(fi), n, edmw_wd_frame_raw(), check[ck], a, b, take);
}

void wd11_dip_log(int id, unsigned hr)
{
    int slot, n;
    if (id < 0 || id > 3)
        return;
    slot = 24 + id;
    if (!wd11_take(slot, hr, 0, 0, 0))
        return;
    n = wd11s[slot].n;
    edmw_log_always("waterdiag dip11 fn=%s n=%d f=%d hr=%08X\r\n",
        wd11_fn(id), n, edmw_wd_frame_raw(), hr);
}

void wd11_ret_log(int id, unsigned eax)
{
    int slot, n;
    if (id < 0 || id > 3)
        return;
    slot = 28 + id;
    if (!wd11_take(slot, eax, 0, 0, 0))
        return;
    n = wd11s[slot].n;
    edmw_log_always("waterdiag ret11 fn=%s n=%d f=%d eax=%08X\r\n",
        wd11_fn(id), n, edmw_wd_frame_raw(), eax);
}

void wd11_vcall_pre(int id, unsigned obj, unsigned vt, unsigned tgt,
    unsigned a0, unsigned a1, unsigned m10, unsigned m14)
{
    int slot;
    if (id < 0 || id > 3)
        return;
    slot = 32 + id;
    if (!wd11_take(slot, obj, vt, tgt, a0 ^ a1 ^ m14)) {
        wd11_vc_save[id].on = 0;
        return;
    }
    wd11_vc_save[id].on = 1;
    wd11_vc_save[id].obj = obj;
    wd11_vc_save[id].vt = vt;
    wd11_vc_save[id].tgt = tgt;
    wd11_vc_save[id].a0 = a0;
    wd11_vc_save[id].a1 = a1;
    wd11_vc_save[id].m10 = m10;
    wd11_vc_save[id].m14 = m14;
}

void wd11_vcall_post(int id, unsigned hr)
{
    static const char *site[] = { "d0", "d4", "dc", "d8" };
    char who[32];
    int n;
    if (id < 0 || id > 3 || !wd11_vc_save[id].on)
        return;
    wd11_vc_save[id].on = 0;
    n = wd11s[32 + id].n;
    wd_ra(wd11_vc_save[id].tgt, who);
    edmw_log_always(
        "waterdiag vcall site=%s n=%d f=%d obj=%08X vt=%08X tgt=%s a0=%08X a1=%08X m10=%08X m14=%08X hr=%08X\r\n",
        site[id], n, edmw_wd_frame_raw(), wd11_vc_save[id].obj, wd11_vc_save[id].vt, who,
        wd11_vc_save[id].a0, wd11_vc_save[id].a1, wd11_vc_save[id].m10, wd11_vc_save[id].m14, hr);
}

void wd_x10_log(unsigned x10, unsigned flags)
{
    int shore_skip = (flags & 0x40u) == 0;
    if (wd11_take(36, x10, (unsigned)shore_skip, 0, 0))
        edmw_log_always("waterdiag x10_11 n=%d f=%d x10=%u shore_skip=%d\r\n",
            wd11s[36].n, edmw_wd_frame_raw(), x10, shore_skip);
    wd_gen_sync();
    if (wd_x10_n >= 4000)
        return;
    wd_x10_n++;
    edmw_log_always("waterdiag passx10 n=%d f=%d x10=%u shore_skip=%d\r\n",
        wd_x10_n, edmw_wd_frame_raw(), x10, shore_skip);
}

void wd_wh_log(int axis, int rect, int cache)
{
    wd_gen_sync();
    if (wd_wh_n >= 2000)
        return;
    wd_wh_n++;
    edmw_log_always("waterdiag dibwh n=%d f=%d axis=%s rect=%d cache=%d\r\n",
        wd_wh_n, edmw_wd_frame_raw(), axis ? "h" : "w", rect, cache);
}

void wd_dibargs_log(int rw, int rh, int cw, int ch, int bw, int bh, unsigned hdc)
{
    wd_gen_sync();
    if (wd_dibc_n >= 200) {
        wd_dib_keep = 0;
        return;
    }
    wd_dibc_n++;
    wd_dib_keep = 1;
    edmw_log_always(
        "waterdiag dibcall n=%d f=%d rect=%d,%d cache=%d,%d bmi=%d,%d hdc=%08X\r\n",
        wd_dibc_n, edmw_wd_frame_raw(), rw, rh, cw, ch, bw, bh, hdc);
}

void wd_dibret_log(unsigned ret)
{
    if (!wd_dib_keep)
        return;
    edmw_log_always("waterdiag dibret n=%d f=%d ret=%08X\r\n",
        wd_dibc_n, edmw_wd_frame_raw(), ret);
}

__attribute__((naked)) static void wd_passin_hook(void) {
    __asm__ __volatile__(
        "pushf\n\t"
        "pushal\n\t"
        "movl 40(%esp), %eax\n\t"
        "movl 36(%esp), %edx\n\t"
        "movl 16(%eax), %ecx\n\t"
        "pushl %ecx\n\t"
        "movl 12(%eax), %ecx\n\t"
        "pushl %ecx\n\t"
        "pushl %edx\n\t"
        "call _wd_passin_log\n\t"
        "addl $12, %esp\n\t"
        "popal\n\t"
        "popf\n\t"
        "pushl %ebp\n\t"
        "movl %esp, %ebp\n\t"
        "subl $0x58, %esp\n\t"
        "jmp *wd_back_ent+16\n\t");
}

__attribute__((naked)) static void wd_passret_hook(void) {
    __asm__ __volatile__(
        "pushf\n\t"
        "pushal\n\t"
        "pushl 28(%esp)\n\t"
        "call _wd_passret_log\n\t"
        "addl $4, %esp\n\t"
        "popal\n\t"
        "popf\n\t"
        "popl %edi\n\t"
        "popl %esi\n\t"
        "leave\n\t"
        "ret $4\n\t");
}

__attribute__((naked)) static void wd_cons_hook(void) {
    __asm__ __volatile__(
        "pushf\n\t"
        "pushal\n\t"
        "movl 40(%esp), %eax\n\t"
        "movl 36(%esp), %edx\n\t"
        "movl 12(%eax), %ecx\n\t"
        "pushl %ecx\n\t"
        "pushl %edx\n\t"
        "call _wd_cons_log\n\t"
        "addl $8, %esp\n\t"
        "popal\n\t"
        "popf\n\t"
        "pushl %esi\n\t"
        "movl 8(%esp), %esi\n\t"
        "jmp *wd_back_cons\n\t");
}

__attribute__((naked)) static void wd_consbr_hook(void) {
    __asm__ __volatile__(
        "pushf\n\t"
        "pushal\n\t"
        "movl 4(%esp), %eax\n\t"
        "movl 32(%esp), %edx\n\t"
        "movl 12(%eax), %ecx\n\t"
        "pushl %edx\n\t"
        "pushl %ecx\n\t"
        "call _wd_consbr_log\n\t"
        "addl $8, %esp\n\t"
        "popal\n\t"
        "popf\n\t"
        "cmpl $0, 12(%esi)\n\t"
        "jne 1f\n\t"
        "jmp *wd_back_consbr\n\t"
        "1:\n\t"
        "jmp *wd_skip_consbr\n\t");
}

__attribute__((naked)) static void wd_x10_hook(void) {
    __asm__ __volatile__(
        "pushf\n\t"
        "pushal\n\t"
        "movl 4(%esp), %eax\n\t"
        "movl 32(%esp), %edx\n\t"
        "movl 16(%eax), %ecx\n\t"
        "pushl %edx\n\t"
        "pushl %ecx\n\t"
        "call _wd_x10_log\n\t"
        "addl $8, %esp\n\t"
        "popal\n\t"
        "popf\n\t"
        "jne 1f\n\t"
        "jmp *wd_back_x10\n\t"
        "1:\n\t"
        "jmp *wd_skip_x10\n\t");
}

__attribute__((naked)) static void wd_dibcall_hook(void) {
    __asm__ __volatile__(
        "pushal\n\t"
        "movl 32(%esp), %eax\n\t"
        "movl 36(%esp), %ecx\n\t"
        "movl 4(%ecx), %edx\n\t"
        "movl 8(%ecx), %esi\n\t"
        "pushl %eax\n\t"
        "pushl %esi\n\t"
        "pushl %edx\n\t"
        "pushl 120(%ebx)\n\t"
        "pushl 116(%ebx)\n\t"
        "pushl 88(%ebp)\n\t"
        "pushl 112(%ebp)\n\t"
        "call _wd_dibargs_log\n\t"
        "addl $28, %esp\n\t"
        "popal\n\t"
        "call *wd_dib_fn\n\t"
        "pushl %eax\n\t"
        "pushal\n\t"
        "pushl 32(%esp)\n\t"
        "call _wd_dibret_log\n\t"
        "addl $4, %esp\n\t"
        "popal\n\t"
        "popl %eax\n\t"
        "jmp *wd_back_dibcall\n\t");
}

static int wd_put5(void *site, const unsigned char *expect, void *hook, void **back)
{
    unsigned char *p = (unsigned char *)site;
    DWORD old = 0;
    int rel;
    if (memcmp(p, expect, 5) != 0 || !VirtualProtect(p, 5, PAGE_EXECUTE_READWRITE, &old))
        return 0;
    if (back)
        *back = p + 5;
    p[0] = 0xE9;
    rel = (int)((unsigned char *)hook - (p + 5));
    memcpy(p + 1, &rel, 4);
    VirtualProtect(p, 5, old, &old);
    FlushInstructionCache(GetCurrentProcess(), p, 5);
    return 1;
}

static int wd_put6(void *site, const unsigned char *expect, void *hook, void **back, void **skip)
{
    unsigned char *p = (unsigned char *)site;
    DWORD old = 0;
    int rel;
    if (memcmp(p, expect, 6) != 0 || !VirtualProtect(p, 6, PAGE_EXECUTE_READWRITE, &old))
        return 0;
    if (back)
        *back = p + 6;
    if (skip && p[0] == 0x0F)
    {
        memcpy(&rel, p + 2, 4);
        *skip = p + 6 + rel;
    }
    p[0] = 0xE9;
    rel = (int)((unsigned char *)hook - (p + 5));
    memcpy(p + 1, &rel, 4);
    p[5] = 0x90;
    VirtualProtect(p, 6, old, &old);
    FlushInstructionCache(GetCurrentProcess(), p, 6);
    return 1;
}

static void wd_pass_install(void)
{
    static const unsigned ent_rva[5] = { 0x1E038u, 0x1E28Bu, 0x1E4C0u, 0x1E6F5u, 0x40971u };
    static void (*const ent_fn[5])(void) = { wd_ent_w, wd_ent_s, wd_ent_v, wd_ent_c, wd_passin_hook };
    static const unsigned char ent_b[5][6] = {
        {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x64},
        {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x64},
        {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x64},
        {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x68},
        {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x58}
    };
    static const unsigned z_rva[4] = { 0x1E141u, 0x1E390u, 0x1E5C5u, 0x1E7FAu };
    static const unsigned v_rva[4] = { 0x1E14Eu, 0x1E39Du, 0x1E5D2u, 0x1E807u };
    static const unsigned i_rva[4] = { 0x1E161u, 0x1E3B0u, 0x1E5E5u, 0x1E81Au };
    static void (*const z_fn[4])(void) = { wd_z0, wd_z1, wd_z2, wd_z3 };
    static void (*const v_fn[4])(void) = { wd_v0, wd_v1, wd_v2, wd_v3 };
    static void (*const i_fn[4])(void) = { wd_i0, wd_i1, wd_i2, wd_i3 };
    const unsigned char ja[2] = {0x0F, 0x87};
    const unsigned char jbe[2] = {0x0F, 0x86};
    const unsigned char parent_e[5] = {0x39, 0x7E, 0x0C, 0x74, 0x0A};
    const unsigned char setup_e[6] = {0x83, 0x7E, 0x60, 0x00, 0x74, 0x07};
    const unsigned char frame_e[6] = {0x83, 0x7E, 0x60, 0x00, 0x75, 0x07};
    const unsigned char rect0_e[6] = {0x0F, 0x84, 0x09, 0x02, 0x00, 0x00};
    const unsigned char rect1_e[6] = {0x0F, 0x84, 0xFE, 0x01, 0x00, 0x00};
    const unsigned char width_e[5] = {0x3B, 0x43, 0x74, 0x77, 0x0C};
    const unsigned char height_e[6] = {0x0F, 0x86, 0x87, 0x00, 0x00, 0x00};
    const unsigned char dib_e[6] = {0x3B, 0xFE, 0x75, 0x07, 0x33, 0xC0};
    const unsigned char flag_e[6] = {0x83, 0x7D, 0x50, 0x00, 0x74, 0x0C};
    const unsigned char fcall_e[6] = {0x83, 0x7D, 0x54, 0x00, 0x75, 0x07};
    const unsigned char terr_e[5] = {0x55, 0x8D, 0x6C, 0x24, 0xA4};
    const unsigned char q_e[5] = {0xFF, 0x50, 0x5C, 0x85, 0xC0};
    const unsigned char vmem_e[5] = {0x5F, 0x5E, 0x33, 0xC0, 0x5B};
    const unsigned char floor_e[5] = {0xB8, 0x00, 0x80, 0x3E, 0x00};
    const unsigned char budget_e[5] = {0x39, 0x45, 0xEC, 0x1A, 0xC0};
    static const unsigned q_rva[3] = { 0x25F3Cu, 0x25F89u, 0x25FD0u };
    static void (*const q_fn[3])(void) = { wd_q0_hook, wd_q1_hook, wd_q2_hook };
    unsigned char *base;
    HMODULE exe;
    int n = 0;
    int i;
    int r0;
    int r1;
    if (!g_orig)
        return;
    base = (unsigned char *)g_orig;
    for (i = 0; i < 5; i++)
        n += wd_put6(base + ent_rva[i], ent_b[i], (void *)ent_fn[i], &wd_back_ent[i], 0);
    for (i = 0; i < 4; i++) {
        unsigned char zb[6], vb[6], ib[6];
        memcpy(zb, base + z_rva[i], 6);
        memcpy(vb, base + v_rva[i], 6);
        memcpy(ib, base + i_rva[i], 6);
        if (zb[0] == jbe[0] && zb[1] == jbe[1])
            n += wd_put6(base + z_rva[i], zb, (void *)z_fn[i], &wd_back_z[i], &wd_skip_z[i]);
        if (vb[0] == ja[0] && vb[1] == ja[1])
            n += wd_put6(base + v_rva[i], vb, (void *)v_fn[i], &wd_back_v[i], &wd_skip_v[i]);
        if (ib[0] == ja[0] && ib[1] == ja[1])
            n += wd_put6(base + i_rva[i], ib, (void *)i_fn[i], &wd_back_i[i], &wd_skip_i[i]);
    }
    if (wd_put5(base + 0x4097Eu, parent_e, (void *)wd_parent_hook, &wd_back_parent)) {
        wd_skip_parent = base + 0x4098Du;
        wd_back_parent = base + 0x40983u;
        n++;
    }
    if (wd_put6(base + 0x440B0u, setup_e, (void *)wd_setup_hook, &wd_back_setup, 0)) {
        wd_skip_setup = base + 0x440BDu;
        n++;
    }
    if (wd_put6(base + 0x4413Du, frame_e, (void *)wd_frame_hook, &wd_back_frame, 0)) {
        wd_skip_frame = base + 0x4414Au;
        n++;
    }
    r0 = wd_put6(base + 0x44423u, rect0_e, (void *)wd_rect0_hook, &wd_back_rect0, &wd_skip_rect0);
    r1 = wd_put6(base + 0x4442Eu, rect1_e, (void *)wd_rect1_hook, &wd_back_rect1, &wd_skip_rect1);
    n += r0 + r1;
    if (r0 && r1) {
        wd_rect_fail_back = base + 0x44912u;
        wd_skip_rect0 = (void *)wd_rect_fail;
        wd_skip_rect1 = (void *)wd_rect_fail;
    }
    if (wd_put5(base + 0x445D3u, width_e, (void *)wd_width_hook, &wd_back_width)) {
        wd_skip_width = base + 0x445E4u;
        n++;
    }
    n += wd_put6(base + 0x445DEu, height_e, (void *)wd_height_hook, &wd_back_height, &wd_skip_height);
    if (wd_put6(base + 0x445BEu, flag_e, (void *)wd_flag_hook, &wd_back_flag, 0)) {
        wd_skip_flag = base + 0x445D0u;
        n++;
    }
    /* The DIB patch covers orig+0x44632, the old rect-fail landing. */
    if (r0 && r1 && wd_put6(base + 0x4462Eu, dib_e, (void *)wd_dib_hook, 0, 0)) {
        wd_back_dib = base + 0x44634u;
        wd_skip_dib = base + 0x44639u;
        n++;
    }
    if (wd_put6(base + 0x44902u, fcall_e, (void *)wd_fcall_hook, &wd_back_fcall, 0)) {
        wd_skip_fcall = base + 0x4490Fu;
        n++;
    }
    n += wd_put5(base + 0x4440Fu, terr_e, (void *)wd_terrain_hook, &wd_back_terrain);
    for (i = 0; i < 3; i++)
        n += wd_put5(base + q_rva[i], q_e, (void *)q_fn[i], &wd_q_back[i]);
    n += wd_put5(base + 0x25FEBu, vmem_e, (void *)wd_vmem_hook, &wd_vmem_back);
    {
        const unsigned char cons_e[5] = {0x56, 0x8B, 0x74, 0x24, 0x08};
        const unsigned char consbr_e[6] = {0x83, 0x7E, 0x0C, 0x00, 0x75, 0x07};
        const unsigned char x10_e[6] = {0x0F, 0x85, 0x50, 0x03, 0x00, 0x00};
        const unsigned char pret_e[6] = {0x5F, 0x5E, 0xC9, 0xC2, 0x04, 0x00};
        unsigned char *dibp = base + 0x44626u;
        void *pret_unused = 0;
        if (wd_put5(base + 0x408A6u, cons_e, (void *)wd_cons_hook, &wd_back_cons))
            n++;
        if (wd_put6(base + 0x408ABu, consbr_e, (void *)wd_consbr_hook, &wd_back_consbr, 0)) {
            wd_skip_consbr = base + 0x408B8u;
            n++;
        }
        if (wd_put6(base + 0x40994u, x10_e, (void *)wd_x10_hook, &wd_back_x10, &wd_skip_x10))
            n++;
        if (wd_put6(base + 0x40D9Fu, pret_e, (void *)wd_passret_hook, &pret_unused, 0))
            n++;
        if (dibp[0] == 0xFF && dibp[1] == 0x15 &&
            *(unsigned *)(dibp + 2) == (unsigned)(base + 0x5C024u)) {
            wd_dib_fn = *(void **)(base + 0x5C024u);
            if (wd_put6(dibp, dibp, (void *)wd_dibcall_hook, &wd_back_dibcall, 0))
                n++;
        }
    }
    {
        static const unsigned empty_rva[4] = { 0x1E11Bu, 0x1E36Au, 0x1E59Fu, 0x1E7D4u };
        static const unsigned i0_rva[4] = { 0x1E156u, 0x1E3A5u, 0x1E5DAu, 0x1E80Fu };
        static const unsigned dip_rva[4] = { 0x1E24Cu, 0x1E482u, 0x1E6B7u, 0x1E907u };
        static const unsigned ret_rva[4] = { 0x1E284u, 0x1E4B9u, 0x1E6EEu, 0x1E93Eu };
        static const unsigned vc_rva[4] = { 0x409A3u, 0x40CD7u, 0x40CF3u, 0x40D02u };
        static void (*const e_fn[4])(void) = { wd11_e0, wd11_e1, wd11_e2, wd11_e3 };
        static void (*const i0_fn[4])(void) = { wd11_i0_0, wd11_i0_1, wd11_i0_2, wd11_i0_3 };
        static void (*const dip_fn[4])(void) = { wd11_dip0, wd11_dip1, wd11_dip2, wd11_dip3 };
        static void (*const ret_fn[4])(void) = {
            wd11_ret_water, wd11_ret_shore, wd11_ret_waves, wd11_ret_caustic
        };
        static void (*const vc_fn[4])(void) = { wd11_vc_d0, wd11_vc_d4, wd11_vc_dc, wd11_vc_d8 };
        const unsigned char dip_e[6] = {0xFF, 0x91, 0x1C, 0x01, 0x00, 0x00};
        const unsigned char ret_w[6] = {0x5F, 0x5E, 0x5B, 0xC9, 0xC2, 0x08};
        const unsigned char ret_z[6] = {0x33, 0xC0, 0x5B, 0xC9, 0xC2, 0x08};
        const unsigned char vc_e[4][6] = {
            {0xFF, 0x91, 0xD0, 0x00, 0x00, 0x00},
            {0xFF, 0x92, 0xD4, 0x00, 0x00, 0x00},
            {0xFF, 0x91, 0xDC, 0x00, 0x00, 0x00},
            {0xFF, 0x91, 0xD8, 0x00, 0x00, 0x00}
        };
        void *ret_unused = 0;
        for (i = 0; i < 4; i++) {
            unsigned char eb[6], ib[6];
            memcpy(eb, base + empty_rva[i], 6);
            memcpy(ib, base + i0_rva[i], 6);
            if (eb[0] == 0x0F && eb[1] == 0x84)
                n += wd_put6(base + empty_rva[i], eb, (void *)e_fn[i],
                    &wd11_back_empty[i], &wd11_skip_empty[i]);
            if (ib[0] == 0x0F && ib[1] == 0x86)
                n += wd_put6(base + i0_rva[i], ib, (void *)i0_fn[i],
                    &wd11_back_i0[i], &wd11_skip_i0[i]);
            n += wd_put6(base + dip_rva[i], dip_e, (void *)dip_fn[i], &wd11_back_dip[i], 0);
            n += wd_put6(base + ret_rva[i], i == 0 ? ret_w : ret_z,
                (void *)ret_fn[i], &ret_unused, 0);
            n += wd_put6(base + vc_rva[i], vc_e[i], (void *)vc_fn[i], &wd11_back_vc[i], 0);
        }
    }
    exe = GetModuleHandleA("Empires_DMW.exe");
    if (exe) {
        unsigned char *ep = (unsigned char *)exe;
        n += wd_put5(ep + 0x1A43EDu, floor_e, (void *)wd_floor_hook, &wd_floor_back);
        n += wd_put5(ep + 0x1A44F5u, budget_e, (void *)wd_budget_hook, &wd_budget_back);
    }
    edmw_log_always("waterdiag pass hooks=%d\r\n", n);
}

/* DrawTerrainWater drops the whole ripple entry when its vertex count
   is above the buffer size. nowater_fix raises that size to 16384.
   At pan 0.583 and farther the same entry is 18265 to 22400 vertices
   and 43836 to 53760 indices, so 16384 skips it and 32768 holds it.
   These 12 immediates are the checks and the vertex-buffer count.
   Indices stay at 65536. */
static void patch_farwater_detail(void) {
    static const unsigned vert[] = {
        0x1D930, 0x1DC6B, 0x1DEEC, 0x1E14A, 0x1E399, 0x1E5CE, 0x1E803,
        0x24361, 0x2564B, 0x2C4E4, 0x2C735, 0x2C907
    };
    int i, verts = 0;
    for (i = 0; i < (int)(sizeof vert / sizeof vert[0]); i++)
        verts += patch_imm_to(g_orig, vert[i], 0x4000u, 0x2328u, 0x8000u);
    edmw_log_always("farwater vert=32768 sites=%d\r\n", verts);
}

/* DrawTerrainFogOfWar drops a whole sheet when the vertex count is above
   the immediate at orig+0x1DEEC or the index count is above orig+0x1DEFF.
   These hooks replace each 6-byte ja. The compare stays. */
static unsigned g_fog_vcap = 0x2328u;
static unsigned g_fog_icap = 0x4800u;
void *fog_entry_back;
void *fog_vert_back;
void *fog_vert_skip;
void *fog_idx_back;
void *fog_idx_skip;
int g_fog_take;

/* A match fills the old 48-line cap in one frame, so a later load logged
   nothing. Each new mesh, or a camera move of about 16 world units, starts
   a fresh set of lines. edmw_fogtex_reset clears the draw log with it. */
void edmw_fogtex_reset(void);
static int g_fog_cap_n;
static int g_fog_mesh_n;
static unsigned g_fog_epoch_mesh;
static int g_fog_epoch_bx, g_fog_epoch_bz, g_fog_epoch_on;
static unsigned g_fog_sig_v[80], g_fog_sig_i[80];
static unsigned char g_fog_sig_k[80], g_fog_sig_t[80];
static int g_fog_sig_n;

static void fog_epoch(unsigned mesh) {
    float ex, ez;
    int bx, bz;
    ex = *(volatile float *)0x0099FB34u;
    ez = *(volatile float *)0x0099FB3Cu;
    bx = (int)(ex / 16.f);
    bz = (int)(ez / 16.f);
    if (g_fog_epoch_on && mesh == g_fog_epoch_mesh &&
        bx == g_fog_epoch_bx && bz == g_fog_epoch_bz)
        return;
    g_fog_epoch_on = 1;
    g_fog_epoch_mesh = mesh;
    g_fog_epoch_bx = bx;
    g_fog_epoch_bz = bz;
    g_fog_cap_n = 0;
    g_fog_mesh_n = 0;
    g_fog_sig_n = 0;
    edmw_fogtex_reset();
    edmw_objlog_line("fogtex epoch mesh=%08X bucket=%d,%d\r\n", mesh, bx, bz);
}

static void fog_cap_note(unsigned verts, unsigned idxs, int kind, int taken) {
    int i;
    if (!g_fogtex)
        return;
    for (i = 0; i < g_fog_sig_n; i++) {
        if (g_fog_sig_v[i] == verts && g_fog_sig_i[i] == idxs &&
            g_fog_sig_k[i] == (unsigned char)kind && g_fog_sig_t[i] == (unsigned char)taken)
            return;
    }
    /* A rejected sheet is the bug. Keep those even after the steady lines fill. */
    if (g_fog_sig_n >= 64 && !taken)
        return;
    if (g_fog_sig_n >= 80)
        return;
    g_fog_sig_v[g_fog_sig_n] = verts;
    g_fog_sig_i[g_fog_sig_n] = idxs;
    g_fog_sig_k[g_fog_sig_n] = (unsigned char)kind;
    g_fog_sig_t[g_fog_sig_n] = (unsigned char)taken;
    g_fog_sig_n++;
    g_fog_cap_n++;
    edmw_objlog_line("fogcap n=%d kind=%s verts=%u idxs=%u vcap=%u icap=%u taken=%d\r\n",
        g_fog_cap_n, kind ? "idx" : "vert", verts, idxs, g_fog_vcap, g_fog_icap, taken);
}

void fog_mesh_note(unsigned mesh) {
    unsigned ox = 0, oy = 0, root;
    int mapw = -1, maph = -1;
    float ex, ey, ez, pan;
    if (!g_fogtex || !ptr_ok(mesh))
        return;
    fog_epoch(mesh);
    if (g_fog_mesh_n >= 4)
        return;
    g_fog_mesh_n++;
    ox = peek32(mesh + 0x34u);
    oy = peek32(mesh + 0x38u);
    root = peek32(0x99EF20u);
    if (ptr_ok(root)) {
        mapw = (int)peek32(root + 0x150u);
        maph = (int)peek32(root + 0x154u);
    }
    ex = *(volatile float *)0x0099FB34u;
    ey = *(volatile float *)0x0099FB38u;
    ez = *(volatile float *)0x0099FB3Cu;
    pan = *(volatile float *)0x0099FB60u;
    edmw_objlog_line("fogmesh n=%d mesh=%08X ox=%u oy=%u eye=%.1f,%.1f,%.1f pan=%.3f map=%d,%d\r\n",
        g_fog_mesh_n, mesh, ox, oy, ex, ey, ez, pan, mapw, maph);
}

void fog_vert_decide(unsigned verts, unsigned idxs) {
    g_fog_take = (g_fog_vcap != 0 && verts > g_fog_vcap) ? 1 : 0;
    fog_cap_note(verts, idxs, 0, g_fog_take);
}

void fog_idx_decide(unsigned verts, unsigned idxs) {
    g_fog_take = (g_fog_icap != 0 && idxs > g_fog_icap) ? 1 : 0;
    fog_cap_note(verts, idxs, 1, g_fog_take);
}

__attribute__((naked)) static void fog_entry_hook(void) {
    __asm__ __volatile__(
        "pushal\n\t"
        "movl 36(%esp), %eax\n\t"
        "pushl %eax\n\t"
        "call _fog_mesh_note\n\t"
        "addl $4, %esp\n\t"
        "popal\n\t"
        "pushl %ebp\n\t"
        "movl %esp, %ebp\n\t"
        "subl $0x68, %esp\n\t"
        "jmp *fog_entry_back\n\t");
}

__attribute__((naked)) static void fog_vert_hook(void) {
    __asm__ __volatile__(
        "pushf\n\t"
        "pushal\n\t"
        "movl 8(%ebp), %ecx\n\t"
        "movl 28(%esp), %edx\n\t"
        "pushl %edx\n\t"
        "pushl %ecx\n\t"
        "call _fog_vert_decide\n\t"
        "addl $8, %esp\n\t"
        "popal\n\t"
        "popf\n\t"
        "cmpl $0, g_fog_take\n\t"
        "jne 1f\n\t"
        "jmp *fog_vert_back\n\t"
        "1:\n\t"
        "jmp *fog_vert_skip\n\t");
}

__attribute__((naked)) static void fog_idx_hook(void) {
    __asm__ __volatile__(
        "pushf\n\t"
        "pushal\n\t"
        "movl 8(%ebp), %ecx\n\t"
        "movl 28(%esp), %edx\n\t"
        "pushl %edx\n\t"
        "pushl %ecx\n\t"
        "call _fog_idx_decide\n\t"
        "addl $8, %esp\n\t"
        "popal\n\t"
        "popf\n\t"
        "cmpl $0, g_fog_take\n\t"
        "jne 1f\n\t"
        "jmp *fog_idx_back\n\t"
        "1:\n\t"
        "jmp *fog_idx_skip\n\t");
}

static void fog_install_log(void) {
    unsigned char *entry, *vja, *ija;
    const unsigned char eexpect[6] = {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x68};
    const unsigned char vexpect[6] = {0x0F, 0x87, 0x1B, 0x01, 0x00, 0x00};
    const unsigned char iexpect[6] = {0x0F, 0x87, 0x08, 0x01, 0x00, 0x00};
    DWORD old = 0;
    unsigned imm = 0;
    if (!g_orig || !g_fogtex)
        return;
    memcpy(&imm, (unsigned char *)g_orig + 0x1DEE9 + 3, 4);
    if (imm >= 0x100u && imm <= 0x100000u)
        g_fog_vcap = imm;
    memcpy(&imm, (unsigned char *)g_orig + 0x1DEFE + 1, 4);
    if (imm >= 0x100u && imm <= 0x100000u)
        g_fog_icap = imm;
    entry = (unsigned char *)g_orig + 0x1DDDA;
    vja = (unsigned char *)g_orig + 0x1DEF0;
    ija = (unsigned char *)g_orig + 0x1DF03;
    if (memcmp(entry, eexpect, 6) == 0 && VirtualProtect(entry, 6, PAGE_EXECUTE_READWRITE, &old)) {
        fog_entry_back = entry + 6;
        entry[0] = 0xE9;
        *(int *)(entry + 1) = (int)((unsigned char *)fog_entry_hook - (entry + 5));
        entry[5] = 0x90;
        VirtualProtect(entry, 6, old, &old);
        FlushInstructionCache(GetCurrentProcess(), entry, 6);
    }
    if (memcmp(vja, vexpect, 6) == 0 && VirtualProtect(vja, 6, PAGE_EXECUTE_READWRITE, &old)) {
        fog_vert_back = vja + 6;
        fog_vert_skip = (unsigned char *)g_orig + 0x1E011;
        vja[0] = 0xE9;
        *(int *)(vja + 1) = (int)((unsigned char *)fog_vert_hook - (vja + 5));
        vja[5] = 0x90;
        VirtualProtect(vja, 6, old, &old);
        FlushInstructionCache(GetCurrentProcess(), vja, 6);
    }
    if (memcmp(ija, iexpect, 6) == 0 && VirtualProtect(ija, 6, PAGE_EXECUTE_READWRITE, &old)) {
        fog_idx_back = ija + 6;
        fog_idx_skip = (unsigned char *)g_orig + 0x1E011;
        ija[0] = 0xE9;
        *(int *)(ija + 1) = (int)((unsigned char *)fog_idx_hook - (ija + 5));
        ija[5] = 0x90;
        VirtualProtect(ija, 6, old, &old);
        FlushInstructionCache(GetCurrentProcess(), ija, 6);
    }
    edmw_log_always("fogtex hooks vcap=%u icap=%u\r\n", g_fog_vcap, g_fog_icap);
}

/* DrawTerrainFogOfWar skips a whole shroud above 9000 vertices
   (orig+0x1DEEC, opcode 81 7D 08, ja at 0x1DEF0) or 18432 indices
   (orig+0x1DEFF, opcode 3D, ja at 0x1DF03). Games\7 4ad7e62 looked for
   32768 and 65536, which this orig never has. Each write is the 4-byte
   immediate only. 65536 vertices is the INDEX16 ceiling. 393216 indices
   is six per vertex. The format byte stays INDEX16. water_cap_fix has
   already raised the shared creates and the index locks; a site already
   at the target is counted and not written. The terrain lock is still
   9000 at this point, and the shroud locks through it. */
static void patch_fogtex_idx(void) {
    static const unsigned vert_ok[] = { 0x2328u, 0x4000u, 0x8000u };
    static const unsigned idx_ok[] = { 0x4800u, 0x8000u, 0x10000u, 0x20000u };
    static const unsigned vert[] = {
        0x1DEEC, /* DrawTerrainFogOfWar verts>9000 */
        0x2C735, /* VSLockTerrainVBs; shroud calls 0x2C712 */
        0x24361  /* CreateVertexBuffers; already 65536 after water_cap_fix */
    };
    static const unsigned idx[] = {
        0x1DEFF, /* DrawTerrainFogOfWar indices>18432 */
        0x2400F, /* CreateIndexBuffers; already 393216 after water_cap_fix */
        0x2C3A9, /* VSLockIndexBuffer; shroud calls 0x2C382 */
        0x2539C  /* FFLockIndexBuffer; already 393216 after water_cap_fix */
    };
    int i, vert_n = 0, idx_n = 0;
    if (!g_fogtex_fix || !g_orig)
        return;
    for (i = 0; i < (int)(sizeof vert / sizeof vert[0]); i++)
        vert_n += patch_cap_imm_who(g_orig, vert[i], vert_ok, 3, 0x10000u, "fogtex");
    for (i = 0; i < (int)(sizeof idx / sizeof idx[0]); i++)
        idx_n += patch_cap_imm_who(g_orig, idx[i], idx_ok, 4, 0x60000u, "fogtex");
    edmw_log_always("fogtex vert=65536 sites=%d idx=393216 sites=%d\r\n", vert_n, idx_n);
}

/* Ripple, shore, shore-wave, and caustic sheets use the same reject as the
   fog shroud: one material over the cap is skipped whole (ja to the next
   material). farwater_fix left the vertex compares at 32768. nowater_fix
   left the index compares at 65536. The water vertex buffer is the stride-44
   buffer CreateVertexBuffers builds from the same ebx as 0x24361, which
   fogtex_fix already sets to 65536. The index buffer and both index locks
   are the shared ones fogtex_fix already sets to 393216. AddVertex returns
   the index in AX, and the water copy pushes index_count*2 bytes into a
   16-bit lock, so 65536 vertices is the ceiling. These sites are only the
   water compares and the water lock's fit check. */
static void patch_watercap(void) {
    static const unsigned vert_sites[] = {
        0x1E14A, /* DrawTerrainWater vertex reject, ja -> next material */
        0x1E399, /* DrawTerrainShoreLine vertex reject */
        0x1E5CE, /* DrawTerrainShoreWaves vertex reject */
        0x1E803, /* DrawTerrainWaterCaustic vertex reject */
        0x2C907  /* VSLockWaterVB cursor fit check */
    };
    static const unsigned idx_sites[] = {
        0x1E15D, /* DrawTerrainWater index reject */
        0x1E3AC, /* DrawTerrainShoreLine index reject */
        0x1E5E1, /* DrawTerrainShoreWaves index reject */
        0x1E816  /* DrawTerrainWaterCaustic index reject */
    };
    int i, vert_n = 0, idx_n = 0;
    unsigned vb = 0, ib = 0;
    if (!g_orig)
        return;
    for (i = 0; i < (int)(sizeof vert_sites / sizeof vert_sites[0]); i++)
        vert_n += patch_imm_to(g_orig, vert_sites[i], 0x8000u, 0x4000u, 0x10000u);
    for (i = 0; i < (int)(sizeof idx_sites / sizeof idx_sites[0]); i++)
        idx_n += patch_imm_to(g_orig, idx_sites[i], 0x10000u, 0x8000u, 0x60000u);
    memcpy(&vb, (unsigned char *)g_orig + 0x24361, 4);
    memcpy(&ib, (unsigned char *)g_orig + 0x2400F, 4);
    edmw_log_always("watercap vert=65536 sites=%d idx=393216 sites=%d vb=%u ib=%u\r\n",
        vert_n, idx_n, vb, ib);
}

/* DrawTerrain and DrawTerrainEdge skip a whole sheet above 9000 vertices
   or 18432 indices. Games\7 6fbb023 raised the same compares after earlier
   steps had already moved them to 32768 and 65536, and it assumed the
   shared buffers and the terrain lock were already 65536 and 393216.
   This orig is still at the stock immediates, so those from-values never
   matched and the sheet still dropped. 65536 vertices is the INDEX16
   ceiling (AddVertex returns the index in AX). 393216 indices is six per
   vertex. The create counts and the lock fit checks move with the
   compares. The index buffer format stays INDEX16. */
static void patch_landcap(void) {
    static const unsigned vert_ok[] = { 0x2328u, 0x4000u, 0x8000u };
    static const unsigned idx_ok[] = { 0x4800u, 0x8000u, 0x10000u };
    static const unsigned vert[] = {
        0x1D930, /* DrawTerrain verts>9000, ja skips the sheet */
        0x1DC6B, /* DrawTerrainEdge verts>9000 */
        0x2C735, /* VSLockTerrainVBs cursor + count */
        0x2564B, /* FFLockQuadVB cursor + count */
        0x2C4E4, /* VSLockModelVBs cursor + count */
        0x24361  /* CreateVertexBuffers count; terrain VB at +0x450 uses it */
    };
    static const unsigned idx[] = {
        0x1D943, /* DrawTerrain indices>18432 */
        0x1DC7E, /* DrawTerrainEdge indices>18432 */
        0x2400F, /* CreateIndexBuffers count; land IB at +0x430 reuses it */
        0x2C3A9  /* VSLockIndexBuffer capacity */
    };
    int i, vert_n = 0, idx_n = 0;
    if (!g_landcap_fix || !g_orig)
        return;
    for (i = 0; i < (int)(sizeof vert / sizeof vert[0]); i++)
        vert_n += patch_cap_imm(g_orig, vert[i], vert_ok, 3, 0x10000u);
    for (i = 0; i < (int)(sizeof idx / sizeof idx[0]); i++)
        idx_n += patch_cap_imm(g_orig, idx[i], idx_ok, 3, 0x60000u);
    edmw_log_always("landcap vert=65536 sites=%d idx=393216 sites=%d\r\n",
        vert_n, idx_n);
}

/* Call sites of the predicate, each one whole E8. Nothing branches
   inside those five bytes. The hook only counts; the predicate still runs. */
static unsigned g_pred_n, g_pred_pass, g_pred_fail, g_pred_tail1, g_pred_tail0;
static unsigned g_pred_r[9];
static unsigned g_pred_fb[4], g_pred_fc[4];
static int g_pred_fn;
static int g_pred_ch;
static float g_pred_cmin, g_pred_cmax;
static unsigned g_pred_db[2], g_pred_dc[2];
static int g_pred_dn;

static unsigned pred_u32(const void *p) {
    unsigned v = 0;
    memcpy(&v, p, 4);
    return v;
}

static void pred_note_f(unsigned bits) {
    int i;
    for (i = 0; i < g_pred_fn; i++) {
        if (g_pred_fb[i] == bits) {
            g_pred_fc[i]++;
            return;
        }
    }
    if (g_pred_fn < 4) {
        g_pred_fb[g_pred_fn] = bits;
        g_pred_fc[g_pred_fn] = 1;
        g_pred_fn++;
    }
}

static void pred_note_c(unsigned bits) {
    float f = 0.f;
    memcpy(&f, &bits, 4);
    if (!g_pred_ch) {
        g_pred_cmin = g_pred_cmax = f;
        g_pred_ch = 1;
        return;
    }
    if (f < g_pred_cmin)
        g_pred_cmin = f;
    if (f > g_pred_cmax)
        g_pred_cmax = f;
}

static void pred_note_d(unsigned bits) {
    int i;
    for (i = 0; i < g_pred_dn; i++) {
        if (g_pred_db[i] == bits) {
            g_pred_dc[i]++;
            return;
        }
    }
    if (g_pred_dn < 2) {
        g_pred_db[g_pred_dn] = bits;
        g_pred_dc[g_pred_dn] = 1;
        g_pred_dn++;
    }
}

static unsigned char __stdcall farwater_pred_hook(void *arg1, void *arg2) {
    typedef unsigned char (__stdcall *PredFn)(void *, void *);
    PredFn orig = (PredFn)(uintptr_t)0x52B47Fu;
    unsigned char *a = (unsigned char *)arg1;
    unsigned char *b = (unsigned char *)arg2;
    unsigned char ret;
    float pan = 0.f;
    int reason = 0;
    memcpy(&pan, (void *)(uintptr_t)0x0099FB60u, 4);
    if (pan >= 0.05f && pan <= 4.f) {
        unsigned char ena = *(volatile unsigned char *)(uintptr_t)0x0099EAACu;
        unsigned char *w = *(unsigned char **)(uintptr_t)0x00992528u;
        if ((uintptr_t)w >= 0x10000u)
            pred_note_d(pred_u32(w + 0xD0));
        if (ena == 0) {
            reason = 1;
        } else if ((uintptr_t)a < 0x10000u) {
            reason = 2;
        } else {
            unsigned char *p = *(unsigned char **)(a + 0x16C);
            pred_note_f(pred_u32(a + 0x1B4));
            pred_note_c(pred_u32(a + 0x3C));
            if ((uintptr_t)p < 0x10000u || p[0x1AC1] == 0)
                reason = 3;
            else if ((uintptr_t)b < 0x10000u)
                reason = 4;
            else {
                unsigned char *q = *(unsigned char **)(b + 0x64);
                if ((uintptr_t)q < 0x10000u || q[0x343] == 0)
                    reason = 5;
                else if (pred_u32(a + 0x1B4) != 0x3F800000u)
                    reason = 6;
                else if ((uintptr_t)w < 0x10000u)
                    reason = 7;
                else if (pred_u32(w + 0xD0) == 0u)
                    reason = 8;
                else
                    reason = 0;
            }
        }
    }
    ret = orig(arg1, arg2);
    if (pan >= 0.05f && pan <= 4.f) {
        g_pred_n++;
        if (ret)
            g_pred_pass++;
        else
            g_pred_fail++;
        if (reason == 0) {
            if (ret)
                g_pred_tail1++;
            else
                g_pred_tail0++;
        }
        if (reason >= 0 && reason <= 8)
            g_pred_r[reason]++;
    }
    return ret;
}

static void patch_farwater_pred_log(void) {
    static const unsigned sites[4] = {0x52D7B4u, 0x52DC90u, 0x52F658u, 0x530095u};
    static const unsigned char expect[4][5] = {
        {0xE8, 0xC6, 0xDC, 0xFF, 0xFF},
        {0xE8, 0xEA, 0xD7, 0xFF, 0xFF},
        {0xE8, 0x22, 0xBE, 0xFF, 0xFF},
        {0xE8, 0xE5, 0xB3, 0xFF, 0xFF}
    };
    int i, done = 0;
    for (i = 0; i < 4; i++) {
        unsigned char *p = (unsigned char *)(uintptr_t)sites[i];
        DWORD old = 0;
        int rel;
        if (memcmp(p, expect[i], 5) != 0)
            continue;
        if (!VirtualProtect(p, 5, PAGE_EXECUTE_READWRITE, &old))
            continue;
        rel = (int)((unsigned char *)farwater_pred_hook - (p + 5));
        p[0] = 0xE8;
        memcpy(p + 1, &rel, 4);
        VirtualProtect(p, 5, old, &old);
        FlushInstructionCache(GetCurrentProcess(), p, 5);
        done++;
    }
    edmw_log_always("farwater pred hooks=%d\r\n", done);
}

void edmw_farwater_pred_dump(void) {
    int i;
    unsigned fb[4], fc[4], db[2], dc[2];
    for (i = 0; i < 4; i++) {
        fb[i] = i < g_pred_fn ? g_pred_fb[i] : 0;
        fc[i] = i < g_pred_fn ? g_pred_fc[i] : 0;
    }
    for (i = 0; i < 2; i++) {
        db[i] = i < g_pred_dn ? g_pred_db[i] : 0;
        dc[i] = i < g_pred_dn ? g_pred_dc[i] : 0;
    }
    edmw_log_always(
        "farwater pred n=%u pass=%u fail=%u tail1=%u tail0=%u r1=%u r2=%u r3=%u r4=%u r5=%u r6=%u r7=%u r8=%u f0=%08X/%u f1=%08X/%u f2=%08X/%u f3=%08X/%u cmin=%.3f cmax=%.3f d0=%08X/%u d1=%08X/%u\r\n",
        g_pred_n, g_pred_pass, g_pred_fail, g_pred_tail1, g_pred_tail0,
        g_pred_r[1], g_pred_r[2], g_pred_r[3], g_pred_r[4], g_pred_r[5],
        g_pred_r[6], g_pred_r[7], g_pred_r[8],
        fb[0], fc[0], fb[1], fc[1], fb[2], fc[2], fb[3], fc[3],
        g_pred_ch ? g_pred_cmin : 0.f, g_pred_ch ? g_pred_cmax : 0.f,
        db[0], dc[0], db[1], dc[1]);
    g_pred_n = g_pred_pass = g_pred_fail = g_pred_tail1 = g_pred_tail0 = 0;
    memset(g_pred_r, 0, sizeof g_pred_r);
    g_pred_fn = 0;
    g_pred_ch = 0;
    g_pred_cmin = g_pred_cmax = 0.f;
    g_pred_dn = 0;
}

/* The four technique-constructor epilogues never returned on a bad launch
   (tech hooks=4, no tech n= line). A null element is stored earlier:
   the archive read into EEROUnit+0x154, the vector copy at 0x52C15D,
   the id fixup at 0x650603, and the menu child list rebuilt at 0x742B47.
   Those are the writers now. Nothing here changes a result or skips a null. */

static int nw_unit_logged_fail = 0;
static unsigned nw_copy_stk[4];
static int nw_copy_depth = 0;
unsigned nw_ui_hold = 0;
void *nw_val_in_back = 0;
void *nw_pre_back = 0;
void *nw_keep_back = 0;
void *nw_fail_back = 0;

typedef struct {
    unsigned writer, rast, flags, seen, kept, first;
    int lines, fails;
} NwVal;

static NwVal nw_val[4];
static int nw_val_depth = 0;

static void nw_hex(unsigned v, char *out, int cap)
{
    if (cap < 9)
        return;
    wsprintfA(out, "%08X", v);
}

static int nw_ascii_path(unsigned p, char *out, int cap)
{
    int i, n = 0, mark = 0;
    if (!ptr_ok(p) || cap < 2)
        return 0;
    for (i = 0; i < 80 && n < cap - 1; i++) {
        unsigned char c;
        if (!ptr_ok(p + (unsigned)i))
            break;
        c = *(volatile unsigned char *)(uintptr_t)(p + (unsigned)i);
        if (c == 0)
            break;
        if (c < 32 || c > 126)
            return 0;
        if (c == '.' || c == '\\' || c == '/')
            mark = 1;
        out[n++] = (char)c;
    }
    out[n] = 0;
    return mark && n >= 4;
}

static void nw_probe_name(unsigned obj, char *out, int cap)
{
    int off;
    lstrcpynA(out, "unavailable", cap);
    if (!ptr_ok(obj))
        return;
    for (off = 0; off <= 0x80; off += 4) {
        char tmp[88];
        unsigned p;
        if (!ptr_ok(obj + (unsigned)off))
            break;
        p = peek32(obj + (unsigned)off);
        if (nw_ascii_path(p, tmp, (int)sizeof tmp)) {
            lstrcpynA(out, tmp, cap);
            return;
        }
    }
}

/* begin/end are the vector's pointer pair. slot0 is element 0.
   nullat is the first null index in the first four slots, or none. */
static void nw_describe(unsigned begin, unsigned end, char *slot0, char *count, char *nullat, unsigned *null_dest)
{
    unsigned n, s, i;
    lstrcpynA(slot0, "unavailable", 16);
    lstrcpynA(count, "unavailable", 16);
    lstrcpynA(nullat, "unavailable", 16);
    if (null_dest)
        *null_dest = 0;
    if (begin == 0 && end == 0) {
        lstrcpynA(slot0, "empty", 16);
        lstrcpynA(count, "0", 16);
        lstrcpynA(nullat, "none", 16);
        return;
    }
    if (begin < 0x10000u || end < begin || ((end - begin) & 3u) != 0 || !ptr_ok(begin))
        return;
    n = (end - begin) / 4u;
    wsprintfA(count, "%u", n);
    if (n == 0) {
        lstrcpynA(slot0, "empty", 16);
        lstrcpynA(nullat, "none", 16);
        return;
    }
    if (!ptr_ok(begin))
        return;
    s = peek32(begin);
    if (s == 0)
        lstrcpynA(slot0, "null", 16);
    else
        nw_hex(s, slot0, 16);
    lstrcpynA(nullat, "none", 16);
    for (i = 0; i < 4 && i < n; i++) {
        unsigned a = begin + i * 4u;
        if (!ptr_ok(a)) {
            lstrcpynA(nullat, "unavailable", 16);
            break;
        }
        if (peek32(a) == 0) {
            wsprintfA(nullat, "%u", i);
            if (null_dest)
                *null_dest = a;
            break;
        }
    }
}

static void nw_nullins(const char *kind, unsigned dest, unsigned creator, unsigned writer)
{
    static int n = 0;
    char mod[96];
    if (!edmw_objlog_on() || n >= 8)
        return;
    n++;
    edmw_objlog_mod(writer, mod, (int)sizeof mod);
    edmw_objlog_line("nullins n=%d kind=%s dest=%08X val=00000000 creator=%08X writer=%s\r\n",
        n, kind, dest, creator, mod);
}

void nw_null_store(unsigned dest, unsigned prev, unsigned id, unsigned writer)
{
    static int n = 0;
    char mod[96];
    if (!edmw_objlog_on())
        return;
    nw_nullins("fixup", dest, 0, writer);
    if (n >= 8)
        return;
    n++;
    edmw_objlog_mod(writer, mod, (int)sizeof mod);
    edmw_objlog_line("fixup n=%d dest=%08X prev=%08X id=%08X val=00000000 writer=%s\r\n",
        n, dest, prev, id, mod);
}

void nw_resolved(unsigned dest, unsigned val, unsigned writer)
{
    static int n = 0;
    char mod[96];
    if (!edmw_objlog_on())
        return;
    if (val == 0)
        nw_nullins("resolve", dest, val, writer);
    if (writer != 0x65A328u)
        return;
    if (n >= 8)
        return;
    n++;
    edmw_objlog_mod(writer, mod, (int)sizeof mod);
    edmw_objlog_line("ins154 n=%d dest=%08X val=%08X creator=%08X writer=%s\r\n",
        n, dest, val, val, mod);
}

static void nw_emit_unit(const char *tag, unsigned result, unsigned self, unsigned stream, unsigned writer)
{
    char mod[96], name[96], vt[16], slot[16], begin_s[16], end_s[16], count[16], nullat[16];
    unsigned begin = 0, end = 0, null_dest = 0;
    lstrcpynA(vt, "unavailable", (int)sizeof vt);
    lstrcpynA(begin_s, "unavailable", (int)sizeof begin_s);
    lstrcpynA(end_s, "unavailable", (int)sizeof end_s);
    lstrcpynA(slot, "unavailable", (int)sizeof slot);
    lstrcpynA(count, "unavailable", (int)sizeof count);
    lstrcpynA(nullat, "unavailable", (int)sizeof nullat);
    if (ptr_ok(self))
        nw_hex(peek32(self), vt, (int)sizeof vt);
    if (ptr_ok(self + 0x158u) && ptr_ok(self + 0x15Cu)) {
        begin = peek32(self + 0x158u);
        end = peek32(self + 0x15Cu);
        nw_hex(begin, begin_s, (int)sizeof begin_s);
        nw_hex(end, end_s, (int)sizeof end_s);
        nw_describe(begin, end, slot, count, nullat, &null_dest);
    }
    (void)null_dest;
    nw_probe_name(stream, name, (int)sizeof name);
    edmw_objlog_mod(writer, mod, (int)sizeof mod);
    edmw_objlog_line("%s self=%08X vt=%s result=%08X slot0=%s begin=%s end=%s count=%s nullat=%s writer=%s name=%s\r\n",
        tag, self, vt, result, slot, begin_s, end_s, count, nullat, mod, name);
}

void nw_unitvec(unsigned result, unsigned self, unsigned stream, unsigned writer)
{
    static int oks = 0;
    static int bads = 0;
    int bad;
    char slot[16], count[16], nullat[16];
    unsigned begin = 0, end = 0, null_dest = 0;
    if (result != 0)
        nw_unit_logged_fail = 1;
    if (!edmw_objlog_on())
        return;
    if (ptr_ok(self + 0x158u) && ptr_ok(self + 0x15Cu)) {
        begin = peek32(self + 0x158u);
        end = peek32(self + 0x15Cu);
        nw_describe(begin, end, slot, count, nullat, &null_dest);
    }
    if (null_dest != 0)
        nw_nullins("unitvec", null_dest, result, writer);
    bad = (result != 0) || (null_dest != 0);
    if (!bad) {
        if (oks >= 8)
            return;
        oks++;
    } else {
        if (bads >= 16)
            return;
        bads++;
    }
    nw_emit_unit(result != 0 ? "loadfail" : "unitvec", result, self, stream, writer);
}

void nw_load_end(unsigned result, unsigned self, unsigned stream, unsigned writer)
{
    static int n = 0;
    int dup = nw_unit_logged_fail;
    nw_unit_logged_fail = 0;
    if (!edmw_objlog_on() || result == 0 || dup)
        return;
    if (ptr_ok(self + 0x158u) && ptr_ok(self + 0x15Cu)) {
        char slot[16], count[16], nullat[16];
        unsigned begin = peek32(self + 0x158u);
        unsigned end = peek32(self + 0x15Cu);
        unsigned null_dest = 0;
        nw_describe(begin, end, slot, count, nullat, &null_dest);
        if (null_dest != 0)
            nw_nullins("unitvec", null_dest, result, writer);
    }
    if (n >= 16)
        return;
    n++;
    nw_emit_unit("loadfail", result, self, stream, writer);
}

void nw_copy_push(unsigned src)
{
    if (nw_copy_depth >= 0 && nw_copy_depth < 4)
        nw_copy_stk[nw_copy_depth] = src;
    if (nw_copy_depth < 8)
        nw_copy_depth++;
}

void nw_copy_note(unsigned dest_obj, unsigned src_obj, unsigned creator)
{
    static int n = 0;
    unsigned src = 0;
    unsigned sb = 0, se = 0, db = 0, de = 0, null_dest = 0;
    char sslot[16], dslot[16], scount[16], dcount[16], snull[16], dnull[16], mod[96];
    (void)dest_obj;
    (void)src_obj;
    if (nw_copy_depth > 0) {
        nw_copy_depth--;
        if (nw_copy_depth < 4)
            src = nw_copy_stk[nw_copy_depth];
    }
    lstrcpynA(sslot, "unavailable", (int)sizeof sslot);
    lstrcpynA(dslot, "unavailable", (int)sizeof dslot);
    lstrcpynA(scount, "unavailable", (int)sizeof scount);
    lstrcpynA(dcount, "unavailable", (int)sizeof dcount);
    lstrcpynA(snull, "unavailable", (int)sizeof snull);
    lstrcpynA(dnull, "unavailable", (int)sizeof dnull);
    if (!edmw_objlog_on())
        return;
    if (ptr_ok(src) && ptr_ok(src + 4u) && ptr_ok(src + 8u)) {
        sb = peek32(src + 4u);
        se = peek32(src + 8u);
        nw_describe(sb, se, sslot, scount, snull, 0);
    }
    if (ptr_ok(creator) && ptr_ok(creator + 4u) && ptr_ok(creator + 8u)) {
        db = peek32(creator + 4u);
        de = peek32(creator + 8u);
        nw_describe(db, de, dslot, dcount, dnull, &null_dest);
    }
    if (null_dest != 0)
        nw_nullins("veccopy", null_dest, creator, 0x52C15Du);
    if (n >= 8 && null_dest == 0)
        return;
    if (n >= 16)
        return;
    n++;
    edmw_objlog_mod(0x52C15Du, mod, (int)sizeof mod);
    edmw_objlog_line("veccopy n=%d dest=%08X src=%08X dslot=%s sslot=%s dcount=%s scount=%s nullat=%s creator=%08X writer=%s\r\n",
        n, creator, src, dslot, sslot, dcount, scount, dnull, creator, mod);
    (void)snull;
}

void nw_ui_note(unsigned obj, unsigned caller, unsigned creator)
{
    static int n = 0;
    unsigned begin = 0, end = 0, null_dest = 0;
    char vt[16], slot[16], count[16], nullat[16], bs[16], es[16], wmod[96], cmod[96];
    lstrcpynA(vt, "unavailable", (int)sizeof vt);
    lstrcpynA(bs, "unavailable", (int)sizeof bs);
    lstrcpynA(es, "unavailable", (int)sizeof es);
    lstrcpynA(slot, "unavailable", (int)sizeof slot);
    lstrcpynA(count, "unavailable", (int)sizeof count);
    lstrcpynA(nullat, "unavailable", (int)sizeof nullat);
    if (!edmw_objlog_on())
        return;
    if (ptr_ok(obj))
        nw_hex(peek32(obj), vt, (int)sizeof vt);
    if (ptr_ok(obj + 0x1E8u) && ptr_ok(obj + 0x1ECu)) {
        begin = peek32(obj + 0x1E8u);
        end = peek32(obj + 0x1ECu);
        nw_hex(begin, bs, (int)sizeof bs);
        nw_hex(end, es, (int)sizeof es);
        nw_describe(begin, end, slot, count, nullat, &null_dest);
    }
    if (null_dest != 0)
        nw_nullins("uilist", null_dest, creator, 0x742B47u);
    if (n >= 16 && null_dest == 0)
        return;
    if (n >= 24)
        return;
    n++;
    edmw_objlog_mod(0x742B47u, wmod, (int)sizeof wmod);
    edmw_objlog_mod(caller, cmod, (int)sizeof cmod);
    edmw_objlog_line("uilist n=%d obj=%08X vt=%s slot0=%s begin=%s end=%s count=%s nullat=%s creator=%08X writer=%s caller=%s\r\n",
        n, obj, vt, slot, bs, es, count, nullat, creator, wmod, cmod);
}

void nw_val_enter(unsigned manager, unsigned writer, unsigned rast, unsigned flags)
{
    (void)manager;
    edmw_objlog_set_tech(0);
    if (nw_val_depth < 4) {
        NwVal *f = &nw_val[nw_val_depth];
        f->writer = writer;
        f->rast = rast;
        f->flags = flags;
        f->seen = 0;
        f->kept = 0;
        f->first = 0;
        f->lines = 0;
        f->fails = 0;
    }
    if (nw_val_depth < 8)
        nw_val_depth++;
}

void nw_val_one(unsigned tech, unsigned hr)
{
    int slot;
    NwVal *f;
    char mod[96], vt[16], q[16];
    edmw_objlog_set_tech(0);
    if (!edmw_objlog_on())
        return;
    slot = nw_val_depth > 0 ? nw_val_depth - 1 : 0;
    if (slot > 3)
        slot = 3;
    f = &nw_val[slot];
    f->seen++;
    if (hr == 0) {
        f->kept++;
        if (f->first == 0)
            f->first = tech;
    }
    if (hr == 0) {
        if (f->lines >= 32)
            return;
    } else {
        if (f->fails >= 32)
            return;
        f->fails++;
    }
    f->lines++;
    lstrcpynA(vt, "unavailable", (int)sizeof vt);
    lstrcpynA(q, "unavailable", (int)sizeof q);
    if (ptr_ok(tech)) {
        nw_hex(peek32(tech), vt, (int)sizeof vt);
        if (ptr_ok(tech + 0xCu))
            nw_hex(peek32(tech + 0xCu), q, (int)sizeof q);
    }
    edmw_objlog_mod(f->writer, mod, (int)sizeof mod);
    edmw_objlog_line("valone n=%d hr=%08X kept=%u tech=%08X vt=%s q=%s writer=%s\r\n",
        f->lines, hr, hr == 0 ? 1u : 0u, tech, vt, q, mod);
}

void nw_val_leave(void)
{
    static int n = 0;
    int slot;
    NwVal *f;
    char mod[96], first[16];
    edmw_objlog_set_tech(0);
    if (nw_val_depth <= 0)
        return;
    nw_val_depth--;
    if (!edmw_objlog_on())
        return;
    slot = nw_val_depth;
    if (slot < 0 || slot >= 4)
        return;
    if (n >= 24)
        return;
    n++;
    f = &nw_val[slot];
    if (f->kept == 0 || f->first == 0)
        lstrcpynA(first, "null", (int)sizeof first);
    else
        nw_hex(f->first, first, (int)sizeof first);
    edmw_objlog_mod(f->writer, mod, (int)sizeof mod);
    edmw_objlog_line("valtech n=%d seen=%u kept=%u first=%s rast=%08X flags=%08X writer=%s\r\n",
        n, f->seen, f->kept, first, f->rast, f->flags, mod);
}

void nw_get_note(unsigned tech, unsigned writer)
{
    static int n = 0;
    static int oks = 0;
    static int nulls = 0;
    char mod[96], vt[16], q[16], pick[16];
    if (!edmw_objlog_on())
        return;
    if (tech == 0) {
        if (nulls >= 16)
            return;
        nulls++;
        lstrcpynA(pick, "null", (int)sizeof pick);
    } else {
        if (oks >= 32)
            return;
        oks++;
        nw_hex(tech, pick, (int)sizeof pick);
    }
    n++;
    lstrcpynA(vt, "unavailable", (int)sizeof vt);
    lstrcpynA(q, "unavailable", (int)sizeof q);
    if (tech != 0 && ptr_ok(tech)) {
        nw_hex(peek32(tech), vt, (int)sizeof vt);
        if (ptr_ok(tech + 0xCu))
            nw_hex(peek32(tech + 0xCu), q, (int)sizeof q);
    }
    edmw_objlog_mod(writer, mod, (int)sizeof mod);
    edmw_objlog_line("gettech n=%d pick=%s vt=%s q=%s writer=%s\r\n",
        n, pick, vt, q, mod);
}

__attribute__((naked)) static void nw_null_hook(void) {
    __asm__ __volatile__(
        "cmpl %edi, (%eax)\n\t"
        "jne 1f\n\t"
        "pushal\n\t"
        "pushl 4(%ebp)\n\t"
        "pushl %edi\n\t"
        "pushl (%esi)\n\t"
        "pushl %esi\n\t"
        "call _nw_null_store\n\t"
        "addl $16, %esp\n\t"
        "popal\n\t"
        "andl $0, (%esi)\n\t"
        "pushl $0x650627\n\t"
        "ret\n\t"
        "1:\n\t"
        "pushl $0x650608\n\t"
        "ret\n\t");
}

__attribute__((naked)) static void nw_store_hook(void) {
    __asm__ __volatile__(
        "movl (%eax), %eax\n\t"
        "movl 0x10(%eax), %eax\n\t"
        "movl %eax, (%esi)\n\t"
        "pushfl\n\t"
        "cmpl $0, %eax\n\t"
        "je 2f\n\t"
        "cmpl $0x65A328, 4(%ebp)\n\t"
        "jne 3f\n\t"
        "2:\n\t"
        "pushal\n\t"
        "pushl 4(%ebp)\n\t"
        "pushl %eax\n\t"
        "pushl %esi\n\t"
        "call _nw_resolved\n\t"
        "addl $12, %esp\n\t"
        "popal\n\t"
        "3:\n\t"
        "popfl\n\t"
        "pushl $0x650627\n\t"
        "ret\n\t");
}

__attribute__((naked)) static void nw_unit_hook(void) {
    __asm__ __volatile__(
        "pushal\n\t"
        "pushl 4(%ebp)\n\t"
        "pushl %edi\n\t"
        "pushl %esi\n\t"
        "pushl %eax\n\t"
        "call _nw_unitvec\n\t"
        "addl $16, %esp\n\t"
        "popal\n\t"
        "testl %eax, %eax\n\t"
        "jne 1f\n\t"
        "pushl $0x57630A\n\t"
        "ret\n\t"
        "1:\n\t"
        "pushl $0x57639A\n\t"
        "ret\n\t");
}

__attribute__((naked)) static void nw_load_end_hook(void) {
    __asm__ __volatile__(
        "pushfl\n\t"
        "pushal\n\t"
        "pushl 4(%ebp)\n\t"
        "pushl %edi\n\t"
        "pushl %esi\n\t"
        "pushl %eax\n\t"
        "call _nw_load_end\n\t"
        "addl $16, %esp\n\t"
        "popal\n\t"
        "popfl\n\t"
        "popl %edi\n\t"
        "popl %esi\n\t"
        "popl %ebx\n\t"
        "leave\n\t"
        "ret $0xC\n\t");
}

__attribute__((naked)) static void nw_copy_hook(void) {
    __asm__ __volatile__(
        "pushl %ecx\n\t"
        "pushl 4(%esp)\n\t"
        "call _nw_copy_push\n\t"
        "addl $4, %esp\n\t"
        "popl %ecx\n\t"
        "movl $0x4540EF, %eax\n\t"
        "call *%eax\n\t"
        "pushfl\n\t"
        "pushl %eax\n\t"
        "pushl %edi\n\t"
        "pushl %esi\n\t"
        "call _nw_copy_note\n\t"
        "addl $12, %esp\n\t"
        "popfl\n\t"
        "pushl $0x52C162\n\t"
        "ret\n\t");
}

__attribute__((naked)) static void nw_ui_hook(void) {
    __asm__ __volatile__(
        "movl $0x596A91, %eax\n\t"
        "call *%eax\n\t"
        "movl %eax, nw_ui_hold\n\t"
        "pushfl\n\t"
        "pushl nw_ui_hold\n\t"
        "pushl 4(%ebp)\n\t"
        "pushl %esi\n\t"
        "call _nw_ui_note\n\t"
        "addl $12, %esp\n\t"
        "popfl\n\t"
        "movl nw_ui_hold, %eax\n\t"
        "pushl $0x742B4C\n\t"
        "ret\n\t");
}

__attribute__((naked)) static void nw_val_in_hook(void) {
    __asm__ __volatile__(
        "pushal\n\t"
        "pushl 40(%esp)\n\t"
        "pushl 40(%esp)\n\t"
        "pushl 40(%esp)\n\t"
        "pushl 36(%esp)\n\t"
        "call _nw_val_enter\n\t"
        "addl $16, %esp\n\t"
        "popal\n\t"
        "pushl %ebp\n\t"
        "movl %esp, %ebp\n\t"
        "subl $0x24, %esp\n\t"
        "jmp *nw_val_in_back\n\t");
}

__attribute__((naked)) static void nw_pre_hook(void) {
    __asm__ __volatile__(
        "pushal\n\t"
        "pushl %esi\n\t"
        "call _edmw_objlog_set_tech\n\t"
        "addl $4, %esp\n\t"
        "popal\n\t"
        "pushl 8(%ebp)\n\t"
        "movl (%esi), %eax\n\t"
        "movl %esi, %ecx\n\t"
        "call *8(%eax)\n\t"
        "jmp *nw_pre_back\n\t");
}

__attribute__((naked)) static void nw_val_one_hook(void) {
    __asm__ __volatile__(
        "pushfl\n\t"
        "pushal\n\t"
        "pushl %eax\n\t"
        "pushl %esi\n\t"
        "call _nw_val_one\n\t"
        "addl $8, %esp\n\t"
        "popal\n\t"
        "popfl\n\t"
        "testl %eax, %eax\n\t"
        "jne 1f\n\t"
        "movl 0xC(%esi), %eax\n\t"
        "jmp *nw_keep_back\n\t"
        "1:\n\t"
        "jmp *nw_fail_back\n\t");
}

__attribute__((naked)) static void nw_val_out_hook(void) {
    __asm__ __volatile__(
        "pushfl\n\t"
        "pushal\n\t"
        "call _nw_val_leave\n\t"
        "popal\n\t"
        "popfl\n\t"
        "popl %edi\n\t"
        "popl %esi\n\t"
        "popl %ebx\n\t"
        "leave\n\t"
        "ret $8\n\t");
}

__attribute__((naked)) static void nw_get_hook(void) {
    __asm__ __volatile__(
        "pushfl\n\t"
        "pushal\n\t"
        "pushl 4(%ebp)\n\t"
        "pushl %ebx\n\t"
        "call _nw_get_note\n\t"
        "addl $8, %esp\n\t"
        "popal\n\t"
        "popfl\n\t"
        "movl %ebx, %eax\n\t"
        "popl %ebx\n\t"
        "leave\n\t"
        "ret $0x10\n\t");
}

static int objlog_patch_epi(unsigned va, const unsigned char *expect, int n, void *hook) {
    unsigned char *p = (unsigned char *)(uintptr_t)va;
    DWORD old = 0;
    int i;
    for (i = 0; i < n; i++) {
        if (p[i] != expect[i])
            return 0;
    }
    if (!VirtualProtect(p, (SIZE_T)n, PAGE_EXECUTE_READWRITE, &old))
        return 0;
    p[0] = 0xE9;
    *(int *)(p + 1) = (int)((unsigned char *)hook - (p + 5));
    for (i = 5; i < n; i++)
        p[i] = 0x90;
    VirtualProtect(p, (SIZE_T)n, old, &old);
    FlushInstructionCache(GetCurrentProcess(), p, (SIZE_T)n);
    return 1;
}

/* The lobby screen, remembered when its fill runs. The climate combo is
   child slot 181, byte offset 0x2D4 in the array at screen+0x2B0.
   Choice 0 leaves the stock Ending Epoch copy. 1 desert, 2 plains, 3 snow.
   The value is written only onto EERandomMap+0x4A0, never onto options+0x4D0. */
void *climate_fill_back;
void *climate_start_back;
void *climate_roll_back;
void *climate_title_back;
int g_climate_fill;
static void *g_climate_screen;
static void *g_climate_combo;
static int g_climate_choice;
/* climate_sync=1 appends this to the options stream. -1 leaves the stock
   copy at 0x79B534. 2, 0, and 100 are Desert, Plains, and Snow. */
static int g_climate_sync;
static int g_climate_have;
static int g_climate_bad;
static int g_climate_code = -1;
/* Set while EEServer/EEClient at [0x99FD8C] was seen. Map gen often runs
   after that pointer is cleared, so the roll cannot test it again. */
static int g_climate_saw_mp;
static int g_climate_last_sent = 0x7fffffff;
static int g_climate_opt_on;
int g_climate_block;
/* VFY1 tail: magic then the first 4 SHA-256 bytes. 8 bytes after CLM1. */
static int g_verify_bad;
static int g_verify_told;
static int g_verify_peer_have;
static unsigned g_verify_peer;
static unsigned g_verify_local;
static int g_verify_local_ok;

void climate_note_screen(void *screen) {
    unsigned char *arr;
    void *combo;
    g_climate_fill = 0;
    g_climate_screen = screen;
    if (!screen)
        return;
    arr = *(unsigned char **)((unsigned char *)screen + 0x2B0);
    if (!arr)
        return;
    combo = *(void **)(arr + 0x2D4);
    if (!combo || combo == g_climate_combo)
        return;
    g_climate_combo = combo;
    g_climate_fill = 1;
    edmw_log_always("climate combo %08X\r\n", (unsigned)(uintptr_t)combo);
}

void climate_snapshot(void) {
    unsigned char *screen = g_climate_screen;
    unsigned char *arr;
    unsigned char *combo;
    int idx;
    if (!screen)
        return;
    arr = *(unsigned char **)(screen + 0x2B0);
    if (!arr)
        return;
    combo = *(unsigned char **)(arr + 0x2D4);
    if (!combo)
        return;
    idx = *(int *)(combo + 0x100);
    if (idx < 0 || idx > 3)
        idx = 0;
    g_climate_choice = idx;
    edmw_log_always("climate choice %d\r\n", idx);
}

/* [0x99FD90] is EEGameSpy. A direct lobby leaves it 0. Map size sends
   through [0x99FD8C] (EEServer on the host, EEClient on the joiner). */
static int climate_host_byte(void);
static int climate_mp(void) {
    return ptr_ok(peek32(0x0099FD8Cu));
}

static int climate_code_from_choice(int idx) {
    if (idx == 1)
        return 2;
    if (idx == 2)
        return 0;
    if (idx == 3)
        return 100;
    return -1;
}

static int climate_choice_from_code(int code) {
    if (code == 2)
        return 1;
    if (code == 0)
        return 2;
    if (code == 100)
        return 3;
    return 0;
}

static void climate_apply_code(unsigned char *rm, int code) {
    if (code == -1)
        return;
    *(int *)(rm + 0x4A0) = code;
    g_roll_wrote = code;
    g_roll_seq++;
}

void climate_roll_note(unsigned char *rm, int stock) {
    static const int val[4] = {0, 2, 0, 100};
    static int n;
    unsigned char *opt;
    int end = -1, wrote = -1, choice = -1;
    if (!rm)
        return;
    opt = *(unsigned char **)(rm + 0x6FC);
    if (opt)
        end = *(int *)(opt + 0x4D0);
    if (g_climate_have && !g_climate_bad && (climate_mp() || g_climate_saw_mp)) {
        /* Same code on both peers, including -1. Local choice is the host
           only, and the joiner never clicked Start. */
        wrote = g_climate_code;
        choice = climate_choice_from_code(wrote);
        climate_apply_code(rm, wrote);
    } else if (!climate_mp() && !g_climate_saw_mp &&
               g_climate_choice >= 1 && g_climate_choice <= 3) {
        choice = g_climate_choice;
        wrote = val[choice];
        climate_apply_code(rm, wrote);
    }
    if (n < 24) {
        edmw_log_always(
            "climate roll n=%d stock=%d end=%d choice=%d wrote=%d sync=%d mp=%d saw=%d gamespy=%08X session=%08X\r\n",
            n, stock, end, choice, wrote, g_climate_have, climate_mp(), g_climate_saw_mp,
            peek32(0x0099FD90u), peek32(0x0099FD8Cu));
        n++;
    }
}

__attribute__((naked)) static void climate_fill_hook(void) {
    __asm__ __volatile__(
        "pushal\n\t"
        "pushl %ebx\n\t"
        "call _climate_note_screen\n\t"
        "addl $4, %esp\n\t"
        "popal\n\t"
        "cmpl $0, g_climate_fill\n\t"
        "je 1f\n\t"
        "movl 0x2B0(%ebx), %eax\n\t"
        "testl %eax, %eax\n\t"
        "je 1f\n\t"
        "movl 0x2D4(%eax), %ecx\n\t"
        "testl %ecx, %ecx\n\t"
        "je 1f\n\t"
        "movl 0x99FC90, %ecx\n\t"
        "leal -0x18(%ebp), %eax\n\t"
        "pushl %eax\n\t"
        "pushl $29025\n\t"
        "call *%edi\n\t"
        "leal -0x18(%ebp), %eax\n\t"
        "pushl %eax\n\t"
        "movl 0x2B0(%ebx), %eax\n\t"
        "movl 0x2D4(%eax), %ecx\n\t"
        "call *%esi\n\t"
        "movl 0x99FC90, %ecx\n\t"
        "leal -0x18(%ebp), %eax\n\t"
        "pushl %eax\n\t"
        "pushl $29030\n\t"
        "call *%edi\n\t"
        "leal -0x18(%ebp), %eax\n\t"
        "pushl %eax\n\t"
        "movl 0x2B0(%ebx), %eax\n\t"
        "movl 0x2D4(%eax), %ecx\n\t"
        "call *%esi\n\t"
        "movl 0x99FC90, %ecx\n\t"
        "leal -0x18(%ebp), %eax\n\t"
        "pushl %eax\n\t"
        "pushl $27001\n\t"
        "call *%edi\n\t"
        "leal -0x18(%ebp), %eax\n\t"
        "pushl %eax\n\t"
        "movl 0x2B0(%ebx), %eax\n\t"
        "movl 0x2D4(%eax), %ecx\n\t"
        "call *%esi\n\t"
        "movl 0x99FC90, %ecx\n\t"
        "leal -0x18(%ebp), %eax\n\t"
        "pushl %eax\n\t"
        "pushl $27021\n\t"
        "call *%edi\n\t"
        "leal -0x18(%ebp), %eax\n\t"
        "pushl %eax\n\t"
        "movl 0x2B0(%ebx), %eax\n\t"
        "movl 0x2D4(%eax), %ecx\n\t"
        "call *%esi\n\t"
        "pushl $0\n\t"
        "movl 0x2B0(%ebx), %eax\n\t"
        "movl 0x2D4(%eax), %ecx\n\t"
        "call *0x7E3294\n\t"
        "1:\n\t"
        "movl $5, 8(%ebp)\n\t"
        "jmp *climate_fill_back\n\t");
}

__attribute__((naked)) static void climate_start_hook(void) {
    __asm__ __volatile__(
        "pushl %ebp\n\t"
        "movl %esp, %ebp\n\t"
        "subl $0x64, %esp\n\t"
        "pushal\n\t"
        "call _climate_before_start\n\t"
        "popal\n\t"
        "cmpl $0, g_climate_block\n\t"
        "jne 1f\n\t"
        "jmp *climate_start_back\n\t"
        "1:\n\t"
        "xorl %eax, %eax\n\t"
        "leave\n\t"
        "ret $8\n\t");
}

/* Record +0x3A0 (control +0x1C0) is 0, so the form build hides the title.
   The stolen call shows the Map Size title (slot 176). Slot 180 is not
   shown: vtable+0x74 is that show, and enable/disable is vtable+0x78. */
__attribute__((naked)) static void climate_title_hook(void) {
    __asm__ __volatile__(
        "movl 0x2B0(%esi), %eax\n\t"
        "movl 0x2C0(%eax), %ecx\n\t"
        "movl (%ecx), %eax\n\t"
        "pushl $1\n\t"
        "call *0x74(%eax)\n\t"
        "jmp *climate_title_back\n\t");
}

static void verify_tell(void) {
    char mine[9], theirs[9], text[320];
    if (g_verify_told)
        return;
    g_verify_told = 1;
    if (g_verify_local_ok)
        edmw_verify_hex(g_verify_local, mine);
    else
        lstrcpyA(mine, "????????");
    if (g_verify_peer_have)
        edmw_verify_hex(g_verify_peer, theirs);
    else
        lstrcpyA(theirs, "none");
    wsprintfA(text,
              "Verify codes do not match. This PC is %s. The other PC is %s. The game was not started.",
              mine, theirs);
    edmw_log_always("verify block local=%s peer=%s\r\n", mine, theirs);
    MessageBoxA(0, text, "Empires", MB_OK | MB_ICONWARNING);
}

/* EEMGameOptions subtype 22. Stock handler compares the subtype with 0x15
   and jumps to the epilogue when it is higher, so the dword is not written
   to a lobby setting. Both peers hook 0x5002F0 and read it. The message
   size stays the stock pack. VFY1 is still the options-stream tail. */
static void climate_publish(int code) {
    g_climate_code = code;
    g_climate_have = 1;
    g_climate_bad = 0;
    g_climate_saw_mp = 1;
}

void climate_note_remote(int code) {
    if (code != -1 && code != 0 && code != 2 && code != 100)
        return;
    climate_publish(code);
    edmw_log_always("climate recv code=%d gamespy=%08X session=%08X host=%d\r\n",
                    code, peek32(0x0099FD90u), peek32(0x0099FD8Cu), climate_host_byte());
}

static void climate_send_code(int code) {
    unsigned gamespy, sess, vt, fn, msg, str_ctor, str_assign, str_dtor, assigned;
    int host;
    unsigned char strbuf[64];
    gamespy = peek32(0x0099FD90u);
    sess = peek32(0x0099FD8Cu);
    if (!g_climate_sync || !g_climate_opt_on || !climate_mp())
        return;
    /* EEServer slot +0x10 returns 1. EEClient slot +0x10 returns 0. */
    host = climate_host_byte();
    if (!host) {
        static int skip;
        if (!skip) {
            skip = 1;
            edmw_log_always("climate send skip gamespy=%08X session=%08X host=%d\r\n",
                            gamespy, sess, host);
        }
        return;
    }
    if (code == g_climate_last_sent && g_climate_have)
        return;
    if (!ptr_ok(sess))
        return;
    vt = peek32(sess);
    if (!ptr_ok(vt))
        return;
    fn = peek32(vt + 0x14);
    str_ctor = peek32(0x007E488Cu);
    str_assign = peek32(0x007E48ACu);
    str_dtor = peek32(0x007E48A8u);
    if (!ptr_ok(fn) || !ptr_ok(str_ctor) || !ptr_ok(str_assign) || !ptr_ok(str_dtor))
        return;
    msg = 0;
    __asm__ __volatile__(
        "pushl $0x2C\n\t"
        "call *%1\n\t"
        "addl $4, %%esp\n\t"
        : "=a"(msg)
        : "r"(0x7D49B6)
        : "ecx", "edx", "memory");
    if (!msg)
        return;
    memset(strbuf, 0, sizeof strbuf);
    __asm__ __volatile__(
        "movl %0, %%ecx\n\t"
        "call *%1\n\t"
        :
        : "r"(strbuf), "r"(str_ctor)
        : "eax", "ecx", "edx", "memory");
    assigned = 0;
    __asm__ __volatile__(
        "pushl $0x876A00\n\t"
        "movl %2, %%ecx\n\t"
        "call *%1\n\t"
        : "=a"(assigned)
        : "r"(str_assign), "r"(strbuf)
        : "ecx", "edx", "memory");
    __asm__ __volatile__(
        "pushl %0\n\t"
        "pushl %1\n\t"
        "pushl $22\n\t"
        "movl %2, %%ecx\n\t"
        "call *%3\n\t"
        :
        : "r"(assigned), "r"(code), "r"(msg), "r"(0x500299)
        : "eax", "ecx", "edx", "memory");
    __asm__ __volatile__(
        "pushl $0xFF\n\t"
        "pushl %0\n\t"
        "movl %1, %%ecx\n\t"
        "call *%2\n\t"
        :
        : "r"(msg), "r"(sess), "r"(fn)
        : "eax", "ecx", "edx", "memory");
    __asm__ __volatile__(
        "movl %0, %%ecx\n\t"
        "call *%1\n\t"
        :
        : "r"(strbuf), "r"(str_dtor)
        : "eax", "ecx", "edx", "memory");
    climate_publish(code);
    g_climate_last_sent = code;
    edmw_log_always("climate send code=%d gamespy=%08X session=%08X host=%d\r\n",
                    code, gamespy, sess, host);
}

void climate_before_start(void) {
    int mp = climate_mp();
    edmw_log_always("climate start gamespy=%08X session=%08X host=%d mp=%d\r\n",
                    peek32(0x0099FD90u), peek32(0x0099FD8Cu), climate_host_byte(), mp);
    if (!mp) {
        g_climate_saw_mp = 0;
        g_climate_have = 0;
        g_climate_bad = 0;
        g_climate_last_sent = 0x7fffffff;
    }
    if (g_climate_sync && climate_mp() && g_climate_bad) {
        g_climate_block = 1;
        edmw_log_always("climate sync blocked start\r\n");
        MessageBoxA(0,
            "The other player does not have the same climate sync build. The game was not started.",
            "Empires", MB_OK | MB_ICONWARNING);
        return;
    }
    if (climate_mp() && g_verify_bad) {
        g_climate_block = 1;
        edmw_log_always("verify blocked start\r\n");
        verify_tell();
        return;
    }
    g_climate_block = 0;
    climate_snapshot();
    if (mp) {
        g_climate_saw_mp = 1;
        climate_send_code(climate_code_from_choice(g_climate_choice));
    }
}

__attribute__((naked)) static void climate_roll_hook(void) {
    __asm__ __volatile__(
        "movl %eax, 0x4A0(%esi)\n\t"
        "pushal\n\t"
        "pushl %eax\n\t"
        "pushl %esi\n\t"
        "call _climate_roll_note\n\t"
        "addl $8, %esp\n\t"
        "popal\n\t"
        "jmp *climate_roll_back\n\t");
}

static int climate_hook(unsigned char *site, int n, const unsigned char *expect,
                        void *hook, void **back, const char *name) {
    DWORD old = 0;
    int i;
    if (memcmp(site, expect, (size_t)n) != 0 ||
        !VirtualProtect(site, (size_t)n, PAGE_EXECUTE_READWRITE, &old)) {
        edmw_log_always("climate %s bytes differ\r\n", name);
        return 0;
    }
    *back = site + n;
    site[0] = 0xE9;
    *(int *)(site + 1) = (int)((unsigned char *)hook - (site + 5));
    for (i = 5; i < n; i++)
        site[i] = 0x90;
    VirtualProtect(site, (size_t)n, old, &old);
    FlushInstructionCache(GetCurrentProcess(), site, (size_t)n);
    edmw_log_always("climate %s hook on\r\n", name);
    return 1;
}

/* Unexplored tiles keep 1 in the low 12 bits. 0x40600B treats any
   value above 0 as seen. 0x406045 is the game's own test that requires
   a value above 1. Both are thiscall, ecx=tile, one stack argument
   (the player), and both return with ret 4. obj_log watches the three
   saved leaks and records which caller or inlined 0xFFF test sees them.
   The four retargets stay whole E8 instructions. */
unsigned g_rf_tile0, g_rf_tile1, g_rf_tile2;
static int g_rf_x[3], g_rf_y[3];
static int g_rf_bits[3];
static int g_rf_ann[3];
static char g_rf_name[3][48];
static const int g_rf_wx[3] = {117, 138, 201};
static const int g_rf_wy[3] = {215, 28, 81};

static int resfog_found(void) {
    return (g_rf_tile0 != 0) + (g_rf_tile1 != 0) + (g_rf_tile2 != 0);
}

static unsigned *resfog_slotp(int slot) {
    if (slot == 0)
        return &g_rf_tile0;
    if (slot == 1)
        return &g_rf_tile1;
    return &g_rf_tile2;
}

static int resfog_slot_of(unsigned tile) {
    if (tile && tile == g_rf_tile0)
        return 0;
    if (tile && tile == g_rf_tile1)
        return 1;
    if (tile && tile == g_rf_tile2)
        return 2;
    return -1;
}

static unsigned resfog_player(unsigned *vis_out) {
    unsigned i, idx, player, vis;
    idx = peek32(0x99FC68);
    player = peek32(0x99EED8 + (idx & 15u) * 4);
    vis = player ? peek32(player + 0x478) : 0;
    if (vis == 2) {
        if (vis_out)
            *vis_out = vis;
        return player;
    }
    for (i = 0; i < 16; i++) {
        player = peek32(0x99EED8 + i * 4);
        if (!player)
            continue;
        vis = peek32(player + 0x478);
        if (vis == 2) {
            if (vis_out)
                *vis_out = vis;
            return player;
        }
    }
    if (vis_out)
        *vis_out = 0;
    return 0;
}

static int resfog_bits(unsigned tile, unsigned player) {
    unsigned vis, table, word, shift;
    if (!player || !ptr_ok(tile))
        return -1;
    vis = peek32(player + 0x478);
    table = peek32(tile + 0xC);
    if (!ptr_ok(table))
        return -1;
    word = peek32(table + (vis >> 1) * 4);
    shift = (vis & 1u) << 4;
    return (int)((word >> shift) & 0xFFFu);
}

static void resfog_raw(unsigned tile, unsigned *w0, unsigned *w1) {
    unsigned table = peek32(tile + 0xC);
    *w0 = ptr_ok(table) ? peek32(table) : 0;
    *w1 = ptr_ok(table) ? peek32(table + 4) : 0;
}

static void resfog_announce(int slot, unsigned obj, const char *when) {
    unsigned vis = 0, w0 = 0, w1 = 0, tile, player;
    int bits;
    char name[48];
    if (slot < 0 || slot > 2)
        return;
    tile = *resfog_slotp(slot);
    player = resfog_player(&vis);
    bits = resfog_bits(tile, player);
    g_rf_bits[slot] = bits;
    resfog_raw(tile, &w0, &w1);
    name[0] = 0;
    if (obj) {
        unsigned def = peek32(obj + 0x64);
        peek_str(peek32(def + 0x20), name, (int)sizeof name);
        if (name[0])
            lstrcpynA(g_rf_name[slot], name, (int)sizeof g_rf_name[slot]);
    }
    if (!name[0])
        lstrcpynA(name, g_rf_name[slot], (int)sizeof name);
    edmw_log_always(
        "resfog tile %s xy=%d,%d obj=%08X tile=%08X bits=%d vis=%u raw0=%08X raw1=%08X name=%s\r\n",
        when, g_rf_x[slot], g_rf_y[slot], obj, tile, bits, vis, w0, w1, name);
    edmw_objlog_line(
        "resfog tile %s xy=%d,%d obj=%08X tile=%08X bits=%d vis=%u raw0=%08X raw1=%08X name=%s\r\n",
        when, g_rf_x[slot], g_rf_y[slot], obj, tile, bits, vis, w0, w1, name);
}

static void resfog_remember(int slot, unsigned obj, unsigned tile, int x, int y) {
    unsigned *s;
    if (slot < 0 || slot > 2 || !tile)
        return;
    s = resfog_slotp(slot);
    g_rf_x[slot] = x;
    g_rf_y[slot] = y;
    if (*s == tile && g_rf_ann[slot])
        return;
    *s = tile;
    g_rf_ann[slot] = 1;
    resfog_announce(slot, obj, "load");
}

static unsigned g_rf_seen_site[32];
static int g_rf_seen_slot[32];
static int g_rf_seen_n;

static void resfog_path(unsigned site, int slot, const char *via) {
    int i, bits;
    unsigned vis = 0, player;
    char mod[96];
    if (slot < 0 || g_rf_seen_n >= 32)
        return;
    for (i = 0; i < g_rf_seen_n; i++) {
        if (g_rf_seen_site[i] == site && g_rf_seen_slot[i] == slot)
            return;
    }
    g_rf_seen_site[g_rf_seen_n] = site;
    g_rf_seen_slot[g_rf_seen_n] = slot;
    g_rf_seen_n++;
    player = resfog_player(&vis);
    bits = resfog_bits(*resfog_slotp(slot), player);
    edmw_objlog_mod(site, mod, (int)sizeof mod);
    edmw_log_always("resfog path xy=%d,%d site=%s via=%s bits=%d\r\n",
                    g_rf_x[slot], g_rf_y[slot], mod, via, bits);
    edmw_objlog_line("resfog path xy=%d,%d site=%s via=%s bits=%d\r\n",
                     g_rf_x[slot], g_rf_y[slot], mod, via, bits);
}

void resfog_inline_note(unsigned site, unsigned tile) {
    resfog_path(site, resfog_slot_of(tile), "inline");
}

void resfog_place_note(unsigned obj, unsigned site) {
    int x, y, i;
    unsigned tile;
    if (!ptr_ok(obj))
        return;
    x = (int)peek32(obj + 0x1C);
    y = (int)peek32(obj + 0x20);
    for (i = 0; i < 3; i++) {
        if (x != g_rf_wx[i] || y != g_rf_wy[i])
            continue;
        tile = peek32(obj + 0x14);
        resfog_remember(i, obj, tile, x, y);
        resfog_path(site, i, "inline");
    }
}

void resfog_loose_note(unsigned ra, unsigned tile) {
    if (ra >= 5)
        resfog_path(ra - 5, resfog_slot_of(tile), "loose");
}

void resfog_strict_note(unsigned ra, unsigned tile) {
    if (ra >= 5)
        resfog_path(ra - 5, resfog_slot_of(tile), "strict");
}

void resfog_ghost_note(unsigned obj, unsigned ra) {
    int x, y, i;
    unsigned tile;
    if (!ptr_ok(obj) || ra < 5)
        return;
    x = (int)peek32(obj + 0x1C);
    y = (int)peek32(obj + 0x20);
    tile = peek32(obj + 0x14);
    for (i = 0; i < 3; i++) {
        if (x == g_rf_wx[i] && y == g_rf_wy[i]) {
            resfog_remember(i, obj, tile, x, y);
            resfog_path(ra - 5, i, "ghost");
        }
    }
}

static void resfog_scan(void) {
    MEMORY_BASIC_INFORMATION m;
    unsigned char *p = (unsigned char *)0x10000;
    int hits = 0, units = 0, fish = 0, samples = 0;
    unsigned bytes = 0;
    while (p) {
        uintptr_t base, end, addr;
        DWORD prot;
        if (!VirtualQuery(p, &m, sizeof m) || m.RegionSize == 0)
            break;
        base = (uintptr_t)m.BaseAddress;
        end = base + m.RegionSize;
        if (end <= base)
            break;
        prot = m.Protect & 0xFFu;
        if (m.State == MEM_COMMIT &&
            !(m.Protect & (PAGE_GUARD | PAGE_NOACCESS)) &&
            (prot == PAGE_READWRITE || prot == PAGE_EXECUTE_READWRITE || prot == PAGE_WRITECOPY) &&
            (end - base) <= (48u * 1024u * 1024u)) {
            bytes += (unsigned)(end - base);
            for (addr = (base + 3u) & ~3u; addr + 0x80 < end; addr += 4) {
                unsigned vt = *(volatile unsigned *)addr;
                int x, y, i;
                unsigned obj, tile;
                if (vt != 0x007F7B48u && vt != 0x007F6C48u)
                    continue;
                obj = (unsigned)addr;
                x = *(volatile int *)(addr + 0x1C);
                y = *(volatile int *)(addr + 0x20);
                if (vt == 0x007F7B48u)
                    units++;
                else
                    fish++;
                if (samples < 8 && x >= 0 && x < 400 && y >= 0 && y < 400) {
                    char name[48];
                    unsigned def = peek32(obj + 0x64);
                    peek_str(peek32(def + 0x20), name, (int)sizeof name);
                    edmw_log_always("resfog sample vt=%08X xy=%d,%d name=%s\r\n",
                                    vt, x, y, name);
                    samples++;
                }
                if (x == 213 && y == 89 && hits < 8) {
                    unsigned vis = 0, tile89 = *(volatile unsigned *)(addr + 0x14);
                    unsigned player = resfog_player(&vis);
                    char name[48];
                    unsigned def = peek32(obj + 0x64);
                    peek_str(peek32(def + 0x20), name, (int)sizeof name);
                    edmw_log_always("resfog town xy=213,89 obj=%08X tile=%08X bits=%d vis=%u name=%s\r\n",
                                    obj, tile89, resfog_bits(tile89, player), vis, name);
                    hits++;
                }
                for (i = 0; i < 3; i++) {
                    if (x != g_rf_wx[i] || y != g_rf_wy[i])
                        continue;
                    tile = *(volatile unsigned *)(addr + 0x14);
                    resfog_remember(i, obj, tile, x, y);
                }
            }
        }
        p = (unsigned char *)end;
    }
    edmw_log_always("resfog scan found=%d units=%d fish=%d bytes=%u\r\n",
                    resfog_found(), units, fish, bytes);
}

void *resfog_loose_back;
void *resfog_strict_back;
void *resfog_ghost_back;
void *resfog_db1_back;
void *resfog_db2_back;
void *resfog_p59_back;
void *resfog_pcc_back;
void *resfog_and1_back;
void *resfog_and2_back;

__attribute__((naked)) static void resfog_loose_hook(void) {
    __asm__ __volatile__(
        "cmpl $0, g_rf_tile0\n\t"
        "je 8f\n\t"
        "cmpl %ecx, g_rf_tile0\n\t"
        "je 1f\n\t"
        "8:\n\t"
        "cmpl $0, g_rf_tile1\n\t"
        "je 9f\n\t"
        "cmpl %ecx, g_rf_tile1\n\t"
        "je 1f\n\t"
        "9:\n\t"
        "cmpl $0, g_rf_tile2\n\t"
        "je 2f\n\t"
        "cmpl %ecx, g_rf_tile2\n\t"
        "je 1f\n\t"
        "2:\n\t"
        "movl 4(%esp), %edx\n\t"
        "movl 0x478(%edx), %eax\n\t"
        "jmp *resfog_loose_back\n\t"
        "1:\n\t"
        "pushal\n\t"
        "pushl %ecx\n\t"
        "pushl 36(%esp)\n\t"
        "call _resfog_loose_note\n\t"
        "addl $8, %esp\n\t"
        "popal\n\t"
        "movl 4(%esp), %edx\n\t"
        "movl 0x478(%edx), %eax\n\t"
        "jmp *resfog_loose_back\n\t");
}

__attribute__((naked)) static void resfog_strict_hook(void) {
    __asm__ __volatile__(
        "cmpl $0, g_rf_tile0\n\t"
        "je 8f\n\t"
        "cmpl %ecx, g_rf_tile0\n\t"
        "je 1f\n\t"
        "8:\n\t"
        "cmpl $0, g_rf_tile1\n\t"
        "je 9f\n\t"
        "cmpl %ecx, g_rf_tile1\n\t"
        "je 1f\n\t"
        "9:\n\t"
        "cmpl $0, g_rf_tile2\n\t"
        "je 2f\n\t"
        "cmpl %ecx, g_rf_tile2\n\t"
        "je 1f\n\t"
        "2:\n\t"
        "movl 4(%esp), %edx\n\t"
        "movl 0x478(%edx), %eax\n\t"
        "jmp *resfog_strict_back\n\t"
        "1:\n\t"
        "pushal\n\t"
        "pushl %ecx\n\t"
        "pushl 36(%esp)\n\t"
        "call _resfog_strict_note\n\t"
        "addl $8, %esp\n\t"
        "popal\n\t"
        "movl 4(%esp), %edx\n\t"
        "movl 0x478(%edx), %eax\n\t"
        "jmp *resfog_strict_back\n\t");
}

__attribute__((naked)) static void resfog_ghost_hook(void) {
    __asm__ __volatile__(
        "pushal\n\t"
        "pushl 32(%esp)\n\t"
        "pushl 40(%esp)\n\t"
        "call _resfog_ghost_note\n\t"
        "addl $8, %esp\n\t"
        "popal\n\t"
        "pushl %ebp\n\t"
        "movl %esp, %ebp\n\t"
        "pushl %ecx\n\t"
        "pushl %ecx\n\t"
        "jmp *resfog_ghost_back\n\t");
}

__attribute__((naked)) static void resfog_db1_hook(void) {
    __asm__ __volatile__(
        "cmpl $0, g_rf_tile0\n\t"
        "je 8f\n\t"
        "cmpl %eax, g_rf_tile0\n\t"
        "je 1f\n\t"
        "8:\n\t"
        "cmpl $0, g_rf_tile1\n\t"
        "je 9f\n\t"
        "cmpl %eax, g_rf_tile1\n\t"
        "je 1f\n\t"
        "9:\n\t"
        "cmpl $0, g_rf_tile2\n\t"
        "je 2f\n\t"
        "cmpl %eax, g_rf_tile2\n\t"
        "je 1f\n\t"
        "2:\n\t"
        "testl $0xFFF, %edx\n\t"
        "jmp *resfog_db1_back\n\t"
        "1:\n\t"
        "pushl %edx\n\t"
        "pushl %ecx\n\t"
        "pushl %eax\n\t"
        "pushl %eax\n\t"
        "pushl $0x56DB4B\n\t"
        "call _resfog_inline_note\n\t"
        "addl $8, %esp\n\t"
        "popl %eax\n\t"
        "popl %ecx\n\t"
        "popl %edx\n\t"
        "testl $0xFFF, %edx\n\t"
        "jmp *resfog_db1_back\n\t");
}

__attribute__((naked)) static void resfog_db2_hook(void) {
    __asm__ __volatile__(
        "cmpl $0, g_rf_tile0\n\t"
        "je 8f\n\t"
        "cmpl %eax, g_rf_tile0\n\t"
        "je 1f\n\t"
        "8:\n\t"
        "cmpl $0, g_rf_tile1\n\t"
        "je 9f\n\t"
        "cmpl %eax, g_rf_tile1\n\t"
        "je 1f\n\t"
        "9:\n\t"
        "cmpl $0, g_rf_tile2\n\t"
        "je 2f\n\t"
        "cmpl %eax, g_rf_tile2\n\t"
        "je 1f\n\t"
        "2:\n\t"
        "testl $0xFFF, %edx\n\t"
        "jmp *resfog_db2_back\n\t"
        "1:\n\t"
        "pushl %edx\n\t"
        "pushl %ecx\n\t"
        "pushl %eax\n\t"
        "pushl %eax\n\t"
        "pushl $0x56DBE8\n\t"
        "call _resfog_inline_note\n\t"
        "addl $8, %esp\n\t"
        "popl %eax\n\t"
        "popl %ecx\n\t"
        "popl %edx\n\t"
        "testl $0xFFF, %edx\n\t"
        "jmp *resfog_db2_back\n\t");
}

__attribute__((naked)) static void resfog_p59_hook(void) {
    __asm__ __volatile__(
        "pushl %eax\n\t"
        "pushl %ecx\n\t"
        "pushl %edx\n\t"
        "movl -4(%ebp), %eax\n\t"
        "cmpl $117, 0x1C(%eax)\n\t"
        "jne 8f\n\t"
        "cmpl $215, 0x20(%eax)\n\t"
        "je 1f\n\t"
        "8:\n\t"
        "cmpl $138, 0x1C(%eax)\n\t"
        "jne 9f\n\t"
        "cmpl $28, 0x20(%eax)\n\t"
        "je 1f\n\t"
        "9:\n\t"
        "cmpl $201, 0x1C(%eax)\n\t"
        "jne 2f\n\t"
        "cmpl $81, 0x20(%eax)\n\t"
        "jne 2f\n\t"
        "1:\n\t"
        "pushl $0x7259A4\n\t"
        "pushl %eax\n\t"
        "call _resfog_place_note\n\t"
        "addl $8, %esp\n\t"
        "2:\n\t"
        "popl %edx\n\t"
        "popl %ecx\n\t"
        "popl %eax\n\t"
        "testl $0xFFF, %edx\n\t"
        "jmp *resfog_p59_back\n\t");
}

__attribute__((naked)) static void resfog_pcc_hook(void) {
    __asm__ __volatile__(
        "pushl %eax\n\t"
        "pushl %ecx\n\t"
        "pushl %edx\n\t"
        "cmpl $117, 0x1C(%esi)\n\t"
        "jne 8f\n\t"
        "cmpl $215, 0x20(%esi)\n\t"
        "je 1f\n\t"
        "8:\n\t"
        "cmpl $138, 0x1C(%esi)\n\t"
        "jne 9f\n\t"
        "cmpl $28, 0x20(%esi)\n\t"
        "je 1f\n\t"
        "9:\n\t"
        "cmpl $201, 0x1C(%esi)\n\t"
        "jne 2f\n\t"
        "cmpl $81, 0x20(%esi)\n\t"
        "jne 2f\n\t"
        "1:\n\t"
        "pushl $0x72CC18\n\t"
        "pushl %esi\n\t"
        "call _resfog_place_note\n\t"
        "addl $8, %esp\n\t"
        "2:\n\t"
        "popl %edx\n\t"
        "popl %ecx\n\t"
        "popl %eax\n\t"
        "testl $0xFFF, %edx\n\t"
        "jmp *resfog_pcc_back\n\t");
}

__attribute__((naked)) static void resfog_and1_hook(void) {
    __asm__ __volatile__(
        "cmpl $0, g_rf_tile0\n\t"
        "je 8f\n\t"
        "cmpl %edi, g_rf_tile0\n\t"
        "je 1f\n\t"
        "8:\n\t"
        "cmpl $0, g_rf_tile1\n\t"
        "je 9f\n\t"
        "cmpl %edi, g_rf_tile1\n\t"
        "je 1f\n\t"
        "9:\n\t"
        "cmpl $0, g_rf_tile2\n\t"
        "je 2f\n\t"
        "cmpl %edi, g_rf_tile2\n\t"
        "je 1f\n\t"
        "2:\n\t"
        "andl $0xFFF, %edx\n\t"
        "jmp *resfog_and1_back\n\t"
        "1:\n\t"
        "pushl %edx\n\t"
        "pushl %ecx\n\t"
        "pushl %eax\n\t"
        "pushl %edi\n\t"
        "pushl $0x574BDD\n\t"
        "call _resfog_inline_note\n\t"
        "addl $8, %esp\n\t"
        "popl %eax\n\t"
        "popl %ecx\n\t"
        "popl %edx\n\t"
        "andl $0xFFF, %edx\n\t"
        "jmp *resfog_and1_back\n\t");
}

__attribute__((naked)) static void resfog_and2_hook(void) {
    __asm__ __volatile__(
        "pushl %eax\n\t"
        "pushl %ecx\n\t"
        "pushl %edx\n\t"
        "movl 0x14(%ebx), %eax\n\t"
        "cmpl $0, g_rf_tile0\n\t"
        "je 8f\n\t"
        "cmpl %eax, g_rf_tile0\n\t"
        "je 1f\n\t"
        "8:\n\t"
        "cmpl $0, g_rf_tile1\n\t"
        "je 9f\n\t"
        "cmpl %eax, g_rf_tile1\n\t"
        "je 1f\n\t"
        "9:\n\t"
        "cmpl $0, g_rf_tile2\n\t"
        "je 2f\n\t"
        "cmpl %eax, g_rf_tile2\n\t"
        "je 1f\n\t"
        "2:\n\t"
        "popl %edx\n\t"
        "popl %ecx\n\t"
        "popl %eax\n\t"
        "andl $0xFFF, %edi\n\t"
        "jmp *resfog_and2_back\n\t"
        "1:\n\t"
        "pushl %eax\n\t"
        "pushl $0x5721AC\n\t"
        "call _resfog_inline_note\n\t"
        "addl $8, %esp\n\t"
        "popl %edx\n\t"
        "popl %ecx\n\t"
        "popl %eax\n\t"
        "andl $0xFFF, %edi\n\t"
        "jmp *resfog_and2_back\n\t");
}

static int resfog_splice(unsigned char *site, const unsigned char *expect, int n,
                         void *hook, void **back, const char *name) {
    DWORD old = 0;
    int i;
    if (n < 5 || memcmp(site, expect, (size_t)n) != 0 ||
        !VirtualProtect(site, (size_t)n, PAGE_EXECUTE_READWRITE, &old)) {
        edmw_log_always("resfog %s bytes differ\r\n", name);
        return 0;
    }
    if (back)
        *back = site + n;
    site[0] = 0xE9;
    *(int *)(site + 1) = (int)((unsigned char *)hook - (site + 5));
    for (i = 5; i < n; i++)
        site[i] = 0x90;
    VirtualProtect(site, (size_t)n, old, &old);
    FlushInstructionCache(GetCurrentProcess(), site, (size_t)n);
    edmw_log_always("resfog %s hook on\r\n", name);
    return 1;
}

void *resfog_child_back;

void resfog_hide_note(unsigned obj) {
    static int n;
    int x, y;
    if (n >= 16 || !ptr_ok(obj))
        return;
    n++;
    x = (int)peek32(obj + 0x1C);
    y = (int)peek32(obj + 0x20);
    edmw_log_always("resfog hide xy=%d,%d obj=%08X\r\n", x, y, obj);
}

/* Human view is the player whose explored id is 2. The index global is
   that player during a match; the scan covers a render frame where it is not. */
unsigned resfog_view_player(void) {
    return resfog_player(0);
}

/* 0x539984 has already pushed the third argument. These 15 bytes are the
   rest of the child submit: load the child, push the context and the
   parent, and call the child's draw. The parent render node is esi.
   Its owner is [esi+0x174], and that is the object 0x569633 passes into
   the mesh draw. Gold, stone, and forage use vtable 0x7F7B48. Fish uses
   0x7F6C48. 0x406045 is the game's own bits>1 test (ecx=tile, one player
   argument, ret 4). A zero result drops the argument already pushed and
   leaves the child undrawn. Anything else runs the original submit. */
__attribute__((naked)) static void resfog_child_hook(void) {
    __asm__ __volatile__(
        "movl 0x174(%esi), %ecx\n\t"
        "testl %ecx, %ecx\n\t"
        "jz 2f\n\t"
        "movl (%ecx), %edx\n\t"
        "cmpl $0x007F7B48, %edx\n\t"
        "je 1f\n\t"
        "cmpl $0x007F6C48, %edx\n\t"
        "jne 2f\n\t"
        "1:\n\t"
        "movl 0x14(%ecx), %ecx\n\t"
        "testl %ecx, %ecx\n\t"
        "jz 2f\n\t"
        "movl 0xC(%ecx), %edx\n\t"
        "testl %edx, %edx\n\t"
        "jz 2f\n\t"
        "pushl %eax\n\t"
        "pushl %ecx\n\t"
        "call _resfog_view_player\n\t"
        "popl %ecx\n\t"
        "movl %eax, %edx\n\t"
        "popl %eax\n\t"
        "testl %edx, %edx\n\t"
        "jz 2f\n\t"
        "pushl %eax\n\t"
        "pushl %edx\n\t"
        "movl $0x406045, %eax\n\t"
        "call *%eax\n\t"
        "testb %al, %al\n\t"
        "popl %eax\n\t"
        "jnz 2f\n\t"
        "pushl 0x174(%esi)\n\t"
        "call _resfog_hide_note\n\t"
        "addl $4, %esp\n\t"
        "addl $4, %esp\n\t"
        "jmp *resfog_child_back\n\t"
        "2:\n\t"
        "movl (%eax), %eax\n\t"
        "movl $0x99FCC4, %edx\n\t"
        "pushl (%edx)\n\t"
        "movl (%eax), %edx\n\t"
        "pushl %esi\n\t"
        "movl %eax, %ecx\n\t"
        "call *(%edx)\n\t"
        "jmp *resfog_child_back\n\t");
}

static void resfog_hook_draw(void) {
    static const unsigned char child[15] = {
        0x8B, 0x00, 0xFF, 0x35, 0xC4, 0xFC, 0x99, 0x00,
        0x8B, 0x10, 0x56, 0x8B, 0xC8, 0xFF, 0x12};
    resfog_splice((unsigned char *)0x539987, child, 15, resfog_child_hook,
                  &resfog_child_back, "child");
}

/* 0x7259AA and 0x72CC1E are the short jbe that guard a call made only
   when the explored field is exactly 1. Left unchanged: that call is
   not the draw. */
static void resfog_skip_sentinel(unsigned addr, unsigned char disp) {
    unsigned char *p = (unsigned char *)(uintptr_t)addr;
    DWORD old = 0;
    if (p[0] != 0x76 || p[1] != disp) {
        edmw_log_always("resfog sentinel %08X bytes=%02X%02X differ\r\n",
                        addr, p[0], p[1]);
        return;
    }
    if (!VirtualProtect(p, 2, PAGE_EXECUTE_READWRITE, &old))
        return;
    p[0] = 0xEB;
    VirtualProtect(p, 2, old, &old);
    FlushInstructionCache(GetCurrentProcess(), p, 2);
    edmw_log_always("resfog sentinel %08X bytes=76%02X matched\r\n", addr, disp);
}

static void patch_resfog(void) {
    static const unsigned sites[] = {
        0x7312EF, 0x731311, 0x4AAC79, 0x4AB2A5, 0x404D88, 0x405006};
    static const unsigned char expect[][5] = {
        {0xE8, 0x17, 0x4D, 0xCD, 0xFF},
        {0xE8, 0xF5, 0x4C, 0xCD, 0xFF},
        {0xE8, 0x8D, 0xB3, 0xF5, 0xFF},
        {0xE8, 0x61, 0xAD, 0xF5, 0xFF},
        {0xE8, 0x7E, 0x12, 0x00, 0x00},
        {0xE8, 0x00, 0x10, 0x00, 0x00}
    };
    static const unsigned char head[10] = {
        0x8B, 0x54, 0x24, 0x04, 0x8B, 0x82, 0x78, 0x04, 0x00, 0x00};
    static const unsigned char ret4[3] = {0xC2, 0x04, 0x00};
    static const unsigned char test6[6] = {0xF7, 0xC2, 0xFF, 0x0F, 0x00, 0x00};
    static const unsigned char and_edx[6] = {0x81, 0xE2, 0xFF, 0x0F, 0x00, 0x00};
    static const unsigned char and_edi[6] = {0x81, 0xE7, 0xFF, 0x0F, 0x00, 0x00};
    static const unsigned char ghost[5] = {0x55, 0x8B, 0xEC, 0x51, 0x51};
    int i, n = 0, n4 = 0;
    if (memcmp((void *)0x40600B, head, 10) == 0 &&
        memcmp((void *)0x406045, head, 10) == 0 &&
        memcmp((void *)0x406042, ret4, 3) == 0 &&
        memcmp((void *)0x40607E, ret4, 3) == 0)
        edmw_log_always("resfog convention matched thiscall ret4 both\r\n");
    else
        edmw_log_always("resfog convention differ\r\n");
    for (i = 0; i < 6; i++) {
        unsigned char *site = (unsigned char *)(uintptr_t)sites[i];
        int matched = memcmp(site, expect[i], 5) == 0;
        edmw_log_always("resfog install %08X bytes=%02X%02X%02X%02X%02X %s\r\n",
                        sites[i], site[0], site[1], site[2], site[3], site[4],
                        matched ? "matched" : "differ");
        if (!matched)
            continue;
        {
            DWORD old = 0;
            if (!VirtualProtect(site, 5, PAGE_EXECUTE_READWRITE, &old))
                continue;
            *(int *)(site + 1) = 0x406045 - ((int)sites[i] + 5);
            VirtualProtect(site, 5, old, &old);
            FlushInstructionCache(GetCurrentProcess(), site, 5);
            n++;
            if (i < 4)
                n4++;
        }
    }
    edmw_log_always("resfog install %d/4 bytes matched\r\n", n4);
    edmw_log_always("resfog fallback %d/2 bytes matched\r\n", n - n4);
    /* The bits==1 stand-in is not the draw. Leave those jumps as the game wrote them. */
    resfog_hook_draw();
    if (!g_obj_log)
        return;
    edmw_log_always(
        "resfog loose-callers 404D88 405006 4AAC79 4AB2A5 4CFBD3 5709E2 6A91A1 6EA9F6 6F21A1 723D95 7312EF 731311 73B50A 73BA42 773AEB\r\n");
    edmw_log_always(
        "resfog inline-fff 56DB4B 56DBE8 7259A4 72CC18 574BDD 5721AC strict 577901 7315C1\r\n");
    resfog_splice((unsigned char *)0x40600B, head, 10, resfog_loose_hook,
                  &resfog_loose_back, "loose");
    resfog_splice((unsigned char *)0x406045, head, 10, resfog_strict_hook,
                  &resfog_strict_back, "strict");
    resfog_splice((unsigned char *)0x6C44C2, ghost, 5, resfog_ghost_hook,
                  &resfog_ghost_back, "ghost");
    resfog_splice((unsigned char *)0x56DB4B, test6, 6, resfog_db1_hook, &resfog_db1_back, "db1");
    resfog_splice((unsigned char *)0x56DBE8, test6, 6, resfog_db2_hook, &resfog_db2_back, "db2");
    resfog_splice((unsigned char *)0x7259A4, test6, 6, resfog_p59_hook, &resfog_p59_back, "p59");
    resfog_splice((unsigned char *)0x72CC18, test6, 6, resfog_pcc_hook, &resfog_pcc_back, "pcc");
    resfog_splice((unsigned char *)0x574BDD, and_edx, 6, resfog_and1_hook, &resfog_and1_back, "and1");
    resfog_splice((unsigned char *)0x5721AC, and_edi, 6, resfog_and2_hook, &resfog_and2_back, "and2");
}

static void resfog_tick(void) {
    static unsigned frames = 0;
    static unsigned found_at = 0;
    unsigned map = peek32(0x99EF20);
    int i;
    if (!map)
        return;
    if (frames == 0)
        edmw_log_always("resfog map=%08X\r\n", map);
    frames++;
    /* A heap walk from here crashed the load when a page was freed under
       the cursor. The placement hooks record the three tiles instead. */
    if (resfog_found() == 3 && !found_at)
        found_at = frames;
    if (found_at && frames == found_at + 450) {
        for (i = 0; i < 3; i++)
            resfog_announce(i, 0, "again");
    }
}

/* resfog-10. The mesh submit's node+0x174 is a matrix, not the unit.
   0x539B35 keeps the drawn object at [ebp-8] - 4*[ebp-0xc] and the render
   node in esi. 0x731280 is the loose explored test, called only from the
   pick at 0x404C7F and 0x404F3E. These hooks record both while resfog_log=1
   and the old gates stay off. */
static int g_rf10_on;
static int g_rf10_depth;
static unsigned g_rf10_obj[8];
static unsigned g_rf10_node[8];
static unsigned g_rf10_gate_n;
static unsigned g_rf10_gate_res;
static unsigned g_rf10_gate_draw;
void *resfog10_pair_back;
void *resfog10_gate_back;

static int resfog10_res_vt(unsigned vt) {
    return vt == 0x007F7B48u || vt == 0x007F6C48u;
}

void resfog10_pair_push(unsigned obj, unsigned node) {
    int d = g_rf10_depth;
    if (d >= 0 && d < 8) {
        g_rf10_obj[d] = obj;
        g_rf10_node[d] = node;
    }
    g_rf10_depth = d + 1;
}

void resfog10_pair_pop(void) {
    if (g_rf10_depth > 0)
        g_rf10_depth--;
}

void resfog10_gate_note(unsigned ra, unsigned obj, unsigned al) {
    unsigned vt = 0;
    int x = 0, y = 0;
    static unsigned shown;
    g_rf10_gate_n++;
    if (ptr_ok(obj))
        vt = peek32(obj);
    if (resfog10_res_vt(vt)) {
        g_rf10_gate_res++;
        x = (int)peek32(obj + 0x1C);
        y = (int)peek32(obj + 0x20);
        if (g_rf10_depth > 0)
            g_rf10_gate_draw++;
    }
    if (shown >= 6 && !(x == 117 && y == 215))
        return;
    if (shown < 6 || (x == 117 && y == 215 && shown < 14)) {
        int bits = -1;
        unsigned tile = 0, player;
        if (resfog10_res_vt(vt)) {
            tile = peek32(obj + 0x14);
            player = resfog_player(0);
            bits = resfog_bits(tile, player);
        }
        shown++;
        edmw_log_always(
            "rf10 gate obj=%08X vt=%08X xy=%d,%d bits=%d al=%u ra=%08X depth=%d n=%u\r\n",
            obj, vt, x, y, bits, al & 0xffu, ra, g_rf10_depth, g_rf10_gate_n);
    }
}

__attribute__((naked)) static void resfog10_pair_hook(void) {
    __asm__ __volatile__(
        "pushal\n\t"
        "movl -8(%ebp), %eax\n\t"
        "movl -12(%ebp), %ecx\n\t"
        "shll $2, %ecx\n\t"
        "subl %ecx, %eax\n\t"
        "pushl %esi\n\t"
        "pushl %eax\n\t"
        "call _resfog10_pair_push\n\t"
        "addl $8, %esp\n\t"
        "popal\n\t"
        "pushl %esi\n\t"
        "movl $0x5396F4, %eax\n\t"
        "call *%eax\n\t"
        "pushal\n\t"
        "call _resfog10_pair_pop\n\t"
        "popal\n\t"
        "jmp *resfog10_pair_back\n\t");
}

__attribute__((naked)) static void resfog10_gate_hook(void) {
    __asm__ __volatile__(
        "pushal\n\t"
        "movzbl %bl, %eax\n\t"
        "pushl %eax\n\t"
        "pushl 8(%ebp)\n\t"
        "pushl 4(%ebp)\n\t"
        "call _resfog10_gate_note\n\t"
        "addl $12, %esp\n\t"
        "popal\n\t"
        "leal -0x1c(%ebp), %ecx\n\t"
        "movl $0x4D851B, %eax\n\t"
        "call *%eax\n\t"
        "jmp *resfog10_gate_back\n\t");
}

static void resfog10_name(unsigned obj, char *out, int cap) {
    unsigned def;
    out[0] = 0;
    if (!ptr_ok(obj))
        return;
    def = peek32(obj + 0x64);
    if (!ptr_ok(def))
        return;
    peek_str(peek32(def + 0x20), out, cap);
}

static void resfog10_dump(unsigned obj) {
    unsigned off;
    static int dumped;
    if (dumped || !ptr_ok(obj))
        return;
    dumped = 1;
    for (off = 0; off < 0x180; off += 32) {
        edmw_log_always(
            "rf10 dump obj=%08X +%03X %08X %08X %08X %08X %08X %08X %08X %08X\r\n",
            obj, off,
            peek32(obj + off), peek32(obj + off + 4),
            peek32(obj + off + 8), peek32(obj + off + 12),
            peek32(obj + off + 16), peek32(obj + off + 20),
            peek32(obj + off + 24), peek32(obj + off + 28));
    }
}

static int resfog10_note_unit(unsigned obj, const char *via, unsigned off, int *gold) {
    unsigned vt, tile, player, def;
    int x, y, bits;
    char name[48];
    if (!ptr_ok(obj))
        return 0;
    vt = peek32(obj);
    if (!resfog10_res_vt(vt))
        return 0;
    x = (int)peek32(obj + 0x1C);
    y = (int)peek32(obj + 0x20);
    tile = peek32(obj + 0x14);
    player = resfog_player(0);
    bits = resfog_bits(tile, player);
    def = peek32(obj + 0x64);
    resfog10_name(obj, name, (int)sizeof name);
    edmw_log_always(
        "rf10 unit via=%s off=%X obj=%08X vt=%08X xy=%d,%d tile=%08X bits=%d def=%08X name=%s gate_n=%u gate_draw=%u\r\n",
        via, off, obj, vt, x, y, tile, bits, def, name, g_rf10_gate_res, g_rf10_gate_draw);
    if (x == 117 && y == 215) {
        *gold = 1;
        resfog10_dump(obj);
    }
    return 1;
}

static int resfog10_scan(unsigned base, const char *via, int *gold) {
    unsigned i, p, vt;
    int n = 0;
    if (!ptr_ok(base))
        return 0;
    if (resfog10_note_unit(base, via, 0, gold))
        return 1;
    for (i = 0; i < 0x280 && n < 4; i += 4) {
        p = peek32(base + i);
        if (resfog10_note_unit(p, via, i, gold)) {
            n++;
            continue;
        }
        if (!ptr_ok(p))
            continue;
        vt = peek32(p);
        if (vt < 0x700000u || vt > 0x820000u)
            continue;
        if (resfog10_note_unit(peek32(p + 0x10), via, i, gold) ||
            resfog10_note_unit(peek32(p + 0x14), via, i, gold) ||
            resfog10_note_unit(peek32(p + 0x174), via, i, gold))
            n++;
    }
    return n;
}

void edmw_resfog10_dip(const char *name, unsigned prims, unsigned ra) {
    static int logs;
    static int raws;
    static int seen;
    static int gold_done;
    int i, n, gold = 0, hit = 0;
    char fold[160];
    if (!g_rf10_on || !name || !name[0] || prims < 150 || seen >= 48 || gold_done)
        return;
    for (i = 0; name[i] && i < 159; i++) {
        char c = name[i];
        if (c >= 'A' && c <= 'Z')
            c = (char)(c - 'A' + 'a');
        fold[i] = c;
    }
    fold[i] = 0;
    if (!strstr(fold, "recourse"))
        return;
    seen++;
    n = g_rf10_depth;
    if (n > 8)
        n = 8;
    for (i = 0; i < n; i++) {
        unsigned obj = g_rf10_obj[i];
        unsigned node = g_rf10_node[i];
        hit += resfog10_scan(obj, "elem", &gold);
        hit += resfog10_scan(node, "node", &gold);
    }
    if (gold)
        gold_done = 1;
    else if (!hit && raws >= 2)
        return;
    else if (!hit)
        raws++;
    else if (logs >= 6)
        return;
    else
        logs++;
    edmw_log_always(
        "rf10 draw prims=%u ra=%08X depth=%d hit=%d gold=%d gate_n=%u gate_res=%u gate_draw=%u\r\n",
        prims, ra, g_rf10_depth, hit, gold, g_rf10_gate_n, g_rf10_gate_res, g_rf10_gate_draw);
    for (i = 0; i < n; i++) {
        unsigned obj = g_rf10_obj[i];
        unsigned node = g_rf10_node[i];
        edmw_log_always(
            "rf10 frame i=%d elem=%08X evt=%08X node=%08X nvt=%08X n174=%08X n228=%08X\r\n",
            i, obj, peek32(obj), node, peek32(node), peek32(node + 0x174), peek32(node + 0x228));
    }
}

static void resfog10_install(void) {
    static const unsigned char pair[6] = {0x56, 0xE8, 0xD3, 0xF9, 0xFF, 0xFF};
    static const unsigned char gate[8] = {0x8D, 0x4D, 0xE4, 0xE8, 0xF3, 0x71, 0xDA, 0xFF};
    if (g_rf10_on)
        return;
    if (!resfog_splice((unsigned char *)0x539D1B, pair, 6, resfog10_pair_hook,
                       &resfog10_pair_back, "rf10-pair"))
        return;
    if (!resfog_splice((unsigned char *)0x731320, gate, 8, resfog10_gate_hook,
                       &resfog10_gate_back, "rf10-gate"))
        return;
    g_rf10_on = 1;
    edmw_log_always("rf10 hooks on pair=539D1B gate=731320\r\n");
}

/* Fresh-game word values for the local player: 0 never explored,
   1 explored then decayed out of sight (0x5778E2 stops at <=1),
   above 1 in sight (the sight pass at 0x577A0D). Class 2-5 models
   and their minimap dots are hidden only while the word is 0.
   The first time an object is seen at 0, bit 4 of [obj+0xA6] is cleared. */
static int g_resfog_log;
static unsigned g_resfog_logged[64];
static int g_resfog_logged_n;
static unsigned g_resfog_seen_obj[96];
static unsigned g_resfog_seen_n;
static unsigned g_resfog_cleared[4096];
static int g_resfog_cleared_n;
static int g_resfog_fix_on;
static unsigned g_rf_frame;
static int g_rf_sight_done;
static unsigned g_rf_sight_frame;
static int g_rf_fog_done;
static unsigned g_rf_fog_frame;
static int g_rf_draw_done;
static unsigned g_rf_draw_frame;
static DWORD g_rf_t0;
static int g_rf_t0_set;
static DWORD g_rf_install_tick;
static DWORD g_rf_sight_tick;
static int g_rf_timing_logged;
static int g_rf_early_n;
static int g_rf_hide_n, g_rf_show_n, g_rf_thick_n;
static int g_rf_hit2, g_rf_hit4, g_rf_hit5;
static int g_rf_hide2, g_rf_hide4, g_rf_hide5;
static int g_rf_show2, g_rf_show4, g_rf_show5;
static int g_rf_wait_logged;
static int g_rf_xmin, g_rf_ymin, g_rf_xmax, g_rf_ymax;
static int g_rf_town_x, g_rf_town_y, g_rf_town_n, g_rf_town_ok;
static unsigned g_rf_once[512];
static int g_rf_once_n;
static int g_rf_lines;
static DWORD g_resfog_t0;
static int g_resfog_t0_set;

__attribute__((naked)) static unsigned char resfog_call_strict(unsigned tile, unsigned player) {
    __asm__ __volatile__(
        "movl 4(%esp), %ecx\n\t"
        "pushl 8(%esp)\n\t"
        "movl $0x406045, %eax\n\t"
        "call *%eax\n\t"
        "ret\n\t");
}

static void resfog_log_event(unsigned obj, unsigned frame) {
    unsigned chain[6];
    unsigned ebp, tile, player;
    int i, n, x, y, bits, pos;
    char line[320];
    wchar_t path[MAX_PATH];
    HANDLE file;
    DWORD wrote;
    if (!g_resfog_log)
        return;
    for (i = 0; i < g_resfog_logged_n; i++) {
        if (g_resfog_logged[i] == obj)
            return;
    }
    if (g_resfog_logged_n >= 64)
        return;
    g_resfog_logged[g_resfog_logged_n++] = obj;
    x = (int)peek32(obj + 0x1C);
    y = (int)peek32(obj + 0x20);
    tile = peek32(obj + 0x14);
    player = resfog_player(0);
    bits = resfog_bits(tile, player);
    n = 0;
    ebp = frame;
    for (i = 0; i < 6; i++) {
        unsigned ra;
        if (!ptr_ok(ebp) || !ptr_ok(ebp + 4))
            break;
        ra = peek32(ebp + 4);
        if (ra < 0x400000u)
            break;
        chain[n++] = ra;
        ebp = peek32(ebp);
        if (ebp < 0x10000u)
            break;
    }
    pos = wsprintfA(line, "resfog block obj=%08X cls=%u xy=%d,%d tile=%08X bits=%d chain=",
                    obj, peek32(peek32(obj + 0x64) + 0x260), x, y, tile, bits);
    for (i = 0; i < n && pos < 280; i++)
        pos += wsprintfA(line + pos, "%s%08X", i ? " " : "", chain[i]);
    if (pos < 300) {
        line[pos++] = '\r';
        line[pos++] = '\n';
        line[pos] = 0;
    }
    lstrcpyW(path, g_dir);
    lstrcatW(path, L"edmw_resfog.log");
    file = CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                        0, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0);
    if (file == INVALID_HANDLE_VALUE)
        return;
    WriteFile(file, line, (DWORD)pos, &wrote, 0);
    CloseHandle(file);
}

/* The current player, the same load as the gather at 0x52DD34:
   player = [0x99EED8 + [0x99FC68]*4]. 0x406045 reads the explored id
   from that object at +0x478. A search for vis==2 picks a different
   player and fails the town. */
static unsigned resfog_local_player(void) {
    unsigned idx = peek32(0x99FC68);
    return peek32(0x99EED8 + (idx & 15u) * 4);
}

/* Database class copied to def+0x260. Live defs: 5 gold, 4 stone,
   3 trees, 2 fish and forage. 0 is citizens. */
static int resfog_is_resource(unsigned obj) {
    unsigned def, cls;
    if (!ptr_ok(obj))
        return 0;
    def = peek32(obj + 0x64);
    if (!ptr_ok(def + 0x260))
        return 0;
    cls = peek32(def + 0x260);
    return cls == 2u || cls == 3u || cls == 4u || cls == 5u;
}

/* Byte [obj+0xA6] value 4, the mask 0x541906 ORs in at 0x541925. */
static int resfog_bit4(unsigned obj) {
    if (!ptr_ok(obj + 0xA6))
        return 0;
    return (peek32(obj + 0xA6) & 4u) != 0;
}

static int resfog_in_window(void) {
    DWORD now = GetTickCount();
    if (!g_resfog_t0_set) {
        g_resfog_t0 = now;
        g_resfog_t0_set = 1;
    }
    return (DWORD)(now - g_resfog_t0) < 30000u;
}

/* Clear bit 4 once per object, and only while its tile word is still 0. */
static void resfog_clear_bit4_once(unsigned obj) {
    unsigned char *p;
    int i;
    if (!resfog_bit4(obj) || !ptr_ok(obj + 0xA6))
        return;
    for (i = 0; i < g_resfog_cleared_n; i++) {
        if (g_resfog_cleared[i] == obj)
            return;
    }
    if (g_resfog_cleared_n < 4096)
        g_resfog_cleared[g_resfog_cleared_n++] = obj;
    p = (unsigned char *)(uintptr_t)(obj + 0xA6);
    *p = (unsigned char)(*p & ~4u);
}

static void resfog_rf_write(const char *line) {
    wchar_t path[MAX_PATH];
    HANDLE file;
    DWORD wrote;
    int n;
    if (!g_resfog_log || !line || g_rf_lines >= 20000)
        return;
    g_rf_lines++;
    n = lstrlenA(line);
    lstrcpyW(path, g_dir);
    lstrcatW(path, L"edmw_resfog.log");
    file = CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                        0, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0);
    if (file == INVALID_HANDLE_VALUE)
        return;
    WriteFile(file, line, (DWORD)n, &wrote, 0);
    CloseHandle(file);
}

static int resfog_rf_once(unsigned obj) {
    int i;
    for (i = 0; i < g_rf_once_n; i++) {
        if (g_rf_once[i] == obj)
            return 1;
    }
    if (g_rf_once_n < 512)
        g_rf_once[g_rf_once_n++] = obj;
    return 0;
}

static void resfog_note_town(int x, int y) {
    if (g_rf_town_ok)
        return;
    g_rf_town_x += x;
    g_rf_town_y += y;
    g_rf_town_n++;
    if (g_rf_town_n >= 12) {
        g_rf_town_x /= g_rf_town_n;
        g_rf_town_y /= g_rf_town_n;
        g_rf_town_ok = 1;
    }
}

static int resfog_dist(int x, int y) {
    int dx, dy, a, b;
    if (!g_rf_town_ok)
        return -1;
    dx = x - g_rf_town_x;
    dy = y - g_rf_town_y;
    if (dx < 0)
        dx = -dx;
    if (dy < 0)
        dy = -dy;
    a = dx > dy ? dx : dy;
    b = dx > dy ? dy : dx;
    return a + b / 2;
}

static void resfog_name(unsigned obj, char *out, int cap) {
    unsigned def, s;
    out[0] = 0;
    if (!ptr_ok(obj + 0x64) || cap < 2)
        return;
    def = peek32(obj + 0x64);
    if (!ptr_ok(def + 0x20))
        return;
    s = peek32(def + 0x20);
    peek_str(s, out, cap);
    if (!out[0])
        lstrcpyA(out, "-");
}

static void resfog_log_refusal(unsigned obj, unsigned tile, int x, int y, unsigned cls,
                               unsigned caller, const char *reason) {
    char name[32];
    char line[360];
    int early, dist;
    if (!g_resfog_log)
        return;
    early = !g_rf_sight_done || !g_rf_fog_done;
    if (!early && resfog_rf_once(obj))
        return;
    if (!early)
        resfog_rf_once(obj);
    if (early) {
        if (g_rf_early_n == 0) {
            g_rf_xmin = g_rf_xmax = x;
            g_rf_ymin = g_rf_ymax = y;
        } else {
            if (x < g_rf_xmin)
                g_rf_xmin = x;
            if (x > g_rf_xmax)
                g_rf_xmax = x;
            if (y < g_rf_ymin)
                g_rf_ymin = y;
            if (y > g_rf_ymax)
                g_rf_ymax = y;
        }
        g_rf_early_n++;
    }
    resfog_name(obj, name, (int)sizeof name);
    dist = resfog_dist(x, y);
    wsprintfA(line,
              "resfog refuse name=%s cls=%u tile=%08X xy=%d,%d dist=%d writer=5417F6 caller=%08X reason=%s frame=%u sight=%d fog=%d\r\n",
              name, cls, tile, x, y, dist, caller, reason, g_rf_frame,
              g_rf_sight_done, g_rf_fog_done);
    resfog_rf_write(line);
}

static void resfog_log_kept(unsigned obj, unsigned tile, unsigned player) {
    char name[32];
    char line[360];
    unsigned def, cls, caller;
    int x, y, bits;
    (void)player;
    if (!g_resfog_log)
        return;
    if (g_rf_sight_done && g_rf_fog_done && resfog_rf_once(obj))
        return;
    if (g_rf_sight_done && g_rf_fog_done)
        resfog_rf_once(obj);
    def = peek32(obj + 0x64);
    cls = ptr_ok(def + 0x260) ? peek32(def + 0x260) : 0;
    x = (int)peek32(obj + 0x1C);
    y = (int)peek32(obj + 0x20);
    bits = resfog_bits(tile, resfog_local_player());
    if (bits != 0)
        return;
    caller = 0;
    resfog_name(obj, name, (int)sizeof name);
    wsprintfA(line,
              "resfog kept name=%s cls=%u tile=%08X xy=%d,%d dist=%d writer=5417F6 caller=%08X reason=word0 frame=%u sight=%d fog=%d\r\n",
              name, cls, tile, x, y, resfog_dist(x, y), caller, g_rf_frame,
              g_rf_sight_done, g_rf_fog_done);
    resfog_rf_write(line);
}

/* 1 when [0x99FC68], the player, player+0x478 and the object's tile
   can all be read. Does not read the explored word. */
static int resfog_ctx_ok(unsigned obj, unsigned *tile_out, unsigned *player_out) {
    unsigned idx, player, tile;
    if (!ptr_ok(0x99FC68))
        return 0;
    idx = peek32(0x99FC68);
    if (idx > 15u)
        return 0;
    player = peek32(0x99EED8 + idx * 4u);
    if (!ptr_ok(player) || !ptr_ok(player + 0x478))
        return 0;
    if (!ptr_ok(obj + 0x14))
        return 0;
    tile = peek32(obj + 0x14);
    if (!ptr_ok(tile) || !ptr_ok(tile + 0xC))
        return 0;
    if (tile_out)
        *tile_out = tile;
    if (player_out)
        *player_out = player;
    return 1;
}

/* One line per class 2/4/5 object the draw hook actually sees.
   Trees stay in the counters. thick counts shows whose shroud cell is 0. */
static int g_rf_listed;
static void resfog_log_shown(unsigned obj, unsigned tile, int x, int y, unsigned cls,
                             int bits, int shroud, const char *what) {
    char name[32];
    char line[380];
    if (!g_resfog_log || cls == 3u || g_rf_listed >= 80)
        return;
    if (resfog_rf_once(obj))
        return;
    g_rf_listed++;
    if (shroud == 0 && what[0] == 's')
        g_rf_thick_n++;
    resfog_name(obj, name, (int)sizeof name);
    wsprintfA(line,
              "resfog shown what=%s name=%s cls=%u tile=%08X xy=%d,%d dist=%d word=%d shroud=%d bit4=%d frame=%u sight=%d fog=%d\r\n",
              what, name, cls, tile, x, y, resfog_dist(x, y), bits, shroud,
              resfog_bit4(obj) ? 1 : 0, g_rf_frame, g_rf_sight_done, g_rf_fog_done);
    resfog_rf_write(line);
}

/* 1 hides a class 2-5 model. Word 0 is explored-never. A word of 1
   has been seen and stays drawn. An unreadable player or tile hides
   the model and does not read the word. A set reveal byte at
   player+0x481 leaves the object drawn. */
int resfog_unexplored(unsigned obj, unsigned frame, int do_log) {
    unsigned tile, player, def, cls;
    int bits, x, y, shroud;
    if (!ptr_ok(obj))
        return 0;
    def = peek32(obj + 0x64);
    cls = ptr_ok(def + 0x260) ? peek32(def + 0x260) : 0;
    if (cls < 2u || cls > 5u)
        return 0;
    if (cls == 2u)
        g_rf_hit2++;
    else if (cls == 4u)
        g_rf_hit4++;
    else if (cls == 5u)
        g_rf_hit5++;
    x = (int)peek32(obj + 0x1C);
    y = (int)peek32(obj + 0x20);
    if (!resfog_ctx_ok(obj, &tile, &player)) {
        g_rf_hide_n++;
        resfog_log_shown(obj, 0, x, y, cls, -1, -1, "hide");
        return 1;
    }
    if (peek32(player + 0x481) & 0xFFu) {
        g_rf_show_n++;
        resfog_log_shown(obj, tile, x, y, cls, -1, resfog_diag_shroud(x, y), "show");
        return 0;
    }
    bits = resfog_bits(tile, player);
    /* Word 0 was never explored. Word 1 at the opening frame is the
       sight pass decaying a tile the player has not looked at: shroud
       stays 1 and the model draws in the grey. A mine the player did
       see keeps bit 4, so that one stays drawn under the see-through. */
    if (bits > 1 || (bits == 1 && resfog_bit4(obj))) {
        g_rf_show_n++;
        if (cls == 2u)
            g_rf_show2++;
        else if (cls == 4u)
            g_rf_show4++;
        else if (cls == 5u)
            g_rf_show5++;
        shroud = resfog_diag_shroud(x, y);
        resfog_log_shown(obj, tile, x, y, cls, bits, shroud, "show");
        return 0;
    }
    g_rf_hide_n++;
    if (cls == 2u)
        g_rf_hide2++;
    else if (cls == 4u)
        g_rf_hide4++;
    else if (cls == 5u)
        g_rf_hide5++;
    resfog_log_shown(obj, tile, x, y, cls, bits, resfog_diag_shroud(x, y), "hide");
    resfog_in_window();
    if (resfog_bit4(obj))
        resfog_log_kept(obj, tile, player);
    resfog_clear_bit4_once(obj);
    if (do_log)
        resfog_log_event(obj, frame);
    return 1;
}

/* 1 refuses the bit-4 set at 0x5417F6. Classes other than 2-5 are
   left to the game. An unreadable player or tile is refused without
   reading the word. */
int resfog_on_seen(unsigned obj, unsigned ebp) {
    unsigned tile, player, caller, def, cls;
    int x, y, bits;
    const char *reason;
    if (!resfog_is_resource(obj))
        return 0;
    caller = 0;
    if (ptr_ok(ebp + 4)) {
        unsigned ra = peek32(ebp + 4);
        if (ra >= 0x400000u && ra < 0x800000u)
            caller = ra;
    }
    def = peek32(obj + 0x64);
    cls = ptr_ok(def + 0x260) ? peek32(def + 0x260) : 0;
    x = (int)peek32(obj + 0x1C);
    y = (int)peek32(obj + 0x20);
    if (!resfog_ctx_ok(obj, &tile, &player)) {
        resfog_log_refusal(obj, 0, x, y, cls, caller, "novalid");
        return 1;
    }
    if (!g_rf_sight_done) {
        resfog_log_refusal(obj, tile, x, y, cls, caller, "nosight");
        return 1;
    }
    bits = resfog_bits(tile, player);
    if (bits > 1)
        resfog_note_town(x, y);
    if (bits == 0 || (bits == 1 && !resfog_bit4(obj))) {
        resfog_log_refusal(obj, tile, x, y, cls, caller, bits == 0 ? "word0" : "word1");
        if (resfog_bit4(obj))
            resfog_log_kept(obj, tile, player);
        return 1;
    }
    return 0;
}

void resfog_note_sight(void) {
    if (g_rf_sight_done)
        return;
    g_rf_sight_done = 1;
    g_rf_sight_frame = g_rf_frame;
    g_rf_sight_tick = GetTickCount();
}

void resfog_note_fog(void) {
    if (g_rf_fog_done)
        return;
    g_rf_fog_done = 1;
    g_rf_fog_frame = g_rf_frame;
}

void resfog_note_draw(void) {
    if (g_rf_draw_done)
        return;
    g_rf_draw_done = 1;
    g_rf_draw_frame = g_rf_frame;
}

static void resfog_log_timing(void) {
    char line[420];
    DWORD now, load;
    int spread;
    if (g_rf_timing_logged || !g_resfog_log)
        return;
    g_rf_timing_logged = 1;
    now = GetTickCount();
    if (g_rf_sight_done && g_rf_t0_set && g_rf_sight_tick >= g_rf_t0)
        load = g_rf_sight_tick - g_rf_t0;
    else if (g_rf_sight_done && g_rf_sight_tick >= g_rf_install_tick)
        load = g_rf_sight_tick - g_rf_install_tick;
    else
        load = now - (g_rf_t0_set ? g_rf_t0 : g_rf_install_tick);
    spread = g_rf_early_n ? (g_rf_xmax - g_rf_xmin) : 0;
    if (g_rf_early_n && (g_rf_ymax - g_rf_ymin) > spread)
        spread = g_rf_ymax - g_rf_ymin;
    wsprintfA(line,
              "resfog timing sight=%u fog=%u draw=%u load_ms=%lu early=%d spread=%d xmin=%d ymin=%d xmax=%d ymax=%d before_render=%d hide=%d show=%d thick=%d hit2=%d hit4=%d hit5=%d hide2=%d hide4=%d hide5=%d show2=%d show4=%d show5=%d\r\n",
              g_rf_sight_done ? g_rf_sight_frame : 0, g_rf_fog_done ? g_rf_fog_frame : 0,
              g_rf_draw_done ? g_rf_draw_frame : 0, (unsigned long)load, g_rf_early_n, spread,
              g_rf_early_n ? g_rf_xmin : 0, g_rf_early_n ? g_rf_ymin : 0,
              g_rf_early_n ? g_rf_xmax : 0, g_rf_early_n ? g_rf_ymax : 0,
              (g_rf_sight_done && g_rf_sight_frame == 0) ? 1 : 0,
              g_rf_hide_n, g_rf_show_n, g_rf_thick_n,
              g_rf_hit2, g_rf_hit4, g_rf_hit5,
              g_rf_hide2, g_rf_hide4, g_rf_hide5,
              g_rf_show2, g_rf_show4, g_rf_show5);
    resfog_rf_write(line);
}

static void resfog_frame_tick(void) {
    unsigned map;
    map = peek32(0x99EF20);
    if (!map)
        return;
    if (!g_rf_t0_set) {
        g_rf_t0 = GetTickCount();
        g_rf_t0_set = 1;
        g_rf_frame = 0;
    }
    g_rf_frame++;
    if (g_rf_timing_logged)
        return;
    /* Frame 180 fired while the match was still paused and the fog and
       draw hooks had not run. That line hid the stone in the thick grey.
       Wait until both have been entered. */
    /* The first draw frame is only the objects submitted that frame.
       Wait another 90 frames so stone and gold have been through the hook. */
    if (g_rf_sight_done && g_rf_fog_done && g_rf_draw_done &&
        g_rf_frame >= g_rf_draw_frame + 90u)
        resfog_log_timing();
    else if (!g_rf_wait_logged && g_rf_frame >= 600u) {
        char line[160];
        g_rf_wait_logged = 1;
        wsprintfA(line,
                  "resfog waiting frame=%u sight=%d fog=%d draw=%d hit4=%d hit5=%d\r\n",
                  g_rf_frame, g_rf_sight_done, g_rf_fog_done, g_rf_draw_done,
                  g_rf_hit4, g_rf_hit5);
        resfog_rf_write(line);
    }
}

void *resfog_mark_back;
void *resfog_draw_a_back;
void *resfog_draw_b_back;
void *resfog_seen_back;
void *resfog_map_back;
void *resfog_sight_back;
void *resfog_fog_back;
void *resfog_mark_skip = (void *)0x541884;
void *resfog_draw_a_skip = (void *)0x52F725;
void *resfog_draw_b_skip = (void *)0x53016D;

__attribute__((naked)) static void resfog_mark_hook(void) {
    __asm__ __volatile__(
        "pushal\n\t"
        "pushl $1\n\t"
        "pushl %ebp\n\t"
        "pushl %edi\n\t"
        "call _resfog_unexplored\n\t"
        "addl $12, %esp\n\t"
        "testl %eax, %eax\n\t"
        "jz 1f\n\t"
        "popal\n\t"
        "jmp *resfog_mark_skip\n\t"
        "1:\n\t"
        "popal\n\t"
        "movl 4(%edi), %eax\n\t"
        "incl %eax\n\t"
        "movl %eax, 4(%edi)\n\t"
        "jmp *resfog_mark_back\n\t");
}

__attribute__((naked)) static void resfog_draw_a_hook(void) {
    __asm__ __volatile__(
        "pushal\n\t"
        "call _resfog_note_draw\n\t"
        "popal\n\t"
        "pushal\n\t"
        "pushl $1\n\t"
        "pushl %ebp\n\t"
        "pushl %edi\n\t"
        "call _resfog_unexplored\n\t"
        "addl $12, %esp\n\t"
        "testl %eax, %eax\n\t"
        "jz 1f\n\t"
        "popal\n\t"
        "jmp *resfog_draw_a_skip\n\t"
        "1:\n\t"
        "popal\n\t"
        "flds 0x198(%ecx)\n\t"
        "jmp *resfog_draw_a_back\n\t");
}

__attribute__((naked)) static void resfog_draw_b_hook(void) {
    __asm__ __volatile__(
        "pushal\n\t"
        "call _resfog_note_draw\n\t"
        "popal\n\t"
        "pushal\n\t"
        "pushl $1\n\t"
        "pushl %ebp\n\t"
        "pushl 0x10(%edi)\n\t"
        "call _resfog_unexplored\n\t"
        "addl $12, %esp\n\t"
        "testl %eax, %eax\n\t"
        "jz 1f\n\t"
        "popal\n\t"
        "jmp *resfog_draw_b_skip\n\t"
        "1:\n\t"
        "popal\n\t"
        "flds 0x198(%ecx)\n\t"
        "jmp *resfog_draw_b_back\n\t");
}

/* Spliced over the call at 0x5417F6. edi is the object.
   The pushes of mask 4 and flag 1 are already on the stack.
   A refusal drops them. The game's call would have cleaned them with ret 8. */
__attribute__((naked)) static void resfog_seen_hook(void) {
    __asm__ __volatile__(
        "pushal\n\t"
        "pushl %ebp\n\t"
        "pushl %edi\n\t"
        "call _resfog_on_seen\n\t"
        "addl $8, %esp\n\t"
        "testl %eax, %eax\n\t"
        "jz 1f\n\t"
        "popal\n\t"
        "addl $8, %esp\n\t"
        "jmp *resfog_seen_back\n\t"
        "1:\n\t"
        "popal\n\t"
        "movl $0x541906, %eax\n\t"
        "call *%eax\n\t"
        "jmp *resfog_seen_back\n\t");
}

__attribute__((naked)) static void resfog_sight_hook(void) {
    __asm__ __volatile__(
        "pushal\n\t"
        "call _resfog_note_sight\n\t"
        "popal\n\t"
        "pushl %ebx\n\t"
        "pushl %esi\n\t"
        "pushl %edi\n\t"
        "movl 0x10(%esp), %edi\n\t"
        "jmp *resfog_sight_back\n\t");
}

__attribute__((naked)) static void resfog_fog_hook(void) {
    __asm__ __volatile__(
        "pushal\n\t"
        "call _resfog_note_fog\n\t"
        "popal\n\t"
        "pushl %ebp\n\t"
        "movl %esp, %ebp\n\t"
        "subl $0x2c, %esp\n\t"
        "jmp *resfog_fog_back\n\t");
}

/* 1 when the minimap plot record's object is a class 2-5 resource
   that resfog_unexplored would hide. The record's object is +0x10. */
int resfog_map_hide(unsigned rec) {
    unsigned obj;
    if (!ptr_ok(rec + 0x10))
        return 0;
    obj = peek32(rec + 0x10);
    return resfog_unexplored(obj, 0, 0);
}

/* Spliced over the 7-byte prologue of the minimap plot at 0x56EFB9. */
__attribute__((naked)) static void resfog_map_hook(void) {
    __asm__ __volatile__(
        "pushal\n\t"
        "pushl 36(%esp)\n\t"
        "call _resfog_map_hide\n\t"
        "addl $4, %esp\n\t"
        "testl %eax, %eax\n\t"
        "jz 1f\n\t"
        "popal\n\t"
        "ret $0x10\n\t"
        "1:\n\t"
        "popal\n\t"
        "pushl %ebp\n\t"
        "movl %esp, %ebp\n\t"
        "subl $0x3c, %esp\n\t"
        "jmp *resfog_map_back\n\t");
}

static int g_diag_lines;
static DWORD g_diag_t0;
static int g_diag_began;
static int g_diag_reported;
static int g_diag_done;
static DWORD g_diag_last_scan;
static unsigned g_diag_tiles[4096];
static unsigned char g_diag_shroud_seen[4096];
static unsigned short g_diag_shroud_last[4096];
static int g_diag_tile_n;
static int g_diag_shroud_same;
static int g_diag_shroud_chg;
unsigned g_diag_ret;

static void resfog_diag_write_ex(const char *line, int force) {
    wchar_t path[MAX_PATH];
    HANDLE file;
    DWORD wrote;
    int n;
    if (!line)
        return;
    if (!force && g_diag_lines >= 40000)
        return;
    if (!force)
        g_diag_lines++;
    n = lstrlenA(line);
    lstrcpyW(path, g_dir);
    lstrcatW(path, L"edmw_resfog_diag.log");
    file = CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                        0, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0);
    if (file == INVALID_HANDLE_VALUE)
        return;
    WriteFile(file, line, (DWORD)n, &wrote, 0);
    CloseHandle(file);
}

static unsigned long resfog_diag_ms(void) {
    DWORD now = GetTickCount();
    if (!g_diag_t0)
        g_diag_t0 = now;
    return (unsigned long)(now - g_diag_t0);
}

static void resfog_diag_write(const char *line) {
    resfog_diag_write_ex(line, 0);
}

static void resfog_diag_write_force(const char *line) {
    resfog_diag_write_ex(line, 1);
}

static unsigned resfog_diag_map(void) {
    return peek32(0x99EF20);
}

static unsigned resfog_diag_tile_at(int x, int y) {
    unsigned map, cells, w, p;
    map = resfog_diag_map();
    if (!map)
        return 0;
    cells = peek32(map + 0x138);
    w = peek32(map + 0xFC);
    if (!cells || !w || x < 0 || y < 0 || (unsigned)x >= w || (unsigned)y >= w)
        return 0;
    p = cells + ((unsigned)y * w + (unsigned)x) * 4u;
    if (!ptr_ok(p))
        return 0;
    return peek32(p);
}

/* Shroud cell word. UpdateFogOfWar reads word [cell+0xE]. The live
   cells that match the tile word are map+0xC4, stride map+0xFC. */
static int resfog_diag_shroud(int x, int y) {
    unsigned map, cells, w, cell, p;
    unsigned short v;
    map = resfog_diag_map();
    if (!map)
        return -1;
    cells = peek32(map + 0xC4);
    w = peek32(map + 0xFC);
    if (!cells || !w || x < 0 || y < 0 || (unsigned)x >= w || (unsigned)y >= w)
        return -1;
    p = cells + ((unsigned)y * w + (unsigned)x) * 4u;
    if (!ptr_ok(p))
        return -1;
    cell = peek32(p);
    if (!ptr_ok(cell + 0xE))
        return -1;
    v = *(volatile unsigned short *)(uintptr_t)(cell + 0xE);
    return (int)v;
}

static int resfog_diag_track(unsigned tile) {
    int i;
    if (!tile)
        return 0;
    for (i = 0; i < g_diag_tile_n; i++) {
        if (g_diag_tiles[i] == tile)
            return 1;
    }
    if (g_diag_tile_n < 4096) {
        g_diag_shroud_seen[g_diag_tile_n] = 0;
        g_diag_tiles[g_diag_tile_n++] = tile;
    }
    return 1;
}

/* Game ebp at the hook. The naked stub does not touch ebp, so the saved
   ebp of this C frame is the game frame that called 0x4D2471. */
static unsigned resfog_diag_game_ebp(void) {
    unsigned ebp = 0;
    __asm__ __volatile__("movl %%ebp, %0" : "=r"(ebp));
    if (!ptr_ok(ebp))
        return 0;
    return peek32(ebp);
}

static int resfog_diag_chain(unsigned frame, char *chain, int cap) {
    int i, pos = 0;
    chain[0] = 0;
    for (i = 0; i < 8 && ptr_ok(frame + 4) && pos < cap - 12; i++) {
        unsigned ra = peek32(frame + 4);
        if (ra >= 0x400000u && ra < 0x800000u)
            pos += wsprintfA(chain + pos, "%s%08X", pos ? "," : "", ra);
        frame = peek32(frame);
        if (!ptr_ok(frame))
            break;
    }
    return pos;
}

/* obj+0x90 gates the reveal (0x6B3D13). def+0x284 is the square half-extent
   the same function walks (0x6B3E91). */
static int resfog_diag_looks_unit(unsigned obj, int *x, int *y, int *r90, int *r284,
                                  unsigned *cls) {
    unsigned def, vt;
    int xx, yy, rad, ext;
    if (!ptr_ok(obj + 0x90))
        return 0;
    vt = peek32(obj);
    if (vt < 0x7E0000u || vt >= 0x800000u)
        return 0;
    def = peek32(obj + 0x64);
    if (!ptr_ok(def + 0x284))
        return 0;
    xx = (int)peek32(obj + 0x1C);
    yy = (int)peek32(obj + 0x20);
    if (xx < 0 || yy < 0 || xx > 400 || yy > 400)
        return 0;
    rad = (int)peek32(obj + 0x90);
    ext = (int)peek32(def + 0x284);
    if (rad < -1 || rad > 80 || ext < 0 || ext > 40)
        return 0;
    *x = xx;
    *y = yy;
    *r90 = rad;
    *r284 = ext;
    *cls = ptr_ok(def + 0x260) ? peek32(def + 0x260) : 0;
    return 1;
}

static unsigned resfog_diag_find_unit(unsigned frame, int *x, int *y, int *r90, int *r284,
                                      unsigned *cls) {
    int depth;
    for (depth = 0; depth < 6 && ptr_ok(frame); depth++) {
        unsigned slot[6];
        int k;
        slot[0] = ptr_ok(frame - 4) ? peek32(frame - 4) : 0;
        slot[1] = ptr_ok(frame - 0x2C) ? peek32(frame - 0x2C) : 0;
        slot[2] = ptr_ok(frame - 8) ? peek32(frame - 8) : 0;
        slot[3] = ptr_ok(frame - 0x30) ? peek32(frame - 0x30) : 0;
        slot[4] = ptr_ok(frame + 8) ? peek32(frame + 8) : 0;
        slot[5] = ptr_ok(frame - 0x10) ? peek32(frame - 0x10) : 0;
        for (k = 0; k < 6; k++) {
            if (resfog_diag_looks_unit(slot[k], x, y, r90, r284, cls))
                return slot[k];
        }
        frame = peek32(frame);
    }
    return 0;
}

/* Called before 0x4D2471 writes. ecx is the tile, arg0 the new 12-bit
   value, arg1 the player. Log only a local-player word leaving 0. */
void resfog_diag_on_word(unsigned tile, unsigned value, unsigned player) {
    unsigned local, frame, unit, cls;
    int old, x, y, r90, r284;
    char line[420];
    char chain[160];
    if (!g_resfog_diag || g_diag_done)
        return;
    local = resfog_local_player();
    if (!local || player != local)
        return;
    old = resfog_bits(tile, player);
    if (old != 0 || (value & 0xFFFu) == 0)
        return;
    resfog_diag_track(tile);
    frame = resfog_diag_game_ebp();
    resfog_diag_chain(frame, chain, (int)sizeof chain);
    if (g_diag_tile_n == 1 && ptr_ok(frame)) {
        wsprintfA(line,
                  "diag frame t=%lu ebp=%08X m4=%08X m2c=%08X p8=%08X\r\n",
                  resfog_diag_ms(), frame,
                  ptr_ok(frame - 4) ? peek32(frame - 4) : 0,
                  ptr_ok(frame - 0x2C) ? peek32(frame - 0x2C) : 0,
                  ptr_ok(frame + 8) ? peek32(frame + 8) : 0);
        resfog_diag_write(line);
    }
    unit = resfog_diag_find_unit(frame, &x, &y, &r90, &r284, &cls);
    wsprintfA(line,
              "diag word t=%lu tile=%08X old=0 new=%u writer=4D2471 ret=%08X caller=%s unit=%08X uxy=%d,%d r90=%d r284=%d ucls=%u\r\n",
              resfog_diag_ms(), tile, value & 0xFFFu, g_diag_ret, chain,
              unit, unit ? x : 0, unit ? y : 0, unit ? r90 : 0, unit ? r284 : 0, unit ? cls : 0);
    resfog_diag_write(line);
}

/* Shroud cell word write. Logged for tiles whose explored word already
   left 0, and only when the stored value changes, so the full-map copy
   at 0x5D436D does not fill the log with repeats. */
void resfog_diag_on_cell(unsigned cell, unsigned x, unsigned y, unsigned value, unsigned writer) {
    unsigned tile, player;
    int bits, i;
    char line[240];
    if (!g_resfog_diag || g_diag_done)
        return;
    if (x > 400u || y > 400u)
        return;
    tile = resfog_diag_tile_at((int)x, (int)y);
    if (!tile)
        return;
    for (i = 0; i < g_diag_tile_n; i++) {
        if (g_diag_tiles[i] != tile)
            continue;
        value &= 0xFFFFu;
        if (g_diag_shroud_seen[i] && g_diag_shroud_last[i] == (unsigned short)value) {
            g_diag_shroud_same++;
            return;
        }
        g_diag_shroud_seen[i] = 1;
        g_diag_shroud_last[i] = (unsigned short)value;
        g_diag_shroud_chg++;
        player = resfog_local_player();
        bits = resfog_bits(tile, player);
        wsprintfA(line,
                  "diag shroud t=%lu xy=%u,%u tile=%08X cell=%08X shroud=%u word=%d writer=%08X\r\n",
                  resfog_diag_ms(), x, y, tile, cell, value, bits, writer);
        resfog_diag_write(line);
        return;
    }
}

void resfog_diag_on_shroud(unsigned cell, unsigned x, unsigned y, unsigned value) {
    resfog_diag_on_cell(cell, x, y, value, 0x5D4363);
}

void resfog_diag_on_bit4(unsigned obj, unsigned node) {
    unsigned tile, player, def, cls, frame;
    int x, y, bits, shroud;
    char line[320];
    char chain[160];
    (void)node;
    if (!g_resfog_diag || g_diag_done || !resfog_is_resource(obj))
        return;
    if (resfog_bit4(obj))
        return;
    def = peek32(obj + 0x64);
    cls = ptr_ok(def + 0x260) ? peek32(def + 0x260) : 0;
    x = (int)peek32(obj + 0x1C);
    y = (int)peek32(obj + 0x20);
    tile = peek32(obj + 0x14);
    player = resfog_local_player();
    bits = resfog_bits(tile, player);
    shroud = resfog_diag_shroud(x, y);
    frame = resfog_diag_game_ebp();
    resfog_diag_chain(frame, chain, (int)sizeof chain);
    wsprintfA(line,
              "diag bit4 t=%lu obj=%08X cls=%u xy=%d,%d tile=%08X word=%d shroud=%d writer=5417F6 caller=%s\r\n",
              resfog_diag_ms(), obj, cls, x, y, tile, bits, shroud, chain);
    resfog_diag_write(line);
}

void *resfog_diag_word_back;
void *resfog_diag_shroud_back;
void *resfog_diag_bit4_back;

__attribute__((naked)) static void resfog_diag_word_hook(void) {
    __asm__ __volatile__(
        "pushal\n\t"
        "movl 32(%esp), %eax\n\t"
        "movl %eax, g_diag_ret\n\t"
        "pushl 40(%esp)\n\t"
        "pushl 40(%esp)\n\t"
        "pushl 12(%esp)\n\t"
        "call _resfog_diag_on_word\n\t"
        "addl $12, %esp\n\t"
        "popal\n\t"
        "movl 8(%esp), %eax\n\t"
        "movl 0x478(%eax), %eax\n\t"
        "jmp *resfog_diag_word_back\n\t");
}

/* Spliced over the 5-byte andw $0xfff, %dx at 0x5D4363, immediately
   before the cell store. edi is y, esi is x, dx is the value. The old
   splice covered the following inc edi and the CPU then executed the
   high byte of that jmp. */
__attribute__((naked)) static void resfog_diag_shroud_hook(void) {
    __asm__ __volatile__(
        "pushal\n\t"
        "pushl %edx\n\t"
        "pushl %edi\n\t"
        "pushl %esi\n\t"
        "pushl $0\n\t"
        "call _resfog_diag_on_shroud\n\t"
        "addl $16, %esp\n\t"
        "popal\n\t"
        "andw $0xfff, %dx\n\t"
        "jmp *resfog_diag_shroud_back\n\t");
}

__attribute__((naked)) static void resfog_diag_bit4_hook(void) {
    __asm__ __volatile__(
        "pushal\n\t"
        "pushl %esi\n\t"
        "pushl %edi\n\t"
        "call _resfog_diag_on_bit4\n\t"
        "addl $8, %esp\n\t"
        "popal\n\t"
        "movl $0x541906, %eax\n\t"
        "call *%eax\n\t"
        "jmp *resfog_diag_bit4_back\n\t");
}

void *resfog_diag_db74_back;
void *resfog_diag_dcb5_back;
void *resfog_diag_de05_back;
void *resfog_diag_df71_back;
void *resfog_diag_91f6_back;

/* movw $1, [eax+0xE] at 0x56DB74. y is edi, x is [ebp+0xC]. */
__attribute__((naked)) static void resfog_diag_db74_hook(void) {
    __asm__ __volatile__(
        "pushal\n\t"
        "pushl $0x56DB74\n\t"
        "pushl $1\n\t"
        "pushl %edi\n\t"
        "pushl 0xc(%ebp)\n\t"
        "pushl %eax\n\t"
        "call _resfog_diag_on_cell\n\t"
        "addl $20, %esp\n\t"
        "popal\n\t"
        "movw $1, 0xe(%eax)\n\t"
        "jmp *resfog_diag_db74_back\n\t");
}

/* movw $1, [eax+0xE] at 0x56DCB5. y is [ebp+0x10], x is [ebp+0xC]. */
__attribute__((naked)) static void resfog_diag_dcb5_hook(void) {
    __asm__ __volatile__(
        "pushal\n\t"
        "pushl $0x56DCB5\n\t"
        "pushl $1\n\t"
        "pushl 0x10(%ebp)\n\t"
        "pushl 0xc(%ebp)\n\t"
        "pushl %eax\n\t"
        "call _resfog_diag_on_cell\n\t"
        "addl $20, %esp\n\t"
        "popal\n\t"
        "movw $1, 0xe(%eax)\n\t"
        "jmp *resfog_diag_dcb5_back\n\t");
}

/* movw $1, [eax+0xE] at 0x56DE05. y is ebx, x is [ebp+0xC]. */
__attribute__((naked)) static void resfog_diag_de05_hook(void) {
    __asm__ __volatile__(
        "pushal\n\t"
        "pushl $0x56DE05\n\t"
        "pushl $1\n\t"
        "pushl %ebx\n\t"
        "pushl 0xc(%ebp)\n\t"
        "pushl %eax\n\t"
        "call _resfog_diag_on_cell\n\t"
        "addl $20, %esp\n\t"
        "popal\n\t"
        "movw $1, 0xe(%eax)\n\t"
        "jmp *resfog_diag_de05_back\n\t");
}

/* andw $0, [eax+0xE] at 0x56DF71. y is [ebp+0xC], x is [ebp-4]. */
__attribute__((naked)) static void resfog_diag_df71_hook(void) {
    __asm__ __volatile__(
        "pushal\n\t"
        "pushl $0x56DF71\n\t"
        "pushl $0\n\t"
        "pushl 0xc(%ebp)\n\t"
        "pushl -4(%ebp)\n\t"
        "pushl %eax\n\t"
        "call _resfog_diag_on_cell\n\t"
        "addl $20, %esp\n\t"
        "popal\n\t"
        "andw $0, 0xe(%eax)\n\t"
        "jmp *resfog_diag_df71_back\n\t");
}

/* movw $1, [eax+0xE] at 0x6591F6. y is [ebp+8], x is [ebp-0x48]. */
__attribute__((naked)) static void resfog_diag_91f6_hook(void) {
    __asm__ __volatile__(
        "pushal\n\t"
        "pushl $0x6591F6\n\t"
        "pushl $1\n\t"
        "pushl 8(%ebp)\n\t"
        "pushl -0x48(%ebp)\n\t"
        "pushl %eax\n\t"
        "call _resfog_diag_on_cell\n\t"
        "addl $20, %esp\n\t"
        "popal\n\t"
        "movw $1, 0xe(%eax)\n\t"
        "jmp *resfog_diag_91f6_back\n\t");
}

static void resfog_diag_install(void) {
    static const unsigned char wordb[10] = {
        0x8B, 0x44, 0x24, 0x08, 0x8B, 0x80, 0x78, 0x04, 0x00, 0x00};
    static const unsigned char shroudb[5] = {0x66, 0x81, 0xE2, 0xFF, 0x0F};
    static const unsigned char bitb[5] = {0xE8, 0x0B, 0x01, 0x00, 0x00};
    static const unsigned char oneb[6] = {0x66, 0xC7, 0x40, 0x0E, 0x01, 0x00};
    static const unsigned char clrb[5] = {0x66, 0x83, 0x60, 0x0E, 0x00};
    resfog_splice((unsigned char *)0x4D2471, wordb, 10, resfog_diag_word_hook,
                  &resfog_diag_word_back, "diag-word");
    resfog_splice((unsigned char *)0x5D4363, shroudb, 5, resfog_diag_shroud_hook,
                  &resfog_diag_shroud_back, "diag-shroud");
    resfog_splice((unsigned char *)0x5417F6, bitb, 5, resfog_diag_bit4_hook,
                  &resfog_diag_bit4_back, "diag-bit4");
    resfog_splice((unsigned char *)0x56DB74, oneb, 6, resfog_diag_db74_hook,
                  &resfog_diag_db74_back, "diag-db74");
    resfog_splice((unsigned char *)0x56DCB5, oneb, 6, resfog_diag_dcb5_hook,
                  &resfog_diag_dcb5_back, "diag-dcb5");
    resfog_splice((unsigned char *)0x56DE05, oneb, 6, resfog_diag_de05_hook,
                  &resfog_diag_de05_back, "diag-de05");
    resfog_splice((unsigned char *)0x56DF71, clrb, 5, resfog_diag_df71_hook,
                  &resfog_diag_df71_back, "diag-df71");
    resfog_splice((unsigned char *)0x6591F6, oneb, 6, resfog_diag_91f6_hook,
                  &resfog_diag_91f6_back, "diag-91f6");
}

struct diag_hit {
    unsigned obj, tile, owner;
    int x, y, bits, shroud, cls, a6, r90, r284;
};

struct diag_ctx {
    int phase;
    struct diag_hit *units;
    int unit_n, unit_cap;
    int sx, sy, sc;
    int rsx, rsy, rsc;
    struct diag_hit *res;
    int res_n, res_cap;
    int leaks, mine, thick, b4w1, vt_n;
    int tx, ty, have_town;
};

static void resfog_diag_walk(void (*fn)(unsigned, void *), void *ctx) {
    MEMORY_BASIC_INFORMATION m;
    unsigned char *p = 0;
    while (VirtualQuery(p, &m, sizeof m)) {
        if (m.State == MEM_COMMIT &&
            (m.Protect & (PAGE_READWRITE | PAGE_EXECUTE_READWRITE)) &&
            !(m.Protect & (PAGE_GUARD | PAGE_NOACCESS)) &&
            m.RegionSize >= 0x1000u && m.RegionSize <= 0x40000000u) {
            unsigned char *b = (unsigned char *)m.BaseAddress;
            unsigned char *end = b + m.RegionSize;
            for (; b + 0x1000 <= end; b += 0x1000) {
                unsigned char *q;
                if (IsBadReadPtr(b, 0x1000))
                    continue;
                for (q = b; q + 4 <= b + 0x1000; q += 4) {
                    unsigned vt = *(unsigned *)q;
                    if (vt == 0x007F7B48u || vt == 0x007F6C48u) {
                        if (((struct diag_ctx *)ctx)->phase == 0)
                            ((struct diag_ctx *)ctx)->vt_n++;
                        fn((unsigned)(uintptr_t)q, ctx);
                    }
                }
            }
        }
        p = (unsigned char *)m.BaseAddress + m.RegionSize;
        if (p <= (unsigned char *)m.BaseAddress)
            break;
    }
}

static void resfog_diag_on_obj(unsigned obj, void *v) {
    struct diag_ctx *c = (struct diag_ctx *)v;
    unsigned def, cls, vt, tile, player;
    int x, y, bits, shroud, bit4;
    vt = peek32(obj);
    def = peek32(obj + 0x64);
    if (!ptr_ok(def + 0x284))
        return;
    cls = peek32(def + 0x260);
    x = (int)peek32(obj + 0x1C);
    y = (int)peek32(obj + 0x20);
    if (x < 0 || y < 0 || x > 400 || y > 400)
        return;
    if (c->phase == 0) {
        if (vt == 0x007F7B48u && cls == 0) {
            c->sx += x;
            c->sy += y;
            c->sc++;
            if (c->unit_n < c->unit_cap) {
                struct diag_hit *h = &c->units[c->unit_n++];
                h->obj = obj;
                h->x = x;
                h->y = y;
                h->cls = 0;
                h->r90 = (int)peek32(obj + 0x90);
                h->r284 = (int)peek32(def + 0x284);
                h->owner = peek32(obj + 0x18);
                h->tile = peek32(obj + 0x14);
            }
        } else if (cls >= 2u && cls <= 5u) {
            tile = peek32(obj + 0x14);
            player = resfog_local_player();
            bits = resfog_bits(tile, player);
            if (bits > 1) {
                c->rsx += x;
                c->rsy += y;
                c->rsc++;
            }
        }
        return;
    }
    if (cls < 2u || cls > 5u)
        return;
    tile = peek32(obj + 0x14);
    player = resfog_local_player();
    bits = resfog_bits(tile, player);
    shroud = resfog_diag_shroud(x, y);
    bit4 = resfog_bit4(obj) ? 1 : 0;
    if (bit4 && shroud == 0) {
        c->leaks++;
        if (cls != 3u)
            c->mine++;
    }
    if (bits == 1 && !bit4 && shroud == 0)
        c->thick++;
    if (bit4 && bits == 1)
        c->b4w1++;
    {
        int dx = x - c->tx;
        int dy = y - c->ty;
        int close = c->have_town && dx * dx + dy * dy <= 40 * 40;
        int leak = bit4 && shroud == 0;
        int w1 = bits == 1 && !bit4 && shroud == 0;
        int seen = bit4 && bits == 1;
        struct diag_hit *h;
        if (!close && !leak && !w1 && !seen)
            return;
        if (c->res_n >= c->res_cap)
            return;
        if (!leak && !w1 && c->res_n >= 80)
            return;
        h = &c->res[c->res_n++];
        h->obj = obj;
        h->tile = tile;
        h->x = x;
        h->y = y;
        h->cls = (int)cls;
        h->bits = bits;
        h->shroud = shroud;
        h->a6 = bit4;
        h->r90 = (int)peek32(obj + 0x90);
        h->r284 = (int)peek32(def + 0x284);
    }
}

static void resfog_diag_cam(const char *tag) {
    unsigned b = 0x99FA60u;
    char line[360];
    int i, pos;
    pos = wsprintfA(line, "diag cam %s", tag);
    for (i = 0; i < 8; i++) {
        unsigned off = 0x30u + (unsigned)i * 4u;
        pos += wsprintfA(line + pos, " %02X=%08X", off, peek32(b + off));
    }
    pos += wsprintfA(line + pos, " e4=%08X e8=%08X ec=%08X 1c=%08X 24=%08X 100=%08X\r\n",
                     peek32(b + 0xE4u), peek32(b + 0xE8u), peek32(b + 0xECu),
                     peek32(b + 0x1Cu), peek32(b + 0x24u), peek32(b + 0x100u));
    resfog_diag_write_force(line);
}

static int resfog_diag_report(const char *tag) {
    struct diag_ctx ctx;
    struct diag_hit *units;
    struct diag_hit *res;
    int i;
    char line[320];
    memset(&ctx, 0, sizeof ctx);
    units = (struct diag_hit *)HeapAlloc(GetProcessHeap(), 0, sizeof(*units) * 48);
    res = (struct diag_hit *)HeapAlloc(GetProcessHeap(), 0, sizeof(*res) * 256);
    if (!units || !res) {
        HeapFree(GetProcessHeap(), 0, units);
        HeapFree(GetProcessHeap(), 0, res);
        return 0;
    }
    ctx.units = units;
    ctx.unit_cap = 48;
    ctx.res = res;
    ctx.res_cap = 256;
    ctx.phase = 0;
    resfog_diag_walk(resfog_diag_on_obj, &ctx);
    if (ctx.sc) {
        ctx.tx = ctx.sx / ctx.sc;
        ctx.ty = ctx.sy / ctx.sc;
        ctx.have_town = 1;
    } else if (ctx.rsc) {
        ctx.tx = ctx.rsx / ctx.rsc;
        ctx.ty = ctx.rsy / ctx.rsc;
        ctx.have_town = 1;
    }
    ctx.phase = 1;
    resfog_diag_walk(resfog_diag_on_obj, &ctx);
    wsprintfA(line, "diag start %s t=%lu town=%d,%d units=%d seenres=%d\r\n",
              tag, resfog_diag_ms(), ctx.tx, ctx.ty, ctx.sc, ctx.rsc);
    resfog_diag_write_force(line);
    resfog_diag_cam(tag);
    for (i = 0; i < ctx.unit_n; i++) {
        wsprintfA(line,
                  "diag unit %s xy=%d,%d r90=%d r284=%d owner=%08X obj=%08X\r\n",
                  tag, units[i].x, units[i].y, units[i].r90, units[i].r284,
                  units[i].owner, units[i].obj);
        resfog_diag_write_force(line);
    }
    for (i = 0; i < ctx.res_n; i++) {
        wsprintfA(line,
                  "diag obj %s xy=%d,%d cls=%d word=%d shroud=%d bit4=%d tile=%08X r90=%d r284=%d obj=%08X\r\n",
                  tag, res[i].x, res[i].y, res[i].cls, res[i].bits, res[i].shroud,
                  res[i].a6, res[i].tile, res[i].r90, res[i].r284, res[i].obj);
        resfog_diag_write_force(line);
    }
    wsprintfA(line,
              "diag census %s leak=%d mineleak=%d word1thick=%d bit4word1=%d shroudchg=%d shroudsame=%d vt=%d\r\n",
              tag, ctx.leaks, ctx.mine, ctx.thick, ctx.b4w1, g_diag_shroud_chg, g_diag_shroud_same,
              ctx.vt_n);
    resfog_diag_write_force(line);
    HeapFree(GetProcessHeap(), 0, units);
    HeapFree(GetProcessHeap(), 0, res);
    return ctx.sc;
}

static void resfog_diag_tick(void) {
    DWORD now;
    unsigned map, player;
    if (!g_resfog_diag || g_diag_done)
        return;
    map = resfog_diag_map();
    player = resfog_local_player();
    if (!map || !player)
        return;
    now = GetTickCount();
    if (!g_diag_began) {
        g_diag_began = 1;
        if (!g_diag_t0)
            g_diag_t0 = now;
        g_diag_last_scan = now;
        resfog_diag_write_force("diag begin\r\n");
        if (resfog_diag_report("start") > 0)
            g_diag_reported = 1;
        return;
    }
    if (!g_diag_reported && now - g_diag_last_scan >= 1000u) {
        g_diag_last_scan = now;
        if (resfog_diag_report("start") > 0 || now - g_diag_t0 >= 4000u)
            g_diag_reported = 1;
    }
    if (now - g_diag_t0 >= 60000u) {
        resfog_diag_report("t60");
        g_diag_done = 1;
    }
}

static void resfog_fix_install(void) {
    static const unsigned char mark[7] = {0x8B, 0x47, 0x04, 0x40, 0x89, 0x47, 0x04};
    static const unsigned char draw[6] = {0xD9, 0x81, 0x98, 0x01, 0x00, 0x00};
    static const unsigned char seen[5] = {0xE8, 0x0B, 0x01, 0x00, 0x00};
    static const unsigned char mapb[7] = {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x3C};
    static const unsigned char sightb[7] = {0x53, 0x56, 0x57, 0x8B, 0x7C, 0x24, 0x10};
    static const unsigned char fogb[6] = {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x2C};
    unsigned char *fog;
    g_rf_install_tick = GetTickCount();
    g_resfog_fix_on = 1;
    resfog_splice((unsigned char *)0x5417E6, mark, 7, resfog_mark_hook,
                  &resfog_mark_back, "mark");
    resfog_splice((unsigned char *)0x52F578, draw, 6, resfog_draw_a_hook,
                  &resfog_draw_a_back, "draw-a");
    resfog_splice((unsigned char *)0x52FFB1, draw, 6, resfog_draw_b_hook,
                  &resfog_draw_b_back, "draw-b");
    resfog_splice((unsigned char *)0x5417F6, seen, 5, resfog_seen_hook,
                  &resfog_seen_back, "seen");
    resfog_splice((unsigned char *)0x56EFB9, mapb, 7, resfog_map_hook,
                  &resfog_map_back, "map");
    resfog_splice((unsigned char *)0x577A0D, sightb, 7, resfog_sight_hook,
                  &resfog_sight_back, "sight");
    if (g_orig) {
        fog = (unsigned char *)g_orig + 0x1168F;
        resfog_splice(fog, fogb, 6, resfog_fog_hook, &resfog_fog_back, "fog");
    }
    edmw_log_always("resfog fix mark=5417E6 draw=52F578,52FFB1 seen=5417F6 map=56EFB9 sight=577A0D fog=orig+1168F\r\n");
}

/* Games 7's 22 dbuicontrols.dat records. Runtime does not open that tree. */
#include "climate_ui_records.inc"

static int g_climate_select;
static int g_climate_ui_logged;
void *climate_ctl_back;
void *climate_ls_back;
void *climate_ls_fn;
static unsigned g_cls_install_tick;
static unsigned g_cls_base;
static unsigned g_cls_tick[3];
static int g_cls_n[3];
static int g_cls_seen;
static int g_cls_logged;

/* The loader has just read one 944-byte record into its stack buffer and
   has not yet skipped a hole. +0x294 == -1 is the skip, checked next. */
void climate_apply_record(unsigned index, unsigned char *rec) {
    int i, slot, matched = 0;
    if (!g_climate_select || rec == 0)
        return;
    for (i = 0; i < 22; i++) {
        if (climate_ui_ids[i] != index)
            continue;
        slot = *(int *)(climate_ui_rec[i] + 0x2A8);
        if (slot == 176 || slot == 177)
            return;
        memcpy(rec, climate_ui_rec[i], 0x3B0);
        if (memcmp(rec, climate_ui_rec[i], 0x3B0) == 0)
            matched = 1;
        /* The climate title is the Map Size title with the show byte still 0.
           The form builds that title hidden. The climate combo's byte is
           already 1, so the label is built visible with it. */
        if (slot == 180)
            rec[0x3A0] = 1;
        break;
    }
    if (!matched)
        return;
    g_climate_ui_logged++;
    if (g_climate_ui_logged == 22)
        edmw_log_always("climate controls memcmp=22\r\n");
}

/* LoadStringA's buffer for the empty ids. The string block is not written. */
int climate_loadstring_special(unsigned id, char *buf) {
    /* Length word plus UTF-16. 27021 is empty in 8 and "Snow" in 7. */
    static const unsigned char u29029[] = {
        0x07, 0x00, 0x43, 0x00, 0x6C, 0x00, 0x69, 0x00,
        0x6D, 0x00, 0x61, 0x00, 0x74, 0x00, 0x65, 0x00};
    static const unsigned char u29030[] = {
        0x06, 0x00, 0x44, 0x00, 0x65, 0x00, 0x73, 0x00,
        0x65, 0x00, 0x72, 0x00, 0x74, 0x00};
    static const unsigned char u27021[] = {
        0x04, 0x00, 0x53, 0x00, 0x6E, 0x00, 0x6F, 0x00, 0x77, 0x00};
    const unsigned char *u = (id == 29029) ? u29029 :
        (id == 29030) ? u29030 : u27021;
    int n = u[0], i;
    if (!buf || (id != 29029 && id != 29030 && id != 27021))
        return 0;
    for (i = 0; i < n; i++) {
        if (u[2 + i * 2 + 1] != 0)
            return 0;
        buf[i] = (char)u[2 + i * 2];
    }
    buf[n] = 0;
    {
        int ix = (id == 29029) ? 0 : (id == 29030) ? 1 : 2;
        if ((g_cls_seen & (1 << ix)) == 0) {
            g_cls_seen |= 1 << ix;
            g_cls_tick[ix] = GetTickCount();
            g_cls_n[ix] = n;
            if (g_cls_seen == 7 && !g_cls_logged) {
                g_cls_logged = 1;
                edmw_log_always(
                    "climate strings install=%u base=%08X "
                    "29029=%u:%d 29030=%u:%d 27021=%u:%d\r\n",
                    g_cls_install_tick, g_cls_base,
                    g_cls_tick[0], g_cls_n[0],
                    g_cls_tick[1], g_cls_n[1],
                    g_cls_tick[2], g_cls_n[2]);
            }
        }
    }
    return n;
}

__attribute__((naked)) static void climate_ctl_hook(void) {
    __asm__ __volatile__(
        "pushal\n\t"
        "leal -0x3C0(%ebp), %eax\n\t"
        "pushl %eax\n\t"
        "pushl %ebx\n\t"
        "call _climate_apply_record\n\t"
        "addl $8, %esp\n\t"
        "popal\n\t"
        "cmpl %esi, -0x12c(%ebp)\n\t"
        "jmp *climate_ctl_back\n\t");
}

__attribute__((naked)) static void climate_ls_hook(void) {
    __asm__ __volatile__(
        "movl 4(%esp), %eax\n\t"
        "cmpl $29029, %eax\n\t"
        "je 1f\n\t"
        "cmpl $29030, %eax\n\t"
        "je 1f\n\t"
        "cmpl $27021, %eax\n\t"
        "je 1f\n\t"
        "call *climate_ls_fn\n\t"
        "jmp *climate_ls_back\n\t"
        "1:\n\t"
        "pushl 8(%esp)\n\t"
        "pushl %eax\n\t"
        "call _climate_loadstring_special\n\t"
        "addl $8, %esp\n\t"
        "addl $16, %esp\n\t"
        "jmp *climate_ls_back\n\t");
}

static void climate_ui_install(void) {
    HMODULE lle;
    unsigned char *ctl;
    const unsigned char ctlb[6] = {0x39, 0xB5, 0xD4, 0xFE, 0xFF, 0xFF};
    DWORD old = 0;
    lle = GetModuleHandleA("Low-Level Engine.dll");
    if (!lle) {
        edmw_log_always("climate ui lle missing\r\n");
        return;
    }
    ctl = (unsigned char *)lle + 0x8279B;
    if (memcmp(ctl, ctlb, 6) == 0 && VirtualProtect(ctl, 6, PAGE_EXECUTE_READWRITE, &old)) {
        climate_ctl_back = ctl + 6;
        ctl[0] = 0xE9;
        *(int *)(ctl + 1) = (int)((unsigned char *)climate_ctl_hook - (ctl + 5));
        ctl[5] = 0x90;
        VirtualProtect(ctl, 6, old, &old);
        FlushInstructionCache(GetCurrentProcess(), ctl, 6);
        edmw_log_always("climate controls hook on\r\n");
    } else {
        edmw_log_always("climate controls bytes differ\r\n");
    }
    climate_ls_install();
}

/* GetString's LoadStringA call. The absolute address is relocated when
   Low-Level Engine does not get 0x10000000, so the preferred-base bytes
   do not match and the hook used to be skipped for the whole launch. */
static void climate_ls_install(void) {
    static int done;
    HMODULE lle;
    unsigned char *ls;
    unsigned slot;
    unsigned char expect[6];
    DWORD old = 0;
    if (done || !g_climate_select)
        return;
    lle = GetModuleHandleA("Low-Level Engine.dll");
    if (!lle)
        return;
    slot = (unsigned)(uintptr_t)lle + 0xC8290u;
    expect[0] = 0xFF;
    expect[1] = 0x15;
    *(unsigned *)(expect + 2) = slot;
    ls = (unsigned char *)lle + 0xA3976;
    if (memcmp(ls, expect, 6) != 0 || !VirtualProtect(ls, 6, PAGE_EXECUTE_READWRITE, &old)) {
        edmw_log_always("climate strings bytes differ %02X%02X%02X%02X%02X%02X base=%08X\r\n",
                        ls[0], ls[1], ls[2], ls[3], ls[4], ls[5],
                        (unsigned)(uintptr_t)lle);
        done = 1;
        return;
    }
    climate_ls_fn = *(void **)(uintptr_t)slot;
    climate_ls_back = ls + 6;
    g_cls_base = (unsigned)(uintptr_t)lle;
    g_cls_install_tick = GetTickCount();
    ls[0] = 0xE9;
    *(int *)(ls + 1) = (int)((unsigned char *)climate_ls_hook - (ls + 5));
    ls[5] = 0x90;
    VirtualProtect(ls, 6, old, &old);
    FlushInstructionCache(GetCurrentProcess(), ls, 6);
    done = 1;
}

static int climate_host_byte(void) {
    unsigned obj, vt, fn, r;
    if (!ptr_ok(peek32(0x0099FD8Cu)))
        return 1;
    obj = peek32(0x0099FD8Cu);
    vt = peek32(obj);
    if (!ptr_ok(vt))
        return 1;
    fn = peek32(vt + 0x10);
    if (!ptr_ok(fn))
        return 1;
    __asm__ __volatile__(
        "movl %1, %%ecx\n\t"
        "call *%2\n\t"
        : "=a"(r)
        : "r"(obj), "r"(fn)
        : "ecx", "edx", "memory");
    return (r & 0xFFu) ? 1 : 0;
}

static int climate_combo_index(void) {
    unsigned screen, arr, combo, idx;
    screen = (unsigned)(uintptr_t)g_climate_screen;
    if (!ptr_ok(screen))
        return 0;
    arr = peek32(screen + 0x2B0);
    if (!ptr_ok(arr))
        return 0;
    combo = peek32(arr + 0x2D4);
    if (!ptr_ok(combo))
        return 0;
    idx = peek32(combo + 0x100);
    if (idx > 3u)
        return 0;
    return (int)idx;
}

static int climate_stream_xfer(unsigned stream, void *buf, int n) {
    unsigned hold_s, hold_b, hold_n, fn;
    int hr;
    if (!ptr_ok(stream))
        return -1;
    fn = peek32(peek32(stream) + 0x50);
    if (!ptr_ok(fn))
        return -1;
    hold_s = stream;
    hold_b = (unsigned)(uintptr_t)buf;
    hold_n = (unsigned)n;
    __asm__ __volatile__(
        "movl %1, %%ecx\n\t"
        "movl (%%ecx), %%edx\n\t"
        "movl 0x50(%%edx), %%edx\n\t"
        "movl %3, %%eax\n\t"
        "movl %2, %%ebx\n\t"
        "pushl %%eax\n\t"
        "pushl %%ebx\n\t"
        "call *%%edx\n\t"
        : "=a"(hr)
        : "m"(hold_s), "m"(hold_b), "m"(hold_n)
        : "ebx", "ecx", "edx", "memory");
    (void)fn;
    return hr;
}

static void climate_set_index(unsigned combo, int idx) {
    unsigned fn;
    if (!ptr_ok(combo))
        return;
    fn = peek32(0x007E3294u);
    if (!ptr_ok(fn))
        return;
    __asm__ __volatile__(
        "pushl %0\n\t"
        "movl %1, %%ecx\n\t"
        "call *%2\n\t"
        :
        : "r"(idx), "r"(combo), "r"(fn)
        : "eax", "ecx", "edx", "memory");
}

static void climate_enable(unsigned ctrl, int on) {
    unsigned vt, fn;
    if (!ptr_ok(ctrl))
        return;
    vt = peek32(ctrl);
    fn = peek32(vt + 0x78);
    if (!ptr_ok(fn))
        return;
    __asm__ __volatile__(
        "pushl %0\n\t"
        "movl %1, %%ecx\n\t"
        "call *%2\n\t"
        :
        : "r"(on ? 1 : 0), "r"(ctrl), "r"(fn)
        : "eax", "ecx", "edx", "memory");
}

/* 8 bytes after CLM1 when that tail was written. magic 'VFY1', then the
   4-byte verify code. A send leaves the buffer unchanged. A receive
   overwrites it. A different code, or any other magic, is a mismatch. */
static void verify_stream_tail(unsigned stream) {
    struct { unsigned magic; unsigned code; } buf;
    unsigned local = 0;
    int hr;
    if (!g_verify_local_ok) {
        if (edmw_verify_code(g_dir, &local) == 0) {
            g_verify_local = local;
            g_verify_local_ok = 1;
        }
    }
    local = g_verify_local;
    if (!g_verify_local_ok) {
        g_verify_bad = 1;
        verify_tell();
        return;
    }
    buf.magic = 0x31594656u;
    buf.code = local;
    hr = climate_stream_xfer(stream, &buf, 8);
    if (hr != 0 || buf.magic != 0x31594656u) {
        g_verify_bad = 1;
        g_verify_peer_have = 0;
        edmw_log_always("verify tail missing hr=%08X tag=%08X\r\n",
                        (unsigned)hr, buf.magic);
        verify_tell();
        return;
    }
    if (buf.code != local) {
        g_verify_bad = 1;
        g_verify_peer = buf.code;
        g_verify_peer_have = 1;
        edmw_log_always("verify tail differ\r\n");
        verify_tell();
    }
}

/* Appended after the stock fields of the options object, both directions.
   magic 'CLM1', then the climate code, then the VFY1 verify tail.
   Not written unless a multiplayer session exists, so a single-player
   save keeps the stock byte stream. */
void climate_stream_tail(unsigned self, unsigned stream, unsigned ebp) {
    struct { unsigned magic; int code; } buf;
    int hr, host, before;
    (void)ebp;
    if (!climate_mp())
        return;
    if (!ptr_ok(self) || !ptr_ok(stream))
        return;
    if (self != peek32(0x009941C0u)) {
        static int once;
        if (!once) {
            once = 1;
            edmw_log_always("climate sync self=%08X vt=%08X global=%08X gamespy=%08X session=%08X\r\n",
                            self, ptr_ok(self) ? peek32(self) : 0, peek32(0x009941C0u),
                            peek32(0x0099FD90u), peek32(0x0099FD8Cu));
        }
        return;
    }
    if (g_climate_sync) {
        host = climate_host_byte();
        if (host)
            before = climate_code_from_choice(climate_combo_index());
        else
            before = g_climate_have ? g_climate_code : -1;
        buf.magic = 0x314D4C43u;
        buf.code = before;
        hr = climate_stream_xfer(stream, &buf, 8);
        if (hr != 0 || buf.magic != 0x314D4C43u) {
            g_climate_have = 0;
            g_climate_bad = 1;
            edmw_log_always("climate sync mismatch hr=%08X tag=%08X\r\n",
                            (unsigned)hr, buf.magic);
            return;
        }
        g_climate_bad = 0;
        if (host) {
            g_climate_code = before;
            g_climate_have = 1;
        } else if (buf.code != before || !g_climate_have) {
            g_climate_code = buf.code;
            g_climate_have = 1;
        }
        edmw_log_always("climate sync code=%d host=%d gamespy=%08X session=%08X\r\n",
                        g_climate_code, host, peek32(0x0099FD90u), peek32(0x0099FD8Cu));
    }
    verify_stream_tail(stream);
}

void *climate_stream_back;
__attribute__((naked)) static void climate_stream_hook(void) {
    __asm__ __volatile__(
        "pushal\n\t"
        "pushl %ebp\n\t"
        "pushl %esi\n\t"
        "pushl %edi\n\t"
        "call _climate_stream_tail\n\t"
        "addl $12, %esp\n\t"
        "popal\n\t"
        "movl 0x41C(%edi), %edi\n\t"
        "jmp *climate_stream_back\n\t");
}

/* Same host test the lobby uses before it enables map size. vtable+0x78
   is the enable call used for the other host-only rows. */
void climate_lobby_apply(unsigned ebp, unsigned esi, unsigned edi) {
    unsigned screen, combo;
    int host, on;
    unsigned char flag;
    if (!g_climate_sync || !g_climate_select || !ptr_ok(ebp) || !ptr_ok(esi))
        return;
    screen = peek32(esi + 0x2B0);
    if (!ptr_ok(screen))
        return;
    combo = peek32(screen + 0x2D4);
    if (!ptr_ok(combo))
        return;
    flag = *(unsigned char *)(uintptr_t)0x9D14F8u;
    on = (*(unsigned char *)(uintptr_t)(ebp - 1) != 0)
        && (*(unsigned char *)(uintptr_t)(ebp - 2) == 0)
        && flag == 0
        && ptr_ok(edi) && peek32(edi + 0x4C0) == 0;
    host = on;
    climate_enable(combo, host);
    if (climate_mp())
        g_climate_saw_mp = 1;
    if (host) {
        int idx = climate_combo_index();
        g_climate_choice = idx;
        /* Changing slot 181 does not mark the options object dirty, so the
           CLM1 tail at 0x6AE72F never runs for that pick. This message does. */
        climate_send_code(climate_code_from_choice(idx));
    } else if (g_climate_have && !g_climate_bad) {
        climate_set_index(combo, climate_choice_from_code(g_climate_code));
    }
}

void *climate_lobby_back;
__attribute__((naked)) static void climate_lobby_hook(void) {
    __asm__ __volatile__(
        "pushal\n\t"
        "pushl %edi\n\t"
        "pushl %esi\n\t"
        "pushl %ebp\n\t"
        "call _climate_lobby_apply\n\t"
        "addl $12, %esp\n\t"
        "popal\n\t"
        "cmpl %ebx, 0x4C0(%edi)\n\t"
        "jmp *climate_lobby_back\n\t");
}

void *climate_opt_back;
__attribute__((naked)) static void climate_opt_hook(void) {
    __asm__ __volatile__(
        "pushl %esi\n\t"
        "movl %ecx, %esi\n\t"
        "movl 0x99f938, %ecx\n\t"
        "pushl %eax\n\t"
        "pushl %ecx\n\t"
        "pushl %edx\n\t"
        "cmpl $22, 0x10(%esi)\n\t"
        "jne 1f\n\t"
        "pushl 0x28(%esi)\n\t"
        "call _climate_note_remote\n\t"
        "addl $4, %esp\n\t"
        "1:\n\t"
        "popl %edx\n\t"
        "popl %ecx\n\t"
        "popl %eax\n\t"
        "jmp *climate_opt_back\n\t");
}

static void climate_sync_install(void) {
    static int stream_done;
    static int lobby_done;
    static int opt_done;
    const unsigned char streamb[6] = {0x8B, 0xBF, 0x1C, 0x04, 0x00, 0x00};
    const unsigned char lobbyb[6] = {0x39, 0x9F, 0xC0, 0x04, 0x00, 0x00};
    const unsigned char optb[9] = {
        0x56, 0x8B, 0xF1, 0x8B, 0x0D, 0x38, 0xF9, 0x99, 0x00};
    if (!stream_done) {
        stream_done = 1;
        climate_hook((unsigned char *)0x006AE72F, 6, streamb, climate_stream_hook,
                     &climate_stream_back, "stream");
    }
    if (g_climate_sync && !lobby_done) {
        lobby_done = 1;
        climate_hook((unsigned char *)0x0069072B, 6, lobbyb, climate_lobby_hook,
                     &climate_lobby_back, "lobby");
    }
    if (g_climate_sync && !opt_done) {
        opt_done = 1;
        g_climate_opt_on = climate_hook((unsigned char *)0x005002F0, 9, optb,
                                        climate_opt_hook, &climate_opt_back, "opt");
    }
}

static void climate_probe_install(void) {
    static int done = 0;
    const unsigned char fillb[7] = {0xC7, 0x45, 0x08, 0x05, 0x00, 0x00, 0x00};
    const unsigned char startb[6] = {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x64};
    const unsigned char rollb[6] = {0x89, 0x86, 0xA0, 0x04, 0x00, 0x00};
    const unsigned char titleb[19] = {
        0x8B, 0x86, 0xB0, 0x02, 0x00, 0x00, 0x8B, 0x88, 0xC0, 0x02,
        0x00, 0x00, 0x8B, 0x01, 0x6A, 0x01, 0xFF, 0x50, 0x74};
    if (done)
        return;
    done = 1;
    climate_hook((unsigned char *)0x00691523, 7, fillb, climate_fill_hook,
                 &climate_fill_back, "fill");
    climate_hook((unsigned char *)0x0068FD75, 19, titleb, climate_title_hook,
                 &climate_title_back, "title");
    climate_hook((unsigned char *)0x0068BA05, 6, startb, climate_start_hook,
                 &climate_start_back, "start");
    climate_hook((unsigned char *)0x0079B534, 6, rollb, climate_roll_hook,
                 &climate_roll_back, "roll");
    climate_ui_install();
}

static void patch_objlog_tech(void) {
    static const unsigned char nullb[7] = {0x39, 0x38, 0x75, 0x05, 0x83, 0x26, 0x00};
    static const unsigned char storeb[7] = {0x8B, 0x00, 0x8B, 0x40, 0x10, 0x89, 0x06};
    static const unsigned char unitb[8] = {0x85, 0xC0, 0x0F, 0x85, 0x90, 0x00, 0x00, 0x00};
    static const unsigned char endb[7] = {0x5F, 0x5E, 0x5B, 0xC9, 0xC2, 0x0C, 0x00};
    static const unsigned char copyb[5] = {0xE8, 0x8D, 0x7F, 0xF2, 0xFF};
    static const unsigned char uib[5] = {0xE8, 0x45, 0x3F, 0xE5, 0xFF};
    static const unsigned char vinb[6] = {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x24};
    static const unsigned char preb[10] = {0xFF, 0x75, 0x08, 0x8B, 0x06, 0x8B, 0xCE, 0xFF, 0x50, 0x08};
    static const unsigned char oneb[7] = {0x85, 0xC0, 0x75, 0x36, 0x8B, 0x46, 0x0C};
    static const unsigned char voutb[7] = {0x5F, 0x5E, 0x5B, 0xC9, 0xC2, 0x08, 0x00};
    static const unsigned char getb[7] = {0x8B, 0xC3, 0x5B, 0xC9, 0xC2, 0x10, 0x00};
    HMODULE lle;
    unsigned char *p;
    int null_n = 0, store_n = 0, unit_n = 0, end_n = 0, copy_n = 0, ui_n = 0;
    int vin = 0, pre = 0, one = 0, vout = 0, get = 0;
    null_n = objlog_patch_epi(0x6505FFu, nullb, 7, nw_null_hook);
    store_n = objlog_patch_epi(0x650620u, storeb, 7, nw_store_hook);
    unit_n = objlog_patch_epi(0x576302u, unitb, 8, nw_unit_hook);
    end_n = objlog_patch_epi(0x57639Au, endb, 7, nw_load_end_hook);
    copy_n = objlog_patch_epi(0x52C15Du, copyb, 5, nw_copy_hook);
    ui_n = objlog_patch_epi(0x742B47u, uib, 5, nw_ui_hook);
    lle = GetModuleHandleA("Low-Level Engine.dll");
    if (!lle) {
        edmw_objlog_line("nullwrite lle=missing\r\n");
    } else {
        p = (unsigned char *)lle;
        nw_val_in_back = p + 0x49716 + 6;
        nw_pre_back = p + 0x4979B;
        nw_keep_back = p + 0x497A2;
        nw_fail_back = p + 0x497D5;
        vin = objlog_patch_epi((unsigned)(uintptr_t)(p + 0x49716), vinb, 6, nw_val_in_hook);
        pre = objlog_patch_epi((unsigned)(uintptr_t)(p + 0x49791), preb, 10, nw_pre_hook);
        one = objlog_patch_epi((unsigned)(uintptr_t)(p + 0x4979B), oneb, 7, nw_val_one_hook);
        vout = objlog_patch_epi((unsigned)(uintptr_t)(p + 0x497DF), voutb, 7, nw_val_out_hook);
        get = objlog_patch_epi((unsigned)(uintptr_t)(p + 0x496F6), getb, 7, nw_get_hook);
    }
    edmw_objlog_line("tech ctor hooks=off\r\n");
    edmw_objlog_line(
        "nullwrite hooks null=%d store=%d unitvec=%d loadend=%d copy=%d ui=%d valin=%d pre=%d valone=%d valout=%d get=%d\r\n",
        null_n, store_n, unit_n, end_n, copy_n, ui_n, vin, pre, one, vout, get);
}

/* CopyData at 0x78077E compares the flare request id with -1 and
   jumps to the clear path when the id is a live counter value from
   0x527913. Nop that jne so the id falls through into 0x781AFB and
   the minimap draws the textures\Flare bitmap. The index check at
   0x780762, the [0x99FDA8] check at 0x780764, and the cancel walk at
   0x570BC5 stay stock. */
static void patch_flare_fix(void) {
    unsigned char *site = (unsigned char *)0x78077E;
    static const unsigned char expect[6] = {
        0x83, 0x78, 0x08, 0xFF, 0x75, 0x39
    };
    DWORD old = 0;
    if (memcmp(site, expect, 6) != 0) {
        edmw_log_always("flare fix bytes differ %02X%02X%02X%02X%02X%02X\r\n",
            site[0], site[1], site[2], site[3], site[4], site[5]);
        return;
    }
    if (!VirtualProtect(site, 6, PAGE_EXECUTE_READWRITE, &old))
        return;
    site[4] = 0x90;
    site[5] = 0x90;
    VirtualProtect(site, 6, old, &old);
    FlushInstructionCache(GetCurrentProcess(), site, 6);
    edmw_log_always("flare fix on\r\n");
}

/* Minimap cell index at exe 0x5720A2. The caller at 0x571B97 walks
   x = 0..[esi+0x16C) and y = 0..[esi+0x168). The 17 bytes replaced here
   were mov eax,[esi+0x164]; imul eax,[ebp+0xC]; add eax,[ebp+8];
   push edi; lea edi,[ecx+eax*4]. ecx is already [esi+0x160], the cell
   array. At 4K the walk is larger than that array (616 by 460 against
   a 256-row allocation). The old .cave at VA 0x9DC000 (commit 2a2d120)
   keeps y * width + x only when both coordinates are below [esi+0x164],
   and otherwise points edi at the local dword [ebp-0x24]. The store is
   mov [edi], eax at 0x57234B. Resume at 0x5720B3. */
__attribute__((naked)) static void match4k_hook(void) {
    __asm__ __volatile__(
        "movl 8(%ebp), %eax\n\t"
        "cmpl 0x164(%esi), %eax\n\t"
        "jae 1f\n\t"
        "movl 12(%ebp), %edx\n\t"
        "cmpl 0x164(%esi), %edx\n\t"
        "jae 1f\n\t"
        "imull 0x164(%esi), %edx\n\t"
        "addl %edx, %eax\n\t"
        "jmp 2f\n\t"
        "1:\n\t"
        "leal -0x24(%ebp), %ecx\n\t"
        "xorl %eax, %eax\n\t"
        "2:\n\t"
        "pushl %edi\n\t"
        "leal (%ecx,%eax,4), %edi\n\t"
        "pushl $0x5720B3\n\t"
        "ret\n\t");
}

static void patch_match4k(void) {
    unsigned char *site = (unsigned char *)0x5720A2;
    static const unsigned char expect[17] = {
        0x8B, 0x86, 0x64, 0x01, 0x00, 0x00,
        0x0F, 0xAF, 0x45, 0x0C,
        0x03, 0x45, 0x08,
        0x57,
        0x8D, 0x3C, 0x81
    };
    DWORD old = 0;
    if (memcmp(site, expect, 17) != 0) {
        edmw_log_always("match4k bytes differ\r\n");
        return;
    }
    if (!VirtualProtect(site, 17, PAGE_EXECUTE_READWRITE, &old))
        return;
    site[0] = 0xE9;
    *(int *)(site + 1) = (int)((unsigned char *)match4k_hook - (site + 5));
    memset(site + 5, 0x90, 12);
    VirtualProtect(site, 17, old, &old);
    FlushInstructionCache(GetCurrentProcess(), site, 17);
    edmw_log_always("match4k on\r\n");
}

/* Camera scroll is a hotkey on the in-game form, not a poll of the camera.
   W A S D are added beside the plain arrow keys and carry a clone of the
   same held event, so speed and the edge clamp stay the game's. AddHotKey
   consumes one reference on that event. The clone is the game's 0x14-byte
   scroll object. It shares the pointer at +0xC, and the scroll destructor
   releases that pointer, so the clone bumps the same count the constructor
   bumps. The extra registration goes through the trampoline: this hook
   rewrites A, S and D, and the camera keys are those letters. */
struct WasdArgs {
    unsigned key;
    unsigned mod1;
    unsigned mod2;
    unsigned mod3;
    void *just;
    void *pressed;
    void *unpressed;
    void *doubled;
    unsigned group;
    unsigned capture;
};

int g_wasd_twin;
unsigned g_wasd_key;
void *g_wasd_clone;
void *wasd_addhk_resume;
static int g_wasd_cam;

static void *wasd_clone_scroll(const unsigned char *ev) {
    typedef void *(__cdecl *OpNew)(unsigned);
    typedef void (__cdecl *OpDel)(void *);
    unsigned char *copy;
    unsigned inner;
    copy = (unsigned char *)((OpNew)0x7D49B6)(0x14u);
    if (!copy)
        return 0;
    memcpy(copy, ev, 0x14);
    *(unsigned *)(copy + 4) = 1;
    inner = *(unsigned *)(copy + 0xC);
    if (!inner) {
        ((OpDel)0x7D4950)(copy);
        return 0;
    }
    *(unsigned *)(inner + 4) += 1;
    return copy;
}

void wasd_prepare(struct WasdArgs *args) {
    unsigned key = args->key;
    static const unsigned arrow[4] = {0xC8u, 0xD0u, 0xCBu, 0xCDu};
    static const unsigned wasd[4] = {0x11u, 0x1Fu, 0x1Eu, 0x20u};
    static int saw_a, saw_s, saw_d;
    unsigned char *pressed;
    unsigned dir;
    g_wasd_twin = 0;
    g_wasd_clone = 0;
    g_wasd_key = 0;
    if (key == 0x1Eu) {
        args->key = 0x10u;
        if (!saw_a) {
            saw_a = 1;
            edmw_log_always("wasd remap A to Q\r\n");
        }
    } else if (key == 0x1Fu) {
        args->key = 0x2Cu;
        if (!saw_s) {
            saw_s = 1;
            edmw_log_always("wasd remap S to Z\r\n");
        }
    } else if (key == 0x20u) {
        args->key = 0x2Du;
        if (!saw_d) {
            saw_d = 1;
            edmw_log_always("wasd remap D to X\r\n");
        }
    }
    if (key != 0xC8u && key != 0xD0u && key != 0xCBu && key != 0xCDu)
        return;
    if (args->mod1 != 0x7FFFu || args->mod2 != 0x7FFFu || args->mod3 != 0x7FFFu)
        return;
    pressed = (unsigned char *)args->pressed;
    if (!pressed || *(unsigned *)pressed != 0x7F42ACu)
        return;
    dir = *(unsigned *)(pressed + 0x10);
    if (dir > 3 || key != arrow[dir])
        return;
    g_wasd_clone = wasd_clone_scroll(pressed);
    if (!g_wasd_clone)
        return;
    g_wasd_key = wasd[dir];
    g_wasd_twin = 1;
}

__attribute__((naked)) void wasd_addhk_tramp(void) {
    __asm__ __volatile__(
        "pushl %ebp\n\t"
        "movl %esp, %ebp\n\t"
        "subl $0x2c, %esp\n\t"
        "pushl %ebx\n\t"
        "pushl %esi\n\t"
        "jmp *wasd_addhk_resume\n\t");
}

__attribute__((naked)) static void wasd_addhk_hook(void) {
    __asm__ __volatile__(
        "pushl %ebp\n\t"
        "movl %esp, %ebp\n\t"
        "pushl %ebx\n\t"
        "pushl %esi\n\t"
        "pushl %edi\n\t"
        "movl %ecx, %edi\n\t"
        "leal 8(%ebp), %eax\n\t"
        "pushl %eax\n\t"
        "call _wasd_prepare\n\t"
        "addl $4, %esp\n\t"
        "cmpl $0, g_wasd_twin\n\t"
        "je 1f\n\t"
        "pushl 44(%ebp)\n\t"
        "pushl 40(%ebp)\n\t"
        "pushl 36(%ebp)\n\t"
        "pushl 32(%ebp)\n\t"
        "pushl g_wasd_clone\n\t"
        "pushl 24(%ebp)\n\t"
        "pushl 20(%ebp)\n\t"
        "pushl 16(%ebp)\n\t"
        "pushl 12(%ebp)\n\t"
        "pushl g_wasd_key\n\t"
        "movl %edi, %ecx\n\t"
        "call _wasd_addhk_tramp\n\t"
        "1:\n\t"
        "pushl 44(%ebp)\n\t"
        "pushl 40(%ebp)\n\t"
        "pushl 36(%ebp)\n\t"
        "pushl 32(%ebp)\n\t"
        "pushl 28(%ebp)\n\t"
        "pushl 24(%ebp)\n\t"
        "pushl 20(%ebp)\n\t"
        "pushl 16(%ebp)\n\t"
        "pushl 12(%ebp)\n\t"
        "pushl 8(%ebp)\n\t"
        "movl %edi, %ecx\n\t"
        "call _wasd_addhk_tramp\n\t"
        "popl %edi\n\t"
        "popl %esi\n\t"
        "popl %ebx\n\t"
        "leave\n\t"
        "ret $0x28\n\t");
}

/* UIForm::AddHotKey, Low-Level Engine + 0x8D3E8. The stolen bytes are the
   prologue through push esi. Resume is push edi. */
static void wasd_cam_install(void) {
    static int done;
    HMODULE lle;
    unsigned char *site;
    const unsigned char expect[8] = {
        0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x2C, 0x53, 0x56
    };
    DWORD old = 0;
    if (done || !g_wasd_cam)
        return;
    lle = GetModuleHandleA("Low-Level Engine.dll");
    if (!lle)
        return;
    site = (unsigned char *)lle + 0x8D3E8;
    if (memcmp(site, expect, 8) != 0) {
        edmw_log_always(
            "wasd cam bytes differ %02X%02X%02X%02X%02X%02X%02X%02X base=%08X\r\n",
            site[0], site[1], site[2], site[3], site[4], site[5], site[6], site[7],
            (unsigned)(uintptr_t)lle);
        done = 1;
        return;
    }
    wasd_addhk_resume = site + 8;
    if (!VirtualProtect(site, 8, PAGE_EXECUTE_READWRITE, &old))
        return;
    site[0] = 0xE9;
    *(int *)(site + 1) = (int)((unsigned char *)wasd_addhk_hook - (site + 5));
    site[5] = site[6] = site[7] = 0x90;
    VirtualProtect(site, 8, old, &old);
    FlushInstructionCache(GetCurrentProcess(), site, 8);
    done = 1;
    edmw_log_always("wasd cam hook on %08X\r\n", (unsigned)(uintptr_t)site);
}

static void read_config(void) {
    wchar_t path[MAX_PATH];
    HANDLE file;
    static char text[32768];
    DWORD n = 0;
    int show;
    lstrcpyW(path, g_dir);
    lstrcatW(path, L"edmw_d3d.ini");
    file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    text[0] = 0;
    if (file != INVALID_HANDLE_VALUE) {
        if (!ReadFile(file, text, sizeof text - 1, &n, NULL))
            n = 0;
        text[n] = 0;
        CloseHandle(file);
    }
    show = ini_value(text, "show_fps");
    g_log_frames = ini_value(text, "log_frame_times") ? 1 : 0;
    g_log_getdevice = 0;
    edmw_set_log_diag(ini_value(text, "log_diag") ? 1 : 0);
    {
        int found = 0;
        int vsync = ini_value_found(text, "vsync", &found);
        edmw_set_vsync(found ? vsync : 0);
    }
    edmw_hd_set_root(g_dir);
    edmw_hd_set_enabled(ini_value(text, "hd") ? 1 : 0);
    {
        int found = 0;
        int which = ini_value_found(text, "hd_set", &found);
        edmw_hd_set_which(found ? which : 2);
    }
    {
        int found = 0;
        int snow = ini_value_found(text, "snowhill_adjust", &found);
        edmw_set_snowhill_adjust(found ? snow : 0);
        found = 0;
        snow = ini_value_found(text, "snowhill_diag", &found);
        g_snowhill_diag = (found && snow) ? 1 : 0;
        found = 0;
        snow = ini_value_found(text, "snowhill_plains", &found);
        edmw_set_snowhill_plains(found ? snow : 0);
        found = 0;
        snow = ini_value_found(text, "snowhill_edge", &found);
        g_snowhill_edge = (found && snow) ? 1 : 0;
        if (g_snowhill_edge)
            snowhill_edge_install();
        found = 0;
        snow = ini_value_found(text, "snowhill_match", &found);
        edmw_set_snowhill_match(found ? snow : 0);
        found = 0;
        snow = ini_value_found(text, "wasd_cam", &found);
        g_wasd_cam = (found && snow) ? 1 : 0;
        found = 0;
        snow = ini_value_found(text, "zoom_slider", &found);
        g_zoom_slider = (found && snow) ? 1 : 0;
        found = 0;
        snow = ini_value_found(text, "snowtree_fix", &found);
        g_snowtree_fix = (found && snow) ? 1 : 0;
        found = 0;
        snow = ini_value_found(text, "snowtree_mask", &found);
        g_snowtree_mask = found ? snow : 7;
        found = 0;
        snow = ini_value_found(text, "snowtree_name", &found);
        g_snowtree_name = found ? (snow ? 1 : 0) : 1;
    }
    edmw_hd_set_aniso16(ini_value(text, "aniso") ? 1 : 0);
    edmw_hd_set_msaa(ini_value(text, "msaa"));
    edmw_hd_set_collect(ini_value(text, "hd_collect"));
    {
        const char *key = "water_style=";
        const char *p = text;
        int pale = 1;
        while (*p) {
            const char *end = strchr(p, '\n');
            const char *line = p;
            if (!end)
                end = p + lstrlenA(p);
            while (line < end && (*line == ' ' || *line == '\t' || *line == '\r'))
                line++;
            if ((size_t)(end - line) > lstrlenA(key) && memcmp(line, key, lstrlenA(key)) == 0) {
                line += lstrlenA(key);
                while (line < end && (*line == ' ' || *line == '\t'))
                    line++;
                if ((size_t)(end - line) >= 4 && memcmp(line, "teal", 4) == 0)
                    pale = 0;
            }
            if (*end == 0)
                break;
            p = end + 1;
        }
        edmw_set_water_pale(pale);
    }
    {
        int found = 0;
        int keep = ini_value_found(text, "water_keep_stage1", &found);
        edmw_set_keep_stage1(found ? keep : 1);
    }
    {
        int found = 0;
        int close_keep = ini_value_found(text, "water_close_keep", &found);
        edmw_set_water_close_keep(found ? close_keep : 0);
    }
    {
        int found = 0;
        int wide = ini_value_found(text, "wide_rt_fix", &found);
        edmw_set_wide_rt_fix(found ? wide : 1);
        edmw_log_always("wide_rt_fix %d\r\n", found ? wide : 1);
    }
    {
        int found = 0;
        int refl = ini_value_found(text, "wide_refl_fix", &found);
        edmw_set_wide_refl_fix(found ? refl : 0);
    }
    {
        int found = 0;
        int d3d8 = ini_value_found(text, "water_validate_d3d8", &found);
        edmw_set_validate_d3d8(found ? d3d8 : 0);
    }
    {
        int found = 0;
        int caller = ini_value_found(text, "water_caller_log", &found);
        edmw_set_caller_log(found ? caller : 0);
    }
    {
        int found = 0;
        int nobump = ini_value_found(text, "water_no_bump", &found);
        edmw_set_water_no_bump(found ? nobump : 1);
    }
    {
        int found = 0;
        int mip = ini_value_found(text, "mipaniso_fix", &found);
        edmw_set_mipaniso_fix(found ? mip : 1);
    }
    {
        int found = 0;
        int on = ini_value_found(text, "flat2_log", &found);
        g_flat2 = (found && on) ? 1 : 0;
        if (g_flat2)
            flat2_install_fixed();
    }
    {
        int found = 0;
        int on = ini_value_found(text, "mem_log", &found);
        g_mem = (found && on) ? 1 : 0;
        if (g_mem)
            mem_install_new();
    }
    {
        int found = 0;
        int on = ini_value_found(text, "zoom_log", &found);
        g_zoom = (found && on) ? 1 : 0;
    }
    {
        int found = 0;
        int on = ini_value_found(text, "sea_log", &found);
        g_sea = (found && on) ? 1 : 0;
        if (g_sea)
            sea_install_orig();
    }
    {
        int found = 0;
        int on = ini_value_found(text, "quality_log", &found);
        g_quality = (found && on) ? 1 : 0;
        if (g_quality || g_sea)
            sea_install_qual();
    }
    {
        int found = 0;
        int on = ini_value_found(text, "select_log", &found);
        g_select = (found && on) ? 1 : 0;
        found = 0;
        on = ini_value_found(text, "water_diag", &found);
        g_water_diag = (found && on) ? 1 : 0;
        if (g_select || g_water_diag)
            select_install();
        if (g_water_diag)
            wd_pass_install();
    }
    {
        int found = 0;
        int on = ini_value_found(text, "select_fix", &found);
        g_select_fix = (found && on) ? 1 : 0;
    }
    {
        int found = 0;
        int on = ini_value_found(text, "vd_log", &found);
        g_vd_log = (found && on) ? 1 : 0;
    }
    {
        int found = 0;
        int on = ini_value_found(text, "vd_fix", &found);
        g_vd_fix = (found && on) ? 1 : 0;
    }
    {
        int found = 0;
        int on = ini_value_found(text, "nowater_log", &found);
        g_nowater_log = (found && on) ? 1 : 0;
    }
    {
        int found = 0;
        int on = ini_value_found(text, "nowater_fix", &found);
        g_nowater_fix = (found && on) ? 1 : 0;
        if (g_nowater_fix)
            patch_nowater_caps();
    }
    {
        int found = 0;
        int on = ini_value_found(text, "water_cap_fix", &found);
        g_water_cap_fix = found ? (on ? 1 : 0) : 1;
        if (g_water_cap_fix)
            patch_water_cap_fix();
    }
    {
        int found = 0;
        int on = ini_value_found(text, "trafalgar_log", &found);
        g_traf_log = (found && on) ? 1 : 0;
    }
    {
        int found = 0;
        int on = ini_value_found(text, "trafalgar_fix", &found);
        g_traf_fix = (found && on) ? 1 : 0;
    }
    {
        int found = 0;
        int on = ini_value_found(text, "nofog_log", &found);
        g_nofog_log = (found && on) ? 1 : 0;
    }
    {
        int found = 0;
        int on = ini_value_found(text, "no_distance_fog", &found);
        g_nofog_fix = (found && on) ? 1 : 0;
    }
    {
        int found = 0;
        int on = ini_value_found(text, "offmap_log", &found);
        g_offmap_log = (found && on) ? 1 : 0;
    }
    {
        int found = 0;
        int on = ini_value_found(text, "offmap_brown", &found);
        g_offmap_brown = found ? (on ? 1 : 0) : 1;
    }
    {
        int found = 0;
        int on = ini_value_found(text, "fow_fix", &found);
        g_fow_fix = found ? (on ? 1 : 0) : 1;
    }
    {
        int found = 0;
        int vis = ini_value_found(text, "fow_vis_fog", &found);
        g_fow_vis = (found && vis) ? 1 : 0;
    }
    {
        int found = 0;
        int water = ini_value_found(text, "fow_vis_fog_water", &found);
        g_fow_vis_water = (found && water) ? 1 : 0;
    }
    {
        int found = 0;
        int on = ini_value_found(text, "waterlod_fix", &found);
        g_waterlod = found ? (on ? 1 : 0) : 1;
    }
    {
        int found = 0;
        int on = ini_value_found(text, "climate_select", &found);
        g_climate_select = (found && on) ? 1 : 0;
        if (g_climate_select)
            climate_probe_install();
    }
    {
        int found = 0;
        int on = ini_value_found(text, "climate_sync", &found);
        g_climate_sync = (found && on) ? 1 : 0;
        climate_sync_install();
    }
    {
        int found = 0;
        int mode = ini_value_found(text, "fow_probe", &found);
        g_fow_probe = found ? mode : 0;
        if (g_fow_probe < 0 || g_fow_probe > 2)
            g_fow_probe = 0;
    }
    {
        int found = 0;
        int on = ini_value_found(text, "farwater_log", &found);
        g_farwater_log = (found && on) ? 1 : 0;
        if (g_farwater_log)
            patch_farwater_pred_log();
    }
    {
        int found = 0;
        int on = ini_value_found(text, "farwater_fix", &found);
        g_farwater_fix = (found && on) ? 1 : 0;
        if (g_farwater_fix)
            patch_farwater_detail();
    }
    {
        int found = 0;
        int on = ini_value_found(text, "fogtex_fix", &found);
        g_fogtex_fix = (!found || on) ? 1 : 0;
        if (g_fogtex_fix)
            patch_fogtex_idx();
    }
    {
        int found = 0;
        int on = ini_value_found(text, "watercap_fix", &found);
        if (!found || on)
            patch_watercap();
    }
    {
        int found = 0;
        int on = ini_value_found(text, "landcap_fix", &found);
        g_landcap_fix = found ? (on ? 1 : 0) : 1;
        if (g_landcap_fix)
            patch_landcap();
    }
    {
        int found = 0;
        int on = ini_value_found(text, "vicar_swap", &found);
        g_vicar_swap = (found && on) ? 1 : 0;
        if (g_vicar_swap) {
            static const unsigned char cardb[5] = {0xA1, 0x68, 0xFC, 0x99, 0x00};
            climate_hook((unsigned char *)0x00773A3E, 5, cardb, vicar_card_hook,
                         &vicar_card_back, "vicar-card");
        }
        found = 0;
        on = ini_value_found(text, "vicar_abilities", &found);
        g_vicar_abilities = (found && on) ? 1 : 0;
        if (g_vicar_abilities) {
            static const unsigned char dbb[9] = {
                0x55, 0x8B, 0xEC, 0x81, 0xEC, 0xB0, 0x00, 0x00, 0x00};
            static const unsigned char unitb[6] = {0x89, 0x9E, 0x94, 0x00, 0x00, 0x00};
            climate_hook((unsigned char *)0x00708908, 9, dbb, vicar_abil_db_hook,
                         &vicar_abil_db_back, "vicar-abil-db");
            climate_hook((unsigned char *)0x006F2E3F, 6, unitb, vicar_abil_unit_hook,
                         &vicar_abil_unit_back, "vicar-abil-unit");
        }
    }
    {
        int found = 0;
        int on = ini_value_found(text, "fogtex_log", &found);
        g_fogtex = (found && on) ? 1 : 0;
        found = 0;
        on = ini_value_found(text, "snow_log", &found);
        g_snowlog = (found && on) ? 1 : 0;
        if (g_fogtex)
            fog_install_log();
    }
    {
        int found = 0;
        int on = ini_value_found(text, "slot_log", &found);
        if (found && on)
            slot_install();
    }
    {
        int found = 0;
        int on = ini_value_found(text, "crash_load_null", &found);
        if (!found || on)
            patch_crash_load_null();
    }
    {
        int found = 0;
        int on = ini_value_found(text, "crash_boot_null", &found);
        if (!found || on)
            patch_crash_boot_null();
    }
    {
        int found = 0;
        int on = ini_value_found(text, "crash_cam_null", &found);
        if (!found || on)
            patch_crash_cam_null();
    }
    {
        int found = 0;
        int depth32 = ini_value_found(text, "texture_depth_32", &found);
        edmw_set_texture_depth_32(found ? depth32 : 1);
    }
    {
        int found = 0;
        int far_idx = ini_value_found(text, "water_far_indices", &found);
        g_water_far_indices = (!found || far_idx) ? 1 : 0;
        if (g_water_far_indices)
            patch_water_index_cap();
    }
    {
        int found = 0;
        int on = ini_value_found(text, "obj_log", &found);
        g_obj_log = (!found || on) ? 1 : 0;
        found = 0;
        on = ini_value_found(text, "tex_life_log", &found);
        g_tex_life = (found && on) ? 1 : 0;
        found = 0;
        on = ini_value_found(text, "menu_tex_fix", &found);
        g_menu_tex_fix = (!found || on) ? 1 : 0;
        found = 0;
        on = ini_value_found(text, "logobj_log", &found);
        g_logobj = (found && on) ? 1 : 0;
        found = 0;
        on = ini_value_found(text, "log_tex_fix", &found);
        g_log_tex_fix = (!found || on) ? 1 : 0;
        if (g_obj_log) {
            edmw_objlog_start(text);
            patch_objlog_tech();
        }
        {
            int found = 0;
            int on = ini_value_found(text, "resfog_fix", &found);
            /* The old loose-test retargets and the node+0x174 gate are not
               the draw. Absent or 1 installs the object-tile check instead. */
            if (!found || on)
                resfog_fix_install();
            found = 0;
            on = ini_value_found(text, "resfog_log", &found);
            g_resfog_log = (!found || on) ? 1 : 0;
            found = 0;
            on = ini_value_found(text, "resfog_diag", &found);
            g_resfog_diag = (found && on) ? 1 : 0;
            if (g_resfog_diag)
                resfog_diag_install();
        }
    }
    {
        int found = 0;
        int on = ini_value_found(text, "flare_fix", &found);
        /* Absent or 1. 0 leaves the stock -1 branch. */
        if (!found || on)
            patch_flare_fix();
    }
    {
        int found = 0;
        int on = ini_value_found(text, "match4k_fix", &found);
        if (!found || on)
            patch_match4k();
    }
    {
        int found = 0;
        int on = ini_value_found(text, "window_fix", &found);
        edmw_set_window_fix((found && on) ? 1 : 0);
        found = 0;
        on = ini_value_found(text, "win_modes", &found);
        edmw_set_win_modes((found && on) ? 1 : 0);
        found = 0;
        on = ini_value_found(text, "win_inject", &found);
        edmw_set_win_inject((found && on) ? 1 : 0);
        found = 0;
        on = ini_value_found(text, "win_borderless", &found);
        edmw_set_win_borderless((found && on) ? 1 : 0);
        found = 0;
        on = ini_value_found(text, "win_parsec", &found);
        edmw_set_win_parsec((found && on) ? 1 : 0);
        found = 0;
        on = ini_value_found(text, "win_adapter", &found);
        edmw_set_win_adapter((found && on) ? 1 : 0);
        found = 0;
        on = ini_value_found(text, "win_checkfmt", &found);
        edmw_set_win_checkfmt((found && on) ? 1 : 0);
        found = 0;
        on = ini_value_found(text, "win_devretry", &found);
        edmw_set_win_devretry((found && on) ? 1 : 0);
        found = 0;
        on = ini_value_found(text, "mode_log", &found);
        edmw_set_mode_log((found && on) ? 1 : 0);
        found = 0;
        on = ini_value_found(text, "menu_res_fix", &found);
        edmw_set_menu_res_fix((found && on) ? 1 : 0);
    }
    g_show_fps = show && !env_is_1("EDMW_HIDE_OVERLAYS");
    if (ini_value(text, "log_getdevice"))
        g_gd_log = log_open(L"edmw_getdevice.log");
    if (g_log_frames)
        g_ft_log = log_open(L"edmw_frametimes.log");
}

static void read_pim_name(void) {
    typedef void* (*Fn)(void);
    Fn fn = (Fn)GetProcAddress(g_orig, "PIMGetName");
    unsigned char* obj;
    int i;
    lstrcpynA(g_pim, "?", sizeof g_pim);
    if (!fn)
        return;
    obj = (unsigned char*)fn();
    if (!readable(obj, 48))
        return;
    for (i = 0; i < 12; i++) {
        unsigned p = *(unsigned*)(obj + i * 4);
        char* s = (char*)(uintptr_t)p;
        if (readable(s, 8) && s[0] == 'D' && s[1] == 'i' && s[2] == 'r') {
            lstrcpynA(g_pim, s, sizeof g_pim);
            return;
        }
    }
}

static void write_header(void) {
    char line[MAX_PATH * 2];
    wchar_t pattern[MAX_PATH];
    WIN32_FIND_DATAW fd;
    HANDLE find;
    char orig_a[MAX_PATH];
    WideCharToMultiByte(CP_UTF8, 0, g_orig_path, -1, orig_a, MAX_PATH, NULL, NULL);
    wsprintfA(line, "session pid=%lu iat=%d backend=d3d9 pim=%s\r\norig %s\r\n", GetCurrentProcessId(), g_iat_ok, g_pim, orig_a);
    log_line(g_gd_log, line);
    log_line(g_ft_log, line);
    lstrcpyW(pattern, g_dir);
    lstrcatW(pattern, L"*.dll");
    find = FindFirstFileW(pattern, &fd);
    if (find != INVALID_HANDLE_VALUE) {
        do {
            char name[MAX_PATH];
            WideCharToMultiByte(CP_UTF8, 0, fd.cFileName, -1, name, MAX_PATH, NULL, NULL);
            wsprintfA(line, "scandll %s\r\n", name);
            log_line(g_gd_log, line);
            log_line(g_ft_log, line);
        } while (FindNextFileW(find, &fd));
        FindClose(find);
    }
}

static int load_orig(HMODULE self) {
    wchar_t* slash;
    unsigned i;
    unsigned missing = 0;
    if (!GetModuleFileNameW(self, g_dir, MAX_PATH))
        return 0;
    slash = wcsrchr(g_dir, L'\\');
    if (!slash)
        return 0;
    slash[1] = 0;
    lstrcpyW(g_orig_path, g_dir);
    lstrcatW(g_orig_path, L"DX8HRTnLDisplay.orig");
    g_orig = LoadLibraryW(g_orig_path);
    if (!g_orig)
        return 0;
    for (i = 0; i < EXPORT_COUNT; i++) {
        orig_ptrs[i] = (void*)GetProcAddress(g_orig, kExportNames[i]);
        if (!orig_ptrs[i])
            missing++;
    }
    return missing == 0;
}

void log_getdevice_caller(unsigned retaddr) {
    HMODULE mod = NULL;
    char line[MAX_PATH + 64];
    char name[MAX_PATH];
    char* base;
    unsigned off = retaddr;
    if (!g_log_getdevice || g_gd_log == INVALID_HANDLE_VALUE)
        return;
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           (LPCSTR)(uintptr_t)retaddr, &mod) && mod) {
        GetModuleFileNameA(mod, name, MAX_PATH);
        base = strrchr(name, '\\');
        base = base ? base + 1 : name;
        off = retaddr - (unsigned)(uintptr_t)mod;
        wsprintfA(line, "caller ret=%08X %s+%08X\r\n", retaddr, base, off);
    } else {
        wsprintfA(line, "caller ret=%08X\r\n", retaddr);
    }
    EnterCriticalSection(&g_log_cs);
    log_line(g_gd_log, line);
    LeaveCriticalSection(&g_log_cs);
    log_modules();
}

BOOL WINAPI DllMain(HINSTANCE self, DWORD reason, LPVOID reserved) {
    (void)reserved;
    if (reason != DLL_PROCESS_ATTACH)
        return TRUE;
    DisableThreadLibraryCalls(self);
    InitializeCriticalSection(&g_cs);
    InitializeCriticalSection(&g_log_cs);
    if (!load_orig(self))
        return FALSE;
    read_config();
    if (g_zoom_slider)
        edmw_zoom_init();
    init_vt();
    g_iat_ok = patch_create8(g_orig);
    read_pim_name();
    write_header();
    /* GetDevice detour is the caller log. It stays off unless that log is open. */
    if (g_gd_log != INVALID_HANDLE_VALUE) {
        install_getdevice();
        g_log_getdevice = 1;
        log_line(g_gd_log, getdevice_trampoline ? "detour=ok\r\n" : "detour=miss\r\n");
    }
    if (g_ft_log != INVALID_HANDLE_VALUE)
        log_line(g_ft_log, getdevice_trampoline ? "detour=ok\r\n" : "detour=miss\r\n");
    return TRUE;
}
