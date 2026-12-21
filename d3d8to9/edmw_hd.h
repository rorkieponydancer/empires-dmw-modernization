#pragma once

#include <d3d9.h>

#ifdef __cplusplus
extern "C" {
#endif

void edmw_hd_set_root(const wchar_t *dir);
void edmw_hd_set_enabled(int on);
void edmw_hd_set_which(int which);
void edmw_hd_set_aniso16(int on);
void edmw_hd_set_msaa(int samples);
void edmw_hd_set_collect(int on);
int edmw_hd_enabled(void);
int edmw_aniso16(void);
int edmw_msaa(void);
void edmw_hd_tick_memory(void);
void edmw_apply_msaa(IDirect3D9 *d3d, UINT adapter, D3DDEVTYPE type, D3DPRESENT_PARAMETERS *pp);
/* Fullscreen presents become a borderless window the size of the backbuffer,
   so Alt+Tab can leave and come back. The game's own present parameters stay
   fullscreen. */
/* window_fix is the master. Each win_* flag is also on when the master is on. */
void edmw_set_window_fix(int on);
void edmw_set_win_modes(int on);
void edmw_set_win_inject(int on);
void edmw_set_win_borderless(int on);
void edmw_set_win_parsec(int on);
void edmw_set_win_adapter(int on);
void edmw_set_win_checkfmt(int on);
void edmw_set_win_devretry(int on);
int edmw_win_modes(void);
int edmw_win_inject(void);
int edmw_win_borderless(void);
int edmw_win_parsec(void);
int edmw_win_adapter(void);
int edmw_win_checkfmt(void);
int edmw_win_devretry(void);
void edmw_borderless(HWND focus, D3DPRESENT_PARAMETERS *pp);
void edmw_borderless_tick(void);

#ifdef __cplusplus
}

class Direct3DTexture8;

bool edmw_hd_find(const unsigned char hash[8], char *rel, int rel_cap);
IDirect3DTexture9 *edmw_hd_load(IDirect3DDevice9 *dev, const char *rel);
void edmw_hd_track(Direct3DTexture8 *tex);
void edmw_hd_untrack(Direct3DTexture8 *tex);
void edmw_hd_lose_default(void);
void edmw_hd_detach(Direct3DTexture8 *tex);
#endif
