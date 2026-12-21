#pragma once

#ifdef __cplusplus
extern "C" {
#endif

void edmw_logf(const char *fmt, ...);
void edmw_log_always(const char *fmt, ...);

/* One file per launch under debug\objlog. On when obj_log is missing or 1. */
void edmw_objlog_start(const char *ini_text);
void edmw_objlog_line(const char *fmt, ...);
int edmw_objlog_on(void);
void edmw_objlog_mod(unsigned addr, char *out, int cap);
void edmw_objlog_reject(unsigned ra, unsigned prims, unsigned stride, const char *s0, unsigned vs, unsigned ps);
/* t= on each objlog line is milliseconds after the first successful CreateDevice.
   rst= is milliseconds after the latest successful Reset. Both read "pre" before that. */
void edmw_objlog_mark_device(void);
void edmw_objlog_mark_reset(void);
/* Technique currently inside ValidateTechniques' per-technique call. 0 means none. */
void edmw_objlog_set_tech(unsigned tech);
unsigned edmw_objlog_tech(void);
/* Log the raw ValidateDevice HRESULT. Does not change it. passes is unavailable when have_passes is 0. */
void edmw_objlog_vd(unsigned hr, unsigned passes, int have_passes, unsigned tech, unsigned ra);
void edmw_set_log_diag(int on);
int edmw_log_diag_on(void);

/* 2 = pass the game's fullscreen interval through (step 2). 0 = immediate. 1 = interval one. */
void edmw_set_vsync(int mode);
int edmw_vsync_mode(void);

void edmw_prof_add_draw(void);
void edmw_prof_add_copy(void);
void edmw_prof_add_vlock(void);
void edmw_prof_add_dstrip(void);
void edmw_prof_add_merge(unsigned us);
void edmw_prof_take(unsigned *merge_n, unsigned *merge_us, unsigned *draws, unsigned *copies, unsigned *vlocks, unsigned *dstrip);

#ifdef __cplusplus
}
#endif
