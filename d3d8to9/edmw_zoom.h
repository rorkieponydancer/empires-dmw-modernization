#pragma once

#ifdef __cplusplus
extern "C" {
#endif

void edmw_zoom_init(void);
void edmw_zoom_hwnd(void *hwnd);
void edmw_zoom_end_scene(void *device);
void edmw_zoom_before_present(void);

#ifdef __cplusplus
}
#endif
