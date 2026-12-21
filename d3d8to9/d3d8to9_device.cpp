/**
 * Copyright (C) 2015 Patrick Mours. All rights reserved.
 * License: https://github.com/crosire/d3d8to9#license
 */

#include "d3d8to9.hpp"
#include "edmw_shader.h"
#include "edmw_log.h"
#include "edmw_hd.h"
#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <string.h>
#include <psapi.h>

extern "C" int edmw_flat2(void);
extern "C" int edmw_mem_on(void);
extern "C" int edmw_zoom_on(void);
extern "C" int edmw_sea_on(void);
extern "C" int edmw_select_on(void);
extern "C" int edmw_select_fix(void);
extern "C" int edmw_vd_on(void);
extern "C" int edmw_vd_fix(void);
extern "C" int edmw_nowater_on(void);
extern "C" int edmw_traf_on(void);
extern "C" int edmw_traf_fix(void);
extern "C" int edmw_nofog_on(void);
extern "C" int edmw_nofog_fix(void);
extern "C" int edmw_offmap_log(void);
extern "C" int edmw_offmap_brown(void);
extern "C" int edmw_fow_fix(void);
extern "C" int edmw_fow_probe(void);
extern "C" int edmw_fow_vis(void);
extern "C" int edmw_fow_vis_water(void);
extern "C" int edmw_waterlod(void);
extern "C" int edmw_tex_life(void);
extern "C" int edmw_menu_tex_fix(void);
extern "C" int edmw_logobj(void);
extern "C" int edmw_fogtex(void);
extern "C" int edmw_snowlog(void);
extern "C" int edmw_farwater_on(void);
extern "C" void edmw_farwater_pred_dump(void);
extern "C" int edmw_mipaniso_fix(void);

static DWORD g_fw_blend = 0, g_fw_src = 0, g_fw_dst = 0;
static int g_fw_blend_set = 0, g_fw_src_set = 0, g_fw_dst_set = 0;
static DWORD g_fw_min[8] = {}, g_fw_mag[8] = {}, g_fw_mip[8] = {};
static DWORD g_fw_lod[8] = {}, g_fw_maxmip[8] = {};
static unsigned char g_fw_lod_set[8] = {}, g_fw_maxmip_set[8] = {};
static DWORD g_rs_z = 0, g_rs_zw = 0, g_rs_at = 0, g_rs_aref = 0, g_rs_afunc = 0;
static int g_rs_z_set = 0, g_rs_zw_set = 0, g_rs_at_set = 0, g_rs_aref_set = 0, g_rs_afunc_set = 0;
static DWORD g_rs_light = 0, g_rs_cv = 0, g_rs_tfactor = 0, g_rs_dms = 0;
static int g_rs_light_set = 0, g_rs_cv_set = 0, g_rs_tfactor_set = 0, g_rs_dms_set = 0;
static unsigned char g_fw_samp[8] = {};
/* Asked is the value SetTextureStageState received. Set is what was sent to D3D9. */
static DWORD g_ask_min[8] = {}, g_ask_mag[8] = {}, g_ask_mip[8] = {}, g_ask_an[8] = {};
static DWORD g_set_an[8] = {};
static int g_tex_bound[8] = {};
static int g_tex_fmt_known[8] = {};
static unsigned g_tex_fmt[8] = {};
static IDirect3D9 *g_filt_d3d = nullptr;
static UINT g_filt_adapter = 0;
static D3DDEVTYPE g_filt_type = D3DDEVTYPE_HAL;
static D3DFORMAT g_filt_afmt = D3DFMT_X8R8G8B8;
static int g_filt_id = 0;
static int g_caps_ready = 0;
static int g_caps_ok = 0;
static DWORD g_max_aniso = 0;
static DWORD g_tf_caps = 0;
extern "C" unsigned edmw_vd_tech, edmw_vd_quality, edmw_vd_class;
extern "C" unsigned edmw_draw_tech, edmw_draw_quality, edmw_draw_class, edmw_draw_objclass;
extern "C" unsigned edmw_kept_tech, edmw_kept_quality, edmw_kept_class;
extern "C" unsigned edmw_mat_slot, edmw_mat_enum, edmw_mat_stage, edmw_mat_tex;

struct VdTexRec {
	char name[96];
	unsigned w, h, levels, fmt;
	int bound;
	int hd;
	int d3d9_null;
};
static DWORD g_vd_req[8][32];
static DWORD g_vd_sub[8][32];
static DWORD g_vd_mask[8];
static VdTexRec g_vd_tex[8];
static DWORD g_vd_rs[256];
static unsigned char g_vd_rs_set[256];
static DWORD g_vd_vs = 0;
static DWORD g_vd_ps = 0;

static void vd_note_tss(DWORD stage, DWORD type, DWORD requested, DWORD submitted)
{
	if (!edmw_vd_on() || stage >= 8 || type >= 32)
		return;
	g_vd_req[stage][type] = requested;
	g_vd_sub[stage][type] = submitted;
	g_vd_mask[stage] |= 1u << type;
}

static void vd_note_rs(DWORD state, DWORD submitted)
{
	if (!edmw_vd_on() || state >= 256)
		return;
	g_vd_rs[state] = submitted;
	g_vd_rs_set[state] = 1;
}

static const char *vd_field(DWORD stage, DWORD type, char *buf, int cap)
{
	if (stage >= 8 || type >= 32 || (g_vd_mask[stage] & (1u << type)) == 0)
	{
		lstrcpynA(buf, "-", cap);
		return buf;
	}
	if (g_vd_req[stage][type] == g_vd_sub[stage][type])
		wsprintfA(buf, "%u", g_vd_sub[stage][type]);
	else
		wsprintfA(buf, "%u>%u", g_vd_req[stage][type], g_vd_sub[stage][type]);
	return buf;
}

static void edmw_mod_off(void *addr, char *out, int cap);

static void vd_rs_text(DWORD state, char *buf, int cap)
{
	if (!g_vd_rs_set[state])
		lstrcpynA(buf, "-", cap);
	else
		wsprintfA(buf, "%u", g_vd_rs[state]);
}

static void vd_dump(unsigned hr, unsigned passes, void *ra, int begins)
{
	static int nall = 0;
	static int n16 = 0;
	static int nfail = 0;
	static int nfilt = 0;
	static int capped = 0;
	char mod[160];
	char tech[96];
	char b[16][24];
	DWORD cop1_set = (g_vd_mask[1] & (1u << 1)) != 0;
	DWORD cop1 = cop1_set ? g_vd_sub[1][1] : 0;
	DWORD stage;
	int is16 = cop1 == 16;
	int is_efail = hr == 0x80004005u;
	int is_filt = hr == 0x88760822u;
	int take = 0;
	int waterq = edmw_vd_quality == 0x4Bu || edmw_vd_quality == 0x5Au || edmw_vd_quality == 0x64u;
	nall++;
	if (is16)
	{
		if (n16 < 12)
		{
			n16++;
			take = 1;
		}
	}
	else if (is_efail)
	{
		if (nfail < 12)
		{
			nfail++;
			take = 1;
		}
	}
	else if (is_filt)
	{
		if (nfilt < 12)
		{
			nfilt++;
			take = 1;
		}
	}
	if (!take && (nall <= 160 || waterq))
		take = 1;
	if (!take)
	{
		if (!capped)
		{
			capped = 1;
			edmw_log_always("vd cap n=%d\r\n", nall);
		}
		return;
	}
	edmw_mod_off(ra, mod, sizeof mod);
	if (edmw_vd_tech != 0)
		wsprintfA(tech, "%08X q=%u (0x%X) class=%u (0x%X)",
			edmw_vd_tech, edmw_vd_quality, edmw_vd_quality, edmw_vd_class, edmw_vd_class);
	else
		lstrcpynA(tech, "unavailable", sizeof tech);
	edmw_log_always("vd n=%d raw=%08X passes=%u ra=%s begins=%d vs=%08X ps=%08X tech=%s\r\n",
		nall, hr, passes, mod, begins, g_vd_vs, g_vd_ps, tech);
	vd_rs_text(27, b[0], 24);
	vd_rs_text(19, b[1], 24);
	vd_rs_text(20, b[2], 24);
	vd_rs_text(28, b[3], 24);
	vd_rs_text(60, b[4], 24);
	vd_rs_text(141, b[5], 24);
	vd_rs_text(137, b[6], 24);
	vd_rs_text(7, b[7], 24);
	vd_rs_text(14, b[8], 24);
	vd_rs_text(15, b[9], 24);
	vd_rs_text(29, b[10], 24);
	edmw_log_always("vd rs ablend=%s src=%s dst=%s fog=%s tf=%s cvtx=%s light=%s zen=%s zw=%s atest=%s spec=%s\r\n",
		b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7], b[8], b[9], b[10]);
	for (stage = 0; stage < 8; stage++)
	{
		char op[24], aop[24], ca1[24], ca2[24], aa1[24], aa2[24];
		char carg0[24], aarg0[24], result[24], tci[24], ttf[24];
		char minu[24], mag[24], mip[24], aniso[24];
		const VdTexRec *tx = &g_vd_tex[stage];
		vd_field(stage, 1, op, 24);
		vd_field(stage, 4, aop, 24);
		vd_field(stage, 2, ca1, 24);
		vd_field(stage, 3, ca2, 24);
		vd_field(stage, 5, aa1, 24);
		vd_field(stage, 6, aa2, 24);
		vd_field(stage, 26, carg0, 24);
		vd_field(stage, 27, aarg0, 24);
		vd_field(stage, 28, result, 24);
		vd_field(stage, 11, tci, 24);
		vd_field(stage, 24, ttf, 24);
		vd_field(stage, 17, minu, 24);
		vd_field(stage, 16, mag, 24);
		vd_field(stage, 18, mip, 24);
		vd_field(stage, 21, aniso, 24);
		edmw_log_always("vd st%u op=%s aop=%s ca1=%s ca2=%s aa1=%s aa2=%s carg0=%s aarg0=%s result=%s tci=%s ttf=%s min=%s mag=%s mip=%s aniso=%s tex=%s %ux%u L%u fmt=%u hd=%d null=%d bound=%d\r\n",
			stage, op, aop, ca1, ca2, aa1, aa2, carg0, aarg0, result, tci, ttf, minu, mag, mip, aniso,
			tx->bound ? (tx->name[0] ? tx->name : "noname") : "-",
			tx->w, tx->h, tx->levels, tx->fmt, tx->hd, tx->d3d9_null, tx->bound);
	}
}
extern "C" unsigned edmw_vd_cop0, edmw_vd_cop1, edmw_vd_ca1, edmw_vd_ca2;
extern "C" unsigned edmw_vd_aop, edmw_vd_aa1, edmw_vd_aa2;
extern "C" unsigned edmw_vd_min0, edmw_vd_mag0, edmw_vd_min1, edmw_vd_mag1;
extern "C" void edmw_unhook_engine_modes(void);
extern "C" int edmw_spare_display(void);

Direct3DDevice8 *g_edmw_device = nullptr;

static int g_tex_ok = 0;
static int g_tex_fail = 0;
static int g_after_reset = 0;
static int g_water_pale = 1;
static int g_keep_stage1 = 1;
static Direct3DTexture8 *g_stage8[4] = {};
static DWORD g_tss_cop[8] = {};
static DWORD g_tss_ca1[8] = {};
static DWORD g_tss_ca2[8] = {};
static DWORD g_tss_aop[8] = {};
static DWORD g_tss_tci[8] = {};
static DWORD g_tss_ttf[8] = {};
static DWORD g_tss_au[8] = {};
static DWORD g_tss_av[8] = {};
static DWORD g_tss_aw[8] = {};
static DWORD g_tss_ca0[8] = {};
static DWORD g_tss_aa0[8] = {};
static DWORD g_tss_aa1[8] = {};
static DWORD g_tss_aa2[8] = {};
static DWORD g_tss_res[8] = {};
static DWORD g_tss_ca0_sent[8] = {};
static DWORD g_tss_aa0_sent[8] = {};
static DWORD g_tss_ca1_sent[8] = {};
static DWORD g_tss_ca2_sent[8] = {};
static DWORD g_tss_aa1_sent[8] = {};
static DWORD g_tss_aa2_sent[8] = {};
static DWORD g_tss_res_sent[8] = {};
static unsigned g_tss_ca0_gen[8] = {};
static unsigned g_tss_aa0_gen[8] = {};
static unsigned g_tss_res_gen[8] = {};
static unsigned g_tss_mip_gen[8] = {};
static unsigned char g_tss_set[8] = {};
static unsigned g_tss_gen[8] = {};
static unsigned g_wd_gen = 1;
static int g_fw_fog_set = 0;
static DWORD g_fw_fog = 0;

struct WdBind {
	int bound;
	unsigned w, h, fmt, lv, pool;
	char caller[72];
};
static WdBind g_wd_bind[8];
static int g_wd_frame = 1;
static int g_wd_set_n = 0;
static int g_wd_set_drop = 0;
struct WdSet {
	unsigned stage, w, h, fmt, lv;
	char caller[72];
};
static WdSet g_wd_sets[200];
static unsigned g_last_vd_hr = 0;
static unsigned g_last_vd_out = 0;
static Direct3DTexture8 *g_water2 = nullptr;
static IDirect3DTexture9 *g_water2_file = nullptr;

static void edmw_drop_water2_file()
{
	if (g_water2_file != nullptr)
	{
		g_water2_file->Release();
		g_water2_file = nullptr;
	}
}

static void edmw_preload_water2_file(IDirect3DDevice9 *dev)
{
	edmw_drop_water2_file();
	if (!g_keep_stage1 || dev == nullptr)
		return;
	g_water2_file = edmw_hd_load(dev, "textures/water2.dds");
	edmw_log_always("water2 file %s\r\n", g_water2_file != nullptr ? "ready" : "missing");
}

static int g_water_close_keep = 0;
/* 1: a wide render target is not enough to skip a draw. Only the additive
   wash is skipped. 0: the old width test skips every large blended batch. */
static int g_wide_rt_fix = 1;
/* 1: draw the stride-36 additive sheet at any width. 0: it stays dropped
   on a render target at least 2000 wide. */
static int g_wide_refl_fix = 0;
static int g_validate_d3d8 = 0;
static int g_caller_log = 0;
static int g_water_frame = 0;
static char g_last_cop_ra[160] = "-";
static unsigned g_last_cop_val = 0;
static char g_last_tex_ra[160] = "-";
static char g_last_tex_rel[80] = "-";
static char g_bump_ra[160] = "-";
static unsigned g_bump_stage = 0;
static unsigned g_bump_type = 0;
static unsigned g_bump_val = 0;
static IDirect3DVertexBuffer9 *g_edmw_vb[4];

static void edmw_log_far_water(IDirect3DDevice9 *dev, UINT prims, UINT stride, UINT base, DWORD blend, DWORD src, DWORD dst, DWORD cop1, const char *rule, const char *decision, const char *rebind)
{
	static int n_far = 0;
	static int n_near = 0;
	if (stride != 44 || prims < 400 || blend == 0)
		return;
	g_water_frame = 1;
	const float pan = *reinterpret_cast<float *>(static_cast<uintptr_t>(0x0099FB60));
	int *slot = pan < 0.98f ? &n_near : &n_far;
	if (*slot >= 48)
		return;
	(*slot)++;
	const char *s0 = "-";
	const char *s1 = "-";
	if (g_stage8[0] != nullptr && g_stage8[0]->HdRel() != nullptr && g_stage8[0]->HdRel()[0] != 0)
		s0 = g_stage8[0]->HdRel();
	if (g_stage8[1] != nullptr && g_stage8[1]->HdRel() != nullptr && g_stage8[1]->HdRel()[0] != 0)
		s1 = g_stage8[1]->HdRel();
	DWORD tci = 0, tt = 0, ze = 0, zw = 0;
	if (dev != nullptr)
	{
		dev->GetTextureStageState(1, D3DTSS_TEXCOORDINDEX, &tci);
		dev->GetTextureStageState(1, D3DTSS_TEXTURETRANSFORMFLAGS, &tt);
		dev->GetRenderState(D3DRS_ZENABLE, &ze);
		dev->GetRenderState(D3DRS_ZWRITEENABLE, &zw);
	}
	float minx = 0, maxx = 0, minz = 0, maxz = 0;
	int boxed = 0;
	IDirect3DVertexBuffer9 *vb = g_edmw_vb[0];
	if (vb != nullptr && stride >= 12)
	{
		void *bits = nullptr;
		if (SUCCEEDED(vb->Lock(0, 0, &bits, D3DLOCK_READONLY)) && bits != nullptr)
		{
			const BYTE *row = static_cast<const BYTE *>(bits) + static_cast<size_t>(base) * stride;
			UINT step = prims > 64 ? prims / 32 : 1;
			if (step < 1)
				step = 1;
			minx = 1.0e9f;
			maxx = -1.0e9f;
			minz = 1.0e9f;
			maxz = -1.0e9f;
			for (UINT i = 0; i < prims && i < 4000; i += step)
			{
				const float *v = reinterpret_cast<const float *>(row + static_cast<size_t>(i) * stride);
				if (v[0] < minx) minx = v[0];
				if (v[0] > maxx) maxx = v[0];
				if (v[2] < minz) minz = v[2];
				if (v[2] > maxz) maxz = v[2];
				boxed = 1;
			}
			vb->Unlock();
		}
	}
	edmw_log_always("water batch prims=%u cop1=%u blend=%u src=%u dst=%u s0=%s s1=%s tci=%u tt=%u ze=%u zw=%u rule=%s decision=%s rebind=%s pan=%.3f lastcop=%u lastcopra=%s lasttex=%s lasttexra=%s\r\n",
		prims, static_cast<unsigned>(cop1), static_cast<unsigned>(blend), static_cast<unsigned>(src), static_cast<unsigned>(dst),
		s0, s1, static_cast<unsigned>(tci), static_cast<unsigned>(tt), static_cast<unsigned>(ze), static_cast<unsigned>(zw),
		rule, decision, rebind, pan, g_last_cop_val, g_last_cop_ra, g_last_tex_rel, g_last_tex_ra);
	static int bump_shot = 0;
	if (!bump_shot && pan < 0.98f && dev != nullptr)
	{
		bump_shot = 1;
		DWORD cop0 = 0, tci0 = 0;
		DWORD m0[4] = {}, sc0 = 0, of0 = 0, m1[4] = {}, sc1 = 0, of1 = 0;
		dev->GetTextureStageState(0, D3DTSS_COLOROP, &cop0);
		dev->GetTextureStageState(0, D3DTSS_TEXCOORDINDEX, &tci0);
		dev->GetTextureStageState(0, static_cast<D3DTEXTURESTAGESTATETYPE>(7), &m0[0]);
		dev->GetTextureStageState(0, static_cast<D3DTEXTURESTAGESTATETYPE>(8), &m0[1]);
		dev->GetTextureStageState(0, static_cast<D3DTEXTURESTAGESTATETYPE>(9), &m0[2]);
		dev->GetTextureStageState(0, static_cast<D3DTEXTURESTAGESTATETYPE>(10), &m0[3]);
		dev->GetTextureStageState(0, static_cast<D3DTEXTURESTAGESTATETYPE>(22), &sc0);
		dev->GetTextureStageState(0, static_cast<D3DTEXTURESTAGESTATETYPE>(23), &of0);
		dev->GetTextureStageState(1, static_cast<D3DTEXTURESTAGESTATETYPE>(7), &m1[0]);
		dev->GetTextureStageState(1, static_cast<D3DTEXTURESTAGESTATETYPE>(8), &m1[1]);
		dev->GetTextureStageState(1, static_cast<D3DTEXTURESTAGESTATETYPE>(9), &m1[2]);
		dev->GetTextureStageState(1, static_cast<D3DTEXTURESTAGESTATETYPE>(10), &m1[3]);
		dev->GetTextureStageState(1, static_cast<D3DTEXTURESTAGESTATETYPE>(22), &sc1);
		dev->GetTextureStageState(1, static_cast<D3DTEXTURESTAGESTATETYPE>(23), &of1);
		edmw_log_always("bumpdraw cop0=%u tci0=%u mat0=%08X %08X %08X %08X sc0=%08X of0=%08X mat1=%08X %08X %08X %08X sc1=%08X of1=%08X lastss=%u:%u:%08X ra=%s\r\n",
			static_cast<unsigned>(cop0), static_cast<unsigned>(tci0),
			m0[0], m0[1], m0[2], m0[3], sc0, of0,
			m1[0], m1[1], m1[2], m1[3], sc1, of1,
			g_bump_stage, g_bump_type, g_bump_val, g_bump_ra);
	}
}

extern "C" void edmw_set_water_close_keep(int on)
{
	g_water_close_keep = on ? 1 : 0;
}

extern "C" void edmw_set_wide_rt_fix(int on)
{
	g_wide_rt_fix = on ? 1 : 0;
}

extern "C" void edmw_set_wide_refl_fix(int on)
{
	g_wide_refl_fix = on ? 1 : 0;
}

extern "C" void edmw_set_validate_d3d8(int on)
{
	g_validate_d3d8 = on ? 1 : 0;
}

extern "C" void edmw_set_caller_log(int on)
{
	g_caller_log = on ? 1 : 0;
}

extern "C" int edmw_caller_log_on(void)
{
	return g_caller_log;
}

static void edmw_mod_off(void *addr, char *out, int cap)
{
	struct Mod { unsigned base, end; char name[48]; };
	static Mod mods[96];
	static int nmods = -1;
	unsigned ip = static_cast<unsigned>(reinterpret_cast<uintptr_t>(addr));
	out[0] = 0;
	if (nmods < 0)
	{
		HMODULE hm[96];
		DWORD need = 0;
		nmods = 0;
		if (EnumProcessModules(GetCurrentProcess(), hm, sizeof hm, &need))
		{
			int n = static_cast<int>(need / sizeof(HMODULE));
			if (n > 96)
				n = 96;
			for (int i = 0; i < n; i++)
			{
				MODULEINFO mi = {};
				if (!GetModuleInformation(GetCurrentProcess(), hm[i], &mi, sizeof mi))
					continue;
				char path[MAX_PATH];
				GetModuleFileNameA(hm[i], path, MAX_PATH);
				const char *slash = strrchr(path, '\\');
				const char *name = slash ? slash + 1 : path;
				mods[nmods].base = static_cast<unsigned>(reinterpret_cast<uintptr_t>(mi.lpBaseOfDll));
				mods[nmods].end = mods[nmods].base + mi.SizeOfImage;
				lstrcpynA(mods[nmods].name, name, 48);
				nmods++;
			}
		}
	}
	for (int i = 0; i < nmods; i++)
	{
		if (ip < mods[i].base || ip >= mods[i].end)
			continue;
		wsprintfA(out, "%s+0x%X", mods[i].name, ip - mods[i].base);
		return;
	}
	(void)cap;
}

extern "C" int edmw_water_diag(void);
extern "C" void *edmw_select_vd_hook;

static int g_wd_fail_logged = 0;
static int g_wd_fail_extra = 0;
static int g_wd_draw_logged = 0;
static int g_wd_draw_dip = 0;
static int g_wd_draw_dp = 0;
static int g_wd_draw_up = 0;
static int g_wd_draw_iup = 0;
static int g_wd_draw_flag = 0;
static unsigned g_wd_draw_tick = 0;
static int g_wd_draw_beat = -1;

static int wd_is_proxy(const char *name)
{
	/* The proxy module only. DX8HRTnLDisplay.orig is the game display DLL. */
	return name != nullptr && strncmp(name, "DX8HRTnLDisplay.dll", 19) == 0 &&
		(name[19] == '+' || name[19] == '\0');
}

static int wd_game_mod(const char *name)
{
	return name != nullptr &&
		(strstr(name, ".exe+") != nullptr ||
		 strstr(name, "Low-Level Engine.dll+") != nullptr ||
		 strstr(name, "DX8HRTnLDisplay.orig+") != nullptr);
}

static int wd_readable(unsigned addr, unsigned bytes)
{
	MEMORY_BASIC_INFORMATION info;
	unsigned end;
	unsigned region_end;
	if (addr < 0x10000u)
		return 0;
	if (VirtualQuery(reinterpret_cast<void *>(static_cast<uintptr_t>(addr)), &info, sizeof info) != sizeof info)
		return 0;
	if (info.State != MEM_COMMIT || (info.Protect & (PAGE_NOACCESS | PAGE_GUARD)) != 0)
		return 0;
	end = addr + bytes;
	region_end = static_cast<unsigned>(reinterpret_cast<uintptr_t>(info.BaseAddress)) + static_cast<unsigned>(info.RegionSize);
	return end >= addr && end <= region_end;
}

/* A return address sits just after a call. Used only for the raw stack scan. */
static int wd_is_ret(unsigned addr)
{
	unsigned char b[6];
	if (!wd_readable(addr - 6u, 6u))
		return 0;
	memcpy(b, reinterpret_cast<void *>(static_cast<uintptr_t>(addr - 6u)), 6);
	if (b[1] == 0xE8)
		return 1;
	if (b[4] == 0xFF && (b[5] & 0xF8) == 0xD0)
		return 1;
	if (b[3] == 0xFF)
		return 1;
	if (b[0] == 0xFF)
		return 1;
	return 0;
}

/* Immediate caller when it is already the game. Otherwise the first frame
   above DX8HRTnLDisplay.dll, so +0x10E16 and the select_vd hook are not logged. */
static void wd_caller(void *ra, char *out, int cap)
{
	char tmp[96];
	char game[96];
	char any[96];
	void *frames[12];
	USHORT n;
	unsigned i;
	unsigned anchor;
	unsigned *slot;
	int k;
	out[0] = 0;
	game[0] = 0;
	any[0] = 0;
	edmw_mod_off(ra, tmp, (int)sizeof tmp);
	if (tmp[0] != 0 && !wd_is_proxy(tmp))
	{
		lstrcpynA(out, tmp, cap);
		return;
	}
	n = CaptureStackBackTrace(0, 12, frames, nullptr);
	for (i = 0; i < n; i++)
	{
		edmw_mod_off(frames[i], tmp, (int)sizeof tmp);
		if (tmp[0] == 0 || wd_is_proxy(tmp))
			continue;
		if (wd_game_mod(tmp))
		{
			lstrcpynA(out, tmp, cap);
			return;
		}
		if (any[0] == 0)
			lstrcpynA(any, tmp, (int)sizeof any);
	}
	anchor = 0;
	slot = &anchor;
	for (k = 0; k < 48; k++)
	{
		unsigned addr = slot[k];
		if (!wd_is_ret(addr))
			continue;
		edmw_mod_off(reinterpret_cast<void *>(static_cast<uintptr_t>(addr)), tmp, (int)sizeof tmp);
		if (tmp[0] == 0 || wd_is_proxy(tmp))
			continue;
		if (wd_game_mod(tmp))
		{
			lstrcpynA(game, tmp, (int)sizeof game);
			break;
		}
		if (any[0] == 0)
			lstrcpynA(any, tmp, (int)sizeof any);
	}
	if (game[0] != 0)
		lstrcpynA(out, game, cap);
	else if (any[0] != 0)
		lstrcpynA(out, any, cap);
	else
		lstrcpynA(out, "?", cap);
}

static int wd_off(const char *caller, unsigned *off)
{
	const char *plus = caller != nullptr ? strstr(caller, "+0x") : nullptr;
	if (plus == nullptr)
		return 0;
	return sscanf(plus + 3, "%x", off) == 1;
}

/* DrawTerrainWater, ShoreLine, ShoreWaves, WaterCaustic. Bounds are the
   prologues at orig 0x1E038, 0x1E28B, 0x1E4C0, 0x1E6F5, and the next at 0x1E945. */
static int wd_water_caller(const char *caller)
{
	unsigned off = 0;
	if (caller == nullptr || strstr(caller, "DX8HRTnLDisplay.orig+") == nullptr)
		return 0;
	if (!wd_off(caller, &off))
		return 0;
	return off >= 0x1E038u && off < 0x1E945u;
}

struct WdStageSaved {
	unsigned tex, w, h, lv, fmt, pool;
	unsigned cop, ca0, ca0_s, ca0_g, ca1, ca1_s, ca2, ca2_s, aop;
	unsigned aa0, aa0_s, aa0_g, aa1, aa1_s, aa2, aa2_s;
	unsigned res_ask, res_set, res_g;
	unsigned tci, ttf;
	unsigned min_a, min_s, mag_a, mag_s, mip_a, mip_s, mip_g;
	unsigned au, av, aw, an_a, an_s, stg_gen;
};

struct WdPassSaved {
	int have;
	unsigned rt_w, rt_h, rt_fmt, ds_w, ds_h, ds_fmt;
	unsigned vp_x, vp_y, vp_w, vp_h, vp_minz, vp_maxz;
	unsigned blend, src, dst, fog, fvf, vs, ps;
	WdStageSaved st[8];
};

static WdPassSaved g_wd_pass;

extern "C" void edmw_water_diag_new_device(void)
{
	g_wd_pass.have = 0;
}

static void wd_draw_totals(const char *tag)
{
	edmw_log_always("waterdiag draw %s dip=%d dp=%d up=%d iup=%d flag=%d logged=%d\r\n",
		tag, g_wd_draw_dip, g_wd_draw_dp, g_wd_draw_up, g_wd_draw_iup, g_wd_draw_flag, g_wd_draw_logged);
}

static void edmw_w12_on_reset(void);
static void edmw_w12_setsurf(const char *which, IDirect3DSurface9 *surf, HRESULT hr);

extern "C" void edmw_water_diag_reset_counts(void)
{
	if (!edmw_water_diag())
		return;
	if (g_wd_fail_extra)
		edmw_log_always("waterdiag FAIL extra=%d\r\n", g_wd_fail_extra);
	if (g_wd_draw_dip || g_wd_draw_dp || g_wd_draw_up || g_wd_draw_iup)
		wd_draw_totals("totals");
	g_wd_gen++;
	g_wd_frame = 1;
	g_wd_set_n = 0;
	g_wd_set_drop = 0;
	memset(g_wd_bind, 0, sizeof g_wd_bind);
	g_wd_fail_logged = 0;
	g_wd_fail_extra = 0;
	g_wd_draw_logged = 0;
	g_wd_draw_dip = 0;
	g_wd_draw_dp = 0;
	g_wd_draw_up = 0;
	g_wd_draw_iup = 0;
	g_wd_draw_flag = 0;
	g_wd_draw_tick = 0;
	g_wd_draw_beat = -1;
	edmw_w12_on_reset();
}

extern "C" int edmw_wd_frame_now(void)
{
	if (!edmw_water_diag())
		return 0;
	if (g_wd_frame < 1 || g_wd_frame > 50)
		return 0;
	return g_wd_frame;
}

extern "C" int edmw_wd_gen_now(void)
{
	return static_cast<int>(g_wd_gen);
}

extern "C" int edmw_wd_frame_raw(void)
{
	if (!edmw_water_diag())
		return 0;
	return g_wd_frame;
}

static void edmw_wd_fail(const char *what, HRESULT hr, void *ra)
{
	char caller[96];
	if (!edmw_water_diag() || hr == D3D_OK)
		return;
	wd_caller(ra, caller, (int)sizeof caller);
	if (g_wd_fail_logged < 50)
	{
		g_wd_fail_logged++;
		edmw_log_always("waterdiag FAIL %s hr=%08X caller=%s\r\n",
			what, static_cast<unsigned>(hr), caller[0] ? caller : "?");
	}
	else
		g_wd_fail_extra++;
}

static void edmw_wd_create(const char *api, unsigned w, unsigned h, unsigned levels,
	unsigned usage, unsigned format, unsigned pool, HRESULT hr, void *ra, int have_hr)
{
	char caller[96];
	if (!edmw_water_diag())
		return;
	wd_caller(ra, caller, (int)sizeof caller);
	if (!have_hr)
		edmw_log_always("waterdiag %s %ux%u lv=%u use=%08X fmt=%u pool=%u caller=%s\r\n",
			api, w, h, levels, usage, format, pool, caller[0] ? caller : "?");
	else
		edmw_log_always("waterdiag %s %ux%u lv=%u use=%08X fmt=%u pool=%u hr=%08X caller=%s%s\r\n",
			api, w, h, levels, usage, format, pool, static_cast<unsigned>(hr),
			caller[0] ? caller : "?", hr == D3D_OK ? "" : " FAIL");
}

/* Render-target and depth-stencil creates only. Logging does not change Usage. */
static void edmw_w12_create(const char *api, unsigned w, unsigned h, unsigned levels,
	unsigned requse, unsigned use, unsigned format, unsigned pool, unsigned ms, HRESULT hr)
{
	const unsigned bits = requse | use;
	if (!edmw_water_diag())
		return;
	if ((bits & (D3DUSAGE_RENDERTARGET | D3DUSAGE_DEPTHSTENCIL)) == 0)
		return;
	edmw_log_always(
		"waterdiag w12create api=%s w=%u h=%u lv=%u fmt=%u pool=%u requse=%08X use=%08X ms=%u hr=%08X\r\n",
		api, w, h, levels, format, pool, requse, use, ms, static_cast<unsigned>(hr));
}

static void edmw_wd_buffer(const char *api, unsigned length, unsigned usage, unsigned fvf_or_fmt, unsigned pool, HRESULT hr, void *ra)
{
	char caller[96];
	if (!edmw_water_diag())
		return;
	wd_caller(ra, caller, (int)sizeof caller);
	edmw_log_always("waterdiag %s len=%u use=%08X fmt=%08X pool=%u hr=%08X caller=%s%s\r\n",
		api, length, usage, fvf_or_fmt, pool, static_cast<unsigned>(hr),
		caller[0] ? caller : "?", hr == D3D_OK ? "" : " FAIL");
}

static void edmw_wd_draw(IDirect3DDevice9 *dev, const char *api, D3DPRIMITIVETYPE type, INT base, UINT min_index,
	UINT num_verts, UINT start, UINT prims, unsigned up_fmt, int have_up_fmt, HRESULT hr, void *ra);
static void edmw_wd_vd_state(IDirect3DDevice9 *dev, unsigned raw, unsigned hr, unsigned passes, const char *caller, unsigned shader);

static void wd_note_bind(unsigned stage, int bound, unsigned w, unsigned h, unsigned fmt, unsigned lv, unsigned pool, void *ra)
{
	WdBind *b;
	if (!edmw_water_diag() || stage >= 8)
		return;
	b = &g_wd_bind[stage];
	b->bound = bound;
	b->w = w;
	b->h = h;
	b->fmt = fmt;
	b->lv = lv;
	b->pool = pool;
	wd_caller(ra, b->caller, (int)sizeof b->caller);
	if (g_wd_frame >= 1 && g_wd_frame <= 50)
	{
		if (g_wd_set_n < 200)
		{
			WdSet *s = &g_wd_sets[g_wd_set_n++];
			s->stage = stage;
			s->w = w;
			s->h = h;
			s->fmt = fmt;
			s->lv = lv;
			lstrcpynA(s->caller, b->caller, (int)sizeof s->caller);
		}
		else
			g_wd_set_drop++;
	}
}

static void wd_water_sets(const char *draw_caller)
{
	int i;
	if (g_wd_frame < 1 || g_wd_frame > 50)
		return;
	edmw_log_always("waterdiag texframe f=%d sets=%d drop=%d draw=%s\r\n",
		g_wd_frame, g_wd_set_n, g_wd_set_drop, draw_caller);
	for (i = 0; i < g_wd_set_n; i++)
	{
		WdSet *s = &g_wd_sets[i];
		edmw_log_always("waterdiag settex f=%d i=%d stage=%u %ux%u lv=%u fmt=%u caller=%s\r\n",
			g_wd_frame, i, s->stage, s->w, s->h, s->lv, s->fmt, s->caller);
	}
	for (i = 0; i < 8; i++)
	{
		WdBind *b = &g_wd_bind[i];
		edmw_log_always("waterdiag bound f=%d stage=%u on=%d %ux%u lv=%u fmt=%u pool=%u caller=%s gen=%u\r\n",
			g_wd_frame, i, b->bound, b->w, b->h, b->lv, b->fmt, b->pool,
			b->caller[0] ? b->caller : "-", g_wd_gen);
	}
}

static void edmw_log_caller(const char *what, unsigned a, unsigned b, unsigned c, void *ra)
{
	if (!g_caller_log)
		return;
	char mod[160];
	edmw_mod_off(ra, mod, sizeof mod);
	if (strcmp(what, "cop1") == 0)
	{
		g_last_cop_val = c;
		lstrcpynA(g_last_cop_ra, mod, sizeof g_last_cop_ra);
	}
	else
	{
		lstrcpynA(g_last_tex_rel, what, sizeof g_last_tex_rel);
		lstrcpynA(g_last_tex_ra, mod, sizeof g_last_tex_ra);
	}
	static int n = 0;
	if (n >= 80)
		return;
	n++;
	unsigned *sp = nullptr;
	__asm__ __volatile__("movl %%esp, %0" : "=r"(sp));
	char stack[320];
	int pos = 0;
	int got = 0;
	if (sp != nullptr)
	{
		for (int i = 0; i < 32 && got < 6; i++)
		{
			unsigned v = sp[i];
			char one[160];
			edmw_mod_off(reinterpret_cast<void *>(static_cast<uintptr_t>(v)), one, sizeof one);
			if (one[0] == 0 || one[0] == '0')
				continue;
			if (strstr(one, "+0x") == nullptr)
				continue;
			pos += wsprintfA(stack + pos, " %s", one);
			got++;
		}
	}
	if (pos == 0)
		stack[0] = 0;
	edmw_log_always("caller %s a=%u b=%u c=%u ra=%s stack%s tid=%lu t=%lu\r\n",
		what, a, b, c, mod, stack, GetCurrentThreadId(), GetTickCount());
}

extern "C" void edmw_note_tex256(unsigned fmt, unsigned levels, unsigned pool, void *ra, const unsigned *sp)
{
	if (!g_caller_log)
		return;
	static int n = 0;
	if (n >= 16)
		return;
	n++;
	char mod[160];
	edmw_mod_off(ra, mod, sizeof mod);
	char stack[480];
	int pos = 0;
	int got = 0;
	stack[0] = 0;
	if (sp != nullptr)
	{
		for (int i = 0; i < 40 && got < 8; i++)
		{
			char one[160];
			edmw_mod_off(reinterpret_cast<void *>(static_cast<uintptr_t>(sp[i])), one, sizeof one);
			if (strstr(one, "+0x") == nullptr)
				continue;
			pos += wsprintfA(stack + pos, " %s", one);
			got++;
		}
	}
	edmw_log_always("caller tex256 fmt=%u lv=%u pool=%u ra=%s stack%s t=%lu\r\n",
		fmt, levels, pool, mod, stack, GetTickCount());
}

static void edmw_d3dtrace(const char *name, unsigned a, unsigned b, unsigned c, unsigned d)
{
	if (!g_caller_log || g_water_frame)
		return;
	static int n = 0;
	if (n >= 4000)
		return;
	n++;
	edmw_log_always("d3d t=%lu tid=%lu %s %u %u %u %08X\r\n",
		GetTickCount(), GetCurrentThreadId(), name, a, b, c, d);
}

extern "C" void edmw_set_water_pale(int on)
{
	g_water_pale = on ? 1 : 0;
}

extern "C" void edmw_set_keep_stage1(int on)
{
	g_keep_stage1 = on ? 1 : 0;
}

extern "C" void edmw_remember_water2(Direct3DTexture8 *tex)
{
	const char *rel;
	if (tex == nullptr)
		return;
	rel = tex->HdRel();
	if (rel == nullptr || strstr(rel, "water2.dds") == nullptr)
		return;
	if (g_water2 == tex)
		return;
	if (g_water2 != nullptr)
		g_water2->Release();
	tex->AddRef();
	g_water2 = tex;
}

// Draw-time picture of the streams and constants. The device may be pure,
// so GetStreamSource is not relied on. Cleared after Reset because DEFAULT
// pool buffers are released.
static UINT g_edmw_vb_stride[4];
static unsigned g_edmw_s2_sets;
static IDirect3DIndexBuffer9 *g_edmw_ib;
static float g_edmw_c[96][4];
static unsigned g_edmw_c25_sets;
// One dynamic buffer for draws whose declaration reads more than one stream.
// It holds a device reference, as do the merged declarations cached per shader.
static IDirect3DVertexBuffer9 *g_edmw_merge_vb = nullptr;
static UINT g_edmw_merge_bytes = 0;
static unsigned g_edmw_merge_decls = 0;
static unsigned g_edmw_merge_ok = 0;
static unsigned g_edmw_merge_abort = 0;

static void edmw_release_merge_vb()
{
	if (g_edmw_merge_vb != nullptr)
	{
		g_edmw_merge_vb->Release();
		g_edmw_merge_vb = nullptr;
		g_edmw_merge_bytes = 0;
	}
}

static DWORD edmw_hidden_refs(DWORD counted)
{
	DWORD n = counted + g_edmw_merge_decls;
	if (g_edmw_merge_vb != nullptr)
		n++;
	return n;
}

struct EdmwSig
{
	unsigned count;
	unsigned prims;
	unsigned char blend, zenable, zwrite, atest, afunc, fog;
	unsigned char has_vs, has_tex, has_s2, cop, aop, ptype, indexed;
	unsigned aref;
};
static EdmwSig g_edmw_sig[24];
static int g_edmw_sig_n;
static unsigned g_edmw_sig_overflow;
static unsigned g_edmw_frame_draws;
static int g_edmw_sig_dumped;
static int g_edmw_detail_logs;

static unsigned edmw_fbits(float f)
{
	unsigned u;
	memcpy(&u, &f, 4);
	return u;
}

static DWORD edmw_rs(IDirect3DDevice9 *dev, D3DRENDERSTATETYPE state)
{
	DWORD v = 0;
	dev->GetRenderState(state, &v);
	return v;
}

static int edmw_rt_is_big(IDirect3DDevice9 *dev)
{
	IDirect3DSurface9 *rt = nullptr;
	int big = 0;
	if (SUCCEEDED(dev->GetRenderTarget(0, &rt)) && rt != nullptr)
	{
		D3DSURFACE_DESC rd;
		if (SUCCEEDED(rt->GetDesc(&rd)))
			big = rd.Width >= 2000;
		rt->Release();
	}
	return big;
}

/* 032aa11 drops the additive sheet: stride 36, source alpha, dest one,
   at least 800 triangles. That blend is the sun-glint layer. The four
   water layers are stride 44 and are not this sheet. wide_refl_fix draws it. */
static int edmw_wide_rt_wash(UINT prims, UINT stride, DWORD blend, DWORD src, DWORD dst)
{
	if (g_wide_refl_fix)
		return 0;
	return blend && stride == 36 && prims >= 800 &&
		src == D3DBLEND_SRCALPHA && dst == D3DBLEND_ONE;
}

static void edmw_dump_vb(IDirect3DVertexBuffer9 *vb, UINT stride, unsigned vtx, char *dst, int cap)
{
	dst[0] = 0;
	if (vb == nullptr)
	{
		lstrcpynA(dst, "null", cap);
		return;
	}
	if (stride == 0)
	{
		lstrcpynA(dst, "stride0", cap);
		return;
	}
	D3DVERTEXBUFFER_DESC vd;
	if (FAILED(vb->GetDesc(&vd)))
	{
		lstrcpynA(dst, "nodesc", cap);
		return;
	}
	UINT n = stride > 24 ? 24 : stride;
	const unsigned long long off64 = static_cast<unsigned long long>(vtx) * stride;
	if (off64 + n > vd.Size)
	{
		wsprintfA(dst, "oob sz=%u", vd.Size);
		return;
	}
	void *p = nullptr;
	const HRESULT hr = vb->Lock(static_cast<UINT>(off64), n, &p, D3DLOCK_READONLY);
	if (FAILED(hr) || p == nullptr)
	{
		wsprintfA(dst, "lock=%08X", static_cast<unsigned>(hr));
		return;
	}
	const BYTE *b = static_cast<const BYTE *>(p);
	int pos = 0;
	for (UINT i = 0; i < n && pos + 3 < cap; i++)
		pos += wsprintfA(dst + pos, "%02X", b[i]);
	vb->Unlock();
}

static void edmw_observe_draw(IDirect3DDevice9 *dev, D3DPRIMITIVETYPE PrimitiveType, UINT PrimitiveCount, int indexed, UINT MinIndex, UINT NumVertices, UINT StartIndex, INT BaseVertex)
{
	if (!edmw_log_diag_on() || g_edmw_sig_dumped || PrimitiveCount == 0 || !edmw_rt_is_big(dev))
		return;

	const DWORD blend = edmw_rs(dev, D3DRS_ALPHABLENDENABLE);
	const DWORD zenable = edmw_rs(dev, D3DRS_ZENABLE);
	const DWORD zwrite = edmw_rs(dev, D3DRS_ZWRITEENABLE);
	const DWORD atest = edmw_rs(dev, D3DRS_ALPHATESTENABLE);
	const DWORD afunc = edmw_rs(dev, D3DRS_ALPHAFUNC);
	const DWORD aref = edmw_rs(dev, D3DRS_ALPHAREF);
	const DWORD fog = edmw_rs(dev, D3DRS_FOGENABLE);
	DWORD cop = 0;
	DWORD aop = 0;
	dev->GetTextureStageState(0, D3DTSS_COLOROP, &cop);
	dev->GetTextureStageState(0, D3DTSS_ALPHAOP, &aop);
	IDirect3DBaseTexture9 *tx = nullptr;
	dev->GetTexture(0, &tx);
	IDirect3DVertexShader9 *vs = nullptr;
	dev->GetVertexShader(&vs);

	EdmwSig cur = {};
	cur.blend = static_cast<unsigned char>(blend & 1u);
	cur.zenable = static_cast<unsigned char>(zenable & 1u);
	cur.zwrite = static_cast<unsigned char>(zwrite & 1u);
	cur.atest = static_cast<unsigned char>(atest & 1u);
	cur.afunc = static_cast<unsigned char>(afunc & 15u);
	cur.fog = static_cast<unsigned char>(fog & 1u);
	cur.has_vs = vs != nullptr;
	cur.has_tex = tx != nullptr;
	cur.has_s2 = g_edmw_vb[2] != nullptr;
	cur.cop = static_cast<unsigned char>(cop & 31u);
	cur.aop = static_cast<unsigned char>(aop & 31u);
	cur.ptype = static_cast<unsigned char>(PrimitiveType & 7u);
	cur.indexed = static_cast<unsigned char>(indexed);
	cur.aref = aref;
	cur.count = 1;
	cur.prims = PrimitiveCount;

	int found = -1;
	for (int i = 0; i < g_edmw_sig_n; i++)
	{
		const EdmwSig &s = g_edmw_sig[i];
		if (s.blend == cur.blend && s.zenable == cur.zenable && s.zwrite == cur.zwrite &&
		    s.atest == cur.atest && s.afunc == cur.afunc && s.fog == cur.fog &&
		    s.has_vs == cur.has_vs && s.has_tex == cur.has_tex && s.has_s2 == cur.has_s2 &&
		    s.cop == cur.cop && s.aop == cur.aop && s.ptype == cur.ptype &&
		    s.indexed == cur.indexed && s.aref == cur.aref)
		{
			found = i;
			break;
		}
	}
	if (found >= 0)
	{
		g_edmw_sig[found].count++;
		if (PrimitiveCount > g_edmw_sig[found].prims)
			g_edmw_sig[found].prims = PrimitiveCount;
	}
	else if (g_edmw_sig_n < 24)
	{
		g_edmw_sig[g_edmw_sig_n++] = cur;
	}
	else
	{
		g_edmw_sig_overflow++;
	}
	g_edmw_frame_draws++;

	if (indexed && PrimitiveCount >= 80 && g_edmw_detail_logs < 4)
	{
		g_edmw_detail_logs++;
		unsigned idx0 = 0, idx1 = 0, idx2 = 0;
		if (g_edmw_ib != nullptr)
		{
			D3DINDEXBUFFER_DESC id;
			if (SUCCEEDED(g_edmw_ib->GetDesc(&id)))
			{
				const UINT ib = (id.Format == D3DFMT_INDEX32) ? 4u : 2u;
				const unsigned long long off64 = static_cast<unsigned long long>(StartIndex) * ib;
				if (off64 + ib * 3ull <= id.Size)
				{
					void *ip = nullptr;
					if (SUCCEEDED(g_edmw_ib->Lock(static_cast<UINT>(off64), ib * 3, &ip, D3DLOCK_READONLY)) && ip != nullptr)
					{
						const BYTE *b = static_cast<const BYTE *>(ip);
						for (int k = 0; k < 3; k++)
						{
							unsigned v;
							if (ib == 4)
								v = *reinterpret_cast<const unsigned *>(b + k * 4);
							else
								v = *reinterpret_cast<const unsigned short *>(b + k * 2);
							if (k == 0)
								idx0 = v;
							else if (k == 1)
								idx1 = v;
							else
								idx2 = v;
						}
						g_edmw_ib->Unlock();
					}
				}
			}
		}
		int vtx = static_cast<int>(idx0) + BaseVertex;
		if (vtx < 0)
			vtx = 0;
		char s0b[80];
		char s2b[80];
		edmw_dump_vb(g_edmw_vb[0], g_edmw_vb_stride[0], static_cast<unsigned>(vtx), s0b, 80);
		edmw_dump_vb(g_edmw_vb[2], g_edmw_vb_stride[2], static_cast<unsigned>(vtx), s2b, 80);
		DWORD pool = 0, usage = 0, sz = 0;
		if (g_edmw_vb[2] != nullptr)
		{
			D3DVERTEXBUFFER_DESC vd;
			if (SUCCEEDED(g_edmw_vb[2]->GetDesc(&vd)))
			{
				pool = vd.Pool;
				usage = vd.Usage;
				sz = vd.Size;
			}
		}
		DWORD addr = 0;
		dev->GetSamplerState(0, D3DSAMP_ADDRESSU, &addr);
		edmw_logf(
			"dip prims=%u base=%d min=%u num=%u start=%u s0=%08X/%u s1=%08X/%u s2=%08X/%u s2n=%u ib=%08X tex=%08X vs=%08X blend=%u z=%u zw=%u atest=%u afunc=%u aref=%u fog=%u cop=%u aop=%u addr=%u idx=%u,%u,%u vtx=%u pool=%u use=%08X sz=%u c0=%08X,%08X,%08X,%08X c25=%08X,%08X,%08X,%08X c26=%08X,%08X,%08X,%08X c25n=%u s0b=%s s2b=%s\r\n",
			PrimitiveCount, BaseVertex, MinIndex, NumVertices, StartIndex,
			static_cast<unsigned>(reinterpret_cast<uintptr_t>(g_edmw_vb[0])), g_edmw_vb_stride[0],
			static_cast<unsigned>(reinterpret_cast<uintptr_t>(g_edmw_vb[1])), g_edmw_vb_stride[1],
			static_cast<unsigned>(reinterpret_cast<uintptr_t>(g_edmw_vb[2])), g_edmw_vb_stride[2],
			g_edmw_s2_sets,
			static_cast<unsigned>(reinterpret_cast<uintptr_t>(g_edmw_ib)),
			static_cast<unsigned>(reinterpret_cast<uintptr_t>(tx)),
			static_cast<unsigned>(reinterpret_cast<uintptr_t>(vs)),
			static_cast<unsigned>(blend), static_cast<unsigned>(zenable), static_cast<unsigned>(zwrite),
			static_cast<unsigned>(atest), static_cast<unsigned>(afunc), static_cast<unsigned>(aref),
			static_cast<unsigned>(fog), static_cast<unsigned>(cop), static_cast<unsigned>(aop),
			static_cast<unsigned>(addr),
			idx0, idx1, idx2, static_cast<unsigned>(vtx),
			static_cast<unsigned>(pool), static_cast<unsigned>(usage), static_cast<unsigned>(sz),
			edmw_fbits(g_edmw_c[0][0]), edmw_fbits(g_edmw_c[0][1]), edmw_fbits(g_edmw_c[0][2]), edmw_fbits(g_edmw_c[0][3]),
			edmw_fbits(g_edmw_c[25][0]), edmw_fbits(g_edmw_c[25][1]), edmw_fbits(g_edmw_c[25][2]), edmw_fbits(g_edmw_c[25][3]),
			edmw_fbits(g_edmw_c[26][0]), edmw_fbits(g_edmw_c[26][1]), edmw_fbits(g_edmw_c[26][2]), edmw_fbits(g_edmw_c[26][3]),
			g_edmw_c25_sets, s0b, s2b);
		if (g_edmw_detail_logs == 1)
		{
			IDirect3DVertexBuffer9 *b0 = nullptr;
			IDirect3DVertexBuffer9 *b1 = nullptr;
			UINT o0 = 0, o1 = 0, st0 = 0, st1 = 0;
			const HRESULT h0 = dev->GetStreamSource(0, &b0, &o0, &st0);
			const HRESULT h1 = dev->GetStreamSource(1, &b1, &o1, &st1);
			edmw_logf("bound h0=%08X s0=%08X/%u/%u h1=%08X s1=%08X/%u/%u expect=%08X\r\n",
				static_cast<unsigned>(h0), static_cast<unsigned>(reinterpret_cast<uintptr_t>(b0)), o0, st0,
				static_cast<unsigned>(h1), static_cast<unsigned>(reinterpret_cast<uintptr_t>(b1)), o1, st1,
				static_cast<unsigned>(reinterpret_cast<uintptr_t>(g_edmw_vb[2])));
			if (b0 != nullptr)
				b0->Release();
			if (b1 != nullptr)
				b1->Release();
		}
		edmw_logf("consts c1=%08X,%08X,%08X,%08X c23=%08X,%08X,%08X,%08X c30=%08X,%08X,%08X,%08X c32=%08X,%08X,%08X,%08X\r\n",
			edmw_fbits(g_edmw_c[1][0]), edmw_fbits(g_edmw_c[1][1]), edmw_fbits(g_edmw_c[1][2]), edmw_fbits(g_edmw_c[1][3]),
			edmw_fbits(g_edmw_c[23][0]), edmw_fbits(g_edmw_c[23][1]), edmw_fbits(g_edmw_c[23][2]), edmw_fbits(g_edmw_c[23][3]),
			edmw_fbits(g_edmw_c[30][0]), edmw_fbits(g_edmw_c[30][1]), edmw_fbits(g_edmw_c[30][2]), edmw_fbits(g_edmw_c[30][3]),
			edmw_fbits(g_edmw_c[32][0]), edmw_fbits(g_edmw_c[32][1]), edmw_fbits(g_edmw_c[32][2]), edmw_fbits(g_edmw_c[32][3]));
		if (g_edmw_detail_logs == 1 && vs != nullptr)
		{
			UINT sz = 0;
			if (SUCCEEDED(vs->GetFunction(nullptr, &sz)) && sz >= 4 && (sz % 4u) == 0)
			{
				DWORD *code = new DWORD[sz / 4];
				UINT n = sz;
				if (SUCCEEDED(vs->GetFunction(code, &n)))
				{
					char dump_dir[MAX_PATH];
					char dump_path[MAX_PATH];
					DWORD dump_n = GetTempPathA(static_cast<DWORD>(sizeof dump_dir), dump_dir);
					HANDLE file = INVALID_HANDLE_VALUE;
					if (dump_n > 0 && dump_n < sizeof dump_dir &&
						wsprintfA(dump_path, "%sedmw_vs_bound.bin", dump_dir) > 0)
						file = CreateFileA(dump_path, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
					if (file != INVALID_HANDLE_VALUE)
					{
						DWORD wrote = 0;
						WriteFile(file, code, n, &wrote, nullptr);
						CloseHandle(file);
					}
					char line[520];
					int pos = wsprintfA(line, "vsfp sz=%u", sz);
					const UINT nd = n / 4;
					for (UINT i = 0; i < nd && i < 16 && pos < 420; i++)
						pos += wsprintfA(line + pos, " %08X", code[i]);
					edmw_logf("%s\r\n", line);
				}
				delete[] code;
			}
		}
	}

	if (tx != nullptr)
		tx->Release();
	if (vs != nullptr)
		vs->Release();
}

static void edmw_dump_sigs()
{
	if (g_edmw_sig_dumped || g_edmw_frame_draws < 40)
	{
		g_edmw_frame_draws = 0;
		g_edmw_sig_n = 0;
		g_edmw_sig_overflow = 0;
		return;
	}
	g_edmw_sig_dumped = 1;
	edmw_logf("sigframe draws=%u kinds=%d overflow=%u merge_ok=%u merge_abort=%u\r\n",
		g_edmw_frame_draws, g_edmw_sig_n, g_edmw_sig_overflow, g_edmw_merge_ok, g_edmw_merge_abort);
	for (int i = 0; i < g_edmw_sig_n; i++)
	{
		const EdmwSig &s = g_edmw_sig[i];
		edmw_logf("sig n=%u prims=%u blend=%u z=%u zw=%u atest=%u afunc=%u aref=%u fog=%u vs=%u tex=%u s2=%u cop=%u aop=%u ptype=%u idx=%u\r\n",
			s.count, s.prims, s.blend, s.zenable, s.zwrite, s.atest, s.afunc, s.aref, s.fog,
			s.has_vs, s.has_tex, s.has_s2, s.cop, s.aop, s.ptype, s.indexed);
	}
}

static void edmw_tex_result(const char *what, HRESULT hr, UINT w, UINT h, UINT levels, DWORD usage, DWORD format, DWORD pool)
{
	if (FAILED(hr))
	{
		if (g_tex_fail < 30)
			edmw_log_always("fail %s hr=%08X %ux%u lv=%u use=%08X fmt=%u pool=%u ra=%p\r\n",
				what, static_cast<unsigned>(hr), w, h, levels, usage, format, pool,
				__builtin_return_address(0));
		g_tex_fail++;
		return;
	}
	g_tex_ok++;
	if (pool == D3DPOOL_DEFAULT)
	{
		static int shown = 0;
		if (shown < 24)
		{
			shown++;
			edmw_logf("tex %s %ux%u lv=%u use=%08X fmt=%u pool=%u\r\n",
				what, w, h, levels, usage, format, pool);
		}
	}
}

struct VertexShaderInfo
{
	IDirect3DVertexShader9 *Shader = nullptr;
	IDirect3DVertexDeclaration9 *Declaration = nullptr;
	IDirect3DVertexDeclaration9 *Merged = nullptr;
	UINT merged_stride[4] = {};
	BYTE d3d9_stream[4] = { 0xFF, 0xFF, 0xFF, 0xFF };
	unsigned code_hash = 0;
	unsigned ofog = 0;
	int v2_usage = -1;
	int v2_index = -1;
	int v2_type = -1;
	int v2_off = -1;
};

static int edmw_vs_arity(unsigned op)
{
	switch (op)
	{
	case 1: case 6: case 7: case 14: case 15: case 16: case 19: case 36: case 37:
		return 2;
	case 2: case 3: case 5: case 8: case 9: case 10: case 11: case 12: case 13:
	case 17: case 20: case 21: case 22: case 23: case 24: case 25:
		return 3;
	case 4: case 18: case 40:
		return 4;
	case 41:
		return 5;
	default:
		return -1;
	}
}

static void edmw_vs_describe(const DWORD *function, unsigned *hash, unsigned *ofog)
{
	unsigned h = 2166136261u;
	unsigned kind = 0;
	unsigned i = 1;
	*hash = 0;
	*ofog = 0;
	if (function == nullptr)
		return;
	h ^= function[0];
	h *= 16777619u;
	for (unsigned guard = 0; guard < 4096 && function[i] != 0x0000FFFFu; guard++)
	{
		const DWORD tok = function[i];
		h ^= tok;
		h *= 16777619u;
		if ((tok & 0xFFFFu) == 0xFFFEu)
		{
			const unsigned n = (tok >> 16) & 0x7FFFu;
			for (unsigned c = 0; c < n && i + 1 + c < 4096; c++)
			{
				h ^= function[i + 1 + c];
				h *= 16777619u;
			}
			i += 1 + n;
			continue;
		}
		const int np = edmw_vs_arity(tok & 0xFFFFu);
		if (np < 1)
			break;
		const DWORD dest = function[i + 1];
		int writes_fog = ((dest >> 28) & 7u) == 4u && (dest & 0x7FFu) == 1u;
		int uses_v2 = 0;
		for (int s = 2; s <= np; s++)
		{
			const DWORD src = function[i + static_cast<unsigned>(s)];
			h ^= src;
			h *= 16777619u;
			if (((src >> 28) & 7u) == 1u && (src & 0x7FFu) == 2u)
				uses_v2 = 1;
		}
		if (writes_fog)
			kind = uses_v2 ? 1u : 2u;
		i += 1u + static_cast<unsigned>(np);
	}
	if (function[i] == 0x0000FFFFu)
	{
		h ^= function[i];
		h *= 16777619u;
	}
	*hash = h;
	*ofog = kind;
}

static const BYTE *edmw_gap_map(DWORD handle)
{
	if ((handle & 0x80000000u) == 0)
		return nullptr;
	VertexShaderInfo *info = reinterpret_cast<VertexShaderInfo *>(handle << 1);
	for (int s = 0; s < 4; s++)
	{
		if (info->d3d9_stream[s] != 0xFF && info->d3d9_stream[s] != static_cast<BYTE>(s))
			return info->d3d9_stream;
	}
	return nullptr;
}

static void edmw_apply_stream_map(IDirect3DDevice9 *dev, const BYTE *map, int restore)
{
	for (int s = 0; s < 4; s++)
	{
		const BYTE dst = map[s];
		if (dst == 0xFF || dst == static_cast<BYTE>(s) || dst >= 4)
			continue;
		if (!restore)
			dev->SetStreamSource(dst, g_edmw_vb[s], 0, g_edmw_vb_stride[s]);
		else
			dev->SetStreamSource(dst, g_edmw_vb[dst], 0, g_edmw_vb_stride[dst]);
	}
}

Direct3DDevice8::Direct3DDevice8(Direct3D8 *d3d, IDirect3DDevice9 *ProxyInterface, DWORD BehaviorFlags, D3DFORMAT ZBufferFormat, BOOL EnableZBufferDiscarding) :
	D3D(d3d), ProxyInterface(ProxyInterface), ZBufferDiscarding(EnableZBufferDiscarding)
{
	ProxyAddressLookupTable = new AddressLookupTable(this);

	const HDC hDC = GetDC(nullptr);
	IsPaletteSupported = (::GetDeviceCaps(hDC, RASTERCAPS) & RC_PALETTE) != 0;
	ReleaseDC(nullptr, hDC);

	IsMixedVertexProcessingDevice = (BehaviorFlags & D3DCREATE_MIXED_VERTEXPROCESSING) != 0;

	CurrentZBufferBitCount = GetDepthStencilBitCount(ZBufferFormat);

	// The default value of D3DRS_POINTSIZE_MIN is 0.0f in D3D8,
	// whereas in D3D9 it is 1.0f, so adjust it as needed
	ProxyInterface->SetRenderState(D3DRS_POINTSIZE_MIN, (DWORD)0.0f);
	// The DEPTHBIAS value of -0.0f works differently than 0.0f
	// Some games require defaulting to -0.0f to work correctly
	const float DepthBias = -0.0f;
	ProxyInterface->SetRenderState(D3DRS_DEPTHBIAS, *(const DWORD *)&DepthBias);
	edmw_preload_water2_file(ProxyInterface);
}
Direct3DDevice8::~Direct3DDevice8()
{
	edmw_logf("device dtor\r\n");
	edmw_drop_water2_file();
	if (g_edmw_device == this)
		g_edmw_device = nullptr;
	delete ProxyAddressLookupTable;
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::QueryInterface(REFIID riid, void **ppvObj)
{
	if (ppvObj == nullptr)
		return E_POINTER;

	if (riid == __uuidof(IDirect3DDevice8) ||
		riid == __uuidof(IUnknown))
	{
		AddRef();
		*ppvObj = static_cast<IDirect3DDevice8 *>(this);

		return S_OK;
	}

	const HRESULT hr = ProxyInterface->QueryInterface(ConvertREFIID(riid), ppvObj);
	if (SUCCEEDED(hr))
		GenericQueryInterface(riid, ppvObj, this);

	return hr;
}
ULONG STDMETHODCALLTYPE Direct3DDevice8::AddRef()
{
	ULONG LastRefCount = ProxyInterface->AddRef();

	// Shaders and state blocks increase ref counter in d3d9 but not in d3d8
	DWORD ExtraRefs = edmw_hidden_refs(VertexShaderAndDeclarationCount + PixelShaderHandles.size() + StateBlockTokens.size());
	if (ExtraRefs <= LastRefCount)
	{
		LastRefCount = LastRefCount - ExtraRefs;
	}

	return LastRefCount;
}

ULONG STDMETHODCALLTYPE Direct3DDevice8::Release()
{
	// Get current value before releasing the device reference
	ULONG LastRefCount = ProxyInterface->AddRef();
	LastRefCount = ProxyInterface->Release();

	// Shaders and StateBlocks are destroyed alongside the device that created them in D3D8 but not in D3D9
	// so we need to Release any remaining shaders or state blocks when the device is released to mirror that behaviour
	DWORD ExtraRefs = edmw_hidden_refs(VertexShaderAndDeclarationCount + PixelShaderHandles.size() + StateBlockTokens.size());
	if (ExtraRefs <= LastRefCount)
	{
		LastRefCount = LastRefCount - ExtraRefs;
		if (LastRefCount == 1)
		{
			// Release shaders and state blocks when only one reference is left.
			// The merge buffer holds a device reference too; drop it with them
			// so DirectDraw can take exclusive mode when this device dies.
			ReleaseShadersAndStateBlocks();
			edmw_release_merge_vb();
		}
	}

	// Release device reference
	const ULONG visible = LastRefCount;
	LastRefCount = ProxyInterface->Release();

	static int release_logs = 0;
	if (release_logs < 8)
	{
		edmw_logf("device release vis=%lu extra=%lu d3d9=%lu\r\n", visible, ExtraRefs, LastRefCount);
		release_logs++;
	}

	if (LastRefCount == 0)
		delete this;

	return LastRefCount;
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::TestCooperativeLevel()
{
	return ProxyInterface->TestCooperativeLevel();
}
UINT STDMETHODCALLTYPE Direct3DDevice8::GetAvailableTextureMem()
{
	const UINT mem = ProxyInterface->GetAvailableTextureMem();
	if (edmw_water_diag())
	{
		static int nmem = 0;
		static unsigned ngen = 0;
		if (ngen != g_wd_gen)
		{
			ngen = g_wd_gen;
			nmem = 0;
		}
		if (nmem < 8)
		{
			nmem++;
			edmw_log_always("waterdiag mem GetAvailableTextureMem raw=%u n=%d\r\n",
				mem, nmem);
		}
	}
	if (g_caller_log)
	{
		static int n = 0;
		if (n < 24)
		{
			n++;
			edmw_log_always("texmem %u t=%lu\r\n", mem, GetTickCount());
		}
	}
	return mem;
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::ResourceManagerDiscardBytes(DWORD Bytes)
{
	UNREFERENCED_PARAMETER(Bytes);

	return ProxyInterface->EvictManagedResources();
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::GetDirect3D(IDirect3D8 **ppD3D8)
{
	if (ppD3D8 == nullptr)
		return D3DERR_INVALIDCALL;

	D3D->AddRef();
	*ppD3D8 = D3D;

	return D3D_OK;
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::GetDeviceCaps(D3DCAPS8 *pCaps)
{
	if (pCaps == nullptr)
		return D3DERR_INVALIDCALL;

	D3DCAPS9 DeviceCaps;

	const HRESULT hr = ProxyInterface->GetDeviceCaps(&DeviceCaps);
	if (FAILED(hr))
		return hr;

	ConvertCaps(DeviceCaps, *pCaps);
	if (edmw_water_diag())
		edmw_log_always("waterdiag caps dev hr=%08X maxtex=%ux%u aspect=%u vol=%u texcaps=%08X repeat=%u prim=%u\r\n",
			static_cast<unsigned>(hr),
			static_cast<unsigned>(pCaps->MaxTextureWidth),
			static_cast<unsigned>(pCaps->MaxTextureHeight),
			static_cast<unsigned>(pCaps->MaxTextureAspectRatio),
			static_cast<unsigned>(pCaps->MaxVolumeExtent),
			static_cast<unsigned>(pCaps->TextureCaps),
			static_cast<unsigned>(pCaps->MaxTextureRepeat),
			static_cast<unsigned>(pCaps->MaxPrimitiveCount));
	static int caps_logged = 0;
	if (!caps_logged)
	{
		caps_logged = 1;
		edmw_log_always("caps blendstages=%u op=%08X bump=%u bumpl=%u\r\n",
			static_cast<unsigned>(pCaps->MaxTextureBlendStages),
			static_cast<unsigned>(pCaps->TextureOpCaps),
			(pCaps->TextureOpCaps & 0x00200000u) ? 1u : 0u,
			(pCaps->TextureOpCaps & 0x00400000u) ? 1u : 0u);
		if (edmw_select_on())
			edmw_log_always("select caps op=%08X blendcurrent=%u bump=%u stages=%u simtex=%u\r\n",
				static_cast<unsigned>(pCaps->TextureOpCaps),
				(pCaps->TextureOpCaps & 0x00008000u) ? 1u : 0u,
				(pCaps->TextureOpCaps & 0x00200000u) ? 1u : 0u,
				static_cast<unsigned>(pCaps->MaxTextureBlendStages),
				static_cast<unsigned>(pCaps->MaxSimultaneousTextures));
	}

	return D3D_OK;
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::GetDisplayMode(D3DDISPLAYMODE *pMode)
{
	return ProxyInterface->GetDisplayMode(0, pMode);
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::GetCreationParameters(D3DDEVICE_CREATION_PARAMETERS *pParameters)
{
	return ProxyInterface->GetCreationParameters(pParameters);
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::SetCursorProperties(UINT XHotSpot, UINT YHotSpot, IDirect3DSurface8 *pCursorBitmap)
{
	if (pCursorBitmap == nullptr)
		return D3DERR_INVALIDCALL;

	auto pCursorBitmapImpl = static_cast<Direct3DSurface8 *>(pCursorBitmap);
	return ProxyInterface->SetCursorProperties(XHotSpot, YHotSpot, pCursorBitmapImpl->GetProxyInterface());
}
void STDMETHODCALLTYPE Direct3DDevice8::SetCursorPosition(UINT XScreenSpace, UINT YScreenSpace, DWORD Flags)
{
	ProxyInterface->SetCursorPosition(XScreenSpace, YScreenSpace, Flags);
}
BOOL STDMETHODCALLTYPE Direct3DDevice8::ShowCursor(BOOL bShow)
{
	return ProxyInterface->ShowCursor(bShow);
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::CreateAdditionalSwapChain(D3DPRESENT_PARAMETERS8 *pPresentationParameters, IDirect3DSwapChain8 **ppSwapChain)
{
#ifndef D3D8TO9NOLOG
	LOG << "Redirecting '" << "IDirect3DDevice8::CreateAdditionalSwapChain" << "(" << this << ", " << pPresentationParameters << ", " << ppSwapChain << ")' ..." << std::endl;
#endif

	if (pPresentationParameters == nullptr || ppSwapChain == nullptr)
		return D3DERR_INVALIDCALL;

	*ppSwapChain = nullptr;

	D3DPRESENT_PARAMETERS PresentParams;
	ConvertPresentParameters(*pPresentationParameters, PresentParams);
	{
		D3DDEVICE_CREATION_PARAMETERS cp = {};
		ProxyInterface->GetCreationParameters(&cp);
		edmw_apply_msaa(D3D->GetProxyInterface(), cp.AdapterOrdinal, cp.DeviceType, &PresentParams);
	}

	IDirect3DSwapChain9 *SwapChainInterface = nullptr;

	const HRESULT hr = ProxyInterface->CreateAdditionalSwapChain(&PresentParams, &SwapChainInterface);
	if (FAILED(hr))
		return hr;

	*ppSwapChain = ProxyAddressLookupTable->FindAddress<Direct3DSwapChain8>(SwapChainInterface);

	return D3D_OK;
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::Reset(D3DPRESENT_PARAMETERS8 *pPresentationParameters)
{
#ifndef D3D8TO9NOLOG
	LOG << "Redirecting '" << "IDirect3DDevice8::Reset" << "(" << this << ", " << pPresentationParameters << ")' ..." << std::endl;
#endif

	if (pPresentationParameters == nullptr)
		return D3DERR_INVALIDCALL;

	CurrentZBiasRenderState = 0;

	const HRESULT deviceState = ProxyInterface->TestCooperativeLevel();

	if (deviceState == D3DERR_DEVICENOTRESET) {
		while (!StateBlockTokens.empty())
		{
			DWORD Token = *StateBlockTokens.begin();
			DeleteStateBlock(Token);
		}
	}

	D3DPRESENT_PARAMETERS PresentParams;
	ConvertPresentParameters(*pPresentationParameters, PresentParams);
	edmw_borderless(PresentParams.hDeviceWindow, &PresentParams);

	// DEFAULT pool buffers do not survive Reset.
	edmw_release_merge_vb();
	edmw_drop_water2_file();
	edmw_hd_lose_default();
	{
		D3DDEVICE_CREATION_PARAMETERS cp = {};
		ProxyInterface->GetCreationParameters(&cp);
		edmw_apply_msaa(D3D->GetProxyInterface(), cp.AdapterOrdinal, cp.DeviceType, &PresentParams);
		// The saved refresh is 75. The spare display is 60 Hz and rejects 75,
		// which makes Reset return NOTAVAILABLE. Use the desktop rate for any
		// fullscreen reset on that display. The registry value is unchanged.
		if (!PresentParams.Windowed && edmw_spare_display())
		{
			D3DDISPLAYMODE desktop = {};
			if (SUCCEEDED(D3D->GetProxyInterface()->GetAdapterDisplayMode(cp.AdapterOrdinal, &desktop)) &&
				desktop.RefreshRate >= 30 &&
				PresentParams.FullScreen_RefreshRateInHz != desktop.RefreshRate &&
				PresentParams.FullScreen_RefreshRateInHz != 0)
				PresentParams.FullScreen_RefreshRateInHz = desktop.RefreshRate;
		}
	}
	HRESULT hr = D3DERR_INVALIDCALL;
	bool skipped = false;
	if (!PresentParams.Windowed && edmw_spare_display())
	{
		const HRESULT coop = ProxyInterface->TestCooperativeLevel();
		D3DDISPLAYMODE cur = {};
		if (coop == D3D_OK &&
			SUCCEEDED(ProxyInterface->GetDisplayMode(0, &cur)) &&
			cur.Width == PresentParams.BackBufferWidth &&
			cur.Height == PresentParams.BackBufferHeight)
		{
			// CreateDevice already opened this size. Reset to it again is
			// rejected on the spare display and leaves the device unrestorable.
			hr = D3D_OK;
			skipped = true;
			edmw_unhook_engine_modes();
			edmw_log_always("present Reset skipped, already %ux%u fmt=%u\r\n",
				cur.Width, cur.Height, static_cast<unsigned>(cur.Format));
		}
	}
	if (!skipped)
		hr = ProxyInterface->Reset(&PresentParams);
	if (!skipped && FAILED(hr) && !PresentParams.Windowed && edmw_spare_display())
	{
		D3DDEVICE_CREATION_PARAMETERS cp = {};
		ProxyInterface->GetCreationParameters(&cp);
		D3DDISPLAYMODE desktop = {};
		if (SUCCEEDED(D3D->GetProxyInterface()->GetAdapterDisplayMode(cp.AdapterOrdinal, &desktop)))
		{
			if (desktop.RefreshRate >= 30)
				PresentParams.FullScreen_RefreshRateInHz = desktop.RefreshRate;
			if (desktop.Format != D3DFMT_UNKNOWN)
				PresentParams.BackBufferFormat = desktop.Format;
			hr = ProxyInterface->Reset(&PresentParams);
			edmw_log_always("present Reset retry fmt=%u rate=%u hr=%08X\r\n",
				static_cast<unsigned>(PresentParams.BackBufferFormat),
				PresentParams.FullScreen_RefreshRateInHz, static_cast<unsigned>(hr));
			if (FAILED(hr))
			{
				// DISCARD cannot keep a lockable backbuffer. That pair is INVALIDCALL.
				PresentParams.SwapEffect = D3DSWAPEFFECT_DISCARD;
				PresentParams.Flags &= ~D3DPRESENTFLAG_LOCKABLE_BACKBUFFER;
				PresentParams.MultiSampleType = D3DMULTISAMPLE_NONE;
				PresentParams.MultiSampleQuality = 0;
				PresentParams.PresentationInterval = D3DPRESENT_INTERVAL_ONE;
				if (PresentParams.EnableAutoDepthStencil)
					PresentParams.AutoDepthStencilFormat = D3DFMT_D24S8;
				hr = ProxyInterface->Reset(&PresentParams);
				edmw_log_always("present Reset retry2 discard depth=%u hr=%08X\r\n",
					static_cast<unsigned>(PresentParams.AutoDepthStencilFormat), static_cast<unsigned>(hr));
			}
		}
	}
	if (FAILED(hr) && edmw_spare_display())
	{
		const HRESULT coop = ProxyInterface->TestCooperativeLevel();
		D3DDISPLAYMODE cur = {};
		const bool shown = SUCCEEDED(ProxyInterface->GetDisplayMode(0, &cur));
		edmw_log_always("present Reset coop=%08X shown=%u %ux%u fmt=%u\r\n",
			static_cast<unsigned>(coop), shown ? 1u : 0u, cur.Width, cur.Height, static_cast<unsigned>(cur.Format));
		if (coop == D3D_OK && shown &&
			cur.Width == pPresentationParameters->BackBufferWidth &&
			cur.Height == pPresentationParameters->BackBufferHeight)
			hr = D3D_OK;
	}

	if (edmw_objlog_on())
		edmw_objlog_line("menu reset hr=%08X %ux%u windowed=%u\r\n",
			static_cast<unsigned>(hr),
			pPresentationParameters->BackBufferWidth,
			pPresentationParameters->BackBufferHeight,
			pPresentationParameters->Windowed);
	if (edmw_water_diag())
	{
		edmw_water_diag_reset_counts();
		edmw_log_always("waterdiag Reset %ux%u fmt=%u depth=%u auto=%u sentfmt=%u sentdepth=%u hr=%08X%s\r\n",
			pPresentationParameters->BackBufferWidth, pPresentationParameters->BackBufferHeight,
			static_cast<unsigned>(pPresentationParameters->BackBufferFormat),
			static_cast<unsigned>(pPresentationParameters->AutoDepthStencilFormat),
			pPresentationParameters->EnableAutoDepthStencil ? 1u : 0u,
			static_cast<unsigned>(PresentParams.BackBufferFormat),
			static_cast<unsigned>(PresentParams.AutoDepthStencilFormat),
			static_cast<unsigned>(hr), hr == D3D_OK ? "" : " FAIL");
	}
	edmw_log_always("present Reset share=0 windowed=%u refresh=%u sent=%u interval=%08X d3d9_interval=%08X %ux%u format=%u sentfmt=%u count=%u samples=%u swap=%u flags=%08X behavior=%08X hr=%08X\r\n",
		pPresentationParameters->Windowed, pPresentationParameters->FullScreen_RefreshRateInHz,
		PresentParams.FullScreen_RefreshRateInHz,
		pPresentationParameters->FullScreen_PresentationInterval, PresentParams.PresentationInterval, pPresentationParameters->BackBufferWidth,
		pPresentationParameters->BackBufferHeight, pPresentationParameters->BackBufferFormat,
		static_cast<unsigned>(PresentParams.BackBufferFormat),
		pPresentationParameters->BackBufferCount, pPresentationParameters->MultiSampleType,
		pPresentationParameters->SwapEffect, pPresentationParameters->Flags, 0u, static_cast<unsigned>(hr));

	if (SUCCEEDED(hr))
	{
		D3DDISPLAYMODE dispMode = {};
		if (SUCCEEDED(ProxyInterface->GetDisplayMode(0, &dispMode)))
		{
			edmw_log_always("present display %ux%u refresh=%u format=%u count=%u swap=%u\r\n",
				dispMode.Width, dispMode.Height, dispMode.RefreshRate, dispMode.Format,
				PresentParams.BackBufferCount, PresentParams.SwapEffect);
		}
		g_after_reset = 1;
		ForgiveSecondBegin = true;
		BeginsSinceReset = 0;
		for (int i = 0; i < 4; i++)
		{
			g_edmw_vb[i] = nullptr;
			g_edmw_vb_stride[i] = 0;
		}
		g_edmw_ib = nullptr;
		// The default value of D3DRS_POINTSIZE_MIN is 0.0f in D3D8,
		// whereas in D3D9 it is 1.0f, so adjust it as needed
		ProxyInterface->SetRenderState(D3DRS_POINTSIZE_MIN, (DWORD) 0.0f);
		// The DEPTHBIAS value of -0.0f works differently than 0.0f
		// Some games require defaulting to -0.0f to work correctly
		float DepthBias = -0.0f;
		ProxyInterface->SetRenderState(D3DRS_DEPTHBIAS, *(DWORD*)&DepthBias);
		edmw_preload_water2_file(ProxyInterface);
		edmw_objlog_mark_reset();
	}

	return hr;
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::Present(const RECT *pSourceRect, const RECT *pDestRect, HWND hDestWindowOverride, const RGNDATA *pDirtyRegion)
{
	UNREFERENCED_PARAMETER(pDirtyRegion);
	edmw_hd_tick_memory();
	edmw_borderless_tick();

	static int present_logs = 0;
	if (present_logs < 2)
	{
		edmw_logf("present frame\r\n");
		present_logs++;
	}
	edmw_dump_sigs();
	if (edmw_water_diag())
	{
		g_wd_frame++;
		g_wd_set_n = 0;
		g_wd_set_drop = 0;
	}
	return ProxyInterface->Present(pSourceRect, pDestRect, hDestWindowOverride, nullptr);
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::GetBackBuffer(UINT iBackBuffer, D3DBACKBUFFER_TYPE Type, IDirect3DSurface8 **ppBackBuffer)
{
	if (ppBackBuffer == nullptr)
		return D3DERR_INVALIDCALL;

	*ppBackBuffer = nullptr;

	IDirect3DSurface9 *SurfaceInterface = nullptr;

	const HRESULT hr = ProxyInterface->GetBackBuffer(0, iBackBuffer, Type, &SurfaceInterface);
	if (FAILED(hr))
		return hr;

	*ppBackBuffer = ProxyAddressLookupTable->FindAddress<Direct3DSurface8>(SurfaceInterface);

	return D3D_OK;
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::GetRasterStatus(D3DRASTER_STATUS *pRasterStatus)
{
	return ProxyInterface->GetRasterStatus(0, pRasterStatus);
}
void STDMETHODCALLTYPE Direct3DDevice8::SetGammaRamp(DWORD Flags, const D3DGAMMARAMP *pRamp)
{
	ProxyInterface->SetGammaRamp(0, Flags, pRamp);
}
void STDMETHODCALLTYPE Direct3DDevice8::GetGammaRamp(D3DGAMMARAMP *pRamp)
{
	ProxyInterface->GetGammaRamp(0, pRamp);
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::CreateTexture(UINT Width, UINT Height, UINT Levels, DWORD Usage, D3DFORMAT Format, D3DPOOL Pool, IDirect3DTexture8 **ppTexture)
{
	void *const tex_ra = __builtin_return_address(0);
	edmw_d3dtrace("CreateTexture", Width, Height, static_cast<unsigned>(Format), Pool);
	if (edmw_water_diag())
		edmw_wd_create("d3d8 CreateTexture", Width, Height, Levels, Usage,
			static_cast<unsigned>(Format), static_cast<unsigned>(Pool), D3D_OK, tex_ra, 0);
	if (Width == 256 && Height == 256 && (Format == 25 || Format == 60))
	{
		static int nmem = 0;
		if (g_caller_log && nmem < 8)
		{
			nmem++;
			edmw_log_always("tex256mem fmt=%u mem=%u t=%lu\r\n",
				static_cast<unsigned>(Format), ProxyInterface->GetAvailableTextureMem(), GetTickCount());
		}
	}
	if (ppTexture == nullptr)
		return D3DERR_INVALIDCALL;

	if (Format == D3DFMT_UNKNOWN)
	{
		static int unknown_logs = 0;
		if (unknown_logs < 8)
		{
			unknown_logs++;
			edmw_logf("fail tex unknown %ux%u lv=%u use=%08X pool=%u\r\n",
				Width, Height, Levels, Usage, Pool);
		}
		edmw_wd_create("d3d8 CreateTexture unknown", Width, Height, Levels, Usage,
			static_cast<unsigned>(Format), static_cast<unsigned>(Pool), D3DERR_INVALIDCALL, tex_ra, 1);
		return D3DERR_INVALIDCALL;
	}

	*ppTexture = nullptr;

	const DWORD requested = Usage;

	// D3D9 only allows D3DUSAGE_RENDERTARGET and D3DUSAGE_DYNAMIC when Levels is 1.
	// A mip chain (Levels == 0 or Levels > 1) must keep the caller's usage or CreateTexture fails
	// and the game stores a null texture.
	if (Pool == D3DPOOL_DEFAULT && Levels == 1)
	{
		D3DDEVICE_CREATION_PARAMETERS CreationParams;
		ProxyInterface->GetCreationParameters(&CreationParams);

		if ((Usage & D3DUSAGE_DYNAMIC) == 0 &&
			SUCCEEDED(D3D->GetProxyInterface()->CheckDeviceFormat(CreationParams.AdapterOrdinal, CreationParams.DeviceType, D3DFMT_X8R8G8B8, D3DUSAGE_RENDERTARGET, D3DRTYPE_TEXTURE, Format)))
		{
			Usage |= D3DUSAGE_RENDERTARGET;
		}
		else if (Usage != D3DUSAGE_DEPTHSTENCIL)
		{
			Usage |= D3DUSAGE_DYNAMIC;
		}
	}

	IDirect3DTexture9 *TextureInterface = nullptr;

	HRESULT hr = ProxyInterface->CreateTexture(Width, Height, Levels, Usage, Format, Pool, &TextureInterface, nullptr);
	edmw_wd_create("d3d9 CreateTexture", Width, Height, Levels, Usage,
		static_cast<unsigned>(Format), static_cast<unsigned>(Pool), hr, tex_ra, 1);
	edmw_w12_create("CreateTexture", Width, Height, Levels, requested, Usage,
		static_cast<unsigned>(Format), static_cast<unsigned>(Pool), 0, hr);
	if (FAILED(hr) && Usage != requested)
	{
		Usage = requested;
		hr = ProxyInterface->CreateTexture(Width, Height, Levels, Usage, Format, Pool, &TextureInterface, nullptr);
		edmw_wd_create("d3d9 CreateTexture retry", Width, Height, Levels, Usage,
			static_cast<unsigned>(Format), static_cast<unsigned>(Pool), hr, tex_ra, 1);
		edmw_w12_create("CreateTextureRetry", Width, Height, Levels, requested, Usage,
			static_cast<unsigned>(Format), static_cast<unsigned>(Pool), 0, hr);
	}
	edmw_tex_result("tex", hr, Width, Height, Levels, Usage, Format, Pool);
	if (Width == 256 && Height == 256)
	{
		static int shown256 = 0;
		if (shown256 < 12)
		{
			shown256++;
			edmw_logf("tex256 hr=%08X lv=%u use=%08X fmt=%u pool=%u\r\n",
				static_cast<unsigned>(hr), Levels, Usage, Format, Pool);
		}
	}
	if (FAILED(hr))
		return hr;

	Direct3DTexture8 *wrapped = ProxyAddressLookupTable->FindAddress<Direct3DTexture8>(TextureInterface);
	wrapped->NoteCreated(Width, Height, Usage, Format, Levels, Pool);
	*ppTexture = wrapped;

	return D3D_OK;
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::CreateVolumeTexture(UINT Width, UINT Height, UINT Depth, UINT Levels, DWORD Usage, D3DFORMAT Format, D3DPOOL Pool, IDirect3DVolumeTexture8 **ppVolumeTexture)
{
	if (ppVolumeTexture == nullptr)
		return D3DERR_INVALIDCALL;

	if (Format == D3DFMT_UNKNOWN)
		return D3DERR_INVALIDCALL;

	*ppVolumeTexture = nullptr;

	IDirect3DVolumeTexture9 *TextureInterface = nullptr;

	const HRESULT hr = ProxyInterface->CreateVolumeTexture(Width, Height, Depth, Levels, Usage, Format, Pool, &TextureInterface, nullptr);
	if (FAILED(hr))
		return hr;

	*ppVolumeTexture = ProxyAddressLookupTable->FindAddress<Direct3DVolumeTexture8>(TextureInterface);

	return D3D_OK;
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::CreateCubeTexture(UINT EdgeLength, UINT Levels, DWORD Usage, D3DFORMAT Format, D3DPOOL Pool, IDirect3DCubeTexture8 **ppCubeTexture)
{
	if (ppCubeTexture == nullptr)
		return D3DERR_INVALIDCALL;

	if (Format == D3DFMT_UNKNOWN)
		return D3DERR_INVALIDCALL;

	*ppCubeTexture = nullptr;

	IDirect3DCubeTexture9 *TextureInterface = nullptr;

	const HRESULT hr = ProxyInterface->CreateCubeTexture(EdgeLength, Levels, Usage, Format, Pool, &TextureInterface, nullptr);
	if (FAILED(hr))
		return hr;

	*ppCubeTexture = ProxyAddressLookupTable->FindAddress<Direct3DCubeTexture8>(TextureInterface);

	return D3D_OK;
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::CreateVertexBuffer(UINT Length, DWORD Usage, DWORD FVF, D3DPOOL Pool, IDirect3DVertexBuffer8 **ppVertexBuffer)
{
	void *const vb_ra = __builtin_return_address(0);
	if (ppVertexBuffer == nullptr)
		return D3DERR_INVALIDCALL;

	*ppVertexBuffer = nullptr;

	IDirect3DVertexBuffer9 *BufferInterface = nullptr;

	const HRESULT hr = ProxyInterface->CreateVertexBuffer(Length, Usage, FVF, Pool, &BufferInterface, nullptr);
	edmw_wd_buffer("CreateVertexBuffer", Length, Usage, FVF, static_cast<unsigned>(Pool), hr, vb_ra);
	if (FAILED(hr))
	{
		edmw_tex_result("vb", hr, Length, FVF, 0, Usage, 0, Pool);
		return hr;
	}

	*ppVertexBuffer = ProxyAddressLookupTable->FindAddress<Direct3DVertexBuffer8>(BufferInterface);

	return D3D_OK;
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::CreateIndexBuffer(UINT Length, DWORD Usage, D3DFORMAT Format, D3DPOOL Pool, IDirect3DIndexBuffer8 **ppIndexBuffer)
{
	void *const ib_ra = __builtin_return_address(0);
	if (ppIndexBuffer == nullptr)
		return D3DERR_INVALIDCALL;

	*ppIndexBuffer = nullptr;

	IDirect3DIndexBuffer9 *BufferInterface = nullptr;

	const HRESULT hr = ProxyInterface->CreateIndexBuffer(Length, Usage, Format, Pool, &BufferInterface, nullptr);
	edmw_wd_buffer("CreateIndexBuffer", Length, Usage, static_cast<unsigned>(Format), static_cast<unsigned>(Pool), hr, ib_ra);
	if (FAILED(hr))
	{
		edmw_tex_result("ib", hr, Length, Format, 0, Usage, Format, Pool);
		return hr;
	}

	*ppIndexBuffer = ProxyAddressLookupTable->FindAddress<Direct3DIndexBuffer8>(BufferInterface);

	return D3D_OK;
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::CreateRenderTarget(UINT Width, UINT Height, D3DFORMAT Format, D3DMULTISAMPLE_TYPE MultiSample, BOOL Lockable, IDirect3DSurface8 **ppSurface)
{
	void *const rt_ra = __builtin_return_address(0);
	if (edmw_water_diag())
		edmw_wd_create("d3d8 CreateRenderTarget", Width, Height, 1, Lockable ? 1u : 0u,
			static_cast<unsigned>(Format), static_cast<unsigned>(MultiSample), D3D_OK, rt_ra, 0);
	if (ppSurface == nullptr)
		return D3DERR_INVALIDCALL;

	if (Format == D3DFMT_UNKNOWN)
		return D3DERR_INVALIDCALL;

	*ppSurface = nullptr;

	IDirect3DSurface9 *SurfaceInterface = nullptr;

	const HRESULT hr = ProxyInterface->CreateRenderTarget(Width, Height, Format, MultiSample, 0, Lockable, &SurfaceInterface, nullptr);
	edmw_wd_create("d3d9 CreateRenderTarget", Width, Height, 1, Lockable ? 1u : 0u,
		static_cast<unsigned>(Format), static_cast<unsigned>(MultiSample), hr, rt_ra, 1);
	edmw_w12_create("CreateRenderTarget", Width, Height, 1, D3DUSAGE_RENDERTARGET, D3DUSAGE_RENDERTARGET,
		static_cast<unsigned>(Format), 0, static_cast<unsigned>(MultiSample), hr);
	if (FAILED(hr))
	{
		edmw_tex_result("rt", hr, Width, Height, MultiSample, Lockable, Format, 0);
		return hr;
	}

	*ppSurface = ProxyAddressLookupTable->FindAddress<Direct3DSurface8>(SurfaceInterface);

	return D3D_OK;
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::CreateDepthStencilSurface(UINT Width, UINT Height, D3DFORMAT Format, D3DMULTISAMPLE_TYPE MultiSample, IDirect3DSurface8 **ppSurface)
{
	void *const ds_ra = __builtin_return_address(0);
	if (edmw_water_diag())
		edmw_wd_create("d3d8 CreateDepthStencil", Width, Height, 1, 0,
			static_cast<unsigned>(Format), static_cast<unsigned>(MultiSample), D3D_OK, ds_ra, 0);
	if (ppSurface == nullptr)
		return D3DERR_INVALIDCALL;

	if (Format == D3DFMT_UNKNOWN)
		return D3DERR_INVALIDCALL;

	*ppSurface = nullptr;

	IDirect3DSurface9 *SurfaceInterface = nullptr;

	const HRESULT hr = ProxyInterface->CreateDepthStencilSurface(Width, Height, Format, MultiSample, 0, ZBufferDiscarding, &SurfaceInterface, nullptr);
	edmw_wd_create("d3d9 CreateDepthStencil", Width, Height, 1, ZBufferDiscarding ? 1u : 0u,
		static_cast<unsigned>(Format), static_cast<unsigned>(MultiSample), hr, ds_ra, 1);
	edmw_w12_create("CreateDepthStencil", Width, Height, 1, D3DUSAGE_DEPTHSTENCIL, D3DUSAGE_DEPTHSTENCIL,
		static_cast<unsigned>(Format), 0, static_cast<unsigned>(MultiSample), hr);
	if (FAILED(hr))
	{
		edmw_tex_result("ds", hr, Width, Height, MultiSample, 0, Format, 0);
		return hr;
	}

	*ppSurface = ProxyAddressLookupTable->FindAddress<Direct3DSurface8>(SurfaceInterface);

	return D3D_OK;
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::CreateImageSurface(UINT Width, UINT Height, D3DFORMAT Format, IDirect3DSurface8 **ppSurface)
{
#ifndef D3D8TO9NOLOG
	LOG << "Redirecting '" << "IDirect3DDevice8::CreateImageSurface" << "(" << this << ", " << Width << ", " << Height << ", " << Format << ", " << ppSurface << ")' ..." << std::endl;
#endif

	if (ppSurface == nullptr)
		return D3DERR_INVALIDCALL;

	// Only 'CreateImageSurface' clears the content of ppSurface before checking if Format is equal to D3DFMT_UNKNOWN.
	*ppSurface = nullptr;

	if (Format == D3DFMT_UNKNOWN)
		return D3DERR_INVALIDCALL;

	IDirect3DSurface9 *SurfaceInterface = nullptr;

	const HRESULT hr = ProxyInterface->CreateOffscreenPlainSurface(Width, Height, Format, D3DPOOL_SYSTEMMEM, &SurfaceInterface, nullptr);

	if (FAILED(hr) && FAILED(ProxyInterface->CreateOffscreenPlainSurface(Width, Height, Format, D3DPOOL_SCRATCH, &SurfaceInterface, nullptr)))
	{
#ifndef D3D8TO9NOLOG
		LOG << "> 'IDirect3DDevice9::CreateOffscreenPlainSurface' failed with error code " << std::hex << hr << std::dec << "!" << std::endl;
#endif
		return hr;
	}

	*ppSurface = ProxyAddressLookupTable->FindAddress<Direct3DSurface8>(SurfaceInterface);

	return D3D_OK;
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::CopyRects(IDirect3DSurface8 *pSourceSurface, const RECT *pSourceRectsArray, UINT cRects, IDirect3DSurface8 *pDestinationSurface, const POINT *pDestPointsArray)
{
	if (pSourceSurface == nullptr || pDestinationSurface == nullptr || pSourceSurface == pDestinationSurface)
		return D3DERR_INVALIDCALL;

	auto pSourceSurfaceImpl = static_cast<Direct3DSurface8 *>(pSourceSurface);
	auto pDestinationSurfaceImpl = static_cast<Direct3DSurface8 *>(pDestinationSurface);

	D3DSURFACE_DESC SourceDesc, DestinationDesc;
	pSourceSurfaceImpl->GetProxyInterface()->GetDesc(&SourceDesc);
	pDestinationSurfaceImpl->GetProxyInterface()->GetDesc(&DestinationDesc);

	if (SourceDesc.Format != DestinationDesc.Format)
		return D3DERR_INVALIDCALL;

	if (GetDepthStencilBitCount(SourceDesc.Format) != 0)
		return D3DERR_INVALIDCALL;

	HRESULT hr = D3DERR_INVALIDCALL;

	if (cRects == 0)
		cRects  = 1;

	for (UINT i = 0; i < cRects; i++)
	{
		RECT SourceRect, DestinationRect;

		if (pSourceRectsArray != nullptr)
		{
			SourceRect = pSourceRectsArray[i];
		}
		else
		{
			SourceRect.left = 0;
			SourceRect.right = SourceDesc.Width;
			SourceRect.top = 0;
			SourceRect.bottom = SourceDesc.Height;
		}

		if (pDestPointsArray != nullptr)
		{
			DestinationRect.left = pDestPointsArray[i].x;
			DestinationRect.right = DestinationRect.left + (SourceRect.right - SourceRect.left);
			DestinationRect.top = pDestPointsArray[i].y;
			DestinationRect.bottom = DestinationRect.top + (SourceRect.bottom - SourceRect.top);
		}
		else
		{
			DestinationRect = SourceRect;
		}

		if (SourceDesc.Pool == D3DPOOL_MANAGED || DestinationDesc.Pool != D3DPOOL_DEFAULT)
		{
			UINT bpp = 0;
			switch (SourceDesc.Format)
			{
			case D3DFMT_A8R8G8B8:
			case D3DFMT_X8R8G8B8:
			case D3DFMT_A8B8G8R8:
			case D3DFMT_X8B8G8R8:
			case D3DFMT_A2R10G10B10:
			case D3DFMT_G16R16:
				bpp = 4;
				break;
			case D3DFMT_R5G6B5:
			case D3DFMT_X1R5G5B5:
			case D3DFMT_A1R5G5B5:
			case D3DFMT_A4R4G4B4:
			case D3DFMT_A8L8:
				bpp = 2;
				break;
			case D3DFMT_A8:
			case D3DFMT_L8:
			case D3DFMT_P8:
				bpp = 1;
				break;
			default:
				bpp = 0;
				break;
			}
			UINT blockBytes = 0;
			if (SourceDesc.Format == D3DFMT_DXT1)
				blockBytes = 8;
			else if (SourceDesc.Format == D3DFMT_DXT2 || SourceDesc.Format == D3DFMT_DXT3 ||
				SourceDesc.Format == D3DFMT_DXT4 || SourceDesc.Format == D3DFMT_DXT5)
				blockBytes = 16;
			hr = D3DERR_INVALIDCALL;
			if (blockBytes != 0)
			{
				// DXT surfaces store 4x4 blocks. A 1x1 or 2x2 mip is still one block.
				const UINT srcBlocksW = (SourceDesc.Width + 3u) / 4u;
				const UINT srcBlocksH = (SourceDesc.Height + 3u) / 4u;
				const UINT dstBlocksW = (DestinationDesc.Width + 3u) / 4u;
				const UINT dstBlocksH = (DestinationDesc.Height + 3u) / 4u;
				const UINT bx = static_cast<UINT>(SourceRect.left) / 4u;
				const UINT by = static_cast<UINT>(SourceRect.top) / 4u;
				UINT bw = (static_cast<UINT>(SourceRect.right - SourceRect.left) + 3u) / 4u;
				UINT bh = (static_cast<UINT>(SourceRect.bottom - SourceRect.top) + 3u) / 4u;
				if (bw == 0)
					bw = 1;
				if (bh == 0)
					bh = 1;
				const UINT dbx = static_cast<UINT>(DestinationRect.left) / 4u;
				const UINT dby = static_cast<UINT>(DestinationRect.top) / 4u;
				const int aligned = ((SourceRect.left | SourceRect.top | DestinationRect.left | DestinationRect.top) & 3) == 0;
				if (aligned && bx + bw <= srcBlocksW && by + bh <= srcBlocksH && dbx + bw <= dstBlocksW && dby + bh <= dstBlocksH)
				{
					D3DLOCKED_RECT src_lock = {};
					D3DLOCKED_RECT dst_lock = {};
					const HRESULT src_hr = pSourceSurfaceImpl->GetProxyInterface()->LockRect(&src_lock, nullptr, D3DLOCK_READONLY);
					if (SUCCEEDED(src_hr) && src_lock.pBits != nullptr)
					{
						const HRESULT dst_hr = pDestinationSurfaceImpl->GetProxyInterface()->LockRect(&dst_lock, nullptr, 0);
						if (SUCCEEDED(dst_hr) && dst_lock.pBits != nullptr)
						{
							const UINT rowBytes = bw * blockBytes;
							for (UINT row = 0; row < bh; row++)
							{
								const BYTE *src = static_cast<const BYTE *>(src_lock.pBits) + (by + row) * static_cast<UINT>(src_lock.Pitch) + bx * blockBytes;
								BYTE *dst = static_cast<BYTE *>(dst_lock.pBits) + (dby + row) * static_cast<UINT>(dst_lock.Pitch) + dbx * blockBytes;
								memcpy(dst, src, rowBytes);
							}
							hr = D3D_OK;
							static int oklog = 0;
							if (oklog < 8)
							{
								oklog++;
								edmw_logf("copyrects dxt ok fmt=%u %ux%u blocks=%ux%u\r\n",
									static_cast<unsigned>(SourceDesc.Format), SourceDesc.Width, SourceDesc.Height, bw, bh);
							}
						}
						if (SUCCEEDED(dst_hr))
							pDestinationSurfaceImpl->GetProxyInterface()->UnlockRect();
						pSourceSurfaceImpl->GetProxyInterface()->UnlockRect();
					}
				}
			}
			if (bpp != 0)
			{
				D3DLOCKED_RECT src_lock = {};
				D3DLOCKED_RECT dst_lock = {};
				HRESULT lock_hr = pSourceSurfaceImpl->GetProxyInterface()->LockRect(&src_lock, &SourceRect, D3DLOCK_READONLY);
				if (SUCCEEDED(lock_hr))
				{
					lock_hr = pDestinationSurfaceImpl->GetProxyInterface()->LockRect(&dst_lock, &DestinationRect, 0);
					if (SUCCEEDED(lock_hr))
					{
						const UINT rows = static_cast<UINT>(SourceRect.bottom - SourceRect.top);
						const UINT bytes = static_cast<UINT>(SourceRect.right - SourceRect.left) * bpp;
						for (UINT row = 0; row < rows; row++)
						{
							memcpy(static_cast<BYTE *>(dst_lock.pBits) + row * dst_lock.Pitch,
								static_cast<const BYTE *>(src_lock.pBits) + row * src_lock.Pitch, bytes);
						}
						pDestinationSurfaceImpl->GetProxyInterface()->UnlockRect();
						hr = D3D_OK;
					}
					pSourceSurfaceImpl->GetProxyInterface()->UnlockRect();
				}
			}
			if (SUCCEEDED(hr))
			{
				edmw_prof_add_copy();
				void *pContainer = nullptr;
				if (SUCCEEDED(pDestinationSurfaceImpl->GetContainer(IID_IDirect3DTexture9, &pContainer)) && pContainer)
				{
					IDirect3DTexture9 *pTexture = (IDirect3DTexture9 *)pContainer;
					pTexture->AddDirtyRect(&DestinationRect);
					pTexture->Release();
				}
			}
		}
		else if (SourceDesc.Pool == D3DPOOL_DEFAULT)
		{
			hr = ProxyInterface->StretchRect(pSourceSurfaceImpl->GetProxyInterface(), &SourceRect, pDestinationSurfaceImpl->GetProxyInterface(), &DestinationRect, D3DTEXF_NONE);
		}
		else if (SourceDesc.Pool == D3DPOOL_SYSTEMMEM)
		{
			const POINT pt = { DestinationRect.left, DestinationRect.top };

			hr = ProxyInterface->UpdateSurface(pSourceSurfaceImpl->GetProxyInterface(), &SourceRect, pDestinationSurfaceImpl->GetProxyInterface(), &pt);
		}

		if (FAILED(hr))
		{
#ifndef D3D8TO9NOLOG
			LOG << "Failed to translate 'IDirect3DDevice8::CopyRects' call from '[" << SourceDesc.Width << "x" << SourceDesc.Height << ", " << SourceDesc.Format << ", " << SourceDesc.MultiSampleType << ", " << SourceDesc.Usage << ", " << SourceDesc.Pool << "]' to '[" << DestinationDesc.Width << "x" << DestinationDesc.Height << ", " << DestinationDesc.Format << ", " << DestinationDesc.MultiSampleType << ", " << DestinationDesc.Usage << ", " << DestinationDesc.Pool << "]'!" << std::endl;
#endif
			break;
		}
		void *copied = nullptr;
		if (SUCCEEDED(pDestinationSurfaceImpl->GetProxyInterface()->GetContainer(IID_IDirect3DTexture9, &copied)) && copied)
		{
			IDirect3DTexture9 *copiedTex = static_cast<IDirect3DTexture9 *>(copied);
			Direct3DTexture8 *owner = ProxyAddressLookupTable->FindAddress<Direct3DTexture8>(copiedTex);
			// Any copy replaces pixels. Keeping the previous HD image here
			// paints that file over a random map's new ground. The drawn
			// texture keeps HD only when nothing has copied over it.
			if (owner)
				owner->InvalidateHd();
			copiedTex->Release();
		}
	}

	return hr;
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::UpdateTexture(IDirect3DBaseTexture8 *pSourceTexture, IDirect3DBaseTexture8 *pDestinationTexture)
{
	if (pSourceTexture == nullptr || pDestinationTexture == nullptr || pSourceTexture->GetType() != pDestinationTexture->GetType())
		return D3DERR_INVALIDCALL;

	IDirect3DBaseTexture9 *SourceBaseTextureInterface, *DestinationBaseTextureInterface;

	switch (pSourceTexture->GetType())
	{
	case D3DRTYPE_TEXTURE:
		SourceBaseTextureInterface = static_cast<Direct3DTexture8 *>(pSourceTexture)->GetProxyInterface();
		DestinationBaseTextureInterface = static_cast<Direct3DTexture8 *>(pDestinationTexture)->GetProxyInterface();
		static_cast<Direct3DTexture8 *>(pDestinationTexture)->AdoptMatch(static_cast<Direct3DTexture8 *>(pSourceTexture));
		break;
	case D3DRTYPE_VOLUMETEXTURE:
		SourceBaseTextureInterface = static_cast<Direct3DVolumeTexture8 *>(pSourceTexture)->GetProxyInterface();
		DestinationBaseTextureInterface = static_cast<Direct3DVolumeTexture8 *>(pDestinationTexture)->GetProxyInterface();
		break;
	case D3DRTYPE_CUBETEXTURE:
		SourceBaseTextureInterface = static_cast<Direct3DCubeTexture8 *>(pSourceTexture)->GetProxyInterface();
		DestinationBaseTextureInterface = static_cast<Direct3DCubeTexture8 *>(pDestinationTexture)->GetProxyInterface();
		break;
	default:
		return D3DERR_INVALIDCALL;
	}

	return ProxyInterface->UpdateTexture(SourceBaseTextureInterface, DestinationBaseTextureInterface);
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::GetFrontBuffer(IDirect3DSurface8 *pDestSurface)
{
	if (pDestSurface == nullptr)
		return D3DERR_INVALIDCALL;

	auto pDestSurfaceImpl = static_cast<Direct3DSurface8 *>(pDestSurface);
	return ProxyInterface->GetFrontBufferData(0, pDestSurfaceImpl->GetProxyInterface());
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::SetRenderTarget(IDirect3DSurface8 *pRenderTarget, IDirect3DSurface8 *pNewZStencil)
{
	HRESULT hr;

	if (pRenderTarget != nullptr)
	{
		auto pRenderTargetImpl = static_cast<Direct3DSurface8 *>(pRenderTarget);
		IDirect3DSurface9 *target9 = pRenderTargetImpl->GetProxyInterface();
		IDirect3DTexture9 *container = nullptr;
		if (target9 && SUCCEEDED(target9->GetContainer(__uuidof(IDirect3DTexture9), reinterpret_cast<void **>(&container))) && container)
		{
			Direct3DTexture8 *owner = ProxyAddressLookupTable->FindAddress<Direct3DTexture8>(container);
			if (owner)
				owner->Forbid();
			container->Release();
		}
		hr = ProxyInterface->SetRenderTarget(0, target9);
		edmw_wd_fail("SetRenderTarget", hr, __builtin_return_address(0));
		edmw_w12_setsurf("setrt", target9, hr);
		if (FAILED(hr))
			return hr;
	}

	if (pNewZStencil != nullptr)
	{
		auto pNewZStencilImpl = static_cast<Direct3DSurface8 *>(pNewZStencil);
		hr = ProxyInterface->SetDepthStencilSurface(pNewZStencilImpl->GetProxyInterface());
		edmw_wd_fail("SetDepthStencil", hr, __builtin_return_address(0));
		edmw_w12_setsurf("setds", pNewZStencilImpl->GetProxyInterface(), hr);
		if (FAILED(hr))
			return hr;

		D3DSURFACE_DESC8 Desc = {};
		pNewZStencilImpl->GetDesc(&Desc);

		CurrentZBufferBitCount = GetDepthStencilBitCount(Desc.Format);

		ProxyInterface->SetRenderState(D3DRS_DEPTHBIAS, CalcDepthBias(CurrentZBiasRenderState, CurrentZBufferBitCount));
	}
	else
	{
		hr = ProxyInterface->SetDepthStencilSurface(nullptr);
		edmw_w12_setsurf("setds", nullptr, hr);
	}

	return D3D_OK;
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::GetRenderTarget(IDirect3DSurface8 **ppRenderTarget)
{
	if (ppRenderTarget == nullptr)
		return D3DERR_INVALIDCALL;

	IDirect3DSurface9 *SurfaceInterface = nullptr;

	const HRESULT hr = ProxyInterface->GetRenderTarget(0, &SurfaceInterface);
	if (FAILED(hr))
		return hr;

	*ppRenderTarget = ProxyAddressLookupTable->FindAddress<Direct3DSurface8>(SurfaceInterface);

	return D3D_OK;
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::GetDepthStencilSurface(IDirect3DSurface8 **ppZStencilSurface)
{
	if (ppZStencilSurface == nullptr)
		return D3DERR_INVALIDCALL;

	IDirect3DSurface9 *SurfaceInterface = nullptr;

	const HRESULT hr = ProxyInterface->GetDepthStencilSurface(&SurfaceInterface);
	if (FAILED(hr))
		return hr;

	*ppZStencilSurface = ProxyAddressLookupTable->FindAddress<Direct3DSurface8>(SurfaceInterface);

	return D3D_OK;
}

/* Distance fog is DX8Rasterizer::SetFog (device state 28) plus the color
   and range states. Fog of war is a separate technique and is not this
   state. Values are the ones SetRenderState already received. No D3D Get*. */
static DWORD g_fog_en = 0, g_fog_color = 0, g_fog_start_bits = 0, g_fog_end_bits = 0;
static DWORD g_fog_table = 0, g_fog_density = 0, g_fog_range = 0, g_fog_vmode = 0;
static int g_fog_en_set = 0, g_fog_color_set = 0, g_fog_start_set = 0, g_fog_end_set = 0;
static int g_fog_table_set = 0, g_fog_density_set = 0, g_fog_range_set = 0, g_fog_vmode_set = 0;
static DWORD g_clear_color = 0;
static int g_clear_set = 0;
static unsigned g_fog_draws_on = 0, g_fog_draws_off = 0;
static int g_off_rs_logs = 0;
static int g_off_clear_logs = 0;
static int g_off_arm = 0;
static int g_off_stable = 0;
static int g_off_done = 0;
static int g_off_capture = 0;
static int g_off_draw_logs = 0;
static int g_off_minx = 100000;
static int g_off_projected = 0;
static unsigned g_off_draws = 0;
static unsigned g_off_left = 0;
static unsigned g_off_best_prims = 0;
static int g_off_best_x = 100000;
static char g_off_best_s0[96];
static char g_off_best_scr[80];
static int g_nofog_changes = 0;
static int g_nofog_arm = 0;
static int g_nofog_capture = 0;
static int g_nofog_done = 0;
static int g_nofog_stable = 0;
static int g_nofog_top = 0;
static int g_hor_y = 100000;
static unsigned g_hor_prims = 0;
static char g_hor_s0[80];
static char g_hor_world[64];
static char g_hor_screen[64];

static const char *edmw_nofog_u(int set, DWORD value, char *buf, int cap)
{
	if (!set)
	{
		lstrcpynA(buf, "unavailable", cap);
		return buf;
	}
	wsprintfA(buf, "%u", value);
	return buf;
}

static const char *edmw_nofog_hex(int set, DWORD value, char *buf, int cap)
{
	if (!set)
	{
		lstrcpynA(buf, "unavailable", cap);
		return buf;
	}
	wsprintfA(buf, "%08X", value);
	return buf;
}

static void edmw_offmap_rs(void)
{
	char en[16], color[16], table[16], range[16], vmode[16];
	float start = 0.f, end = 0.f;
	if (!edmw_offmap_log() || g_off_rs_logs >= 8)
		return;
	g_off_rs_logs++;
	if (g_fog_start_set)
		memcpy(&start, &g_fog_start_bits, 4);
	if (g_fog_end_set)
		memcpy(&end, &g_fog_end_bits, 4);
	edmw_log_always("offmap rs en=%s color=%s start=%.2f end=%.2f table=%s range=%s vmode=%s density_set=%d\r\n",
		edmw_nofog_u(g_fog_en_set, g_fog_en, en, 16),
		edmw_nofog_hex(g_fog_color_set, g_fog_color, color, 16),
		g_fog_start_set ? start : 0.f,
		g_fog_end_set ? end : 0.f,
		edmw_nofog_u(g_fog_table_set, g_fog_table, table, 16),
		edmw_nofog_u(g_fog_range_set, g_fog_range, range, 16),
		edmw_nofog_u(g_fog_vmode_set, g_fog_vmode, vmode, 16),
		g_fog_density_set);
}

static void edmw_nofog_note_rs(DWORD state, DWORD value)
{
	int changed = 0;
	char en[16], color[16], table[16], range[16], vmode[16];
	float start = 0.f, end = 0.f;
	switch (state)
	{
	case D3DRS_FOGENABLE:
		changed = !g_fog_en_set || g_fog_en != value;
		g_fog_en = value;
		g_fog_en_set = 1;
		break;
	case D3DRS_FOGCOLOR:
		changed = !g_fog_color_set || g_fog_color != value;
		g_fog_color = value;
		g_fog_color_set = 1;
		break;
	case D3DRS_FOGSTART:
		changed = !g_fog_start_set || g_fog_start_bits != value;
		g_fog_start_bits = value;
		g_fog_start_set = 1;
		break;
	case D3DRS_FOGEND:
		changed = !g_fog_end_set || g_fog_end_bits != value;
		g_fog_end_bits = value;
		g_fog_end_set = 1;
		break;
	case D3DRS_FOGTABLEMODE:
		g_fog_table = value;
		g_fog_table_set = 1;
		edmw_offmap_rs();
		return;
	case D3DRS_FOGDENSITY:
		g_fog_density = value;
		g_fog_density_set = 1;
		edmw_offmap_rs();
		return;
	case D3DRS_RANGEFOGENABLE:
		g_fog_range = value;
		g_fog_range_set = 1;
		edmw_offmap_rs();
		return;
	case D3DRS_FOGVERTEXMODE:
		g_fog_vmode = value;
		g_fog_vmode_set = 1;
		edmw_offmap_rs();
		return;
	default:
		return;
	}
	edmw_offmap_rs();
	if (!edmw_nofog_on() || !changed || g_nofog_done || g_nofog_changes >= 16)
		return;
	{
		float pan_now = *reinterpret_cast<volatile float *>(static_cast<uintptr_t>(0x0099FB60));
		if (pan_now < 0.90f || pan_now > 1.50f)
			return;
	}
	g_nofog_changes++;
	if (g_fog_start_set)
		memcpy(&start, &g_fog_start_bits, 4);
	if (g_fog_end_set)
		memcpy(&end, &g_fog_end_bits, 4);
	edmw_log_always("nofog rs en=%s color=%s start=%.2f end=%.2f start_set=%d end_set=%d table=%s range=%s vmode=%s\r\n",
		edmw_nofog_u(g_fog_en_set, g_fog_en, en, 16),
		edmw_nofog_hex(g_fog_color_set, g_fog_color, color, 16),
		g_fog_start_set ? start : 0.f,
		g_fog_end_set ? end : 0.f,
		g_fog_start_set, g_fog_end_set,
		edmw_nofog_u(g_fog_table_set, g_fog_table, table, 16),
		edmw_nofog_u(g_fog_range_set, g_fog_range, range, 16),
		edmw_nofog_u(g_fog_vmode_set, g_fog_vmode, vmode, 16));
}

static void edmw_nofog_begin_frame(void)
{
	g_nofog_capture = 0;
	g_nofog_top = 0;
	g_fog_draws_on = 0;
	g_fog_draws_off = 0;
	g_hor_y = 100000;
	g_hor_prims = 0;
	lstrcpynA(g_hor_s0, "unavailable", 80);
	lstrcpynA(g_hor_world, "unavailable", 64);
	lstrcpynA(g_hor_screen, "unavailable", 64);
	if (!edmw_nofog_on() || g_nofog_done || !g_nofog_arm)
		return;
	g_nofog_capture = 1;
}

static void edmw_nofog_end_frame(void);
static void edmw_nofog_count_draw(UINT prims, int indexed, UINT base, UINT min_index, UINT num_verts, UINT stride);
static void edmw_offmap_begin(void);
static void edmw_offmap_end(void);
static void edmw_offmap_draw(UINT prims, int indexed, UINT base, UINT min_index, UINT num_verts, UINT stride, void *ra, DWORD shader);
static void edmw_farwater_begin(void);
static void edmw_farwater_end(void);
static void edmw_farwater_note(UINT prims, UINT stride);

/* Copies of the matrices and viewport the game submitted. sea_log uses them
   to put a draw on the screen. No D3D Get*. */
static D3DMATRIX g_xf_world = {};
static D3DMATRIX g_xf_view = {};
static D3DMATRIX g_xf_proj = {};
static int g_xf_world_set = 0;
static int g_xf_view_set = 0;
static int g_xf_proj_set = 0;
static DWORD g_vp_x = 0, g_vp_y = 0, g_vp_w = 3840, g_vp_h = 2160;
static float g_vp_minz = 0.f, g_vp_maxz = 1.f;
static int g_vp_set = 0;
static DWORD g_w12_rs[256];
static unsigned char g_w12_rs_set[256];
static D3DMATRIX g_w12_tex[4];
static int g_w12_tex_set[4];
static int g_w12_scene = 0;
static int g_w12_saw_water = 0;
static int g_wd12_layer = -1;

static void edmw_w12_on_reset(void)
{
	memset(g_w12_rs_set, 0, sizeof g_w12_rs_set);
	memset(g_w12_tex_set, 0, sizeof g_w12_tex_set);
	g_w12_scene = 0;
	g_w12_saw_water = 0;
	g_wd12_layer = -1;
}

static void edmw_w12_setsurf(const char *which, IDirect3DSurface9 *surf, HRESULT hr)
{
	unsigned w = 0, h = 0, fmt = 0, ms = 0;
	if (!edmw_water_diag() || !g_w12_scene || g_w12_saw_water || which == nullptr)
		return;
	if (surf != nullptr)
	{
		D3DSURFACE_DESC desc;
		if (SUCCEEDED(surf->GetDesc(&desc)))
		{
			w = desc.Width;
			h = desc.Height;
			fmt = static_cast<unsigned>(desc.Format);
			ms = static_cast<unsigned>(desc.MultiSampleType);
		}
	}
	edmw_log_always("waterdiag w12 %s ptr=%08X w=%u h=%u fmt=%u ms=%u hr=%08X\r\n",
		which, static_cast<unsigned>(reinterpret_cast<uintptr_t>(surf)), w, h, fmt, ms,
		static_cast<unsigned>(hr));
}

extern "C" void edmw_wd12_enter(int id)
{
	if (id >= 0 && id <= 3)
		g_wd12_layer = id;
}

extern "C" void edmw_wd12_leave(int id)
{
	(void)id;
	g_wd12_layer = -1;
}

static DWORD g_zfunc = 4;
static int g_zfunc_set = 0;

/* Menu frames are the ones with no display-DLL draw. Boot keeps two.
   After the first world frame, the next eight are the leave-match path.
   No D3D Get*. */
struct EdmwMenuSlot {
	unsigned prims, stride, shader;
	unsigned fog_en, fog_color, blend, src, dst, zfunc;
	unsigned cop0, cop1, aop0;
	unsigned min0, mag0, mip0, min1, mag1, mip1;
	unsigned w0, h0, w1, h1;
	unsigned vpx, vpy, vpw, vph;
	int fog_set, blend_set, z_set, xf;
	int indexed;
	char caller[64];
	char s0[40];
	char s1[24];
	char over[8];
};
static EdmwMenuSlot g_menu_slot[12];
static int g_menu_n = 0;
static int g_menu_world = 0;
static int g_menu_seen_world = 0;
static int g_menu_boot = 0;
static int g_menu_after = 0;
static int g_menu_arm = 0;
static int g_menu_texn = 0;

static void edmw_menu_texname(int stage, char *name, int cap, unsigned *w, unsigned *h)
{
	Direct3DTexture8 *tex;
	const char *rel;
	lstrcpynA(name, "-", cap);
	*w = 0;
	*h = 0;
	if (stage < 0 || stage > 3)
		return;
	tex = g_stage8[stage];
	if (tex == nullptr)
		return;
	*w = tex->CreatedW();
	*h = tex->CreatedH();
	rel = tex->HdRel();
	if (rel != nullptr && rel[0] != 0)
		lstrcpynA(name, rel, cap);
	else
		lstrcpynA(name, "noname", cap);
}

struct EdmwLife
{
	char kind[12];
	char rel[48];
	unsigned d8, d9, w, h, fmt, pool, stage, stale;
};
static EdmwLife g_life[160];
static int g_life_n = 0;
static int g_life_dumps = 0;

extern "C" void edmw_tex_unbind(Direct3DTexture8 *tex)
{
	int i;
	if (tex == nullptr)
		return;
	for (i = 0; i < 4; i++)
		if (g_stage8[i] == tex)
			g_stage8[i] = nullptr;
	if (g_water2 == tex)
		g_water2 = nullptr;
}

extern "C" void edmw_tex_life_rec(const char *kind, void *d8, void *d9,
	unsigned w, unsigned h, unsigned fmt, unsigned pool, const char *rel,
	unsigned stage, unsigned stale)
{
	EdmwLife *r;
	if (!edmw_tex_life() || !g_menu_seen_world)
		return;
	if (kind != nullptr && lstrcmpA(kind, "set") == 0 && g_menu_world)
		return;
	if (g_life_n >= 160)
	{
		memmove(&g_life[0], &g_life[1], sizeof(g_life[0]) * 159);
		g_life_n = 159;
	}
	r = &g_life[g_life_n++];
	memset(r, 0, sizeof *r);
	lstrcpynA(r->kind, kind != nullptr ? kind : "-", 12);
	lstrcpynA(r->rel, (rel != nullptr && rel[0] != 0) ? rel : "-", 48);
	r->d8 = static_cast<unsigned>(reinterpret_cast<uintptr_t>(d8));
	r->d9 = static_cast<unsigned>(reinterpret_cast<uintptr_t>(d9));
	r->w = w;
	r->h = h;
	r->fmt = fmt;
	r->pool = pool;
	r->stage = stage;
	r->stale = stale;
}

static void edmw_tex_life_dump(const char *tag)
{
	int i;
	if (!edmw_tex_life() || !edmw_objlog_on() || g_life_dumps >= 24 || g_life_n == 0)
		return;
	g_life_dumps++;
	edmw_objlog_line("texlife dump tag=%s n=%d\r\n", tag, g_life_n);
	for (i = 0; i < g_life_n; i++)
	{
		EdmwLife *r = &g_life[i];
		edmw_objlog_line("texlife %s d8=%08X d9=%08X %ux%u fmt=%u pool=%u stage=%u stale=%u hd=%s\r\n",
			r->kind, r->d8, r->d9, r->w, r->h, r->fmt, r->pool, r->stage, r->stale, r->rel);
	}
	g_life_n = 0;
}

static void edmw_menu_begin(void)
{
	g_menu_n = 0;
	g_menu_world = 0;
}

static unsigned edmw_fow_off(void *ra);

static void edmw_menu_note(UINT prims, UINT stride, int indexed, void *ra, DWORD shader)
{
	char caller[96];
	EdmwMenuSlot *s;
	unsigned off;
	if (!edmw_objlog_on())
		return;
	edmw_mod_off(ra, caller, (int)sizeof caller);
	/* Terrain, water, and units live in this band. The menu globe does not,
	   so a globe draw must not hide the button draws. */
	off = edmw_fow_off(ra);
	if (off >= 0x10000u && off < 0x25000u)
	{
		g_menu_world = 1;
		return;
	}
	if (g_menu_world || g_menu_n >= 12)
		return;
	s = &g_menu_slot[g_menu_n++];
	memset(s, 0, sizeof *s);
	s->prims = prims;
	s->stride = stride;
	s->shader = shader;
	s->indexed = indexed;
	s->fog_set = g_fog_en_set;
	s->fog_en = g_fog_en_set ? g_fog_en : 0;
	s->fog_color = g_fog_color_set ? g_fog_color : 0;
	s->blend_set = g_fw_blend_set;
	s->blend = g_fw_blend;
	s->src = g_fw_src_set ? g_fw_src : 0;
	s->dst = g_fw_dst_set ? g_fw_dst : 0;
	s->z_set = g_zfunc_set;
	s->zfunc = g_zfunc;
	s->cop0 = (g_tss_set[0] & 1u) ? g_tss_cop[0] : 0;
	s->cop1 = (g_tss_set[1] & 1u) ? g_tss_cop[1] : 0;
	s->aop0 = (g_tss_set[0] & 8u) ? g_tss_aop[0] : 0;
	s->min0 = g_fw_min[0];
	s->mag0 = g_fw_mag[0];
	s->mip0 = g_fw_mip[0];
	s->min1 = g_fw_min[1];
	s->mag1 = g_fw_mag[1];
	s->mip1 = g_fw_mip[1];
	s->vpx = g_vp_x;
	s->vpy = g_vp_y;
	s->vpw = g_vp_w;
	s->vph = g_vp_h;
	s->xf = (g_xf_world_set ? 1 : 0) | (g_xf_view_set ? 2 : 0) | (g_xf_proj_set ? 4 : 0);
	lstrcpynA(s->caller, caller[0] ? caller : "-", 64);
	lstrcpynA(s->over, "-", 8);
	edmw_menu_texname(0, s->s0, 40, &s->w0, &s->h0);
	edmw_menu_texname(1, s->s1, 24, &s->w1, &s->h1);
}

static void edmw_menu_override(const char *over)
{
	if (g_menu_world || g_menu_n <= 0 || over == nullptr)
		return;
	lstrcpynA(g_menu_slot[g_menu_n - 1].over, over, 8);
}

static void edmw_menu_end(void)
{
	const char *tag;
	float ex, pan;
	int i;
	if (!edmw_objlog_on())
		return;
	if (g_menu_world)
	{
		g_menu_seen_world = 1;
		g_menu_arm = 12;
		return;
	}
	if (g_menu_n == 0)
		return;
	if (!g_menu_seen_world)
	{
		if (g_menu_boot >= 2)
			return;
		g_menu_boot++;
		tag = "boot";
	}
	else
	{
		if (g_menu_arm > 0)
			g_menu_arm--;
		if (g_menu_after >= 24)
			return;
		g_menu_after++;
		tag = "after";
		edmw_tex_life_dump(tag);
	}
	ex = *reinterpret_cast<volatile float *>(static_cast<uintptr_t>(0x0099FB34));
	pan = *reinterpret_cast<volatile float *>(static_cast<uintptr_t>(0x0099FB60));
	edmw_objlog_line("menu frame tag=%s n=%d draws=%d eye=%.1f pan=%.3f fog=%d:%u:%08X vp=%u,%u %ux%u scissor=none\r\n",
		tag, !g_menu_seen_world ? g_menu_boot : g_menu_after, g_menu_n, ex, pan,
		g_menu_slot[0].fog_set, g_menu_slot[0].fog_en, g_menu_slot[0].fog_color,
		g_menu_slot[0].vpx, g_menu_slot[0].vpy, g_menu_slot[0].vpw, g_menu_slot[0].vph);
	for (i = 0; i < g_menu_n; i++)
	{
		EdmwMenuSlot *s = &g_menu_slot[i];
		edmw_objlog_line(
			"menu draw i=%d prims=%u idx=%d stride=%u sh=%08X fog=%d:%u:%08X blend=%d:%u/%u/%u z=%d:%u cop=%u/%u aop=%u filt=%u,%u,%u/%u,%u,%u tex0=%s %ux%u tex1=%s %ux%u xf=%d vp=%u,%u %ux%u over=%s ra=%s\r\n",
			i, s->prims, s->indexed, s->stride, s->shader,
			s->fog_set, s->fog_en, s->fog_color,
			s->blend_set, s->blend, s->src, s->dst,
			s->z_set, s->zfunc, s->cop0, s->cop1, s->aop0,
			s->min0, s->mag0, s->mip0, s->min1, s->mag1, s->mip1,
			s->s0, s->w0, s->h0, s->s1, s->w1, s->h1,
			s->xf, s->vpx, s->vpy, s->vpw, s->vph, s->over, s->caller);
	}
}

static void edmw_menu_settex(DWORD stage, IDirect3DBaseTexture8 *pTexture, void *ra)
{
	char caller[96];
	char name[48];
	unsigned w = 0, h = 0;
	if (!edmw_objlog_on() || g_menu_arm <= 0 || g_menu_texn >= 30)
		return;
	if (pTexture != nullptr && pTexture->GetType() == D3DRTYPE_TEXTURE)
	{
		Direct3DTexture8 *tex = static_cast<Direct3DTexture8 *>(pTexture);
		const char *rel = tex->HdRel();
		w = tex->CreatedW();
		h = tex->CreatedH();
		lstrcpynA(name, (rel != nullptr && rel[0] != 0) ? rel : "noname", 48);
	}
	else
		lstrcpynA(name, "null", 48);
	edmw_mod_off(ra, caller, (int)sizeof caller);
	g_menu_texn++;
	edmw_objlog_line("menu tex n=%d stage=%u name=%s %ux%u ra=%s\r\n",
		g_menu_texn, stage, name, w, h, caller[0] ? caller : "-");
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::BeginScene()
{
	edmw_menu_begin();
	edmw_farwater_begin();
	edmw_nofog_begin_frame();
	edmw_offmap_begin();
	g_w12_scene = 1;
	g_w12_saw_water = 0;
	HRESULT hr = ProxyInterface->BeginScene();
	static int begin_logs = 0;
	if (begin_logs < 4 || g_after_reset)
	{
		edmw_logf("beginscene hr=%08X n=%d tex_ok=%d tex_fail=%d\r\n",
			static_cast<unsigned>(hr), begin_logs, g_tex_ok, g_tex_fail);
		begin_logs++;
		g_after_reset = 0;
	}
	if (ForgiveSecondBegin)
	{
		BeginsSinceReset++;
		if (BeginsSinceReset == 2 && hr == D3DERR_INVALIDCALL)
		{
			edmw_logf("beginscene second_after_reset=ok\r\n");
			hr = D3D_OK;
		}
		if (BeginsSinceReset >= 2)
			ForgiveSecondBegin = false;
	}
	return hr;
}
static void edmw_nowater_end_frame(void);
static void edmw_traf_end_frame(void);

HRESULT STDMETHODCALLTYPE Direct3DDevice8::EndScene()
{
	g_w12_scene = 0;
	edmw_menu_end();
	edmw_nowater_end_frame();
	edmw_traf_end_frame();
	edmw_nofog_end_frame();
	edmw_offmap_end();
	edmw_farwater_end();
	ForgiveSecondBegin = false;
	return ProxyInterface->EndScene();
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::Clear(DWORD Count, const D3DRECT *pRects, DWORD Flags, D3DCOLOR Color, float Z, DWORD Stencil)
{
	if ((Flags & D3DCLEAR_TARGET) != 0)
	{
		g_clear_color = Color;
		g_clear_set = 1;
		if (edmw_offmap_log() && g_off_clear_logs < 6)
		{
			g_off_clear_logs++;
			edmw_log_always("offmap clear n=%d color=%08X flags=%08X count=%u\r\n",
				g_off_clear_logs, static_cast<unsigned>(Color), static_cast<unsigned>(Flags), Count);
		}
	}
	return ProxyInterface->Clear(Count, pRects, Flags, Color, Z, Stencil);
}

static void edmw_row_mul(const D3DMATRIX *m, float x, float y, float z, float w,
	float *ox, float *oy, float *oz, float *ow)
{
	*ox = x * m->_11 + y * m->_21 + z * m->_31 + w * m->_41;
	*oy = x * m->_12 + y * m->_22 + z * m->_32 + w * m->_42;
	*oz = x * m->_13 + y * m->_23 + z * m->_33 + w * m->_43;
	*ow = x * m->_14 + y * m->_24 + z * m->_34 + w * m->_44;
}

static D3DMATRIX edmw_mat_mul(const D3DMATRIX *a, const D3DMATRIX *b)
{
	D3DMATRIX r;
	edmw_row_mul(b, a->_11, a->_12, a->_13, a->_14, &r._11, &r._12, &r._13, &r._14);
	edmw_row_mul(b, a->_21, a->_22, a->_23, a->_24, &r._21, &r._22, &r._23, &r._24);
	edmw_row_mul(b, a->_31, a->_32, a->_33, a->_34, &r._31, &r._32, &r._33, &r._34);
	edmw_row_mul(b, a->_41, a->_42, a->_43, a->_44, &r._41, &r._42, &r._43, &r._44);
	return r;
}

static void edmw_note_matrix(DWORD state, const D3DMATRIX *m, int replace)
{
	D3DMATRIX *dst = nullptr;
	int *flag = nullptr;
	if (state == 2)
	{
		dst = &g_xf_view;
		flag = &g_xf_view_set;
	}
	else if (state == 3)
	{
		dst = &g_xf_proj;
		flag = &g_xf_proj_set;
	}
	else if (state == 256)
	{
		dst = &g_xf_world;
		flag = &g_xf_world_set;
	}
	else if (state >= 16 && state <= 19)
	{
		g_w12_tex[state - 16] = *m;
		g_w12_tex_set[state - 16] = 1;
		return;
	}
	else
		return;
	if (replace || *flag == 0)
		*dst = *m;
	else
		*dst = edmw_mat_mul(dst, m);
	*flag = 1;
}

static void edmw_note_viewport(DWORD x, DWORD y, DWORD w, DWORD h)
{
	g_vp_x = x;
	g_vp_y = y;
	g_vp_w = w;
	g_vp_h = h;
	g_vp_set = 1;
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::SetTransform(D3DTRANSFORMSTATETYPE State, const D3DMATRIX *pMatrix)
{
	if (pMatrix != nullptr && (edmw_water_diag() || edmw_sea_on() || edmw_nowater_on() || edmw_traf_on() || edmw_farwater_on() || edmw_offmap_log() || edmw_offmap_brown()))
		edmw_note_matrix(static_cast<DWORD>(State), pMatrix, 1);
	return ProxyInterface->SetTransform(State, pMatrix);
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::GetTransform(D3DTRANSFORMSTATETYPE State, D3DMATRIX *pMatrix)
{
	return ProxyInterface->GetTransform(State, pMatrix);
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::MultiplyTransform(D3DTRANSFORMSTATETYPE State, const D3DMATRIX *pMatrix)
{
	if (pMatrix != nullptr && (edmw_water_diag() || edmw_sea_on() || edmw_nowater_on() || edmw_traf_on() || edmw_offmap_log() || edmw_offmap_brown()))
		edmw_note_matrix(static_cast<DWORD>(State), pMatrix, 0);
	return ProxyInterface->MultiplyTransform(State, pMatrix);
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::SetViewport(const D3DVIEWPORT8 *pViewport)
{
	if (pViewport != nullptr && edmw_water_diag())
	{
		edmw_note_viewport(pViewport->X, pViewport->Y, pViewport->Width, pViewport->Height);
		g_vp_minz = pViewport->MinZ;
		g_vp_maxz = pViewport->MaxZ;
	}
	else if (pViewport != nullptr && (edmw_sea_on() || edmw_nowater_on() || edmw_traf_on() || edmw_offmap_log() || edmw_offmap_brown()))
		edmw_note_viewport(pViewport->X, pViewport->Y, pViewport->Width, pViewport->Height);
	IDirect3DSurface9 *pCurrentRenderTarget = nullptr;
	if (SUCCEEDED(ProxyInterface->GetRenderTarget(0, &pCurrentRenderTarget)))
	{
		D3DSURFACE_DESC Desc;
		pCurrentRenderTarget->GetDesc(&Desc);

		pCurrentRenderTarget->Release();

		if (pViewport->Y + pViewport->Height > Desc.Height || pViewport->X + pViewport->Width > Desc.Width)
			return D3DERR_INVALIDCALL;
	}

	return ProxyInterface->SetViewport(pViewport);
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::GetViewport(D3DVIEWPORT8 *pViewport)
{
	return ProxyInterface->GetViewport(pViewport);
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::SetMaterial(const D3DMATERIAL8 *pMaterial)
{
	return ProxyInterface->SetMaterial(pMaterial);
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::GetMaterial(D3DMATERIAL8 *pMaterial)
{
	return ProxyInterface->GetMaterial(pMaterial);
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::SetLight(DWORD Index, const D3DLIGHT8 *pLight)
{
	if (pLight == nullptr)
		return D3DERR_INVALIDCALL;

	D3DLIGHT8 Light = *pLight;

	// Make spot light work more like it did in Direct3D 8
	if (Light.Type == D3DLIGHTTYPE::D3DLIGHT_SPOT)
	{
		// Theta must be in the range from 0 through the value specified by Phi
		if (Light.Theta <= Light.Phi)
		{
			Light.Theta /= 1.75f;
		}
	}

	return ProxyInterface->SetLight(Index, &Light);
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::GetLight(DWORD Index, D3DLIGHT8 *pLight)
{
	return ProxyInterface->GetLight(Index, pLight);
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::LightEnable(DWORD Index, BOOL Enable)
{
	return ProxyInterface->LightEnable(Index, Enable);
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::GetLightEnable(DWORD Index, BOOL *pEnable)
{
	return ProxyInterface->GetLightEnable(Index, pEnable);
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::SetClipPlane(DWORD Index, const float *pPlane)
{
	if (pPlane == nullptr || Index >= MAX_CLIP_PLANES)
		return D3DERR_INVALIDCALL;

	memcpy(StoredClipPlanes[Index], pPlane, sizeof(StoredClipPlanes[0]));
	return D3D_OK;
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::GetClipPlane(DWORD Index, float *pPlane)
{
	if (pPlane == nullptr || Index >= MAX_CLIP_PLANES)
		return D3DERR_INVALIDCALL;

	memcpy(pPlane, StoredClipPlanes[Index], sizeof(StoredClipPlanes[0]));
	return D3D_OK;
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::SetRenderState(D3DRENDERSTATETYPE State, DWORD Value)
{
	HRESULT hr;

	switch (static_cast<DWORD>(State))
	{
	case D3DRS_ZVISIBLE:
	case D3DRS_PATCHSEGMENTS:
	case D3DRS_LINEPATTERN:
		return D3D_OK;
	case D3DRS_SOFTWAREVERTEXPROCESSING:
		// SWVP can be modified by this render state only on devices
		// created with the D3DCREATE_MIXED_VERTEXPROCESSING flag
		if (IsMixedVertexProcessingDevice)
			return ProxyInterface->SetSoftwareVertexProcessing(static_cast<BOOL>(Value));
		return D3D_OK;
	case D3DRS_EDGEANTIALIAS:
		return ProxyInterface->SetRenderState(D3DRS_ANTIALIASEDLINEENABLE, Value);
	case D3DRS_CLIPPLANEENABLE:
		hr = ProxyInterface->SetRenderState(State, Value);
		if (SUCCEEDED(hr))
		{
			ClipPlaneRenderState = Value;
			if (edmw_water_diag())
			{
				g_w12_rs[D3DRS_CLIPPLANEENABLE] = Value;
				g_w12_rs_set[D3DRS_CLIPPLANEENABLE] = 1;
			}
		}
		return hr;
	case D3DRS_ZBIAS:
		CurrentZBiasRenderState = Value;
		Value = CalcDepthBias(Value, CurrentZBufferBitCount);
		State = D3DRS_DEPTHBIAS;
	default:
		if (static_cast<DWORD>(State) == D3DRS_ALPHABLENDENABLE)
		{
			g_fw_blend = Value;
			g_fw_blend_set = 1;
		}
		else if (static_cast<DWORD>(State) == D3DRS_SRCBLEND)
		{
			g_fw_src = Value;
			g_fw_src_set = 1;
		}
		else if (static_cast<DWORD>(State) == D3DRS_DESTBLEND)
		{
			g_fw_dst = Value;
			g_fw_dst_set = 1;
		}
		else if (static_cast<DWORD>(State) == D3DRS_ZFUNC)
		{
			g_zfunc = Value;
			g_zfunc_set = 1;
		}
		else if (static_cast<DWORD>(State) == D3DRS_ZENABLE)
		{
			g_rs_z = Value;
			g_rs_z_set = 1;
		}
		else if (static_cast<DWORD>(State) == D3DRS_ZWRITEENABLE)
		{
			g_rs_zw = Value;
			g_rs_zw_set = 1;
		}
		else if (static_cast<DWORD>(State) == D3DRS_ALPHATESTENABLE)
		{
			g_rs_at = Value;
			g_rs_at_set = 1;
		}
		else if (static_cast<DWORD>(State) == D3DRS_ALPHAREF)
		{
			g_rs_aref = Value;
			g_rs_aref_set = 1;
		}
		else if (static_cast<DWORD>(State) == D3DRS_ALPHAFUNC)
		{
			g_rs_afunc = Value;
			g_rs_afunc_set = 1;
		}
		else if (static_cast<DWORD>(State) == D3DRS_LIGHTING)
		{
			g_rs_light = Value;
			g_rs_light_set = 1;
		}
		else if (static_cast<DWORD>(State) == D3DRS_COLORVERTEX)
		{
			g_rs_cv = Value;
			g_rs_cv_set = 1;
		}
		else if (static_cast<DWORD>(State) == D3DRS_TEXTUREFACTOR)
		{
			g_rs_tfactor = Value;
			g_rs_tfactor_set = 1;
		}
		else if (static_cast<DWORD>(State) == D3DRS_DIFFUSEMATERIALSOURCE)
		{
			g_rs_dms = Value;
			g_rs_dms_set = 1;
		}
		edmw_nofog_note_rs(static_cast<DWORD>(State), Value);
		/* SetFog pushes state 28. Submitting 0 drops the brown distance
		   blend. The fog-of-war technique does not use this state. */
		if (static_cast<DWORD>(State) == D3DRS_FOGENABLE)
		{
			g_fw_fog = Value;
			g_fw_fog_set = 1;
		}
		if (edmw_nofog_fix() && static_cast<DWORD>(State) == D3DRS_FOGENABLE)
			Value = 0;
		vd_note_rs(static_cast<DWORD>(State), Value);
		if (edmw_water_diag() && static_cast<DWORD>(State) < 256)
		{
			g_w12_rs[static_cast<DWORD>(State)] = Value;
			g_w12_rs_set[static_cast<DWORD>(State)] = 1;
		}
		return ProxyInterface->SetRenderState(State, Value);
	}
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::GetRenderState(D3DRENDERSTATETYPE State, DWORD *pValue)
{
	if (pValue == nullptr)
		return D3DERR_INVALIDCALL;

	*pValue = 0;

	switch (static_cast<DWORD>(State))
	{
	case D3DRS_ZVISIBLE:
	case D3DRS_LINEPATTERN:
		*pValue = 0;
		return D3D_OK;
	case D3DRS_EDGEANTIALIAS:
		return ProxyInterface->GetRenderState(D3DRS_ANTIALIASEDLINEENABLE, pValue);
	case D3DRS_ZBIAS:
		*pValue = CurrentZBiasRenderState;
		return D3D_OK;
	case D3DRS_SOFTWAREVERTEXPROCESSING:
		*pValue = static_cast<DWORD>(ProxyInterface->GetSoftwareVertexProcessing());
		return D3D_OK;
	case D3DRS_PATCHSEGMENTS:
		*pValue = 1;
		return D3D_OK;
	default:
		return ProxyInterface->GetRenderState(State, pValue);
	}
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::BeginStateBlock()
{
	if (IsRecordingState)
		return D3DERR_INVALIDCALL;

	HRESULT hr = ProxyInterface->BeginStateBlock();

	if (SUCCEEDED(hr))
		IsRecordingState = true;

	return hr;
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::EndStateBlock(DWORD *pToken)
{
	if (pToken == nullptr)
		return D3DERR_INVALIDCALL;

	if (!IsRecordingState)
		return D3DERR_INVALIDCALL;

	HRESULT hr = ProxyInterface->EndStateBlock(reinterpret_cast<IDirect3DStateBlock9**>(pToken));

	if (SUCCEEDED(hr))
	{
		StateBlockTokens.insert(*pToken);
		IsRecordingState = false;
	}

	return hr;
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::ApplyStateBlock(DWORD Token)
{
	if (Token == 0)
		return D3DERR_INVALIDCALL;

	if (IsRecordingState)
		return D3DERR_INVALIDCALL;

	if (StateBlockTokens.find(Token) == StateBlockTokens.end())
		return D3D_OK;

	return reinterpret_cast<IDirect3DStateBlock9 *>(Token)->Apply();
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::CaptureStateBlock(DWORD Token)
{
	if (Token == 0)
		return D3DERR_INVALIDCALL;

	if (IsRecordingState)
		return D3DERR_INVALIDCALL;

	if (StateBlockTokens.find(Token) == StateBlockTokens.end())
		return D3D_OK;

	return reinterpret_cast<IDirect3DStateBlock9 *>(Token)->Capture();
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::DeleteStateBlock(DWORD Token)
{
	if (Token == 0)
		return D3DERR_INVALIDCALL;

	if (IsRecordingState)
		return D3DERR_INVALIDCALL;

	if (StateBlockTokens.find(Token) == StateBlockTokens.end())
		return D3D_OK;

	reinterpret_cast<IDirect3DStateBlock9 *>(Token)->Release();

	StateBlockTokens.erase(Token);

	return D3D_OK;
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::CreateStateBlock(D3DSTATEBLOCKTYPE Type, DWORD *pToken)
{
#ifndef D3D8TO9NOLOG
	LOG << "Redirecting '" << "IDirect3DDevice8::CreateStateBlock" << "(" << Type << ", " << pToken << ")' ..." << std::endl;
#endif

	if (pToken == nullptr)
		return D3DERR_INVALIDCALL;

	if (IsRecordingState)
		return D3DERR_INVALIDCALL;

	HRESULT hr = ProxyInterface->CreateStateBlock(Type, reinterpret_cast<IDirect3DStateBlock9 **>(pToken));

	if (SUCCEEDED(hr))
		StateBlockTokens.insert(*pToken);

	return hr;
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::SetClipStatus(const D3DCLIPSTATUS8 *pClipStatus)
{
	return ProxyInterface->SetClipStatus(pClipStatus);
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::GetClipStatus(D3DCLIPSTATUS8 *pClipStatus)
{
	return ProxyInterface->GetClipStatus(pClipStatus);
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::GetTexture(DWORD Stage, IDirect3DBaseTexture8 **ppTexture)
{
	if (ppTexture == nullptr)
		return D3DERR_INVALIDCALL;

	*ppTexture = nullptr;

	IDirect3DBaseTexture9 *BaseTextureInterface = nullptr;

	const HRESULT hr = ProxyInterface->GetTexture(Stage, &BaseTextureInterface);
	if (FAILED(hr))
		return hr;

	if (BaseTextureInterface != nullptr)
	{
		IDirect3DTexture9 *TextureInterface = nullptr;
		IDirect3DCubeTexture9 *CubeTextureInterface = nullptr;
		IDirect3DVolumeTexture9 *VolumeTextureInterface = nullptr;

		switch (BaseTextureInterface->GetType())
		{
		case D3DRTYPE_TEXTURE:
			BaseTextureInterface->QueryInterface(IID_PPV_ARGS(&TextureInterface));
			*ppTexture = ProxyAddressLookupTable->FindAddress<Direct3DTexture8>(TextureInterface);
			BaseTextureInterface->Release();
			break;
		case D3DRTYPE_VOLUMETEXTURE:
			BaseTextureInterface->QueryInterface(IID_PPV_ARGS(&VolumeTextureInterface));
			*ppTexture = ProxyAddressLookupTable->FindAddress<Direct3DVolumeTexture8>(VolumeTextureInterface);
			BaseTextureInterface->Release();
			break;
		case D3DRTYPE_CUBETEXTURE:
			BaseTextureInterface->QueryInterface(IID_PPV_ARGS(&CubeTextureInterface));
			*ppTexture = ProxyAddressLookupTable->FindAddress<Direct3DCubeTexture8>(CubeTextureInterface);
			BaseTextureInterface->Release();
			break;
		default:
			BaseTextureInterface->Release();
			return D3DERR_INVALIDCALL;
		}
	}

	return D3D_OK;
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::SetTexture(DWORD Stage, IDirect3DBaseTexture8 *pTexture)
{
	if (edmw_mem_on() && Stage == 1)
	{
		static int ns = 0;
		const char *name = "null";
		int s0w = 0;
		if (g_stage8[0] != nullptr)
		{
			const char *r0 = g_stage8[0]->HdRel();
			if (r0 != nullptr && strstr(r0, "water") != nullptr)
				s0w = 1;
		}
		if (pTexture != nullptr && pTexture->GetType() == D3DRTYPE_TEXTURE)
		{
			const char *r = static_cast<Direct3DTexture8 *>(pTexture)->HdRel();
			if (r != nullptr && r[0] != 0)
				name = r;
		}
		if (ns < 12 && (s0w || (name != nullptr && strstr(name, "water") != nullptr)))
		{
			void *hd = nullptr;
			ns++;
			if (pTexture != nullptr && pTexture->GetType() == D3DRTYPE_TEXTURE)
				hd = static_cast<Direct3DTexture8 *>(pTexture)->HdForBind();
			edmw_log_always("s1tex n=%d ptr=%p name=%s hd=%p s0w=%d ra=%p\r\n",
				ns, pTexture, name, hd, s0w, __builtin_return_address(0));
		}
	}
	if (Stage == 1)
	{
		const char *rel = "-";
		if (pTexture != nullptr && pTexture->GetType() == D3DRTYPE_TEXTURE)
		{
			const char *r = static_cast<Direct3DTexture8 *>(pTexture)->HdRel();
			if (r != nullptr && r[0] != 0)
				rel = r;
		}
		edmw_log_caller(pTexture ? rel : "null", Stage, 0, pTexture ? 1u : 0u, __builtin_return_address(0));
	}
	edmw_d3dtrace("SetTexture", Stage, pTexture ? 1u : 0u, 0, 0);
	if (pTexture == nullptr)
	{
		if (Stage < 4)
			g_stage8[Stage] = nullptr;
		if (Stage < 8)
		{
			memset(&g_vd_tex[Stage], 0, sizeof g_vd_tex[Stage]);
			g_tex_bound[Stage] = 0;
			g_tex_fmt_known[Stage] = 0;
			g_tex_fmt[Stage] = 0;
		}
		edmw_menu_settex(Stage, nullptr, __builtin_return_address(0));
		wd_note_bind(Stage, 0, 0, 0, 0, 0, 0, __builtin_return_address(0));
		return ProxyInterface->SetTexture(Stage, nullptr);
	}
	edmw_menu_settex(Stage, pTexture, __builtin_return_address(0));

	IDirect3DBaseTexture9 *BaseTextureInterface;

	if (Stage < 4)
		g_stage8[Stage] = nullptr;
	switch (pTexture->GetType())
	{
	case D3DRTYPE_TEXTURE:
	{
		Direct3DTexture8 *tex = static_cast<Direct3DTexture8 *>(pTexture);
		if (Stage < 4)
			g_stage8[Stage] = tex;
		edmw_tex_life_rec("set", tex, tex->GetProxyInterface(), tex->CreatedW(), tex->CreatedH(),
			tex->CreatedFmt(), tex->CreatedPool(), tex->HdRel(), Stage, 0);
		wd_note_bind(Stage, 1, tex->CreatedW(), tex->CreatedH(), tex->CreatedFmt(),
			tex->CreatedLevels(), static_cast<unsigned>(tex->CreatedPool()), __builtin_return_address(0));
		edmw_remember_water2(tex);
		IDirect3DTexture9 *hd = tex->HdForBind();
		BaseTextureInterface = hd ? hd : tex->GetProxyInterface();
		if (Stage < 8)
		{
			g_tex_bound[Stage] = 1;
			g_tex_fmt_known[Stage] = 1;
			g_tex_fmt[Stage] = tex->CreatedFmt();
			if (edmw_vd_on())
			{
				const char *rel = tex->HdRel();
				VdTexRec *rec = &g_vd_tex[Stage];
				memset(rec, 0, sizeof *rec);
				if (rel != nullptr)
					lstrcpynA(rec->name, rel, sizeof rec->name);
				rec->w = tex->CreatedW();
				rec->h = tex->CreatedH();
				rec->levels = tex->CreatedLevels();
				rec->fmt = tex->CreatedFmt();
				rec->bound = 1;
				rec->hd = hd != nullptr ? 1 : 0;
				rec->d3d9_null = BaseTextureInterface == nullptr ? 1 : 0;
			}
		}
		break;
	}
	case D3DRTYPE_VOLUMETEXTURE:
		if (Stage < 8)
		{
			g_tex_bound[Stage] = 1;
			g_tex_fmt_known[Stage] = 0;
		}
		BaseTextureInterface = static_cast<Direct3DVolumeTexture8 *>(pTexture)->GetProxyInterface();
		wd_note_bind(Stage, 1, 0, 0, 0, 0, 0, __builtin_return_address(0));
		break;
	case D3DRTYPE_CUBETEXTURE:
		if (Stage < 8)
		{
			g_tex_bound[Stage] = 1;
			g_tex_fmt_known[Stage] = 0;
		}
		BaseTextureInterface = static_cast<Direct3DCubeTexture8 *>(pTexture)->GetProxyInterface();
		wd_note_bind(Stage, 1, 0, 0, 0, 0, 0, __builtin_return_address(0));
		break;
	default:
		return D3DERR_INVALIDCALL;
	}

	return ProxyInterface->SetTexture(Stage, BaseTextureInterface);
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::GetTextureStageState(DWORD Stage, D3DTEXTURESTAGESTATETYPE Type, DWORD *pValue)
{
	switch (static_cast<DWORD>(Type))
	{
	case D3DTSS_ADDRESSU:
		return ProxyInterface->GetSamplerState(Stage, D3DSAMP_ADDRESSU, pValue);
	case D3DTSS_ADDRESSV:
		return ProxyInterface->GetSamplerState(Stage, D3DSAMP_ADDRESSV, pValue);
	case D3DTSS_ADDRESSW:
		return ProxyInterface->GetSamplerState(Stage, D3DSAMP_ADDRESSW, pValue);
	case D3DTSS_BORDERCOLOR:
		return ProxyInterface->GetSamplerState(Stage, D3DSAMP_BORDERCOLOR, pValue);
	case D3DTSS_MAGFILTER:
		return ProxyInterface->GetSamplerState(Stage, D3DSAMP_MAGFILTER, pValue);
	case D3DTSS_MINFILTER:
		return ProxyInterface->GetSamplerState(Stage, D3DSAMP_MINFILTER, pValue);
	case D3DTSS_MIPFILTER:
		return ProxyInterface->GetSamplerState(Stage, D3DSAMP_MIPFILTER, pValue);
	case D3DTSS_MIPMAPLODBIAS:
		return ProxyInterface->GetSamplerState(Stage, D3DSAMP_MIPMAPLODBIAS, pValue);
	case D3DTSS_MAXMIPLEVEL:
		return ProxyInterface->GetSamplerState(Stage, D3DSAMP_MAXMIPLEVEL, pValue);
	case D3DTSS_MAXANISOTROPY:
		return ProxyInterface->GetSamplerState(Stage, D3DSAMP_MAXANISOTROPY, pValue);
	default:
		return ProxyInterface->GetTextureStageState(Stage, Type, pValue);
	}
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::SetTextureStageState(DWORD Stage, D3DTEXTURESTAGESTATETYPE Type, DWORD Value)
{
	if (Stage == 1 && Type == D3DTSS_COLOROP)
		edmw_log_caller("cop1", Stage, static_cast<unsigned>(Type), Value, __builtin_return_address(0));
	if (g_caller_log && Stage <= 1)
	{
		const unsigned t = static_cast<unsigned>(Type);
		if (t == 7 || t == 8 || t == 9 || t == 10 || t == 11 || t == 22 || t == 23)
		{
			char mod[160];
			edmw_mod_off(__builtin_return_address(0), mod, sizeof mod);
			lstrcpynA(g_bump_ra, mod, sizeof g_bump_ra);
			g_bump_stage = Stage;
			g_bump_type = t;
			g_bump_val = Value;
			static int nb = 0;
			if (nb < 40)
			{
				nb++;
				edmw_log_always("bump ss stage=%u type=%u val=%08X ra=%s t=%lu\r\n",
					Stage, t, Value, mod, GetTickCount());
			}
		}
	}
	edmw_d3dtrace("SetTextureStageState", Stage, static_cast<unsigned>(Type), Value, 0);
	const DWORD requested = Value;
	HRESULT hr;
	if (Stage < 8)
	{
		if (Type == D3DTSS_COLOROP)
		{
			g_tss_cop[Stage] = requested;
			g_tss_set[Stage] = static_cast<unsigned char>(g_tss_set[Stage] | 1u);
		}
		else if (Type == D3DTSS_COLORARG1)
		{
			g_tss_ca1[Stage] = requested;
			g_tss_set[Stage] = static_cast<unsigned char>(g_tss_set[Stage] | 2u);
		}
		else if (Type == D3DTSS_COLORARG2)
		{
			g_tss_ca2[Stage] = requested;
			g_tss_set[Stage] = static_cast<unsigned char>(g_tss_set[Stage] | 4u);
		}
		else if (Type == D3DTSS_ALPHAOP)
		{
			g_tss_aop[Stage] = requested;
			g_tss_set[Stage] = static_cast<unsigned char>(g_tss_set[Stage] | 8u);
		}
		else if (Type == D3DTSS_ALPHAARG1)
		{
			g_tss_aa1[Stage] = requested;
			g_tss_set[Stage] = static_cast<unsigned char>(g_tss_set[Stage] | 0x10u);
		}
		else if (Type == D3DTSS_ALPHAARG2)
		{
			g_tss_aa2[Stage] = requested;
			g_tss_set[Stage] = static_cast<unsigned char>(g_tss_set[Stage] | 0x20u);
		}
		else if (static_cast<DWORD>(Type) == 11u)
			g_tss_tci[Stage] = requested;
		else if (static_cast<DWORD>(Type) == 24u)
			g_tss_ttf[Stage] = requested;
		else if (static_cast<DWORD>(Type) == 13u)
			g_tss_au[Stage] = requested;
		else if (static_cast<DWORD>(Type) == 14u)
			g_tss_av[Stage] = requested;
		else if (Type == D3DTSS_ADDRESSW)
			g_tss_aw[Stage] = requested;
		else if (static_cast<DWORD>(Type) == 26u)
		{
			g_tss_ca0[Stage] = requested;
			g_tss_ca0_gen[Stage] = g_wd_gen;
		}
		else if (static_cast<DWORD>(Type) == 27u)
		{
			g_tss_aa0[Stage] = requested;
			g_tss_aa0_gen[Stage] = g_wd_gen;
		}
		else if (static_cast<DWORD>(Type) == 28u)
		{
			g_tss_res[Stage] = requested;
			g_tss_res_gen[Stage] = g_wd_gen;
		}
		g_tss_gen[Stage] = g_wd_gen;
	}
	switch (static_cast<DWORD>(Type))
	{
	case D3DTSS_ADDRESSU:
		hr = ProxyInterface->SetSamplerState(Stage, D3DSAMP_ADDRESSU, Value);
		break;
	case D3DTSS_ADDRESSV:
		hr = ProxyInterface->SetSamplerState(Stage, D3DSAMP_ADDRESSV, Value);
		break;
	case D3DTSS_ADDRESSW:
		hr = ProxyInterface->SetSamplerState(Stage, D3DSAMP_ADDRESSW, Value);
		break;
	case D3DTSS_BORDERCOLOR:
		hr = ProxyInterface->SetSamplerState(Stage, D3DSAMP_BORDERCOLOR, Value);
		break;
	case D3DTSS_MAGFILTER:
		if (Stage < 8)
			g_ask_mag[Stage] = requested;
		if (Value == D3DTEXF_FLATCUBIC || Value == D3DTEXF_GAUSSIANCUBIC)
			Value = D3DTEXF_LINEAR;
		if (Stage < 8)
		{
			g_fw_mag[Stage] = Value;
			g_fw_samp[Stage] = static_cast<unsigned char>(g_fw_samp[Stage] | 1u);
		}
		hr = ProxyInterface->SetSamplerState(Stage, D3DSAMP_MAGFILTER, Value);
		break;
	case D3DTSS_MINFILTER:
		if (Stage < 8)
		{
			g_ask_min[Stage] = requested;
			g_fw_min[Stage] = Value;
			g_fw_samp[Stage] = static_cast<unsigned char>(g_fw_samp[Stage] | 2u);
		}
		hr = ProxyInterface->SetSamplerState(Stage, D3DSAMP_MINFILTER, Value);
		break;
	case D3DTSS_MIPFILTER:
		/* D3D9 rejects anisotropic (3) and the cubic filters as a mip filter.
		   The display DLL sends 3. Ask stays the original value for the log. */
		if (Stage < 8)
			g_ask_mip[Stage] = requested;
		if (edmw_mipaniso_fix() && Value > D3DTEXF_LINEAR)
			Value = D3DTEXF_LINEAR;
		if (Stage < 8)
		{
			g_fw_mip[Stage] = Value;
			g_fw_samp[Stage] = static_cast<unsigned char>(g_fw_samp[Stage] | 4u);
			g_tss_mip_gen[Stage] = g_wd_gen;
		}
		hr = ProxyInterface->SetSamplerState(Stage, D3DSAMP_MIPFILTER, Value);
		break;
	case D3DTSS_MIPMAPLODBIAS:
		if (Stage < 8)
		{
			g_fw_lod[Stage] = Value;
			g_fw_lod_set[Stage] = 1;
		}
		hr = ProxyInterface->SetSamplerState(Stage, D3DSAMP_MIPMAPLODBIAS, Value);
		break;
	case D3DTSS_MAXMIPLEVEL:
		if (Stage < 8)
		{
			g_fw_maxmip[Stage] = Value;
			g_fw_maxmip_set[Stage] = 1;
		}
		hr = ProxyInterface->SetSamplerState(Stage, D3DSAMP_MAXMIPLEVEL, Value);
		break;
	case D3DTSS_MAXANISOTROPY:
		if (Stage < 8)
			g_ask_an[Stage] = requested;
		if (edmw_aniso16() && Value >= 2 && Value < 16)
			Value = 16;
		if (Stage < 8)
		{
			g_set_an[Stage] = Value;
			g_fw_samp[Stage] = static_cast<unsigned char>(g_fw_samp[Stage] | 8u);
		}
		hr = ProxyInterface->SetSamplerState(Stage, D3DSAMP_MAXANISOTROPY, Value);
		break;
	case D3DTSS_COLORARG1:
	case D3DTSS_COLORARG2:
	case D3DTSS_ALPHAARG1:
	case D3DTSS_ALPHAARG2:
		/* D3DTA (d3d9types.h): an argument flag may be combined with one
		   modifier, D3DTA_COMPLEMENT (0x10) or D3DTA_ALPHAREPLICATE (0x20).
		   A single modifier stays. Both bits at once are not a legal value,
		   so they are cleared and the selector stays. */
		if (edmw_vd_fix() && (Value & 0x30u) == 0x30u)
			Value &= ~0x30u;
		if (Stage < 8)
		{
			if (Type == D3DTSS_COLORARG1)
				g_tss_ca1_sent[Stage] = Value;
			else if (Type == D3DTSS_COLORARG2)
				g_tss_ca2_sent[Stage] = Value;
			else if (Type == D3DTSS_ALPHAARG1)
				g_tss_aa1_sent[Stage] = Value;
			else
				g_tss_aa2_sent[Stage] = Value;
		}
		hr = ProxyInterface->SetTextureStageState(Stage, Type, Value);
		break;
	case 26: /* D3DTSS_COLORARG0. d3d9types.h: "D3DTA_* third arg for triadic
	            ops". The D3DTA page allows one modifier on an argument. The
	            D3D9 runtime still rejects D3DTA_COMPLEMENT (0x10) and
	            D3DTA_ALPHAREPLICATE (0x20) on arg0 inside ValidateDevice
	            (E_FAIL 80004005), including when COLOROP does not read arg0.
	            Strip the modifier bits. The selector stays: 33
	            (CURRENT|ALPHAREPLICATE) becomes 1. */
	case 27: /* D3DTSS_ALPHAARG0. Same rule as COLORARG0. */
		if (edmw_vd_fix())
			Value &= ~0x30u;
		if (Stage < 8)
		{
			if (static_cast<DWORD>(Type) == 26u)
				g_tss_ca0_sent[Stage] = Value;
			else
				g_tss_aa0_sent[Stage] = Value;
		}
		hr = ProxyInterface->SetTextureStageState(Stage, Type, Value);
		break;
	case 28: /* D3DTSS_RESULTARG. d3d9types.h: "D3DTA_* arg for result
	            (CURRENT or TEMP)". Only D3DTA_CURRENT (1) or D3DTA_TEMP (5).
	            Modifier bits are not legal, and ValidateDevice returns E_FAIL
	            (80004005). 33 = CURRENT|ALPHAREPLICATE, 17 = CURRENT|COMPLEMENT.
	            Same rewrite as 7f0fca8. */
		if (edmw_vd_fix())
		{
			Value &= ~0x30u;
			if (Value != 1u && Value != 5u)
				Value = 1u;
		}
		if (Stage < 8)
			g_tss_res_sent[Stage] = Value;
		hr = ProxyInterface->SetTextureStageState(Stage, Type, Value);
		break;
	default:
		hr = ProxyInterface->SetTextureStageState(Stage, Type, Value);
		break;
	}
	vd_note_tss(Stage, static_cast<DWORD>(Type), requested, Value);
	return hr;
}
void edmw_filt_identity(IDirect3D9 *d3d, UINT adapter, D3DDEVTYPE type, D3DFORMAT fmt)
{
	g_filt_d3d = d3d;
	g_filt_adapter = adapter;
	g_filt_type = type;
	g_filt_afmt = fmt;
	g_filt_id = d3d != nullptr ? 1 : 0;
	g_caps_ready = 0;
}

static int filt_readable(unsigned a)
{
	MEMORY_BASIC_INFORMATION info;
	if (a < 0x10000u)
		return 0;
	if (VirtualQuery(reinterpret_cast<void *>(static_cast<uintptr_t>(a)), &info, sizeof info) != sizeof info)
		return 0;
	if (info.State != MEM_COMMIT)
		return 0;
	if (info.Protect & (PAGE_NOACCESS | PAGE_GUARD))
		return 0;
	return 1;
}

static void filt_caps(void)
{
	D3DCAPS9 caps = {};
	if (g_caps_ready)
		return;
	g_caps_ready = 1;
	g_caps_ok = 0;
	if (g_filt_d3d == nullptr)
		return;
	if (FAILED(g_filt_d3d->GetDeviceCaps(g_filt_adapter, g_filt_type, &caps)))
		return;
	g_caps_ok = 1;
	g_max_aniso = caps.MaxAnisotropy;
	g_tf_caps = caps.TextureFilterCaps;
}

/* 1 = format supports D3DUSAGE_QUERY_FILTER, 0 = no, -1 = unavailable. */
static int filt_query(unsigned fmt)
{
	static unsigned cached[24];
	static int cok[24];
	static int cn = 0;
	int i;
	HRESULT hr;
	if (!g_filt_id || g_filt_d3d == nullptr)
		return -1;
	for (i = 0; i < cn; i++)
	{
		if (cached[i] == fmt)
			return cok[i];
	}
	hr = g_filt_d3d->CheckDeviceFormat(g_filt_adapter, g_filt_type, g_filt_afmt,
		D3DUSAGE_QUERY_FILTER, D3DRTYPE_TEXTURE, static_cast<D3DFORMAT>(fmt));
	if (FAILED(hr) && g_filt_afmt != D3DFMT_X8R8G8B8)
		hr = g_filt_d3d->CheckDeviceFormat(g_filt_adapter, g_filt_type, D3DFMT_X8R8G8B8,
			D3DUSAGE_QUERY_FILTER, D3DRTYPE_TEXTURE, static_cast<D3DFORMAT>(fmt));
	if (cn < 24)
	{
		cached[cn] = fmt;
		cok[cn] = SUCCEEDED(hr) ? 1 : 0;
		cn++;
	}
	return SUCCEEDED(hr) ? 1 : 0;
}

static void filt_num(int have, DWORD v, char *out, int cap)
{
	if (!have)
		lstrcpynA(out, "unavailable", cap);
	else
		_snprintf(out, static_cast<size_t>(cap), "%u", static_cast<unsigned>(v));
	out[cap - 1] = 0;
}

/* One line per stage. Uses tracked sampler and texture state only.
   CheckDeviceFormat and GetDeviceCaps go to the D3D object, not the device. */
static void vd_filt_log(unsigned hr)
{
	static int calls = 0;
	static int fails = 0;
	unsigned tech;
	char vt[16], q[16], caps[96];
	DWORD stage;
	const int bad = (hr == 0x88760822u);
	if (!edmw_objlog_on())
		return;
	if (bad)
	{
		if (fails >= 64 && calls >= 96)
			return;
		fails++;
	}
	else if (calls >= 96)
		return;
	calls++;
	filt_caps();
	tech = edmw_objlog_tech();
	lstrcpynA(vt, "unavailable", (int)sizeof vt);
	lstrcpynA(q, "unavailable", (int)sizeof q);
	if (tech == 0)
	{
		lstrcpynA(vt, "none", (int)sizeof vt);
		lstrcpynA(q, "none", (int)sizeof q);
	}
	else if (filt_readable(tech))
	{
		_snprintf(vt, sizeof vt, "%08X",
			*reinterpret_cast<volatile unsigned *>(static_cast<uintptr_t>(tech)));
		if (filt_readable(tech + 0xCu))
			_snprintf(q, sizeof q, "%08X",
				*reinterpret_cast<volatile unsigned *>(static_cast<uintptr_t>(tech + 0xCu)));
	}
	if (!g_caps_ok)
		lstrcpynA(caps, "maxA=unavailable tf=unavailable minA=unavailable magA=unavailable minL=unavailable magL=unavailable mipL=unavailable", (int)sizeof caps);
	else
		_snprintf(caps, sizeof caps, "maxA=%u tf=%08X minA=%u magA=%u minL=%u magL=%u mipL=%u",
			static_cast<unsigned>(g_max_aniso), static_cast<unsigned>(g_tf_caps),
			(g_tf_caps & D3DPTFILTERCAPS_MINFANISOTROPIC) ? 1u : 0u,
			(g_tf_caps & D3DPTFILTERCAPS_MAGFANISOTROPIC) ? 1u : 0u,
			(g_tf_caps & D3DPTFILTERCAPS_MINFLINEAR) ? 1u : 0u,
			(g_tf_caps & D3DPTFILTERCAPS_MAGFLINEAR) ? 1u : 0u,
			(g_tf_caps & D3DPTFILTERCAPS_MIPFLINEAR) ? 1u : 0u);
	caps[sizeof caps - 1] = 0;
	for (stage = 0; stage < 8; stage++)
	{
		char amin[16], amag[16], amip[16], aan[16];
		char smin[16], smag[16], smip[16], san[16];
		char fmt[16], qf[16];
		const unsigned char bits = g_fw_samp[stage];
		filt_num((bits & 2u) != 0, g_ask_min[stage], amin, (int)sizeof amin);
		filt_num((bits & 1u) != 0, g_ask_mag[stage], amag, (int)sizeof amag);
		filt_num((bits & 4u) != 0, g_ask_mip[stage], amip, (int)sizeof amip);
		filt_num((bits & 8u) != 0, g_ask_an[stage], aan, (int)sizeof aan);
		filt_num((bits & 2u) != 0, g_fw_min[stage], smin, (int)sizeof smin);
		filt_num((bits & 1u) != 0, g_fw_mag[stage], smag, (int)sizeof smag);
		filt_num((bits & 4u) != 0, g_fw_mip[stage], smip, (int)sizeof smip);
		filt_num((bits & 8u) != 0, g_set_an[stage], san, (int)sizeof san);
		if (!g_tex_bound[stage])
		{
			lstrcpynA(fmt, "none", (int)sizeof fmt);
			lstrcpynA(qf, "none", (int)sizeof qf);
		}
		else if (!g_tex_fmt_known[stage])
		{
			lstrcpynA(fmt, "unavailable", (int)sizeof fmt);
			lstrcpynA(qf, "unavailable", (int)sizeof qf);
		}
		else
		{
			const int ok = filt_query(g_tex_fmt[stage]);
			_snprintf(fmt, sizeof fmt, "%08X", g_tex_fmt[stage]);
			fmt[sizeof fmt - 1] = 0;
			lstrcpynA(qf, ok < 0 ? "unavailable" : (ok ? "yes" : "no"), (int)sizeof qf);
		}
		edmw_objlog_line(
			"vdfilt n=%d hr=%08X tech=%08X vt=%s q=%s st=%u ask=%s/%s/%s/%s set=%s/%s/%s/%s fmt=%s qf=%s %s\r\n",
			calls, hr, tech, vt, q, static_cast<unsigned>(stage),
			amin, amag, amip, aan, smin, smag, smip, san, fmt, qf, caps);
	}
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::ValidateDevice(DWORD *pNumPasses)
{
	HRESULT hr = ProxyInterface->ValidateDevice(pNumPasses);
	g_last_vd_hr = static_cast<unsigned>(hr);
	/* Raw result, before the D3D8 anisotropic rewrite below. Logging only. */
	if (edmw_objlog_on())
	{
		const int have = pNumPasses != nullptr;
		edmw_objlog_vd(static_cast<unsigned>(hr),
			have ? static_cast<unsigned>(*pNumPasses) : 0u,
			have,
			edmw_objlog_tech(),
			static_cast<unsigned>(reinterpret_cast<uintptr_t>(__builtin_return_address(0))));
		vd_filt_log(static_cast<unsigned>(hr));
	}
	if (edmw_vd_on())
		vd_dump(static_cast<unsigned>(hr), pNumPasses ? static_cast<unsigned>(*pNumPasses) : 0u,
			__builtin_return_address(0), BeginsSinceReset);

	// D3D9 rejects anisotropic min/mag filtering unless a pixel shader is
	// bound (D3DERR_UNSUPPORTEDTEXTUREFILTER). D3D8 accepts that state, and
	// the display DLL's filter patch turns linear into anisotropic before
	// this probe. The registrar keeps the technique only when the call
	// succeeds, so report the D3D8 result.
	if (hr == D3DERR_UNSUPPORTEDTEXTUREFILTER)
	{
		IDirect3DPixelShader9 *ps = nullptr;
		ProxyInterface->GetPixelShader(&ps);
		if (ps != nullptr)
		{
			ps->Release();
		}
		else
		{
			bool aniso = false;
			for (DWORD stage = 0; stage < 4 && !aniso; stage++)
			{
				DWORD minf = 0, magf = 0;
				GetTextureStageState(stage, static_cast<D3DTEXTURESTAGESTATETYPE>(D3DTSS_MINFILTER), &minf);
				GetTextureStageState(stage, static_cast<D3DTEXTURESTAGESTATETYPE>(D3DTSS_MAGFILTER), &magf);
				aniso = (minf == D3DTEXF_ANISOTROPIC || magf == D3DTEXF_ANISOTROPIC);
			}
			if (aniso || g_validate_d3d8)
			{
				if (pNumPasses != nullptr)
					*pNumPasses = 1;
				hr = D3D_OK;
			}
		}
	}

	if (hr == D3DERR_UNSUPPORTEDTEXTUREFILTER && edmw_flat2())
	{
		static int badf = 0;
		if (badf < 8)
		{
			DWORD cop0 = 0, cop1 = 0, min0 = 0, mag0 = 0, mip0 = 0, min1 = 0, mag1 = 0, mip1 = 0;
			badf++;
			GetTextureStageState(0, D3DTSS_COLOROP, &cop0);
			GetTextureStageState(1, D3DTSS_COLOROP, &cop1);
			GetTextureStageState(0, static_cast<D3DTEXTURESTAGESTATETYPE>(D3DTSS_MINFILTER), &min0);
			GetTextureStageState(0, static_cast<D3DTEXTURESTAGESTATETYPE>(D3DTSS_MAGFILTER), &mag0);
			GetTextureStageState(0, static_cast<D3DTEXTURESTAGESTATETYPE>(D3DTSS_MIPFILTER), &mip0);
			GetTextureStageState(1, static_cast<D3DTEXTURESTAGESTATETYPE>(D3DTSS_MINFILTER), &min1);
			GetTextureStageState(1, static_cast<D3DTEXTURESTAGESTATETYPE>(D3DTSS_MAGFILTER), &mag1);
			GetTextureStageState(1, static_cast<D3DTEXTURESTAGESTATETYPE>(D3DTSS_MIPFILTER), &mip1);
			edmw_log_always("validate reject ra=%p cop0=%u cop1=%u min0=%u mag0=%u mip0=%u min1=%u mag1=%u mip1=%u\r\n",
				__builtin_return_address(0),
				static_cast<unsigned>(cop0), static_cast<unsigned>(cop1),
				static_cast<unsigned>(min0), static_cast<unsigned>(mag0), static_cast<unsigned>(mip0),
				static_cast<unsigned>(min1), static_cast<unsigned>(mag1), static_cast<unsigned>(mip1));
		}
	}

	if (edmw_select_on())
	{
		DWORD v = 0;
		GetTextureStageState(0, D3DTSS_COLOROP, &v); edmw_vd_cop0 = v;
		GetTextureStageState(1, D3DTSS_COLOROP, &v); edmw_vd_cop1 = v;
		GetTextureStageState(1, D3DTSS_COLORARG1, &v); edmw_vd_ca1 = v;
		GetTextureStageState(1, D3DTSS_COLORARG2, &v); edmw_vd_ca2 = v;
		GetTextureStageState(1, D3DTSS_ALPHAOP, &v); edmw_vd_aop = v;
		GetTextureStageState(1, D3DTSS_ALPHAARG1, &v); edmw_vd_aa1 = v;
		GetTextureStageState(1, D3DTSS_ALPHAARG2, &v); edmw_vd_aa2 = v;
		GetTextureStageState(0, static_cast<D3DTEXTURESTAGESTATETYPE>(D3DTSS_MINFILTER), &v); edmw_vd_min0 = v;
		GetTextureStageState(0, static_cast<D3DTEXTURESTAGESTATETYPE>(D3DTSS_MAGFILTER), &v); edmw_vd_mag0 = v;
		GetTextureStageState(1, static_cast<D3DTEXTURESTAGESTATETYPE>(D3DTSS_MINFILTER), &v); edmw_vd_min1 = v;
		GetTextureStageState(1, static_cast<D3DTEXTURESTAGESTATETYPE>(D3DTSS_MAGFILTER), &v); edmw_vd_mag1 = v;
	}

	/* D3D9 returns E_FAIL for stage-1 BLENDCURRENTALPHA with arg1=texture
	   and arg2=current. D3D8 accepts that blend. The caps bit is set.
	   Quality90Validate keeps the technique only when this call succeeds. */
	if (edmw_select_fix() && hr == static_cast<HRESULT>(0x80004005u))
	{
		DWORD cop1 = 0;
		GetTextureStageState(1, D3DTSS_COLOROP, &cop1);
		if (cop1 == D3DTOP_BLENDCURRENTALPHA)
		{
			if (pNumPasses != nullptr)
				*pNumPasses = 1;
			edmw_log_always("select fix hr=80004005 cop1=16 -> 00000000 passes=1\r\n");
			hr = D3D_OK;
		}
	}

	static int logs = 0;
	if (logs < 8)
	{
		logs++;
		DWORD cop0 = 0, cop1 = 0, min0 = 0, mag0 = 0, min1 = 0, mag1 = 0;
		GetTextureStageState(0, D3DTSS_COLOROP, &cop0);
		GetTextureStageState(1, D3DTSS_COLOROP, &cop1);
		GetTextureStageState(0, static_cast<D3DTEXTURESTAGESTATETYPE>(D3DTSS_MINFILTER), &min0);
		GetTextureStageState(0, static_cast<D3DTEXTURESTAGESTATETYPE>(D3DTSS_MAGFILTER), &mag0);
		GetTextureStageState(1, static_cast<D3DTEXTURESTAGESTATETYPE>(D3DTSS_MINFILTER), &min1);
		GetTextureStageState(1, static_cast<D3DTEXTURESTAGESTATETYPE>(D3DTSS_MAGFILTER), &mag1);
		edmw_log_always("validate hr=%08X passes=%u cop0=%u cop1=%u min0=%u mag0=%u min1=%u mag1=%u\r\n",
			static_cast<unsigned>(hr),
			pNumPasses ? static_cast<unsigned>(*pNumPasses) : 0u,
			static_cast<unsigned>(cop0), static_cast<unsigned>(cop1),
			static_cast<unsigned>(min0), static_cast<unsigned>(mag0),
			static_cast<unsigned>(min1), static_cast<unsigned>(mag1));
	}
	g_last_vd_out = static_cast<unsigned>(hr);
	if (edmw_water_diag())
	{
		char caller[96];
		void *const vd_ra = __builtin_return_address(0);
		const unsigned passes = pNumPasses ? static_cast<unsigned>(*pNumPasses) : 0u;
		const unsigned hook = static_cast<unsigned>(reinterpret_cast<uintptr_t>(edmw_select_vd_hook));
		const unsigned ret = static_cast<unsigned>(reinterpret_cast<uintptr_t>(vd_ra));
		wd_caller(vd_ra, caller, (int)sizeof caller);
		edmw_log_always("waterdiag ValidateDevice raw=%08X hr=%08X passes=%u caller=%s%s\r\n",
			g_last_vd_hr,
			static_cast<unsigned>(hr),
			passes,
			caller[0] ? caller : "?",
			hr == D3D_OK ? "" : " FAIL");
		if (hook != 0 && ret >= hook && ret < hook + 0x40u)
			edmw_wd_vd_state(ProxyInterface, g_last_vd_hr, static_cast<unsigned>(hr), passes, caller, CurrentVertexShaderHandle);
	}
	return hr;
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::GetInfo(DWORD DevInfoID, void *pDevInfoStruct, DWORD DevInfoStructSize)
{
#ifndef D3D8TO9NOLOG
	LOG << "Redirecting '" << "IDirect3DDevice8::GetInfo" << "(" << this << ", " << DevInfoID << ", " << pDevInfoStruct << ", " << DevInfoStructSize << ")' ..." << std::endl;
#endif

	if (pDevInfoStruct == nullptr || DevInfoStructSize == 0)
		return D3DERR_INVALIDCALL;

	/* These three ids are what GetVideoMemory (orig 0x10025EC0) stores in
	   the block it passes to vtable+0x5C. They are not D3DDEVINFOID values,
	   so the switch below returns E_FAIL and no D3D9 query runs. */
	if (edmw_water_diag() && (DevInfoID == 0x10007000u || DevInfoID == 0x10005000u ||
		DevInfoID == 0x10004040u))
	{
		static int ninfo = 0;
		if (ninfo < 24)
		{
			ninfo++;
			edmw_log_always("waterdiag mem GetInfo id=%08X size=%u hr=80004005 d3d9=none n=%d\r\n",
				DevInfoID, DevInfoStructSize, ninfo);
		}
	}

	HRESULT hr;
	IDirect3DQuery9 *pQuery = nullptr;

	switch (DevInfoID)
	{
		case 0:
		case D3DDEVINFOID_TEXTUREMANAGER:
		case D3DDEVINFOID_D3DTEXTUREMANAGER:
		case D3DDEVINFOID_TEXTURING:
			return E_FAIL; // Unsupported query IDs

		case D3DDEVINFOID_VCACHE:
			hr = ProxyInterface->CreateQuery(D3DQUERYTYPE_VCACHE, &pQuery);

			if (FAILED(hr))
			{
				if (DevInfoStructSize != sizeof(D3DDEVINFO_VCACHE))
					return D3DERR_INVALIDCALL;

				// The contents of pDevInfoStruct are zeroed before return
				memset(pDevInfoStruct, 0, sizeof(D3DDEVINFO_VCACHE));
				return S_FALSE;
			}

			break;

		case D3DDEVINFOID_RESOURCEMANAGER:
			hr = ProxyInterface->CreateQuery(D3DQUERYTYPE_RESOURCEMANAGER, &pQuery);
			break;

		case D3DDEVINFOID_VERTEXSTATS:
			hr = ProxyInterface->CreateQuery(D3DQUERYTYPE_VERTEXSTATS, &pQuery);
			break;

		default: // D3DDEVINFOID_UNKNOWN
			return E_FAIL;
	}

	if ((FAILED(hr)))
	{
		if (hr == D3DERR_NOTAVAILABLE)
		{
			return E_FAIL;
		}
		else
		{
			return S_FALSE;
		}
	}

	if (pQuery != nullptr)
	{
		pQuery->Issue(D3DISSUE_END);
		hr = pQuery->GetData(pDevInfoStruct, DevInfoStructSize, D3DGETDATA_FLUSH);

		pQuery->Release();
	}

	return hr;
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::SetPaletteEntries(UINT PaletteNumber, const PALETTEENTRY *pEntries)
{
	if (pEntries == nullptr)
		return D3DERR_INVALIDCALL;

	return ProxyInterface->SetPaletteEntries(PaletteNumber, pEntries);
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::GetPaletteEntries(UINT PaletteNumber, PALETTEENTRY *pEntries)
{
	if (pEntries == nullptr)
		return D3DERR_INVALIDCALL;

	return ProxyInterface->GetPaletteEntries(PaletteNumber, pEntries);
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::SetCurrentTexturePalette(UINT PaletteNumber)
{
	if (!IsPaletteSupported)
		return D3DERR_INVALIDCALL;

	return ProxyInterface->SetCurrentTexturePalette(PaletteNumber);
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::GetCurrentTexturePalette(UINT *pPaletteNumber)
{
	if (!IsPaletteSupported)
		return D3DERR_INVALIDCALL;

	return ProxyInterface->GetCurrentTexturePalette(pPaletteNumber);
}
struct EdmwTintSave
{
	int on;
	DWORD fog;
	DWORD atest;
	DWORD cop;
	DWORD arg;
};

static void edmw_tint_begin(IDirect3DDevice9 *dev, UINT prims, EdmwTintSave *saved)
{
	saved->on = 0;
	(void)dev;
	(void)prims;
}

static void edmw_tint_end(IDirect3DDevice9 *dev, const EdmwTintSave *saved)
{
	if (!saved->on)
		return;
	dev->SetRenderState(D3DRS_FOGENABLE, saved->fog);
	dev->SetTextureStageState(0, D3DTSS_COLOROP, saved->cop);
	dev->SetTextureStageState(0, D3DTSS_COLORARG1, saved->arg);
}

static unsigned edmw_since_us(LARGE_INTEGER t0)
{
	LARGE_INTEGER t1;
	static LARGE_INTEGER freq = {};
	if (freq.QuadPart == 0)
		QueryPerformanceFrequency(&freq);
	QueryPerformanceCounter(&t1);
	if (freq.QuadPart == 0 || t1.QuadPart < t0.QuadPart)
		return 0;
	return static_cast<unsigned>((static_cast<unsigned long long>(t1.QuadPart - t0.QuadPart) * 1000000ull) / static_cast<unsigned long long>(freq.QuadPart));
}

static void edmw_merge_abort(unsigned why, UINT verts, UINT stride, HRESULT hr)
{
	g_edmw_merge_abort++;
	if (g_edmw_merge_abort <= 8)
		edmw_logf("merge abort why=%u verts=%u stride=%u hr=%08X\r\n", why, verts, stride, static_cast<unsigned>(hr));
}

static UINT edmw_prim_vertex_count(D3DPRIMITIVETYPE type, UINT prims)
{
	switch (type)
	{
	case D3DPT_POINTLIST:
		return prims;
	case D3DPT_LINELIST:
		if (prims > 0x7FFFFFFFu)
			return 0;
		return prims * 2u;
	case D3DPT_LINESTRIP:
		if (prims > 0xFFFFFFFEu)
			return 0;
		return prims + 1u;
	case D3DPT_TRIANGLELIST:
		if (prims > 0x55555555u)
			return 0;
		return prims * 3u;
	case D3DPT_TRIANGLESTRIP:
	case D3DPT_TRIANGLEFAN:
		if (prims > 0xFFFFFFFDu)
			return 0;
		return prims + 2u;
	default:
		return 0;
	}
}

static int edmw_merge_src0(INT base, UINT minIndex, UINT *src0)
{
	if (base >= 0)
	{
		if (static_cast<UINT>(base) > 0xFFFFFFFFu - minIndex)
			return 0;
		*src0 = static_cast<UINT>(base) + minIndex;
		return 1;
	}
	if (base == static_cast<INT>(0x80000000u))
		return 0;
	const UINT neg = static_cast<UINT>(-base);
	if (neg > minIndex)
		return 0;
	*src0 = minIndex - neg;
	return 1;
}

static int edmw_merge_vb_fit(IDirect3DDevice9 *dev, UINT bytes, HRESULT *hrOut)
{
	*hrOut = D3D_OK;
	if (g_edmw_merge_vb != nullptr && g_edmw_merge_bytes >= bytes)
		return 1;
	if (g_edmw_merge_vb != nullptr)
	{
		g_edmw_merge_vb->Release();
		g_edmw_merge_vb = nullptr;
		g_edmw_merge_bytes = 0;
	}
	UINT cap = 256u * 1024u;
	while (cap < bytes)
	{
		if (cap > 0x40000000u)
			return 0;
		cap *= 2u;
	}
	const HRESULT hr = dev->CreateVertexBuffer(cap, D3DUSAGE_DYNAMIC | D3DUSAGE_WRITEONLY, 0, D3DPOOL_DEFAULT, &g_edmw_merge_vb, nullptr);
	if (FAILED(hr) || g_edmw_merge_vb == nullptr)
	{
		g_edmw_merge_vb = nullptr;
		*hrOut = hr;
		return 0;
	}
	g_edmw_merge_bytes = cap;
	return 1;
}

static IDirect3DVertexDeclaration9 *edmw_merged_decl(IDirect3DDevice9 *dev, VertexShaderInfo *info, const UINT *strideOf, const UINT *placeOf)
{
	bool same = info->Merged != nullptr;
	for (int i = 0; same && i < 4; i++)
	{
		if (info->merged_stride[i] != strideOf[i])
			same = false;
	}
	if (same)
		return info->Merged;
	if (info->Merged != nullptr)
	{
		info->Merged->Release();
		info->Merged = nullptr;
		if (g_edmw_merge_decls > 0)
			g_edmw_merge_decls--;
	}
	if (info->Declaration == nullptr)
		return nullptr;
	D3DVERTEXELEMENT9 elems[34];
	UINT n = 34;
	if (FAILED(info->Declaration->GetDeclaration(elems, &n)) || n == 0 || n > 34)
		return nullptr;
	UINT count = 0;
	for (; count < n; count++)
	{
		if (elems[count].Stream == 0xFF)
			break;
		const WORD stream = elems[count].Stream;
		if (stream >= 4 || strideOf[stream] == 0)
			return nullptr;
		const UINT off = placeOf[stream] + elems[count].Offset;
		if (off > 65535u)
			return nullptr;
		elems[count].Offset = static_cast<WORD>(off);
		elems[count].Stream = 0;
	}
	for (UINT a = 1; a < count; a++)
	{
		const D3DVERTEXELEMENT9 key = elems[a];
		UINT b = a;
		while (b > 0 && elems[b - 1].Offset > key.Offset)
		{
			elems[b] = elems[b - 1];
			b--;
		}
		elems[b] = key;
	}
	{
		static int shown = 0;
		if (shown < 2)
		{
			char line[320];
			int pos = wsprintfA(line, "merge decl n=%u", count);
			for (UINT i = 0; i < count && i < 8 && pos < 240; i++)
				pos += wsprintfA(line + pos, " s%u o%u t%u m%u u%u.%u",
					elems[i].Stream, elems[i].Offset, elems[i].Type, elems[i].Method,
					elems[i].Usage, elems[i].UsageIndex);
			edmw_logf("%s\r\n", line);
			shown++;
		}
	}
	IDirect3DVertexDeclaration9 *created = nullptr;
	if (FAILED(dev->CreateVertexDeclaration(elems, &created)) || created == nullptr)
		return nullptr;
	info->Merged = created;
	memcpy(info->merged_stride, strideOf, sizeof info->merged_stride);
	g_edmw_merge_decls++;
	return info->Merged;
}

static IDirect3DTexture9 *g_edmw_magenta = nullptr;

static IDirect3DTexture9 *edmw_magenta_tex(IDirect3DDevice9 *dev)
{
	if (g_edmw_magenta != nullptr)
		return g_edmw_magenta;
	if (FAILED(dev->CreateTexture(4, 4, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &g_edmw_magenta, nullptr)) ||
	    g_edmw_magenta == nullptr)
	{
		g_edmw_magenta = nullptr;
		return nullptr;
	}
	D3DLOCKED_RECT locked;
	if (SUCCEEDED(g_edmw_magenta->LockRect(0, &locked, nullptr, 0)))
	{
		for (int y = 0; y < 4; y++)
		{
			DWORD *row = reinterpret_cast<DWORD *>(static_cast<BYTE *>(locked.pBits) + static_cast<UINT>(y) * locked.Pitch);
			for (int x = 0; x < 4; x++)
				row[x] = 0xFFFF00FFu;
		}
		g_edmw_magenta->UnlockRect(0);
	}
	return g_edmw_magenta;
}

// Draws that do not take the multi-stream merge keep the game texture.
// A 2x2 point-sampled grid shows whether those draws cover the basin and
// whether their texture coordinates vary. Red, green, blue, white.
static IDirect3DTexture9 *g_edmw_grid = nullptr;

static IDirect3DTexture9 *edmw_grid_tex(IDirect3DDevice9 *dev)
{
	if (g_edmw_grid != nullptr)
		return g_edmw_grid;
	if (FAILED(dev->CreateTexture(2, 2, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &g_edmw_grid, nullptr)) ||
	    g_edmw_grid == nullptr)
	{
		g_edmw_grid = nullptr;
		return nullptr;
	}
	D3DLOCKED_RECT locked;
	if (SUCCEEDED(g_edmw_grid->LockRect(0, &locked, nullptr, 0)))
	{
		DWORD *row0 = reinterpret_cast<DWORD *>(locked.pBits);
		DWORD *row1 = reinterpret_cast<DWORD *>(static_cast<BYTE *>(locked.pBits) + locked.Pitch);
		row0[0] = 0xFFFF0000u;
		row0[1] = 0xFF00FF00u;
		row1[0] = 0xFF0000FFu;
		row1[1] = 0xFFFFFFFFu;
		g_edmw_grid->UnlockRect(0);
	}
	return g_edmw_grid;
}

struct EdmwProbe
{
	int on;
	IDirect3DBaseTexture9 *oldTex;
	DWORD minf;
	DWORD magf;
	DWORD mipf;
	DWORD addu;
	DWORD addv;
};

static void edmw_log_fallback_tex(IDirect3DDevice9 *dev, UINT prims)
{
	static IDirect3DBaseTexture9 *seen[8];
	static int nseen = 0;
	static int null_logged = 0;
	IDirect3DBaseTexture9 *base = nullptr;
	const HRESULT thr = dev->GetTexture(0, &base);
	if (FAILED(thr) || base == nullptr)
	{
		if (!null_logged)
		{
			null_logged = 1;
			edmw_logf("fallback tex hr=%08X nil=1 prims=%u\r\n", static_cast<unsigned>(thr), prims);
		}
		if (base != nullptr)
			base->Release();
		return;
	}
	int known = 0;
	for (int i = 0; i < nseen; i++)
	{
		if (seen[i] == base)
			known = 1;
	}
	if (!known && nseen < 8 && base->GetType() == D3DRTYPE_TEXTURE)
	{
		seen[nseen++] = base;
		IDirect3DTexture9 *tex = static_cast<IDirect3DTexture9 *>(base);
		D3DSURFACE_DESC sd;
		ZeroMemory(&sd, sizeof(sd));
		tex->GetLevelDesc(0, &sd);
		DWORD blocks = 0;
		DWORD nz = 0;
		DWORD nz1 = 0;
		DWORD blocks1 = 0;
		unsigned head = 0;
		UINT blockBytes = 0;
		if (sd.Format == D3DFMT_DXT1)
			blockBytes = 8;
		else if (sd.Format == D3DFMT_DXT2 || sd.Format == D3DFMT_DXT3 || sd.Format == D3DFMT_DXT4 || sd.Format == D3DFMT_DXT5)
			blockBytes = 16;
		if (blockBytes != 0 && sd.Width >= 4 && sd.Height >= 4)
		{
			D3DLOCKED_RECT lr;
			if (SUCCEEDED(tex->LockRect(0, &lr, nullptr, D3DLOCK_READONLY)) && lr.pBits != nullptr)
			{
				const UINT bw = sd.Width / 4u;
				const UINT bh = sd.Height / 4u;
				blocks = bw * bh;
				const BYTE *bits = static_cast<const BYTE *>(lr.pBits);
				head = bits[0] | (static_cast<unsigned>(bits[1]) << 8) |
					(static_cast<unsigned>(bits[2]) << 16) | (static_cast<unsigned>(bits[3]) << 24);
				for (UINT y = 0; y < bh; y++)
				{
					const BYTE *row = bits + y * static_cast<UINT>(lr.Pitch);
					for (UINT x = 0; x < bw; x++)
					{
						const BYTE *b = row + x * blockBytes;
						int any = 0;
						for (UINT k = 0; k < blockBytes; k++)
							any |= b[k];
						if (any)
							nz++;
					}
				}
				tex->UnlockRect(0);
			}
			if (tex->GetLevelCount() > 1)
			{
				D3DSURFACE_DESC sd1;
				ZeroMemory(&sd1, sizeof(sd1));
				if (SUCCEEDED(tex->GetLevelDesc(1, &sd1)) && sd1.Width >= 4 && sd1.Height >= 4 &&
					SUCCEEDED(tex->LockRect(1, &lr, nullptr, D3DLOCK_READONLY)) && lr.pBits != nullptr)
				{
					const UINT bw = sd1.Width / 4u;
					const UINT bh = sd1.Height / 4u;
					blocks1 = bw * bh;
					const BYTE *bits = static_cast<const BYTE *>(lr.pBits);
					for (UINT y = 0; y < bh; y++)
					{
						const BYTE *row = bits + y * static_cast<UINT>(lr.Pitch);
						for (UINT x = 0; x < bw; x++)
						{
							const BYTE *b = row + x * blockBytes;
							int any = 0;
							for (UINT k = 0; k < blockBytes; k++)
								any |= b[k];
							if (any)
								nz1++;
						}
					}
					tex->UnlockRect(1);
				}
			}
		}
		edmw_logf("fallback tex fmt=%u pool=%u %ux%u lv=%lu nz0=%lu/%lu nz1=%lu/%lu head=%08X prims=%u\r\n",
			static_cast<unsigned>(sd.Format), static_cast<unsigned>(sd.Pool),
			sd.Width, sd.Height, tex->GetLevelCount(), nz, blocks, nz1, blocks1, head, prims);
	}
	base->Release();
}

static void edmw_probe_begin(IDirect3DDevice9 *dev, UINT prims, int is_vs, EdmwProbe *saved)
{
	saved->on = 0;
	saved->oldTex = nullptr;
	if (!is_vs || prims < 8)
		return;
	edmw_log_fallback_tex(dev, prims);
	(void)dev;
}

static void edmw_probe_end(IDirect3DDevice9 *dev, const EdmwProbe *saved)
{
	(void)dev;
	(void)saved;
}

// This runtime leaves color and texture coordinates at zero when those
// elements sit on a stream other than 0. Copy every stream the declaration
// reads into one dynamic buffer and draw that. A pure device rejects
// DrawIndexedPrimitiveUP. The copy starts at BaseVertexIndex + MinIndex, and
// the draw uses BaseVertexIndex -MinIndex so the original index buffer still
// addresses those vertices.
static int edmw_try_merged(IDirect3DDevice9 *dev, DWORD handle, const BYTE *map,
	D3DPRIMITIVETYPE type, UINT prims, UINT src0, UINT numVerts,
	int indexed, UINT minIndex, UINT startIndex, INT newBase)
{
	if ((handle & 0x80000000u) == 0 || map == nullptr || numVerts == 0 || prims == 0)
		return 0;
	if (numVerts > 200000u)
	{
		edmw_merge_abort(2, numVerts, 0, 0);
		return 0;
	}
	VertexShaderInfo *info = reinterpret_cast<VertexShaderInfo *>(handle << 1);
	IDirect3DVertexBuffer9 *vbOf[4] = {};
	UINT strideOf[4] = {};
	UINT placeOf[4] = {};
	for (int s = 0; s < 4; s++)
	{
		const BYTE dst = map[s];
		if (dst == 0xFF)
			continue;
		if (dst >= 4 || g_edmw_vb[s] == nullptr || g_edmw_vb_stride[s] == 0 || g_edmw_vb_stride[s] > 4096u)
		{
			edmw_merge_abort(1, numVerts, g_edmw_vb_stride[s], 0);
			return 0;
		}
		vbOf[dst] = g_edmw_vb[s];
		strideOf[dst] = g_edmw_vb_stride[s];
	}
	UINT mergedStride = 0;
	int pieces = 0;
	for (int dst = 0; dst < 4; dst++)
	{
		if (vbOf[dst] == nullptr)
			continue;
		if (mergedStride > 4096u - strideOf[dst])
		{
			edmw_merge_abort(1, numVerts, strideOf[dst], 0);
			return 0;
		}
		placeOf[dst] = mergedStride;
		mergedStride += strideOf[dst];
		pieces++;
	}
	// One remapped stream is repaired by binding it as stream 0.
	if (pieces < 2)
		return 0;
	if (mergedStride == 0 || numVerts > 0xFFFFFFFFu / mergedStride)
	{
		edmw_merge_abort(2, numVerts, mergedStride, 0);
		return 0;
	}
	const UINT need = numVerts * mergedStride;

	IDirect3DVertexDeclaration9 *mergedDecl = edmw_merged_decl(dev, info, strideOf, placeOf);
	if (mergedDecl == nullptr)
	{
		edmw_merge_abort(4, numVerts, mergedStride, 0);
		return 0;
	}
	HRESULT vhr = D3D_OK;
	if (!edmw_merge_vb_fit(dev, need, &vhr))
	{
		edmw_merge_abort(6, numVerts, need, vhr);
		return 0;
	}

	BYTE *srcPtr[4] = {};
	IDirect3DVertexBuffer9 *lockedVb[4] = {};
	int locked = 0;
	LARGE_INTEGER merge_t0;
	QueryPerformanceCounter(&merge_t0);
	for (int dst = 0; dst < 4; dst++)
	{
		if (vbOf[dst] == nullptr)
			continue;
		D3DVERTEXBUFFER_DESC vd;
		const HRESULT dhr = vbOf[dst]->GetDesc(&vd);
		const unsigned long long off = static_cast<unsigned long long>(src0) * strideOf[dst];
		const unsigned long long bytes = static_cast<unsigned long long>(numVerts) * strideOf[dst];
		if (FAILED(dhr) || off + bytes > vd.Size)
		{
			for (int i = 0; i < locked; i++)
				lockedVb[i]->Unlock();
			edmw_merge_abort(3, numVerts, strideOf[dst], FAILED(dhr) ? dhr : D3DERR_INVALIDCALL);
			edmw_prof_add_merge(edmw_since_us(merge_t0));
			return 0;
		}
		void *p = nullptr;
		const HRESULT hr = vbOf[dst]->Lock(static_cast<UINT>(off), static_cast<UINT>(bytes), &p, D3DLOCK_READONLY);
		if (FAILED(hr) || p == nullptr)
		{
			for (int i = 0; i < locked; i++)
				lockedVb[i]->Unlock();
			edmw_merge_abort(5, numVerts, strideOf[dst], hr);
			edmw_prof_add_merge(edmw_since_us(merge_t0));
			return 0;
		}
		srcPtr[dst] = static_cast<BYTE *>(p);
		lockedVb[locked++] = vbOf[dst];
	}

	void *dp = nullptr;
	const HRESULT lhr = g_edmw_merge_vb->Lock(0, 0, &dp, D3DLOCK_DISCARD);
	if (FAILED(lhr) || dp == nullptr)
	{
		for (int i = 0; i < locked; i++)
			lockedVb[i]->Unlock();
		edmw_merge_abort(5, numVerts, mergedStride, lhr);
		edmw_prof_add_merge(edmw_since_us(merge_t0));
		return 0;
	}
	BYTE *dstBytes = static_cast<BYTE *>(dp);
	for (UINT v = 0; v < numVerts; v++)
	{
		BYTE *out = dstBytes + v * mergedStride;
		for (int dst = 0; dst < 4; dst++)
		{
			if (srcPtr[dst] == nullptr)
				continue;
			memcpy(out + placeOf[dst], srcPtr[dst] + v * strideOf[dst], strideOf[dst]);
		}
	}
	{
		static int logged_any = 0;
		static int logged_big = 0;
		const int big = numVerts >= 80u;
		if (!logged_any || (big && !logged_big))
		{
			char hex[100];
			int pos = 0;
			const UINT nshow = mergedStride < 36u ? mergedStride : 36u;
			hex[0] = 0;
			for (UINT i = 0; i < nshow && pos < 90; i++)
				pos += wsprintfA(hex + pos, "%02X", dstBytes[i]);
			edmw_logf("merge ok verts=%u stride=%u src0=%u base=%d bytes=%s\r\n",
				numVerts, mergedStride, src0, newBase, hex);
			logged_any = 1;
			if (big)
				logged_big = 1;
		}
	}
	g_edmw_merge_vb->Unlock();
	for (int i = 0; i < locked; i++)
		lockedVb[i]->Unlock();
	edmw_prof_add_merge(edmw_since_us(merge_t0));
	g_edmw_merge_ok++;

	// Stream, then declaration, then the shader, so the shader links against
	// the merged layout.
	const HRESULT bhr = dev->SetStreamSource(0, g_edmw_merge_vb, 0, mergedStride);
	const HRESULT dhr = dev->SetVertexDeclaration(mergedDecl);
	const HRESULT sshr = (info->Shader != nullptr) ? dev->SetVertexShader(info->Shader) : D3D_OK;
	{
		static int shown = 0;
		if (shown < 2)
		{
			shown++;
			IDirect3DVertexDeclaration9 *cur = nullptr;
			const HRESULT ghr = dev->GetVertexDeclaration(&cur);
			IDirect3DVertexBuffer9 *bound = nullptr;
			UINT boff = 0;
			UINT bstride = 0;
			const HRESULT gshr = dev->GetStreamSource(0, &bound, &boff, &bstride);
			DWORD tci = 0;
			DWORD ttf = 0;
			DWORD mipf = 0;
			dev->GetTextureStageState(0, D3DTSS_TEXCOORDINDEX, &tci);
			dev->GetTextureStageState(0, D3DTSS_TEXTURETRANSFORMFLAGS, &ttf);
			dev->GetSamplerState(0, D3DSAMP_MIPFILTER, &mipf);
			edmw_logf("merge bind stream=%08X decl=%08X vs=%08X getdecl=%08X same=%d getstream=%08X vb=%08X/%u/%u tci=%08X ttf=%08X mip=%u\r\n",
				static_cast<unsigned>(bhr), static_cast<unsigned>(dhr), static_cast<unsigned>(sshr),
				static_cast<unsigned>(ghr), cur == mergedDecl,
				static_cast<unsigned>(gshr), static_cast<unsigned>(reinterpret_cast<uintptr_t>(bound)), boff, bstride,
				static_cast<unsigned>(tci), static_cast<unsigned>(ttf), static_cast<unsigned>(mipf));
			if (cur != nullptr)
				cur->Release();
			if (bound != nullptr)
				bound->Release();
		}
	}
	EdmwTintSave tint;
	edmw_tint_begin(dev, prims, &tint);
	HRESULT hr;
	if (indexed)
		hr = dev->DrawIndexedPrimitive(type, newBase, minIndex, numVerts, startIndex, prims);
	else
		hr = dev->DrawPrimitive(type, 0, prims);
	edmw_tint_end(dev, &tint);
	if (g_edmw_vb[0] != nullptr)
		dev->SetStreamSource(0, g_edmw_vb[0], 0, g_edmw_vb_stride[0]);
	else
		dev->SetStreamSource(0, nullptr, 0, 0);
	if (info->Declaration != nullptr)
		dev->SetVertexDeclaration(info->Declaration);
	if (FAILED(hr))
	{
		static int fails = 0;
		if (fails < 4)
		{
			fails++;
			edmw_logf("merge dip hr=%08X prims=%u base=%d verts=%u\r\n",
				static_cast<unsigned>(hr), prims, newBase, numVerts);
		}
	}
	return 1;
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::DrawPrimitive(D3DPRIMITIVETYPE PrimitiveType, UINT StartVertex, UINT PrimitiveCount)
{
	edmw_menu_note(PrimitiveCount, g_edmw_vb_stride[0], 0, __builtin_return_address(0), CurrentVertexShaderHandle);
	edmw_nofog_count_draw(PrimitiveCount, 0, 0, 0, 0, g_edmw_vb_stride[0]);
	edmw_offmap_draw(PrimitiveCount, 0, 0, 0, 0, g_edmw_vb_stride[0], __builtin_return_address(0), CurrentVertexShaderHandle);
	edmw_prof_add_draw();
	ApplyClipPlanes();
	edmw_observe_draw(ProxyInterface, PrimitiveType, PrimitiveCount, 0, 0, 0, StartVertex, 0);
	const BYTE *gap = edmw_gap_map(CurrentVertexShaderHandle);
	if (gap != nullptr)
	{
		// The packed declaration already names the stream. Binding that buffer
		// is the draw Direct3D 8 did. Copying both streams on the CPU locked
		// the source buffers every frame.
		edmw_apply_stream_map(ProxyInterface, gap, 0);
	}
	if ((CurrentVertexShaderHandle & 0x80000000u) != 0)
	{
		VertexShaderInfo *info = reinterpret_cast<VertexShaderInfo *>(CurrentVertexShaderHandle << 1);
		if (info->Declaration != nullptr)
			ProxyInterface->SetVertexDeclaration(info->Declaration);
	}
	EdmwTintSave tint;
	edmw_tint_begin(ProxyInterface, PrimitiveCount, &tint);
	{
		const HRESULT draw_hr = ProxyInterface->DrawPrimitive(PrimitiveType, StartVertex, PrimitiveCount);
		edmw_wd_fail("DrawPrimitive", draw_hr, __builtin_return_address(0));
		edmw_wd_draw(ProxyInterface, "dp", PrimitiveType, 0, 0, 0, StartVertex, PrimitiveCount, 0, 0, draw_hr, __builtin_return_address(0));
	}
	edmw_tint_end(ProxyInterface, &tint);
	if (gap != nullptr)
		edmw_apply_stream_map(ProxyInterface, gap, 1);
	return D3D_OK;
}
static void edmw_dump_hud_quad(IDirect3DDevice9 *dev, UINT NumVertices, INT base, DWORD shader)
{
	if (!edmw_log_diag_on() || NumVertices != 4 || g_edmw_vb[0] == nullptr || g_edmw_vb_stride[0] != 64)
		return;
	if ((shader & 0x80000000u) != 0 || base < 0)
		return;
	static int dumped = 0;
	if (dumped >= 16)
		return;
	void *bits = nullptr;
	const UINT offset = static_cast<UINT>(base) * 64u;
	if (FAILED(g_edmw_vb[0]->Lock(offset, 64u * 4u, &bits, D3DLOCK_READONLY)) || bits == nullptr)
		return;
	int hit = 0;
	for (int v = 0; v < 4; v++)
	{
		const float *vp = reinterpret_cast<const float *>(static_cast<BYTE *>(bits) + v * 64);
		if (vp[1] > 1948.f && vp[1] < 1958.f && vp[8] > 0.f && vp[9] > 0.54f && vp[9] < 0.57f)
			hit = 1;
	}
	BYTE verts[256];
	memcpy(verts, bits, sizeof verts);
	g_edmw_vb[0]->Unlock();
	if (!hit)
		return;

	IDirect3DBaseTexture9 *base_tex = nullptr;
	dev->GetTexture(0, &base_tex);
	if (base_tex == nullptr || base_tex->GetType() != D3DRTYPE_TEXTURE)
	{
		if (base_tex != nullptr)
			base_tex->Release();
		return;
	}
	IDirect3DTexture9 *tex = static_cast<IDirect3DTexture9 *>(base_tex);
	D3DSURFACE_DESC sd = {};
	D3DLOCKED_RECT lr = {};
	if (FAILED(tex->GetLevelDesc(0, &sd)) || FAILED(tex->LockRect(0, &lr, nullptr, D3DLOCK_READONLY)) || lr.pBits == nullptr || lr.Pitch <= 0)
	{
		tex->Release();
		return;
	}
	UINT rows = sd.Height;
	const DWORD fourcc = static_cast<DWORD>(sd.Format);
	if (fourcc == D3DFMT_DXT1 || fourcc == D3DFMT_DXT2 || fourcc == D3DFMT_DXT3 || fourcc == D3DFMT_DXT4 || fourcc == D3DFMT_DXT5)
		rows = (sd.Height + 3u) / 4u;
	const UINT nbytes = rows * static_cast<UINT>(lr.Pitch);
	char dump_dir[MAX_PATH];
	char path[MAX_PATH];
	DWORD dump_n = GetTempPathA(static_cast<DWORD>(sizeof dump_dir), dump_dir);
	path[0] = 0;
	if (dump_n > 0 && dump_n < sizeof dump_dir)
		wsprintfA(path, "%sedmw_hud_d3d9_%d.bin", dump_dir, dumped);
	HANDLE file = path[0] ? CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr) : INVALID_HANDLE_VALUE;
	if (file != INVALID_HANDLE_VALUE)
	{
		DWORD wrote = 0;
		char hdr[256];
		const int hlen = wsprintfA(hdr, "d3d9 base=%d stride=64 fmt=%u %ux%u pitch=%d rows=%u levels=%u pool=%u\r\n",
			base, static_cast<unsigned>(sd.Format), sd.Width, sd.Height, lr.Pitch, rows, tex->GetLevelCount(), static_cast<unsigned>(sd.Pool));
		WriteFile(file, hdr, static_cast<DWORD>(hlen), &wrote, nullptr);
		WriteFile(file, verts, sizeof verts, &wrote, nullptr);
		BYTE *row = static_cast<BYTE *>(lr.pBits);
		for (UINT y = 0; y < rows; y++)
		{
			WriteFile(file, row, static_cast<DWORD>(lr.Pitch), &wrote, nullptr);
			row += lr.Pitch;
		}
		CloseHandle(file);
		edmw_log_always("hud dump %s bytes=%u\r\n", path, nbytes);
	}
	tex->UnlockRect(0);
	tex->Release();
	dumped++;
}

static void edmw_zoom_batch(IDirect3DDevice9 *dev, UINT prims, UINT stride, DWORD cop1, const char *rule, const char *decision)
{
	if (!edmw_zoom_on() || dev == nullptr)
		return;
	if (stride != 44 && stride != 36)
		return;
	if (prims < 400)
		return;
	const float pan = *reinterpret_cast<float *>(static_cast<uintptr_t>(0x0099FB60));
	const char *s0 = "-";
	const char *s1 = "-";
	UINT w = 0, h = 0, mips = 0;
	if (g_stage8[0] != nullptr && g_stage8[0]->HdRel() != nullptr && g_stage8[0]->HdRel()[0] != 0)
		s0 = g_stage8[0]->HdRel();
	if (g_stage8[1] != nullptr && g_stage8[1]->HdRel() != nullptr && g_stage8[1]->HdRel()[0] != 0)
		s1 = g_stage8[1]->HdRel();
	DWORD tci = 0, tt = 0, minf = 0, magf = 0, mipf = 0, lod = 0, cop0 = 0;
	dev->GetTextureStageState(1, D3DTSS_TEXCOORDINDEX, &tci);
	dev->GetTextureStageState(1, D3DTSS_TEXTURETRANSFORMFLAGS, &tt);
	dev->GetTextureStageState(0, D3DTSS_COLOROP, &cop0);
	dev->GetTextureStageState(1, static_cast<D3DTEXTURESTAGESTATETYPE>(D3DTSS_MINFILTER), &minf);
	dev->GetTextureStageState(1, static_cast<D3DTEXTURESTAGESTATETYPE>(D3DTSS_MAGFILTER), &magf);
	dev->GetTextureStageState(1, static_cast<D3DTEXTURESTAGESTATETYPE>(D3DTSS_MIPFILTER), &mipf);
	dev->GetTextureStageState(1, static_cast<D3DTEXTURESTAGESTATETYPE>(D3DTSS_MIPMAPLODBIAS), &lod);
	D3DMATRIX mx = {};
	char sig[320];
	wsprintfA(sig, "%u|%u|%u|%u|%s|%s|%u|%u|%u|%u|%08X|%u|%u|%u|%.3f|%s|%s",
		prims, stride, static_cast<unsigned>(cop0), static_cast<unsigned>(cop1), s0, s1,
		static_cast<unsigned>(tci), static_cast<unsigned>(tt),
		static_cast<unsigned>(minf), static_cast<unsigned>(magf), static_cast<unsigned>(mipf), lod,
		w, h, mips, pan, rule, decision);
	static char last[320];
	static int n = 0;
	if (lstrcmpA(sig, last) == 0 || n >= 80)
		return;
	n++;
	lstrcpynA(last, sig, 320);
	edmw_log_always("zoom n=%d pan=%.3f prims=%u stride=%u cop0=%u cop1=%u s0=%s s1=%s tci=%u tt=%u min=%u mag=%u mip=%u lod=%08X w2=%ux%u mips=%u x11=%.4f x22=%.4f rule=%s decision=%s\r\n",
		n, pan, prims, stride, static_cast<unsigned>(cop0), static_cast<unsigned>(cop1), s0, s1,
		static_cast<unsigned>(tci), static_cast<unsigned>(tt),
		static_cast<unsigned>(minf), static_cast<unsigned>(magf), static_cast<unsigned>(mipf), lod,
		w, h, mips, mx._11, mx._22, rule, decision);
}

/* Screen box from the vertex buffer and the matrices the game already set.
   No D3D Get*. world is minx,minz,maxx,maxz. */
static void edmw_sea_box(UINT base, UINT min_index, UINT num_verts, UINT stride,
	char *world, int world_cap, char *screen, int screen_cap)
{
	IDirect3DVertexBuffer9 *vb = g_edmw_vb[0];
	void *bits = nullptr;
	UINT step;
	UINT start;
	UINT i;
	float minx = 1.0e9f, maxx = -1.0e9f, minz = 1.0e9f, maxz = -1.0e9f;
	int sx0 = 0, sy0 = 0, sx1 = 0, sy1 = 0;
	int world_n = 0;
	int screen_n = 0;
	int mats = g_xf_view_set && g_xf_proj_set;
	lstrcpynA(world, "unavailable", world_cap);
	lstrcpynA(screen, "unavailable", screen_cap);
	if (vb == nullptr || stride < 12 || num_verts == 0)
		return;
	if (FAILED(vb->Lock(0, 0, &bits, D3DLOCK_READONLY)) || bits == nullptr)
		return;
	step = num_verts > 24 ? num_verts / 24 : 1;
	if (step < 1)
		step = 1;
	start = base + min_index;
	for (i = 0; i < num_verts; i += step)
	{
		const float *v = reinterpret_cast<const float *>(static_cast<const BYTE *>(bits) + static_cast<size_t>(start + i) * stride);
		float x = v[0], y = v[1], z = v[2], w = 1.0f;
		float ndx, ndy;
		int sx, sy;
		if (x < minx) minx = x;
		if (x > maxx) maxx = x;
		if (z < minz) minz = z;
		if (z > maxz) maxz = z;
		world_n++;
		if (!mats)
			continue;
		if (g_xf_world_set)
			edmw_row_mul(&g_xf_world, x, y, z, 1.0f, &x, &y, &z, &w);
		edmw_row_mul(&g_xf_view, x, y, z, w, &x, &y, &z, &w);
		edmw_row_mul(&g_xf_proj, x, y, z, w, &x, &y, &z, &w);
		if (w > -1.0e-4f && w < 1.0e-4f)
			continue;
		ndx = x / w;
		ndy = y / w;
		sx = static_cast<int>((ndx * 0.5f + 0.5f) * static_cast<float>(g_vp_w) + static_cast<float>(g_vp_x));
		sy = static_cast<int>((-ndy * 0.5f + 0.5f) * static_cast<float>(g_vp_h) + static_cast<float>(g_vp_y));
		if (screen_n == 0 || sx < sx0) sx0 = sx;
		if (screen_n == 0 || sy < sy0) sy0 = sy;
		if (screen_n == 0 || sx > sx1) sx1 = sx;
		if (screen_n == 0 || sy > sy1) sy1 = sy;
		screen_n++;
	}
	vb->Unlock();
	if (world_n)
	{
		_snprintf(world, static_cast<size_t>(world_cap), "%.1f,%.1f,%.1f,%.1f", minx, minz, maxx, maxz);
		world[world_cap - 1] = 0;
	}
	if (screen_n)
		wsprintfA(screen, "%d,%d-%d,%d vpset=%d", sx0, sy0, sx1, sy1, g_vp_set);
}

static void edmw_offmap_begin(void)
{
	g_off_capture = 0;
	g_off_minx = 100000;
	g_off_projected = 0;
	g_off_draws = 0;
	g_off_left = 0;
	g_off_best_prims = 0;
	g_off_best_x = 100000;
	lstrcpynA(g_off_best_s0, "none", 96);
	lstrcpynA(g_off_best_scr, "unavailable", 80);
	if (!edmw_offmap_log() || !g_off_arm)
		return;
	g_off_capture = 1;
}

static void edmw_offmap_end(void)
{
	float pan;
	char en[16], color[16], table[16], vmode[16], range[16], clear[16];
	float start = 0.f, end = 0.f;
	int mapw = -1, maph = -1;
	if (!edmw_offmap_log())
		return;
	pan = *reinterpret_cast<volatile float *>(static_cast<uintptr_t>(0x0099FB60));
	if (g_off_capture)
	{
		unsigned root;
		g_off_done++;
		if (g_off_draws < 40 || (g_off_done % 45) != 0)
			return;
		root = *reinterpret_cast<unsigned *>(static_cast<uintptr_t>(0x0099EF20));
		if (g_fog_start_set)
			memcpy(&start, &g_fog_start_bits, 4);
		if (g_fog_end_set)
			memcpy(&end, &g_fog_end_bits, 4);
		if (root > 0x10000u && root < 0x80000000u)
		{
			mapw = *reinterpret_cast<int *>(root + 0x150);
			maph = *reinterpret_cast<int *>(root + 0x154);
		}
		edmw_log_always(
			"offmap frame en=%s sent=%u color=%s start=%.2f end=%.2f table=%s vmode=%s range=%s clear=%s draws=%u left=%u projected=%d minx=%d best_prims=%u best_s0=%s best_screen=%s pan=%.3f eye=%.1f,%.1f map=%d,%d\r\n",
			edmw_nofog_u(g_fog_en_set, g_fog_en, en, 16),
			edmw_nofog_fix() ? 0u : (g_fog_en_set ? g_fog_en : 0u),
			edmw_nofog_hex(g_fog_color_set, g_fog_color, color, 16),
			g_fog_start_set ? start : 0.f,
			g_fog_end_set ? end : 0.f,
			edmw_nofog_u(g_fog_table_set, g_fog_table, table, 16),
			edmw_nofog_u(g_fog_vmode_set, g_fog_vmode, vmode, 16),
			edmw_nofog_u(g_fog_range_set, g_fog_range, range, 16),
			edmw_nofog_hex(g_clear_set, g_clear_color, clear, 16),
			g_off_draws, g_off_left, g_off_projected, g_off_minx, g_off_best_prims,
			g_off_best_s0, g_off_best_scr, pan,
			*reinterpret_cast<volatile float *>(static_cast<uintptr_t>(0x0099FB34)),
			*reinterpret_cast<volatile float *>(static_cast<uintptr_t>(0x0099FB3C)),
			mapw, maph);
		return;
	}
	if (pan > 0.85f && pan < 3.0f)
		g_off_stable++;
	else
		g_off_stable = 0;
	if (g_off_stable >= 8)
		g_off_arm = 1;
}

static void edmw_offmap_game(char *out, int cap)
{
	unsigned *sp;
	int i;
	lstrcpynA(out, "unavailable", cap);
	__asm__ volatile("mov %%esp, %0" : "=r"(sp));
	for (i = 0; i < 32; i++)
	{
		char mod[96];
		edmw_mod_off(reinterpret_cast<void *>(static_cast<uintptr_t>(sp[i])), mod, (int)sizeof mod);
		if (strstr(mod, "Empires_DMW.exe") == nullptr && strstr(mod, "Low-Level Engine") == nullptr)
			continue;
		lstrcpynA(out, mod, cap);
		return;
	}
}

static void edmw_offmap_draw(UINT prims, int indexed, UINT base, UINT min_index, UINT num_verts, UINT stride, void *ra, DWORD shader)
{
	char world[64], screen[80], en[16], color[16], caller[96], game[96], fvf[16];
	const char *s0 = "none";
	int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
	int bare = 1;
	int off = 0;
	int edge = 0;
	float ex, ez;
	float wx0 = 0.f, wz0 = 0.f, wx1 = 0.f, wz1 = 0.f;
	struct Seen { unsigned ra; unsigned prims; unsigned stride; int edge; int cell; char s0[40]; };
	static Seen seen[96];
	static int nseen = 0;
	int i;
	int cell;
	if (!g_off_capture || prims == 0)
		return;
	g_off_draws++;
	if (g_stage8[0] != nullptr && g_stage8[0]->HdRel() != nullptr && g_stage8[0]->HdRel()[0] != 0)
	{
		s0 = g_stage8[0]->HdRel();
		bare = 0;
	}
	lstrcpynA(world, "unavailable", 64);
	lstrcpynA(screen, "unavailable", 80);
	if (indexed && num_verts > 0 && stride >= 12)
	{
		edmw_sea_box(base, min_index, num_verts, stride, world, 64, screen, 80);
		if (sscanf(screen, "%d,%d-%d,%d", &x0, &y0, &x1, &y1) == 4)
		{
			g_off_projected++;
			if (x0 < g_off_minx)
				g_off_minx = x0;
			if (x0 < g_off_best_x)
			{
				g_off_best_x = x0;
				g_off_best_prims = prims;
				lstrcpynA(g_off_best_s0, s0, 96);
				lstrcpynA(g_off_best_scr, screen, 80);
			}
			if (x0 < 80)
				g_off_left++;
			if (x0 < -40)
				edge |= 1;
			if (x1 > static_cast<int>(g_vp_w) + 40)
				edge |= 2;
			if (y0 < -40)
				edge |= 4;
			if (y1 > static_cast<int>(g_vp_h) + 40)
				edge |= 8;
			off = edge != 0;
		}
		if (sscanf(world, "%f,%f,%f,%f", &wx0, &wz0, &wx1, &wz1) == 4)
		{
			if ((wx1 - wx0) > 30.f || (wz1 - wz0) > 30.f)
				off = 1;
		}
	}
	if (!bare && !off)
		return;
	if (!(g_fog_en_set && g_fog_en) && !bare)
		return;
	if (g_off_draw_logs >= 220)
		return;
	ex = *reinterpret_cast<volatile float *>(static_cast<uintptr_t>(0x0099FB34));
	ez = *reinterpret_cast<volatile float *>(static_cast<uintptr_t>(0x0099FB3C));
	cell = static_cast<int>(ex / 40.f) * 64 + static_cast<int>(ez / 40.f);
	for (i = 0; i < nseen; i++)
	{
		if (seen[i].ra == static_cast<unsigned>(reinterpret_cast<uintptr_t>(ra)) &&
			seen[i].prims == prims && seen[i].stride == stride &&
			seen[i].edge == edge && seen[i].cell == cell &&
			lstrcmpA(seen[i].s0, s0) == 0)
			return;
	}
	if (nseen < 96)
	{
		seen[nseen].ra = static_cast<unsigned>(reinterpret_cast<uintptr_t>(ra));
		seen[nseen].prims = prims;
		seen[nseen].stride = stride;
		seen[nseen].edge = edge;
		seen[nseen].cell = cell;
		lstrcpynA(seen[nseen].s0, s0, 40);
		nseen++;
	}
	g_off_draw_logs++;
	edmw_mod_off(ra, caller, (int)sizeof caller);
	if (caller[0] == 0)
		lstrcpynA(caller, "unavailable", 96);
	edmw_offmap_game(game, (int)sizeof game);
	if (shader < 0x80000000u)
		wsprintfA(fvf, "%08X", shader);
	else
		lstrcpynA(fvf, "shader", 16);
	edmw_log_always(
		"offmap draw prims=%u indexed=%d stride=%u vb=%08X fvf=%s en=%s color=%s s0=%s ra=%s game=%s screen=%s world=%s eye=%.1f,%.1f edge=%d\r\n",
		prims, indexed, stride,
		static_cast<unsigned>(reinterpret_cast<uintptr_t>(g_edmw_vb[0])),
		fvf,
		edmw_nofog_u(g_fog_en_set, g_fog_en, en, 16),
		edmw_nofog_hex(g_fog_color_set, g_fog_color, color, 16),
		s0, caller, game, screen, world, ex, ez, edge);
}

/* Border sheets are the untextured stride-36 draws from the display DLL
   site orig+0x1DD75. Fog uses the color the game already set. No D3D Get*. */
static int edmw_offmap_skirt(UINT prims, UINT stride, void *ra)
{
	char caller[96];
	const char *rel;
	if (!edmw_offmap_brown() || !edmw_nofog_fix())
		return 0;
	if (stride != 36 || prims < 8)
		return 0;
	if (g_stage8[0] != nullptr)
	{
		rel = g_stage8[0]->HdRel();
		if (rel != nullptr && rel[0] != 0)
			return 0;
	}
	edmw_mod_off(ra, caller, (int)sizeof caller);
	return strstr(caller, "DX8HRTnLDisplay.orig+0x1DD75") != nullptr;
}

/* DrawTerrainFogOfWar multiplies the framebuffer (DESTCOLOR, ZERO).
   Rule C was written for the black shore sheets. This caller is not one of them. */
static int edmw_fow_keep(void *ra, DWORD src, DWORD dst)
{
	char caller[96];
	const char *rel;
	if (!edmw_fow_fix())
		return 0;
	if (src != D3DBLEND_DESTCOLOR || dst != D3DBLEND_ZERO)
		return 0;
	if (g_stage8[0] != nullptr)
	{
		rel = g_stage8[0]->HdRel();
		if (rel != nullptr && rel[0] != 0)
			return 0;
	}
	edmw_mod_off(ra, caller, (int)sizeof caller);
	return strstr(caller, "DX8HRTnLDisplay.orig+0x1DFFF") != nullptr;
}

static void edmw_tss_text(DWORD stage, int bit, DWORD value, char *buf, int cap)
{
	if (stage >= 8 || (g_tss_set[stage] & static_cast<unsigned char>(bit)) == 0)
		lstrcpynA(buf, "-", cap);
	else
		wsprintfA(buf, "%u", value);
}

/* Vertex colour, UV, and the fog state already recorded at SetRenderState.
   Upper half of the viewport is the far water. No D3D Get*. */
static void edmw_sea_water_extra(UINT base, UINT min_index, UINT num_verts, UINT stride, float pan)
{
	static int nfar = 0;
	static int nnear = 0;
	int *slot = pan < 0.98f ? &nnear : &nfar;
	IDirect3DVertexBuffer9 *vb;
	void *bits = nullptr;
	UINT step, start, i;
	unsigned far_n = 0, near_n = 0;
	unsigned far_amin = 255, far_amax = 0, near_amin = 255, near_amax = 0;
	unsigned far_r = 0, far_g = 0, far_b = 0, near_r = 0, near_g = 0, near_b = 0;
	float u0min = 1.0e9f, u0max = -1.0e9f, v0min = 1.0e9f, v0max = -1.0e9f;
	float u1min = 1.0e9f, u1max = -1.0e9f, v1min = 1.0e9f, v1max = -1.0e9f;
	int uv_n = 0;
	char fog[160];
	char samp[16], mag[16], mip[16], samp1[16], mag1[16], mip1[16];
	unsigned mid;
	if (*slot >= 3)
		return;
	vb = g_edmw_vb[0];
	if (vb == nullptr || stride < 28 || num_verts == 0)
		return;
	if (FAILED(vb->Lock(0, 0, &bits, D3DLOCK_READONLY)) || bits == nullptr)
		return;
	step = num_verts > 32 ? num_verts / 32 : 1;
	start = base + min_index;
	mid = g_vp_y + g_vp_h / 2u;
	for (i = 0; i < num_verts; i += step)
	{
		const BYTE *row = static_cast<const BYTE *>(bits) + static_cast<size_t>(start + i) * stride;
		const float *p = reinterpret_cast<const float *>(row);
		DWORD col = *reinterpret_cast<const DWORD *>(row + 24);
		unsigned a = (col >> 24) & 255u;
		unsigned r = (col >> 16) & 255u;
		unsigned g = (col >> 8) & 255u;
		unsigned b = col & 255u;
		float x = p[0], y = p[1], z = p[2], w = 1.0f;
		int sy = 0;
		int have = 0;
		if (g_xf_view_set && g_xf_proj_set)
		{
			if (g_xf_world_set)
				edmw_row_mul(&g_xf_world, x, y, z, 1.0f, &x, &y, &z, &w);
			edmw_row_mul(&g_xf_view, x, y, z, w, &x, &y, &z, &w);
			edmw_row_mul(&g_xf_proj, x, y, z, w, &x, &y, &z, &w);
			if (w < -1.0e-4f || w > 1.0e-4f)
			{
				sy = static_cast<int>((-(y / w) * 0.5f + 0.5f) * static_cast<float>(g_vp_h) + static_cast<float>(g_vp_y));
				have = 1;
			}
		}
		if (have && static_cast<unsigned>(sy) < mid)
		{
			far_n++;
			far_r += r; far_g += g; far_b += b;
			if (a < far_amin) far_amin = a;
			if (a > far_amax) far_amax = a;
		}
		else
		{
			near_n++;
			near_r += r; near_g += g; near_b += b;
			if (a < near_amin) near_amin = a;
			if (a > near_amax) near_amax = a;
		}
		if (stride >= 44)
		{
			const float *uv0 = reinterpret_cast<const float *>(row + 28);
			const float *uv1 = reinterpret_cast<const float *>(row + 36);
			if (uv0[0] < u0min) u0min = uv0[0];
			if (uv0[0] > u0max) u0max = uv0[0];
			if (uv0[1] < v0min) v0min = uv0[1];
			if (uv0[1] > v0max) v0max = uv0[1];
			if (uv1[0] < u1min) u1min = uv1[0];
			if (uv1[0] > u1max) u1max = uv1[0];
			if (uv1[1] < v1min) v1min = uv1[1];
			if (uv1[1] > v1max) v1max = uv1[1];
			uv_n++;
		}
	}
	vb->Unlock();
	(*slot)++;
	if (g_vd_rs_set[28])
	{
		float fstart = 0, fend = 0;
		memcpy(&fstart, &g_vd_rs[36], 4);
		memcpy(&fend, &g_vd_rs[37], 4);
		_snprintf(fog, sizeof fog, "en=%u color=%08X start=%.1f end=%.1f table=%u density=%08X range=%u vmode=%u",
			g_vd_rs_set[28] ? g_vd_rs[28] : 0u,
			g_vd_rs_set[34] ? g_vd_rs[34] : 0u,
			g_vd_rs_set[36] ? fstart : 0.0f,
			g_vd_rs_set[37] ? fend : 0.0f,
			g_vd_rs_set[35] ? g_vd_rs[35] : 0u,
			g_vd_rs_set[38] ? g_vd_rs[38] : 0u,
			g_vd_rs_set[48] ? g_vd_rs[48] : 0u,
			g_vd_rs_set[140] ? g_vd_rs[140] : 0u);
	}
	else
		lstrcpynA(fog, "unavailable", sizeof fog);
	if ((g_vd_mask[0] & (1u << 17)) != 0)
		wsprintfA(samp, "%u", g_vd_sub[0][17]);
	else
		lstrcpynA(samp, "-", 16);
	if ((g_vd_mask[0] & (1u << 16)) != 0)
		wsprintfA(mag, "%u", g_vd_sub[0][16]);
	else
		lstrcpynA(mag, "-", 16);
	if ((g_vd_mask[0] & (1u << 18)) != 0)
		wsprintfA(mip, "%u", g_vd_sub[0][18]);
	else
		lstrcpynA(mip, "-", 16);
	if ((g_vd_mask[1] & (1u << 17)) != 0)
		wsprintfA(samp1, "%u", g_vd_sub[1][17]);
	else
		lstrcpynA(samp1, "-", 16);
	if ((g_vd_mask[1] & (1u << 16)) != 0)
		wsprintfA(mag1, "%u", g_vd_sub[1][16]);
	else
		lstrcpynA(mag1, "-", 16);
	if ((g_vd_mask[1] & (1u << 18)) != 0)
		wsprintfA(mip1, "%u", g_vd_sub[1][18]);
	else
		lstrcpynA(mip1, "-", 16);
	edmw_log_always("sea vert n=%d pan=%.6f far=%u rgb=%u,%u,%u a=%u-%u near=%u rgb=%u,%u,%u a=%u-%u uv0=%.2f,%.2f-%.2f,%.2f uv1=%.2f,%.2f-%.2f,%.2f fog=%s min0=%s mag0=%s mip0=%s min1=%s mag1=%s mip1=%s\r\n",
		*slot, pan, far_n,
		far_n ? far_r / far_n : 0u, far_n ? far_g / far_n : 0u, far_n ? far_b / far_n : 0u,
		far_n ? far_amin : 0u, far_n ? far_amax : 0u,
		near_n, near_n ? near_r / near_n : 0u, near_n ? near_g / near_n : 0u, near_n ? near_b / near_n : 0u,
		near_n ? near_amin : 0u, near_n ? near_amax : 0u,
		uv_n ? u0min : 0.0f, uv_n ? v0min : 0.0f, uv_n ? u0max : 0.0f, uv_n ? v0max : 0.0f,
		uv_n ? u1min : 0.0f, uv_n ? v1min : 0.0f, uv_n ? u1max : 0.0f, uv_n ? v1max : 0.0f,
		fog, samp, mag, mip, samp1, mag1, mip1);
}

/* Draw-time water line. Uses the blend and cop1 values the rules already
   read, plus stage state recorded at SetTextureStageState. No D3D Get*.
   Pan 1.000 and the closer pan each have their own budgets. */
static void edmw_sea_batch(UINT prims, UINT stride, DWORD cop1, DWORD blend, DWORD src, DWORD dst, int pale, int border,
	UINT base, UINT min_index, UINT num_verts)
{
	const char *s0 = "-";
	const char *s1 = "-";
	int water = 0;
	int sheet = 0;
	int tested = 0;
	const char *rule = "-";
	const char *decision = "DRAW";
	const char *kind;
	float pan;
	float eye_x;
	float eye_z;
	int pan_close;
	int mats;
	char sig[360];
	char *last;
	int *count;
	int limit;
	if (!edmw_sea_on())
		return;
	if (g_stage8[0] != nullptr && g_stage8[0]->HdRel() != nullptr && g_stage8[0]->HdRel()[0] != 0)
		s0 = g_stage8[0]->HdRel();
	if (g_stage8[1] != nullptr && g_stage8[1]->HdRel() != nullptr && g_stage8[1]->HdRel()[0] != 0)
		s1 = g_stage8[1]->HdRel();
	sheet = (strstr(s0, "water1") != nullptr || strstr(s0, "water2") != nullptr ||
		strstr(s0, "advancedwater") != nullptr || strstr(s1, "water1") != nullptr ||
		strstr(s1, "water2") != nullptr || strstr(s1, "advancedwater") != nullptr);
	water = sheet || (s0[0] != '-' && strstr(s0, "water") != nullptr) ||
		(s1[0] != '-' && strstr(s1, "water") != nullptr);
	pan = *reinterpret_cast<volatile float *>(static_cast<uintptr_t>(0x0099FB60));
	eye_x = *reinterpret_cast<volatile float *>(static_cast<uintptr_t>(0x0099FB34));
	eye_z = *reinterpret_cast<volatile float *>(static_cast<uintptr_t>(0x0099FB3C));
	pan_close = pan < 0.98f;
	mats = (g_xf_view_set && g_xf_proj_set) ? 1 : 0;
	if (g_water_close_keep && pale && cop1 != D3DTOP_BLENDCURRENTALPHA && prims >= 5000 && pan_close)
	{
		rule = "A";
		decision = "SKIP";
		tested = 1;
	}
	else if (!pale && !border && prims >= 800 && (stride == 36 || stride == 44) && blend &&
		src == D3DBLEND_SRCALPHA &&
		((stride == 36 && dst == D3DBLEND_ONE) || (stride == 44 && dst == D3DBLEND_INVSRCALPHA)))
	{
		rule = "B";
		decision = "SKIP";
		tested = 1;
	}
	else if (pale || border)
	{
		rule = pale ? "A" : "border";
		decision = "KEEP";
		tested = 1;
	}
	else if (prims >= 100 && blend)
	{
		rule = "C";
		decision = "SKIP";
		tested = 1;
	}
	if (!water && !tested)
		return;
	wsprintfA(sig, "%u|%u|%u|%s|%s|%s|%s|%d|%d|%d",
		prims, stride, static_cast<unsigned>(cop1), s0, s1, rule, decision,
		static_cast<int>(eye_x / 80.0f), static_cast<int>(eye_z / 80.0f), mats);
	{
		static char far_s[360], near_s[360], far_w[360], near_w[360], far_o[360], near_o[360];
		static int far_sn = 0, near_sn = 0, far_wn = 0, near_wn = 0, far_on = 0, near_on = 0;
		char world[64], screen[64], cop0[16], ca1[16], ca2[16], aop0[16], aop1[16];
		char tech[96], kept[96], mat[96];
		if (sheet)
		{
			last = pan_close ? near_s : far_s;
			count = pan_close ? &near_sn : &far_sn;
			limit = 48;
			kind = "sheet";
		}
		else if (water)
		{
			last = pan_close ? near_w : far_w;
			count = pan_close ? &near_wn : &far_wn;
			limit = 32;
			kind = "water";
		}
		else
		{
			last = pan_close ? near_o : far_o;
			count = pan_close ? &near_on : &far_on;
			limit = 96;
			kind = "other";
		}
		if (lstrcmpA(sig, last) == 0)
			return;
		if (*count >= limit)
		{
			if (*count == limit)
			{
				(*count)++;
				edmw_log_always("sea cap bucket=%s kind=%s\r\n", pan_close ? "0.916667" : "1.000", kind);
			}
			return;
		}
		(*count)++;
		lstrcpynA(last, sig, 360);
		edmw_sea_box(base, min_index, num_verts, stride, world, 64, screen, 64);
		edmw_tss_text(0, 1, g_tss_cop[0], cop0, 16);
		edmw_tss_text(1, 2, g_tss_ca1[1], ca1, 16);
		edmw_tss_text(1, 4, g_tss_ca2[1], ca2, 16);
		edmw_tss_text(0, 8, g_tss_aop[0], aop0, 16);
		edmw_tss_text(1, 8, g_tss_aop[1], aop1, 16);
		if (edmw_draw_tech != 0)
			wsprintfA(tech, "%08X q=%u (0x%X) class=%u (0x%X) obj=%u (0x%X)",
				edmw_draw_tech, edmw_draw_quality, edmw_draw_quality, edmw_draw_class, edmw_draw_class,
				edmw_draw_objclass, edmw_draw_objclass);
		else
			lstrcpynA(tech, "unavailable", 96);
		if (edmw_kept_tech != 0)
			wsprintfA(kept, "%08X q=%u (0x%X) class=%u (0x%X)",
				edmw_kept_tech, edmw_kept_quality, edmw_kept_quality, edmw_kept_class, edmw_kept_class);
		else
			lstrcpynA(kept, "unavailable", 96);
		if (edmw_mat_slot != 0)
			wsprintfA(mat, "slot=%08X enum=%u (0x%X) stage=%u tex=%08X",
				edmw_mat_slot, edmw_mat_enum, edmw_mat_enum, edmw_mat_stage, edmw_mat_tex);
		else
			lstrcpynA(mat, "unavailable", 96);
		edmw_log_always("sea draw n=%d bucket=%s pan=%.6f eye=%.1f,%.1f prims=%u stride=%u cop0=%s cop1=%u ca1=%s ca2=%s aop0=%s aop1=%s blend=%u src=%u dst=%u s0=%s s1=%s rule=%s decision=%s get=%s kept=%s mat=%s world=%s screen=%s\r\n",
			*count, pan_close ? "0.916667" : "1.000", pan, eye_x, eye_z, prims, stride,
			cop0, static_cast<unsigned>(cop1), ca1, ca2, aop0, aop1,
			static_cast<unsigned>(blend), static_cast<unsigned>(src), static_cast<unsigned>(dst),
			s0, s1, rule, decision, tech, kept, mat, world, screen);
		if (strstr(s0, "water1") != nullptr && lstrcmpA(decision, "KEEP") == 0)
			edmw_sea_water_extra(base, min_index, num_verts, stride, pan);
	}
}

static int g_nw_phase = 0;
static int g_nw_open = 0;
static int g_nw_stable = 0;
static int g_nw_count = 0;
static int g_nw_water = 0;
static int g_nw_skip = 0;
static int g_nw_small = 0;
static int g_nw_wait_n = 0;

static void edmw_nowater_eye(float *ex, float *ez, float *pan)
{
	*pan = *reinterpret_cast<volatile float *>(static_cast<uintptr_t>(0x0099FB60));
	*ex = *reinterpret_cast<volatile float *>(static_cast<uintptr_t>(0x0099FB34));
	*ez = *reinterpret_cast<volatile float *>(static_cast<uintptr_t>(0x0099FB3C));
}

static int edmw_nowater_settled(float ex, float ez, float pan)
{
	return pan > 0.99f && ex > 184.2f && ex < 184.8f && ez > 23.0f && ez < 24.2f;
}

static void edmw_nowater_end_frame(void)
{
	float ex, ez, pan;
	if (!edmw_nowater_on() || g_nw_phase >= 4)
		return;
	edmw_nowater_eye(&ex, &ez, &pan);
	if (g_nw_open)
	{
		edmw_log_always("nowater frame end zoom=%s draws=%d water1=%d skipped=%d small=%d eye=%.2f,%.2f pan=%.6f cap=0\r\n",
			g_nw_phase == 1 ? "639" : "in", g_nw_count, g_nw_water, g_nw_skip, g_nw_small, ex, ez, pan);
		g_nw_open = 0;
		g_nw_phase = (g_nw_phase == 1) ? 2 : 4;
		return;
	}
	if (g_nw_phase == 0)
	{
		if (edmw_nowater_settled(ex, ez, pan))
			g_nw_stable++;
		else
			g_nw_stable = 0;
		if (g_nw_wait_n < 24)
		{
			g_nw_wait_n++;
			edmw_log_always("nowater wait n=%d eye=%.2f,%.2f pan=%.6f stable=%d\r\n",
				g_nw_wait_n, ex, ez, pan, g_nw_stable);
		}
		if (g_nw_stable >= 8)
		{
			g_nw_phase = 1;
			g_nw_open = 1;
			g_nw_count = 0;
			g_nw_water = 0;
			g_nw_skip = 0;
			g_nw_small = 0;
			edmw_log_always("nowater frame begin zoom=639 eye=%.2f,%.2f pan=%.6f\r\n", ex, ez, pan);
		}
		return;
	}
	if (g_nw_phase == 2 && pan < 0.98f)
	{
		g_nw_phase = 3;
		g_nw_open = 1;
		g_nw_count = 0;
		g_nw_water = 0;
		g_nw_skip = 0;
		g_nw_small = 0;
		edmw_log_always("nowater frame begin zoom=in eye=%.2f,%.2f pan=%.6f\r\n", ex, ez, pan);
	}
}

static void edmw_nowater_draw(UINT prims, UINT stride, DWORD cop1, DWORD blend, DWORD src, DWORD dst,
	int pale, int border, UINT base, UINT min_index, UINT num_verts, void *ra, int big)
{
	const char *s0 = "-";
	const char *s1 = "-";
	const char *s2 = "-";
	const char *s3 = "-";
	const char *rule = "-";
	const char *decision = "DRAW";
	char world[64];
	char screen[64];
	char mod[160];
	char cop0[16];
	float ex, ez, pan;
	int overlap;
	int water;
	if (!g_nw_open)
		return;
	if (g_stage8[0] != nullptr && g_stage8[0]->HdRel() != nullptr && g_stage8[0]->HdRel()[0] != 0)
		s0 = g_stage8[0]->HdRel();
	if (g_stage8[1] != nullptr && g_stage8[1]->HdRel() != nullptr && g_stage8[1]->HdRel()[0] != 0)
		s1 = g_stage8[1]->HdRel();
	if (g_stage8[2] != nullptr && g_stage8[2]->HdRel() != nullptr && g_stage8[2]->HdRel()[0] != 0)
		s2 = g_stage8[2]->HdRel();
	if (g_stage8[3] != nullptr && g_stage8[3]->HdRel() != nullptr && g_stage8[3]->HdRel()[0] != 0)
		s3 = g_stage8[3]->HdRel();
	water = strstr(s0, "water1") != nullptr || strstr(s1, "water1") != nullptr;
	if (!big && !water && prims < 100)
	{
		g_nw_small++;
		return;
	}
	edmw_nowater_eye(&ex, &ez, &pan);
	if (g_water_close_keep && pale && cop1 != D3DTOP_BLENDCURRENTALPHA && prims >= 5000 && pan < 0.98f)
	{
		rule = "A";
		decision = "SKIP";
	}
	else if (!pale && !border && prims >= 800 && (stride == 36 || stride == 44) && blend &&
		src == D3DBLEND_SRCALPHA &&
		((stride == 36 && dst == D3DBLEND_ONE) || (stride == 44 && dst == D3DBLEND_INVSRCALPHA)))
	{
		rule = "B";
		decision = "SKIP";
	}
	else if (pale || border)
	{
		rule = pale ? "A" : "border";
		decision = "KEEP";
	}
	else if (prims >= 100 && blend && big)
	{
		rule = "C";
		decision = "SKIP";
	}
	if (lstrcmpA(decision, "SKIP") == 0)
		g_nw_skip++;
	if (water)
		g_nw_water++;
	g_nw_count++;
	if ((g_tss_set[0] & 1u) != 0)
		wsprintfA(cop0, "%u", g_tss_cop[0]);
	else
		lstrcpynA(cop0, "-", 16);
	if (big && (prims >= 50 || water || stride == 44 || stride == 36))
		edmw_sea_box(base, min_index, num_verts, stride, world, 64, screen, 64);
	else
	{
		lstrcpynA(world, "unavailable", 64);
		lstrcpynA(screen, "unavailable", 64);
	}
	overlap = -1;
	if (screen[0] != 'u')
	{
		int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
		if (sscanf(screen, "%d,%d-%d,%d", &x0, &y0, &x1, &y1) == 4)
			overlap = (x1 >= 150 && x0 <= 3700 && y1 >= 400 && y0 <= 1900) ? 1 : 0;
	}
	edmw_mod_off(ra, mod, sizeof mod);
	if (blend == 0xFFFFFFFFu)
		edmw_log_always("nowater draw n=%d zoom=%s ra=%s prims=%u stride=%u base=%u min=%u nvert=%u cop0=%s cop1=%u blend=unavailable src=unavailable dst=unavailable s0=%s s1=%s s2=%s s3=%s rule=%s decision=%s overlap=%d world=%s screen=%s eye=%.2f,%.2f pan=%.6f rt=%s\r\n",
			g_nw_count, g_nw_phase == 1 ? "639" : "in", mod[0] ? mod : "unavailable",
			prims, stride, base, min_index, num_verts, cop0, static_cast<unsigned>(cop1),
			s0, s1, s2, s3, rule, decision, overlap, world, screen, ex, ez, pan, big ? "big" : "small");
	else
		edmw_log_always("nowater draw n=%d zoom=%s ra=%s prims=%u stride=%u base=%u min=%u nvert=%u cop0=%s cop1=%u blend=%u src=%u dst=%u s0=%s s1=%s s2=%s s3=%s rule=%s decision=%s overlap=%d world=%s screen=%s eye=%.2f,%.2f pan=%.6f rt=%s\r\n",
			g_nw_count, g_nw_phase == 1 ? "639" : "in", mod[0] ? mod : "unavailable",
			prims, stride, base, min_index, num_verts, cop0, static_cast<unsigned>(cop1),
			static_cast<unsigned>(blend), static_cast<unsigned>(src), static_cast<unsigned>(dst),
			s0, s1, s2, s3, rule, decision, overlap, world, screen, ex, ez, pan, big ? "big" : "small");
}

static int g_traf_phase = 0;
static int g_traf_open = 0;
static int g_traf_stable = 0;
static int g_traf_n = 0;

static void edmw_traf_end_frame(void)
{
	float ex, ez, pan;
	if (!edmw_traf_on() || g_traf_phase >= 2)
		return;
	edmw_nowater_eye(&ex, &ez, &pan);
	if (g_traf_open)
	{
		edmw_log_always("traf frame end draws=%d eye=%.2f,%.2f pan=%.6f cap=0\r\n",
			g_traf_n, ex, ez, pan);
		g_traf_open = 0;
		g_traf_phase = 2;
		return;
	}
	if (ex > 136.5f && ex < 139.5f && ez > 22.5f && ez < 25.5f && pan > 0.99f)
		g_traf_stable++;
	else
		g_traf_stable = 0;
	if (g_traf_stable >= 8)
	{
		g_traf_phase = 1;
		g_traf_open = 1;
		g_traf_n = 0;
		edmw_log_always("traf frame begin eye=%.2f,%.2f pan=%.6f\r\n", ex, ez, pan);
	}
}

static void edmw_traf_draw(UINT prims, UINT stride, DWORD cop1, DWORD blend, DWORD src, DWORD dst,
	int pale, int border, UINT base, UINT min_index, UINT num_verts, void *ra)
{
	const char *s0 = "-";
	const char *s1 = "-";
	const char *rule = "-";
	const char *decision = "DRAW";
	char world[64];
	char screen[64];
	char mod[160];
	int overlap = -1;
	int wonder = 0;
	float ex, ez, pan;
	if (!g_traf_open)
		return;
	if (g_stage8[0] != nullptr && g_stage8[0]->HdRel() != nullptr && g_stage8[0]->HdRel()[0] != 0)
		s0 = g_stage8[0]->HdRel();
	if (g_stage8[1] != nullptr && g_stage8[1]->HdRel() != nullptr && g_stage8[1]->HdRel()[0] != 0)
		s1 = g_stage8[1]->HdRel();
	wonder = strstr(s0, "wonder") != nullptr || strstr(s1, "wonder") != nullptr ||
		strstr(s0, "xuk") != nullptr || strstr(s1, "xuk") != nullptr;
	edmw_sea_box(base, min_index, num_verts, stride, world, 64, screen, 64);
	if (screen[0] != 'u')
	{
		int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
		if (sscanf(screen, "%d,%d-%d,%d", &x0, &y0, &x1, &y1) == 4)
			overlap = (x1 >= 1500 && x0 <= 2300 && y1 >= 1000 && y0 <= 1600) ? 1 : 0;
	}
	if (!wonder && overlap != 1)
		return;
	if (g_water_close_keep && pale && cop1 != D3DTOP_BLENDCURRENTALPHA && prims >= 5000)
	{
		rule = "A";
		decision = "SKIP";
	}
	else if (!pale && !border && prims >= 800 && (stride == 36 || stride == 44) && blend &&
		src == D3DBLEND_SRCALPHA &&
		((stride == 36 && dst == D3DBLEND_ONE) || (stride == 44 && dst == D3DBLEND_INVSRCALPHA)))
	{
		rule = "B";
		decision = "SKIP";
	}
	else if (pale || border)
	{
		rule = pale ? "A" : "border";
		decision = "KEEP";
	}
	else if (prims >= 100 && blend)
	{
		rule = "C";
		decision = "SKIP";
	}
	g_traf_n++;
	edmw_nowater_eye(&ex, &ez, &pan);
	edmw_mod_off(ra, mod, sizeof mod);
	edmw_log_always("traf draw n=%d ra=%s prims=%u stride=%u base=%u min=%u nvert=%u cop1=%u blend=%u src=%u dst=%u s0=%s s1=%s rule=%s decision=%s overlap=%d world=%s screen=%s\r\n",
		g_traf_n, mod[0] ? mod : "unavailable", prims, stride, base, min_index, num_verts,
		static_cast<unsigned>(cop1), static_cast<unsigned>(blend), static_cast<unsigned>(src),
		static_cast<unsigned>(dst), s0, s1, rule, decision, overlap, world, screen);
	(void)ex; (void)ez; (void)pan;
}

static void edmw_nofog_end_frame(void)
{
	float ex, ez, pan, zoom, clip;
	char en[16], color[16], clear[16];
	if (!edmw_nofog_on() || g_nofog_done)
		return;
	edmw_nowater_eye(&ex, &ez, &pan);
	if (g_nofog_capture)
	{
		unsigned root = *reinterpret_cast<unsigned *>(static_cast<uintptr_t>(0x0099EF20));
		int mapw = -1, maph = -1, mmesh = -1;
		float zn = 0.f, zf = 0.f, ey = 0.f;
		memcpy(&zoom, reinterpret_cast<void *>(static_cast<uintptr_t>(0x007EE8A0)), 4);
		memcpy(&clip, reinterpret_cast<void *>(static_cast<uintptr_t>(0x007EE8A4)), 4);
		memcpy(&ey, reinterpret_cast<void *>(static_cast<uintptr_t>(0x0099FB38)), 4);
		if (root > 0x10000u && root < 0x80000000u)
		{
			mapw = *reinterpret_cast<int *>(root + 0x150);
			maph = *reinterpret_cast<int *>(root + 0x154);
			unsigned mesh = *reinterpret_cast<unsigned *>(root + 0x24);
			if (mesh > 0x10000u && mesh < 0x80000000u)
				mmesh = *reinterpret_cast<int *>(mesh + 0xD8);
		}
		if (g_xf_proj_set && g_xf_proj._33 != 1.f)
		{
			zf = g_xf_proj._43 / (g_xf_proj._33 - 1.f);
			if (g_xf_proj._33 != 0.f)
				zn = g_xf_proj._43 / g_xf_proj._33;
		}
		edmw_log_always("nofog frame en=%s color=%s clear=%s draws_on=%u draws_off=%u zoom=%.2f clip=%.2f eye=%.2f,%.2f,%.2f pan=%.6f top=%d map=%d,%d mesh=%d zn=%.2f zf=%.2f proj=%d hor_y=%d hor_prims=%u hor_s0=%s hor_world=%s hor_screen=%s\r\n",
			edmw_nofog_u(g_fog_en_set, g_fog_en, en, 16),
			edmw_nofog_hex(g_fog_color_set, g_fog_color, color, 16),
			edmw_nofog_hex(g_clear_set, g_clear_color, clear, 16),
			g_fog_draws_on, g_fog_draws_off, zoom, clip, ex, ey, ez, pan, g_nofog_top,
			mapw, maph, mmesh, zn, zf, g_xf_proj_set, g_hor_y, g_hor_prims,
			g_hor_s0, g_hor_world, g_hor_screen);
		g_nofog_done = 1;
		g_nofog_capture = 0;
		return;
	}
	/* Menu pan sits near 0.5. The saved match view is pan 1 at this eye. */
	if (pan > 0.90f && pan < 1.15f && ex > 140.f && ex < 190.f)
		g_nofog_stable++;
	else
		g_nofog_stable = 0;
	if (g_nofog_stable >= 8)
		g_nofog_arm = 1;
}

static void edmw_nofog_count_draw(UINT prims, int indexed, UINT base, UINT min_index, UINT num_verts, UINT stride)
{
	const char *s0 = "-";
	char screen[64];
	char world[64];
	char en[16], color[16];
	int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
	int top = 0;
	if (!g_nofog_capture || prims == 0)
		return;
	if (g_fog_en_set && g_fog_en)
		g_fog_draws_on++;
	else
		g_fog_draws_off++;
	if (indexed && prims >= 100 && num_verts > 0 && stride > 0)
	{
		char tworld[64], tscreen[64];
		int tx0, ty0, tx1, ty1;
		edmw_sea_box(base, min_index, num_verts, stride, tworld, 64, tscreen, 64);
		if (sscanf(tscreen, "%d,%d-%d,%d", &tx0, &ty0, &tx1, &ty1) == 4 && ty0 < g_hor_y && ty0 > -2000)
		{
			const char *ts0 = "-";
			g_hor_y = ty0;
			g_hor_prims = prims;
			if (g_stage8[0] != nullptr && g_stage8[0]->HdRel() != nullptr && g_stage8[0]->HdRel()[0] != 0)
				ts0 = g_stage8[0]->HdRel();
			lstrcpynA(g_hor_s0, ts0, 80);
			lstrcpynA(g_hor_world, tworld, 64);
			lstrcpynA(g_hor_screen, tscreen, 64);
		}
	}
	if (!indexed || g_nofog_top >= 12)
		return;
	if (prims > 2 && prims < 200)
		return;
	if (g_stage8[0] != nullptr && g_stage8[0]->HdRel() != nullptr && g_stage8[0]->HdRel()[0] != 0)
		s0 = g_stage8[0]->HdRel();
	lstrcpynA(screen, "unavailable", 64);
	if (num_verts > 0 && stride > 0)
	{
		edmw_sea_box(base, min_index, num_verts, stride, world, 64, screen, 64);
		if (sscanf(screen, "%d,%d-%d,%d", &x0, &y0, &x1, &y1) == 4)
			top = y0 < 700;
	}
	if (screen[0] != 'u' && !top)
		return;
	if (screen[0] == 'u' && prims < 800)
		return;
	g_nofog_top++;
	edmw_log_always("nofog draw prims=%u indexed=%d en=%s color=%s s0=%s screen=%s\r\n",
		prims, indexed,
		edmw_nofog_u(g_fog_en_set, g_fog_en, en, 16),
		edmw_nofog_hex(g_fog_color_set, g_fog_color, color, 16),
		s0, screen);
}

struct FwSlot {
	unsigned prims, stride, cop1, blend, src, dst, mip0, mip1, count;
	int blend_set, src_set, dst_set, mip0_set, mip1_set, cop_set;
	char s0[48], s1[48];
};

static FwSlot g_fw_slot[24];
static int g_fw_slots = 0;
static unsigned g_fw_dips = 0, g_fw_water = 0, g_fw_over = 0;
static int g_fw_stable = 0;
static int g_fw_have = 0;
static float g_fw_pan = -1000.f;

static const char *fw_u(int set, DWORD value, char *buf, int cap)
{
	if (!set)
	{
		lstrcpynA(buf, "unavailable", cap);
		return buf;
	}
	wsprintfA(buf, "%u", value);
	return buf;
}

static int fw_is_water(const char *s)
{
	return s != nullptr && s[0] != 0 && (strstr(s, "water") != nullptr || strstr(s, "caust") != nullptr);
}

static void edmw_farwater_begin(void)
{
	g_fw_slots = 0;
	g_fw_dips = 0;
	g_fw_water = 0;
	g_fw_over = 0;
}

static void edmw_farwater_note(UINT prims, UINT stride)
{
	const char *s0 = "-";
	const char *s1 = "-";
	unsigned cop1 = 0;
	int cop_set = 0;
	int i;
	if (!edmw_farwater_on() || prims == 0)
		return;
	g_fw_dips++;
	if (g_stage8[0] != nullptr && g_stage8[0]->HdRel() != nullptr && g_stage8[0]->HdRel()[0] != 0)
		s0 = g_stage8[0]->HdRel();
	if (g_stage8[1] != nullptr && g_stage8[1]->HdRel() != nullptr && g_stage8[1]->HdRel()[0] != 0)
		s1 = g_stage8[1]->HdRel();
	if (!fw_is_water(s0) && !fw_is_water(s1))
		return;
	g_fw_water++;
	if ((g_tss_set[1] & 1u) != 0)
	{
		cop1 = g_tss_cop[1];
		cop_set = 1;
	}
	for (i = 0; i < g_fw_slots; i++)
	{
		FwSlot *s = &g_fw_slot[i];
		if (s->prims == prims && s->stride == stride && s->cop1 == cop1 && s->cop_set == cop_set &&
			s->blend == g_fw_blend && s->blend_set == g_fw_blend_set &&
			s->src == g_fw_src && s->src_set == g_fw_src_set &&
			s->dst == g_fw_dst && s->dst_set == g_fw_dst_set &&
			s->mip0 == g_fw_mip[0] && s->mip0_set == ((g_fw_samp[0] & 4u) != 0) &&
			s->mip1 == g_fw_mip[1] && s->mip1_set == ((g_fw_samp[1] & 4u) != 0) &&
			lstrcmpA(s->s0, s0) == 0 && lstrcmpA(s->s1, s1) == 0)
		{
			s->count++;
			return;
		}
	}
	if (g_fw_slots >= 24)
	{
		g_fw_over++;
		return;
	}
	{
		FwSlot *s = &g_fw_slot[g_fw_slots++];
		memset(s, 0, sizeof *s);
		s->prims = prims;
		s->stride = stride;
		s->cop1 = cop1;
		s->cop_set = cop_set;
		s->blend = g_fw_blend;
		s->blend_set = g_fw_blend_set;
		s->src = g_fw_src;
		s->src_set = g_fw_src_set;
		s->dst = g_fw_dst;
		s->dst_set = g_fw_dst_set;
		s->mip0 = g_fw_mip[0];
		s->mip0_set = (g_fw_samp[0] & 4u) != 0;
		s->mip1 = g_fw_mip[1];
		s->mip1_set = (g_fw_samp[1] & 4u) != 0;
		s->count = 1;
		lstrcpynA(s->s0, s0, 48);
		lstrcpynA(s->s1, s1, 48);
	}
}

static void edmw_farwater_end(void)
{
	float pan, ex, ez, ey, zoom, clip, camclip;
	int i;
	if (!edmw_farwater_on())
		return;
	pan = *reinterpret_cast<volatile float *>(static_cast<uintptr_t>(0x0099FB60));
	ex = *reinterpret_cast<volatile float *>(static_cast<uintptr_t>(0x0099FB34));
	ey = *reinterpret_cast<volatile float *>(static_cast<uintptr_t>(0x0099FB38));
	ez = *reinterpret_cast<volatile float *>(static_cast<uintptr_t>(0x0099FB3C));
	if (pan < 0.05f || pan > 4.f || ex < 50.f)
	{
		g_fw_stable = 0;
		return;
	}
	if (g_fw_have && (pan > g_fw_pan + 0.02f || pan < g_fw_pan - 0.02f))
	{
		g_fw_stable = 0;
		g_fw_have = 0;
	}
	g_fw_stable++;
	if (g_fw_stable < 8 || g_fw_have)
		return;
	g_fw_have = 1;
	g_fw_pan = pan;
	memcpy(&zoom, reinterpret_cast<void *>(static_cast<uintptr_t>(0x007EE8A0)), 4);
	memcpy(&clip, reinterpret_cast<void *>(static_cast<uintptr_t>(0x007EE8A4)), 4);
	memcpy(&camclip, reinterpret_cast<void *>(static_cast<uintptr_t>(0x0099FA60 + 0x1c)), 4);
	edmw_log_always("farwater sum pan=%.4f zoom=%.2f clip=%.2f camclip=%.2f eye=%.2f,%.2f,%.2f dips=%u water=%u slots=%d over=%u\r\n",
		pan, zoom, clip, camclip, ex, ey, ez, g_fw_dips, g_fw_water, g_fw_slots, g_fw_over);
	for (i = 0; i < g_fw_slots; i++)
	{
		FwSlot *s = &g_fw_slot[i];
		char cop[16], blend[16], src[16], dst[16], mip0[16], mip1[16];
		edmw_log_always("farwater slot i=%d count=%u prims=%u stride=%u cop1=%s blend=%s src=%s dst=%s mip0=%s mip1=%s s0=%s s1=%s\r\n",
			i, s->count, s->prims, s->stride,
			fw_u(s->cop_set, s->cop1, cop, 16),
			fw_u(s->blend_set, s->blend, blend, 16),
			fw_u(s->src_set, s->src, src, 16),
			fw_u(s->dst_set, s->dst, dst, 16),
			fw_u(s->mip0_set, s->mip0, mip0, 16),
			fw_u(s->mip1_set, s->mip1, mip1, 16),
			s->s0, s->s1);
	}
	edmw_farwater_pred_dump();
}

static unsigned edmw_fow_off(void *ra)
{
	static const char kPref[] = "DX8HRTnLDisplay.orig+0x";
	char caller[96];
	const char *p;
	edmw_mod_off(ra, caller, (int)sizeof caller);
	p = strstr(caller, kPref);
	if (p == nullptr)
		return 0;
	return strtoul(p + (sizeof(kPref) - 1), nullptr, 16);
}

static int g_fow_probe_on = 0;
static int g_fow_probe_z = 0;
static int g_fow_probe_blend = 0;
static int g_fow_probe_cop = 0;
static int g_fow_probe_ca = 0;

static void edmw_fow_probe_begin(IDirect3DDevice9 *dev, unsigned off)
{
	int mode = edmw_fow_probe();
	g_fow_probe_on = 0;
	g_fow_probe_z = 0;
	g_fow_probe_blend = 0;
	g_fow_probe_cop = 0;
	g_fow_probe_ca = 0;
	if (mode == 0 || off != 0x1DFFFu || dev == nullptr)
		return;
	g_fow_probe_on = mode;
	if (g_zfunc_set)
	{
		dev->SetRenderState(D3DRS_ZFUNC, D3DCMP_ALWAYS);
		g_fow_probe_z = 1;
	}
	if (mode == 1)
	{
		dev->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
		dev->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
		g_fow_probe_cop = 1;
		g_fow_probe_ca = 1;
	}
	else if (mode == 2)
	{
		dev->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
		dev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_ONE);
		dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_ZERO);
		g_fow_probe_blend = 1;
	}
}

static void edmw_fow_probe_end(IDirect3DDevice9 *dev)
{
	if (!g_fow_probe_on || dev == nullptr)
		return;
	if (g_fow_probe_z)
		dev->SetRenderState(D3DRS_ZFUNC, g_zfunc);
	if (g_fow_probe_cop && (g_tss_set[0] & 1u) != 0)
		dev->SetTextureStageState(0, D3DTSS_COLOROP, g_tss_cop[0]);
	if (g_fow_probe_ca && (g_tss_set[0] & 2u) != 0)
		dev->SetTextureStageState(0, D3DTSS_COLORARG1, g_tss_ca1[0]);
	if (g_fow_probe_blend)
	{
		if (g_fw_blend_set)
			dev->SetRenderState(D3DRS_ALPHABLENDENABLE, g_fw_blend);
		if (g_fw_src_set)
			dev->SetRenderState(D3DRS_SRCBLEND, g_fw_src);
		if (g_fw_dst_set)
			dev->SetRenderState(D3DRS_DESTBLEND, g_fw_dst);
	}
	g_fow_probe_on = 0;
}

static void edmw_logobj_draw(void *ra, UINT prims, UINT stride, DWORD shader)
{
	char caller[96];
	char line[640];
	int hit = 0;
	int stage;
	int n;
	static int logged = 0;
	if (!edmw_logobj() || !edmw_objlog_on() || logged >= 40)
		return;
	for (stage = 0; stage < 4; stage++)
	{
		const char *rel = nullptr;
		if (g_stage8[stage] != nullptr)
			rel = g_stage8[stage]->HdRel();
		if (rel != nullptr && (strstr(rel, "xlog") != nullptr || strstr(rel, "bglog") != nullptr))
			hit = 1;
	}
	if (!hit)
		return;
	logged++;
	edmw_mod_off(ra, caller, (int)sizeof caller);
	n = _snprintf(line, sizeof line,
		"logobj n=%d prims=%u stride=%u sh=%08X q=%u gq=%u tier=%u tech=%08X vd=%08X vdout=%08X blend=%u/%u/%u ra=%s",
		logged, prims, stride, shader,
		edmw_draw_quality,
		*reinterpret_cast<unsigned *>(static_cast<uintptr_t>(0x0099EA34)),
		*reinterpret_cast<unsigned *>(static_cast<uintptr_t>(0x0099E9CC)),
		edmw_draw_tech, g_last_vd_hr, g_last_vd_out,
		g_fw_blend_set ? g_fw_blend : 0u,
		g_fw_src_set ? g_fw_src : 0u,
		g_fw_dst_set ? g_fw_dst : 0u,
		caller[0] ? caller : "-");
	for (stage = 0; stage < 3 && n > 0 && n < (int)sizeof line - 8; stage++)
	{
		Direct3DTexture8 *tex = g_stage8[stage];
		const char *rel = (tex != nullptr) ? tex->HdRel() : nullptr;
		n += _snprintf(line + n, sizeof line - (size_t)n,
			" s%d d8=%08X d9=%08X %ux%u fmt=%u mips=%u hd=%s cop=%u ca1=%u ca2=%u aop=%u res=%u tci=%u au=%u av=%u",
			stage,
			static_cast<unsigned>(reinterpret_cast<uintptr_t>(tex)),
			tex != nullptr ? static_cast<unsigned>(reinterpret_cast<uintptr_t>(tex->GetProxyInterface())) : 0u,
			tex != nullptr ? tex->CreatedW() : 0u,
			tex != nullptr ? tex->CreatedH() : 0u,
			tex != nullptr ? tex->CreatedFmt() : 0u,
			tex != nullptr ? tex->CreatedLevels() : 0u,
			(rel != nullptr && rel[0] != 0) ? rel : "-",
			g_tss_cop[stage], g_tss_ca1[stage], g_tss_ca2[stage], g_tss_aop[stage],
			g_tss_res[stage], g_tss_tci[stage], g_tss_au[stage], g_tss_av[stage]);
	}
	if (n > 0 && n < (int)sizeof line - 2)
	{
		line[n] = '\r';
		line[n + 1] = '\n';
		line[n + 2] = 0;
		edmw_objlog_line("%s", line);
	}
}

static int g_fogtex_dip_n = 0;
static unsigned g_fogtex_dip_sig[48];

extern "C" void edmw_fogtex_reset(void)
{
	g_fogtex_dip_n = 0;
}

static int edmw_fog_caller(void *ra, unsigned *off_out)
{
	char caller[96];
	const char *p;
	unsigned off = 0;
	edmw_mod_off(ra, caller, (int)sizeof caller);
	/* The marker is the three characters "+0x". An earlier parse started
	   24 bytes into "DX8HRTnLDisplay.orig+0x", which is one past the hex
	   digit, so 0x1DFFF was read as 0xDFFF and never matched. */
	p = strstr(caller, "+0x");
	if (p == nullptr)
		return 0;
	if (sscanf(p + 3, "%x", &off) != 1)
		return 0;
	if (off < 0x1DDDAu || off > 0x1E035u)
		return 0;
	if (off_out != nullptr)
		*off_out = off;
	return 1;
}

static void edmw_fogtex_draw(void *ra, UINT prims, UINT min_index, UINT num_verts, UINT start_index, UINT stride, DWORD shader, INT base_vertex)
{
	char caller[96];
	char line[900];
	unsigned off = 0;
	int n;
	int stage;
	int rule;
	unsigned imin = 0, imax = 0, in = 0;
	float umin = 1.0e9f, umax = -1.0e9f, vmin = 1.0e9f, vmax = -1.0e9f;
	int uvn = 0;
	unsigned sig;
	int i;
	if (!edmw_fogtex() || !edmw_objlog_on())
		return;
	if (!edmw_fog_caller(ra, &off))
		return;
	/* One line per distinct sheet in this camera bucket. edmw_fogtex_reset
	   clears the set when the map or the camera bucket changes. */
	sig = (off << 16) ^ num_verts ^ (prims << 1) ^ min_index ^ start_index;
	for (i = 0; i < g_fogtex_dip_n; i++)
	{
		if (g_fogtex_dip_sig[i] == sig)
			return;
	}
	if (g_fogtex_dip_n >= 48)
		return;
	g_fogtex_dip_sig[g_fogtex_dip_n++] = sig;
	edmw_mod_off(ra, caller, (int)sizeof caller);
	if (g_edmw_ib != nullptr && prims > 0)
	{
		void *ip = nullptr;
		UINT count = prims * 3u;
		if (count > 24000u)
			count = 24000u;
		if (SUCCEEDED(g_edmw_ib->Lock(start_index * 2u, count * 2u, &ip, D3DLOCK_READONLY)) && ip != nullptr)
		{
			const WORD *w = static_cast<const WORD *>(ip);
			UINT i;
			imin = w[0];
			imax = w[0];
			for (i = 0; i < count; i++)
			{
				unsigned v = w[i];
				if (v < imin) imin = v;
				if (v > imax) imax = v;
			}
			in = count;
			g_edmw_ib->Unlock();
		}
	}
	if (g_edmw_vb[0] != nullptr && stride >= 36 && num_verts > 0)
	{
		void *bits = nullptr;
		UINT step = num_verts > 64u ? num_verts / 64u : 1u;
		UINT start = static_cast<UINT>(base_vertex) + min_index;
		if (SUCCEEDED(g_edmw_vb[0]->Lock(0, 0, &bits, D3DLOCK_READONLY)) && bits != nullptr)
		{
			UINT i;
			for (i = 0; i < num_verts; i += step)
			{
				const float *uv = reinterpret_cast<const float *>(
					static_cast<const BYTE *>(bits) + static_cast<size_t>(start + i) * stride + 28);
				if (uv[0] < umin) umin = uv[0];
				if (uv[0] > umax) umax = uv[0];
				if (uv[1] < vmin) vmin = uv[1];
				if (uv[1] > vmax) vmax = uv[1];
				uvn++;
			}
			g_edmw_vb[0]->Unlock();
		}
	}
	rule = 0;
	if (g_fw_blend_set && g_fw_blend && prims >= 100)
	{
		int keep = edmw_fow_fix() && g_fw_src_set && g_fw_dst_set &&
			g_fw_src == 9u && g_fw_dst == 1u && off == 0x1DFFFu;
		if (keep && g_stage8[0] != nullptr)
		{
			const char *rel = g_stage8[0]->HdRel();
			if (rel != nullptr && rel[0] != 0)
				keep = 0;
		}
		rule = keep ? 1 : 2;
	}
	n = _snprintf(line, sizeof line,
		"fogtex n=%d ra=%s prims=%u min=%u nvert=%u start=%u stride=%u sh=%08X vd=%08X vdout=%08X blend=%u/%u/%u rule=%d imin=%u imax=%u in=%u uv=%.3f,%.3f,%.3f,%.3f uvn=%d",
		g_fogtex_dip_n, caller[0] ? caller : "-", prims, min_index, num_verts, start_index, stride, shader,
		g_last_vd_hr, g_last_vd_out,
		g_fw_blend_set ? g_fw_blend : 0u,
		g_fw_src_set ? g_fw_src : 0u,
		g_fw_dst_set ? g_fw_dst : 0u,
		rule, imin, imax, in,
		uvn ? umin : 0.f, uvn ? umax : 0.f, uvn ? vmin : 0.f, uvn ? vmax : 0.f, uvn);
	for (stage = 0; stage < 2 && n > 0 && n < (int)sizeof line - 8; stage++)
	{
		Direct3DTexture8 *tex = g_stage8[stage];
		const char *rel = (tex != nullptr) ? tex->HdRel() : nullptr;
		n += _snprintf(line + n, sizeof line - (size_t)n,
			/* hashed is m_hashed: the upload was fingerprinted. It is not
			   texlife's stale bit, which is an old HD name at CreateTexture. */
			" s%d %ux%u fmt=%u hd=%s hashed=%d cop=%u tci=%u ttf=%u au=%u av=%u",
			stage,
			tex != nullptr ? tex->CreatedW() : 0u,
			tex != nullptr ? tex->CreatedH() : 0u,
			tex != nullptr ? tex->CreatedFmt() : 0u,
			(rel != nullptr && rel[0] != 0) ? rel : "-",
			tex != nullptr ? tex->HdHashed() : 0,
			g_tss_cop[stage], g_tss_tci[stage], g_tss_ttf[stage], g_tss_au[stage], g_tss_av[stage]);
	}
	if (n > 0 && n < (int)sizeof line - 2)
	{
		line[n] = '\r';
		line[n + 1] = '\n';
		line[n + 2] = 0;
		edmw_objlog_line("%s", line);
	}
}

static int edmw_snow_caller(unsigned off)
{
	return off == 0x1E252u || off == 0x1E488u || off == 0x1E6BDu || off == 0x1E90Du ||
		off == 0x1DFFFu || off == 0x1DAFDu;
}

static void edmw_snow_draw(void *ra, UINT prims, UINT min_index, UINT num_verts, UINT start_index, UINT stride, DWORD shader, INT base_vertex)
{
	char caller[96];
	char line[2400];
	unsigned off = 0;
	int n;
	int stage;
	float start = 0.f, end = 0.f, zoom = 0.f, clip = 0.f;
	float ex, ey, ez;
	float near_v = 0.f, far_v = 0.f;
	unsigned vis_min = 255, vis_max = 0;
	unsigned bmin[4] = { 255, 255, 255, 255 };
	unsigned bmax[4] = { 0, 0, 0, 0 };
	float rmin = 0.f, rmax = 0.f, tmin = 0.f, tmax = 0.f;
	float near_r = 0.f, near_t = 0.f, far_r = 0.f, far_t = 0.f;
	float near_e = 0.f, far_e = 0.f;
	int have_r = 0;
	int n255 = 0, n128 = 0, nlow = 0, nother = 0, nscan = 0;
	static int logged = 0;
	if (!edmw_snowlog() || !edmw_objlog_on() || logged >= 48)
		return;
	edmw_mod_off(ra, caller, (int)sizeof caller);
	{
		const char *p = strstr(caller, "+0x");
		if (p == nullptr || sscanf(p + 3, "%x", &off) != 1)
			return;
	}
	if (!edmw_snow_caller(off))
		return;
	if (g_fog_start_set)
		memcpy(&start, &g_fog_start_bits, 4);
	if (g_fog_end_set)
		memcpy(&end, &g_fog_end_bits, 4);
	memcpy(&zoom, reinterpret_cast<void *>(0x007EE8A0), 4);
	memcpy(&clip, reinterpret_cast<void *>(0x007EE8A4), 4);
	ex = *reinterpret_cast<volatile float *>(0x0099FB34);
	ey = *reinterpret_cast<volatile float *>(0x0099FB38);
	ez = *reinterpret_cast<volatile float *>(0x0099FB3C);
	if (g_edmw_vb[0] != nullptr && stride >= 28 && num_verts > 0)
	{
		void *bits = nullptr;
		UINT step = num_verts > 64u ? num_verts / 64u : 1u;
		UINT base = static_cast<UINT>(base_vertex) + min_index;
		if (SUCCEEDED(g_edmw_vb[0]->Lock(0, 0, &bits, D3DLOCK_READONLY)) && bits != nullptr)
		{
			UINT i;
			const float *c9 = g_edmw_c[9];
			const float c22y = g_edmw_c[22][1];
			const float c22z = g_edmw_c[22][2];
			const float c22w = g_edmw_c[22][3];
			near_e = 1.0e9f;
			far_e = -1.f;
			for (i = 0; i < num_verts; i += step)
			{
				const BYTE *row = static_cast<const BYTE *>(bits) + static_cast<size_t>(base + i) * stride;
				const float *p = reinterpret_cast<const float *>(row);
				float dx = p[0] - ex, dy = p[1] - ey, dz = p[2] - ez;
				float dist = sqrtf(dx * dx + dy * dy + dz * dz);
				float r11y = c9[0] * p[0] + c9[1] * p[1] + c9[2] * p[2] + c9[3];
				float term = (c22y - r11y) * c22z;
				unsigned vis = row[26];
				int b;
				if (term < 0.f)
					term = 0.f;
				if (term > c22w)
					term = c22w;
				if (!have_r || r11y < rmin)
					rmin = r11y;
				if (!have_r || r11y > rmax)
					rmax = r11y;
				if (!have_r || term < tmin)
					tmin = term;
				if (!have_r || term > tmax)
					tmax = term;
				have_r = 1;
				for (b = 0; b < 4; b++)
				{
					unsigned c = row[24 + b];
					if (c < bmin[b])
						bmin[b] = c;
					if (c > bmax[b])
						bmax[b] = c;
				}
				if (vis < vis_min)
					vis_min = vis;
				if (vis > vis_max)
					vis_max = vis;
				nscan++;
				if (vis >= 250)
					n255++;
				else if (vis <= 48)
					nlow++;
				else if (vis >= 120 && vis <= 136)
					n128++;
				else
					nother++;
				/* Closest sample to the eye, and the farthest. v2.x is the
				   red byte. term is (c22.y - r11.y) * c22.z clamped. */
				if (dist < near_e)
				{
					near_e = dist;
					near_v = vis / 255.f;
					near_r = r11y;
					near_t = term;
				}
				if (dist > far_e)
				{
					far_e = dist;
					far_v = vis / 255.f;
					far_r = r11y;
					far_t = term;
				}
			}
			g_edmw_vb[0]->Unlock();
		}
	}
	logged++;
	{
		unsigned hash = 0;
		float ofog_n = near_v < near_t ? near_v : near_t;
		float ofog_f = far_v < far_t ? far_v : far_t;
		if ((shader & 0x80000000u) != 0)
		{
			VertexShaderInfo *info = reinterpret_cast<VertexShaderInfo *>(shader << 1);
			hash = info->code_hash;
		}
		n = _snprintf(line, sizeof line,
			"snow n=%d ra=%s hash=%08X prims=%u nvert=%u nidx=%u start=%u stride=%u sh=%08X blend=%u/%u/%u fog=%d:%u color=%08X z=%d:%u zw=%d:%u at=%d:%u/%u/%u start=%.2f end=%.2f c22=%.3f,%.3f,%.3f,%.3f eye=%.1f,%.1f,%.1f zoom=%.2f clip=%.2f v2=%u-%u term=%.2f..%.2f ofog=%.2f/%.2f hist=%d/%d/%d/%d/%d",
			logged, caller[0] ? caller : "-", hash, prims, num_verts, prims * 3u, start_index, stride, shader,
			g_fw_blend_set ? g_fw_blend : 0u,
			g_fw_src_set ? g_fw_src : 0u,
			g_fw_dst_set ? g_fw_dst : 0u,
			g_fog_en_set, g_fog_en_set ? g_fog_en : 0u,
			g_fog_color_set ? g_fog_color : 0u,
			g_rs_z_set, g_rs_z_set ? g_rs_z : 0u,
			g_rs_zw_set, g_rs_zw_set ? g_rs_zw : 0u,
			g_rs_at_set, g_rs_at_set ? g_rs_at : 0u,
			g_rs_aref_set ? g_rs_aref : 0u,
			g_rs_afunc_set ? g_rs_afunc : 0u,
			start, end,
			g_edmw_c[22][0], g_edmw_c[22][1], g_edmw_c[22][2], g_edmw_c[22][3],
			ex, ey, ez, zoom, clip,
			vis_min, vis_max, tmin, tmax, ofog_n, ofog_f,
			nscan, n255, n128, nlow, nother);
	}
	for (stage = 0; stage < 2 && n > 0 && n < (int)sizeof line - 8; stage++)
	{
		Direct3DTexture8 *tex = g_stage8[stage];
		const char *rel = (tex != nullptr) ? tex->HdRel() : nullptr;
		float lod = 0.f;
		if (g_fw_lod_set[stage])
			memcpy(&lod, &g_fw_lod[stage], 4);
		n += _snprintf(line + n, sizeof line - (size_t)n,
			" s%d %ux%u fmt=%u mip=%u lod=%.2f maxmip=%u hd=%s hashed=%d",
			stage,
			tex != nullptr ? tex->CreatedW() : 0u,
			tex != nullptr ? tex->CreatedH() : 0u,
			tex != nullptr ? tex->CreatedFmt() : 0u,
			g_fw_samp[stage] & 4u ? g_fw_mip[stage] : 0u,
			lod,
			g_fw_maxmip_set[stage] ? g_fw_maxmip[stage] : 0u,
			(rel != nullptr && rel[0] != 0) ? rel : "-",
			tex != nullptr ? tex->HdHashed() : 0);
	}
	if (n > 0 && n < (int)sizeof line - 2)
	{
		line[n] = '\r';
		line[n + 1] = '\n';
		line[n + 2] = 0;
		edmw_objlog_line("%s", line);
	}
}


static int resfog_tex_hit(const char *s)
{
	char b[180];
	int i;
	if (s == nullptr || s[0] == 0)
		return 0;
	for (i = 0; s[i] != 0 && i < 179; i++)
		b[i] = (s[i] >= 'A' && s[i] <= 'Z') ? (char)(s[i] + 32) : s[i];
	b[i] = 0;
	if (strstr(b, "cobble") != nullptr)
		return 0;
	if (strstr(b, "recourse") != nullptr || strstr(b, "xtuna") != nullptr ||
	    strstr(b, "xelk") != nullptr || strstr(b, "gold") != nullptr ||
	    strstr(b, "fish") != nullptr || strstr(b, "stone") != nullptr)
		return 1;
	return 0;
}

/* One leaking resource is still drawn after the explored-bit retargets.
   Record its texture, vertex buffer, and the return addresses above this
   draw for a handful of frames. Whole instructions elsewhere are unchanged. */
static void edmw_resfog_dip(void *ra, unsigned prims, unsigned stride)
{
	const char *rel = "";
	void *frames[10];
	USHORT n, i;
	char line[640];
	char mods[10][80];
	int hit, pos;
	static int logged = 0;
	static int census = 0;
	static char seen[24][64];
	static int seen_n = 0;
	if (!edmw_objlog_on())
		return;
	if (g_stage8[0] != nullptr && g_stage8[0]->HdRel() != nullptr)
		rel = g_stage8[0]->HdRel();
	hit = resfog_tex_hit(rel);
	if (!hit && prims >= 8 && prims <= 1500 && census < 30 && rel[0] != 0)
	{
		int k, known = 0;
		for (k = 0; k < seen_n; k++)
		{
			if (strncmp(seen[k], rel, 63) == 0)
			{
				known = 1;
				break;
			}
		}
		if (!known && seen_n < 24)
		{
			lstrcpynA(seen[seen_n], rel, 64);
			seen_n++;
			census++;
			edmw_objlog_line("resfog tex prims=%u stride=%u vb=%08X name=%s\r\n",
				prims, stride, static_cast<unsigned>(reinterpret_cast<uintptr_t>(g_edmw_vb[0])), rel);
		}
	}
	if (!hit || logged >= 12)
		return;
	logged++;
	n = CaptureStackBackTrace(0, 10, frames, nullptr);
	pos = 0;
	for (i = 0; i < n && i < 10; i++)
	{
		edmw_objlog_mod(static_cast<unsigned>(reinterpret_cast<uintptr_t>(frames[i])), mods[i], 80);
		pos += _snprintf(line + pos, sizeof line - pos, "%s%s", i ? " | " : "", mods[i]);
		if (pos < 0 || pos >= (int)sizeof line)
			break;
	}
	if (pos < 0)
		pos = 0;
	line[pos < (int)sizeof line ? pos : (int)sizeof line - 1] = 0;
	edmw_log_always("resfog draw prims=%u stride=%u vb=%08X ra=%08X name=%s\r\n",
		prims, stride, static_cast<unsigned>(reinterpret_cast<uintptr_t>(g_edmw_vb[0])),
		static_cast<unsigned>(reinterpret_cast<uintptr_t>(ra)), rel);
	edmw_log_always("resfog chain %s\r\n", line);
	edmw_objlog_line("resfog draw prims=%u stride=%u vb=%08X name=%s chain=%s\r\n",
		prims, stride, static_cast<unsigned>(reinterpret_cast<uintptr_t>(g_edmw_vb[0])), rel, line);
}

static unsigned wd_prim_indices(D3DPRIMITIVETYPE type, unsigned prims)
{
	switch (type)
	{
	case D3DPT_POINTLIST: return prims;
	case D3DPT_LINELIST: return prims * 2u;
	case D3DPT_LINESTRIP: return prims + 1u;
	case D3DPT_TRIANGLELIST: return prims * 3u;
	case D3DPT_TRIANGLESTRIP:
	case D3DPT_TRIANGLEFAN: return prims + 2u;
	default: return prims;
	}
}

static void edmw_wd_draw(IDirect3DDevice9 *dev, const char *api, D3DPRIMITIVETYPE type, INT base, UINT min_index,
	UINT num_verts, UINT start, UINT prims, unsigned up_fmt, int have_up_fmt, HRESULT hr, void *ra)
{
	char caller[96];
	char flag[32];
	unsigned ib_fmt = 0;
	unsigned ib_bytes = 0;
	unsigned ib_count = 0;
	unsigned vb_bytes = 0;
	unsigned nidx;
	int bad = 0;
	int *bucket;
	if (!edmw_water_diag())
		return;
	(void)dev;
	wd_caller(ra, caller, (int)sizeof caller);
	if (!wd_water_caller(caller))
		return;
	if (strstr(caller, "orig+0x1E252") != nullptr)
		wd_water_sets(caller);
	if (strcmp(api, "dip") == 0)
		bucket = &g_wd_draw_dip;
	else if (strcmp(api, "dp") == 0)
		bucket = &g_wd_draw_dp;
	else if (strcmp(api, "up") == 0)
		bucket = &g_wd_draw_up;
	else
		bucket = &g_wd_draw_iup;
	*bucket += 1;
	nidx = wd_prim_indices(type, prims);
	flag[0] = 0;
	if (have_up_fmt)
		ib_fmt = up_fmt;
	else if (g_edmw_ib != nullptr)
	{
		D3DINDEXBUFFER_DESC id = {};
		if (SUCCEEDED(g_edmw_ib->GetDesc(&id)))
		{
			ib_fmt = static_cast<unsigned>(id.Format);
			ib_bytes = id.Size;
			ib_count = (id.Format == D3DFMT_INDEX32) ? id.Size / 4u : id.Size / 2u;
		}
	}
	if (g_edmw_vb[0] != nullptr)
	{
		D3DVERTEXBUFFER_DESC vd = {};
		if (SUCCEEDED(g_edmw_vb[0]->GetDesc(&vd)))
			vb_bytes = vd.Size;
	}
	if ((ib_fmt == static_cast<unsigned>(D3DFMT_INDEX16) || (have_up_fmt && up_fmt == static_cast<unsigned>(D3DFMT_INDEX16))) &&
		(num_verts > 65535u || min_index + num_verts > 65536u))
	{
		lstrcatA(flag, flag[0] ? ",idx16" : "idx16");
		bad = 1;
	}
	if (!have_up_fmt && ib_count != 0 && start + nidx > ib_count)
	{
		lstrcatA(flag, flag[0] ? ",ib" : "ib");
		bad = 1;
	}
	if (bad)
		g_wd_draw_flag++;
	if (g_wd_draw_logged < 200)
	{
		char tex[512];
		int pos = 0;
		unsigned stage;
		g_wd_draw_logged++;
		tex[0] = 0;
		for (stage = 0; stage < 8 && pos < (int)sizeof tex - 48; stage++)
		{
			const WdBind *b = &g_wd_bind[stage];
			pos += _snprintf(tex + pos, sizeof tex - pos, " t%u=%d/%ux%u/L%u/f%u/p%u",
				stage, b->bound, b->w, b->h, b->lv, b->fmt, b->pool);
			if (pos < 0)
				break;
		}
		if (pos < 0)
			pos = 0;
		tex[pos < (int)sizeof tex ? pos : (int)sizeof tex - 1] = 0;
		edmw_log_always(
			"waterdiag draw %s caller=%s prim=%u base=%d min=%u verts=%u start=%u prims=%u ibfmt=%u ibytes=%u vbbytes=%u stride=%u hr=%08X%s%s%s\r\n",
			api, caller, static_cast<unsigned>(type), base, min_index, num_verts, start, prims,
			ib_fmt, ib_bytes, vb_bytes, g_edmw_vb_stride[0], static_cast<unsigned>(hr),
			bad ? " FLAG=" : "", bad ? flag : "", tex);
	}
	else
	{
		unsigned now = GetTickCount();
		int sum = g_wd_draw_dip + g_wd_draw_dp + g_wd_draw_up + g_wd_draw_iup;
		if (g_wd_draw_tick == 0 || now - g_wd_draw_tick >= 2000u)
		{
			if (sum != g_wd_draw_beat)
			{
				g_wd_draw_tick = now;
				g_wd_draw_beat = sum;
				wd_draw_totals("more");
			}
		}
	}
}

static void wd_mark(char *buf, int cap, int *pos, const char *key, unsigned cur, int have, unsigned prev)
{
	int n;
	if (*pos < 0 || *pos >= cap - 1)
		return;
	n = _snprintf(buf + *pos, static_cast<size_t>(cap - *pos), " %s=%u%s", key, cur, (have && cur != prev) ? "*" : "");
	if (n > 0)
		*pos += n;
}

static void edmw_wd_vd_state(IDirect3DDevice9 *dev, unsigned raw, unsigned hr, unsigned passes, const char *caller, unsigned shader)
{
	WdPassSaved cur = {};
	IDirect3DSurface9 *rt = nullptr;
	IDirect3DSurface9 *ds = nullptr;
	D3DSURFACE_DESC rd = {};
	D3DSURFACE_DESC dd = {};
	D3DVIEWPORT9 vp = {};
	char head[700];
	int pos = 0;
	int have;
	unsigned stage;
	if (dev == nullptr)
		return;
	have = g_wd_pass.have;
	if (SUCCEEDED(dev->GetRenderTarget(0, &rt)) && rt != nullptr && SUCCEEDED(rt->GetDesc(&rd)))
	{
		cur.rt_w = rd.Width;
		cur.rt_h = rd.Height;
		cur.rt_fmt = static_cast<unsigned>(rd.Format);
	}
	if (rt != nullptr)
		rt->Release();
	if (SUCCEEDED(dev->GetDepthStencilSurface(&ds)) && ds != nullptr && SUCCEEDED(ds->GetDesc(&dd)))
	{
		cur.ds_w = dd.Width;
		cur.ds_h = dd.Height;
		cur.ds_fmt = static_cast<unsigned>(dd.Format);
	}
	if (ds != nullptr)
		ds->Release();
	if (SUCCEEDED(dev->GetViewport(&vp)))
	{
		cur.vp_x = vp.X;
		cur.vp_y = vp.Y;
		cur.vp_w = vp.Width;
		cur.vp_h = vp.Height;
		memcpy(&cur.vp_minz, &vp.MinZ, 4);
		memcpy(&cur.vp_maxz, &vp.MaxZ, 4);
	}
	/* Pure device: GetRenderState, GetTextureStageState, GetSamplerState,
	   GetTexture, GetFVF, GetVertexShader, and GetPixelShader are not
	   supported. These fields are the values the game passed to Set*. */
	cur.blend = g_fw_blend_set ? g_fw_blend : 0u;
	cur.src = g_fw_src_set ? g_fw_src : 0u;
	cur.dst = g_fw_dst_set ? g_fw_dst : 0u;
	cur.fog = g_fw_fog_set ? g_fw_fog : 0u;
	cur.fvf = (g_vd_vs & 0x80000000u) ? 0u : g_vd_vs;
	cur.vs = shader;
	cur.ps = g_vd_ps;
	pos = _snprintf(head, sizeof head, "waterdiag vd state raw=%08X hr=%08X passes=%u caller=%s src=proxy gen=%u%s",
		raw, hr, passes, caller != nullptr ? caller : "?", g_wd_gen, have ? "" : " base=first");
	if (pos < 0)
		pos = 0;
	wd_mark(head, (int)sizeof head, &pos, "rtw", cur.rt_w, have, g_wd_pass.rt_w);
	wd_mark(head, (int)sizeof head, &pos, "rth", cur.rt_h, have, g_wd_pass.rt_h);
	wd_mark(head, (int)sizeof head, &pos, "rtfmt", cur.rt_fmt, have, g_wd_pass.rt_fmt);
	wd_mark(head, (int)sizeof head, &pos, "dsw", cur.ds_w, have, g_wd_pass.ds_w);
	wd_mark(head, (int)sizeof head, &pos, "dsh", cur.ds_h, have, g_wd_pass.ds_h);
	wd_mark(head, (int)sizeof head, &pos, "dsfmt", cur.ds_fmt, have, g_wd_pass.ds_fmt);
	wd_mark(head, (int)sizeof head, &pos, "vpx", cur.vp_x, have, g_wd_pass.vp_x);
	wd_mark(head, (int)sizeof head, &pos, "vpy", cur.vp_y, have, g_wd_pass.vp_y);
	wd_mark(head, (int)sizeof head, &pos, "vpw", cur.vp_w, have, g_wd_pass.vp_w);
	wd_mark(head, (int)sizeof head, &pos, "vph", cur.vp_h, have, g_wd_pass.vp_h);
	wd_mark(head, (int)sizeof head, &pos, "vpminz", cur.vp_minz, have, g_wd_pass.vp_minz);
	wd_mark(head, (int)sizeof head, &pos, "vpmaxz", cur.vp_maxz, have, g_wd_pass.vp_maxz);
	wd_mark(head, (int)sizeof head, &pos, "blend", cur.blend, have, g_wd_pass.blend);
	wd_mark(head, (int)sizeof head, &pos, "src", cur.src, have, g_wd_pass.src);
	wd_mark(head, (int)sizeof head, &pos, "dst", cur.dst, have, g_wd_pass.dst);
	wd_mark(head, (int)sizeof head, &pos, "fog", cur.fog, have, g_wd_pass.fog);
	wd_mark(head, (int)sizeof head, &pos, "fvf", cur.fvf, have, g_wd_pass.fvf);
	wd_mark(head, (int)sizeof head, &pos, "vs", cur.vs, have, g_wd_pass.vs);
	wd_mark(head, (int)sizeof head, &pos, "ps", cur.ps, have, g_wd_pass.ps);
	if (pos > 0 && pos < (int)sizeof head - 2)
	{
		head[pos++] = '\r';
		head[pos++] = '\n';
		head[pos] = 0;
	}
	edmw_log_always("%s", head);
	for (stage = 0; stage < 8; stage++)
	{
		WdStageSaved *s = &cur.st[stage];
		const WdStageSaved *p = &g_wd_pass.st[stage];
		const WdBind *b = &g_wd_bind[stage];
		char line[760];
		int lp = 0;
		const unsigned char bits = g_fw_samp[stage];
		const unsigned char tbits = g_tss_set[stage];
		s->tex = b->bound ? 1u : 0u;
		s->w = b->w;
		s->h = b->h;
		s->lv = b->lv;
		s->fmt = b->fmt;
		s->pool = b->pool;
		s->cop = (tbits & 1u) ? g_tss_cop[stage] : 0u;
		s->ca0 = g_tss_ca0[stage];
		s->ca0_s = g_tss_ca0_sent[stage];
		s->ca0_g = g_tss_ca0_gen[stage];
		s->ca1 = (tbits & 2u) ? g_tss_ca1[stage] : 0u;
		s->ca1_s = g_tss_ca1_sent[stage];
		s->ca2 = (tbits & 4u) ? g_tss_ca2[stage] : 0u;
		s->ca2_s = g_tss_ca2_sent[stage];
		s->aop = (tbits & 8u) ? g_tss_aop[stage] : 0u;
		s->aa0 = g_tss_aa0[stage];
		s->aa0_s = g_tss_aa0_sent[stage];
		s->aa0_g = g_tss_aa0_gen[stage];
		s->aa1 = (tbits & 0x10u) ? g_tss_aa1[stage] : 0u;
		s->aa1_s = g_tss_aa1_sent[stage];
		s->aa2 = (tbits & 0x20u) ? g_tss_aa2[stage] : 0u;
		s->aa2_s = g_tss_aa2_sent[stage];
		s->res_ask = g_tss_res[stage];
		s->res_set = g_tss_res_sent[stage];
		s->res_g = g_tss_res_gen[stage];
		s->tci = g_tss_tci[stage];
		s->ttf = g_tss_ttf[stage];
		s->min_a = (bits & 2u) ? g_ask_min[stage] : 0u;
		s->min_s = (bits & 2u) ? g_fw_min[stage] : 0u;
		s->mag_a = (bits & 1u) ? g_ask_mag[stage] : 0u;
		s->mag_s = (bits & 1u) ? g_fw_mag[stage] : 0u;
		s->mip_a = (bits & 4u) ? g_ask_mip[stage] : 0u;
		s->mip_s = (bits & 4u) ? g_fw_mip[stage] : 0u;
		s->mip_g = g_tss_mip_gen[stage];
		s->au = g_tss_au[stage];
		s->av = g_tss_av[stage];
		s->aw = g_tss_aw[stage];
		s->an_a = (bits & 8u) ? g_ask_an[stage] : 0u;
		s->an_s = (bits & 8u) ? g_set_an[stage] : 0u;
		s->stg_gen = g_tss_gen[stage];
		lp = _snprintf(line, sizeof line, "waterdiag vd st%u", stage);
		if (lp < 0)
			lp = 0;
		wd_mark(line, (int)sizeof line, &lp, "tex", s->tex, have, p->tex);
		wd_mark(line, (int)sizeof line, &lp, "w", s->w, have, p->w);
		wd_mark(line, (int)sizeof line, &lp, "h", s->h, have, p->h);
		wd_mark(line, (int)sizeof line, &lp, "lv", s->lv, have, p->lv);
		wd_mark(line, (int)sizeof line, &lp, "fmt", s->fmt, have, p->fmt);
		wd_mark(line, (int)sizeof line, &lp, "pool", s->pool, have, p->pool);
		wd_mark(line, (int)sizeof line, &lp, "cop", s->cop, have, p->cop);
		wd_mark(line, (int)sizeof line, &lp, "ca0", s->ca0, have, p->ca0);
		wd_mark(line, (int)sizeof line, &lp, "ca0s", s->ca0_s, have, p->ca0_s);
		wd_mark(line, (int)sizeof line, &lp, "ca0g", s->ca0_g, have, p->ca0_g);
		wd_mark(line, (int)sizeof line, &lp, "ca1", s->ca1, have, p->ca1);
		wd_mark(line, (int)sizeof line, &lp, "ca1s", s->ca1_s, have, p->ca1_s);
		wd_mark(line, (int)sizeof line, &lp, "ca2", s->ca2, have, p->ca2);
		wd_mark(line, (int)sizeof line, &lp, "ca2s", s->ca2_s, have, p->ca2_s);
		wd_mark(line, (int)sizeof line, &lp, "aop", s->aop, have, p->aop);
		wd_mark(line, (int)sizeof line, &lp, "aa0", s->aa0, have, p->aa0);
		wd_mark(line, (int)sizeof line, &lp, "aa0s", s->aa0_s, have, p->aa0_s);
		wd_mark(line, (int)sizeof line, &lp, "aa0g", s->aa0_g, have, p->aa0_g);
		wd_mark(line, (int)sizeof line, &lp, "aa1", s->aa1, have, p->aa1);
		wd_mark(line, (int)sizeof line, &lp, "aa1s", s->aa1_s, have, p->aa1_s);
		wd_mark(line, (int)sizeof line, &lp, "aa2", s->aa2, have, p->aa2);
		wd_mark(line, (int)sizeof line, &lp, "aa2s", s->aa2_s, have, p->aa2_s);
		wd_mark(line, (int)sizeof line, &lp, "resask", s->res_ask, have, p->res_ask);
		wd_mark(line, (int)sizeof line, &lp, "resset", s->res_set, have, p->res_set);
		wd_mark(line, (int)sizeof line, &lp, "resg", s->res_g, have, p->res_g);
		wd_mark(line, (int)sizeof line, &lp, "tci", s->tci, have, p->tci);
		wd_mark(line, (int)sizeof line, &lp, "ttf", s->ttf, have, p->ttf);
		wd_mark(line, (int)sizeof line, &lp, "mina", s->min_a, have, p->min_a);
		wd_mark(line, (int)sizeof line, &lp, "mins", s->min_s, have, p->min_s);
		wd_mark(line, (int)sizeof line, &lp, "maga", s->mag_a, have, p->mag_a);
		wd_mark(line, (int)sizeof line, &lp, "mags", s->mag_s, have, p->mag_s);
		wd_mark(line, (int)sizeof line, &lp, "mipa", s->mip_a, have, p->mip_a);
		wd_mark(line, (int)sizeof line, &lp, "mips", s->mip_s, have, p->mip_s);
		wd_mark(line, (int)sizeof line, &lp, "mipg", s->mip_g, have, p->mip_g);
		wd_mark(line, (int)sizeof line, &lp, "au", s->au, have, p->au);
		wd_mark(line, (int)sizeof line, &lp, "av", s->av, have, p->av);
		wd_mark(line, (int)sizeof line, &lp, "aw", s->aw, have, p->aw);
		wd_mark(line, (int)sizeof line, &lp, "ana", s->an_a, have, p->an_a);
		wd_mark(line, (int)sizeof line, &lp, "ans", s->an_s, have, p->an_s);
		wd_mark(line, (int)sizeof line, &lp, "stgg", s->stg_gen, have, p->stg_gen);
		if (lp > 0 && lp < (int)sizeof line - 2)
		{
			line[lp++] = '\r';
			line[lp++] = '\n';
			line[lp] = 0;
		}
		edmw_log_always("%s", line);
	}
	if (hr == D3D_OK)
	{
		g_wd_pass = cur;
		g_wd_pass.have = 1;
	}
}

/* migrate-12: log only. The draw, its arguments, and the HRESULT are not changed. */
struct EdmwW12Sig {
	unsigned proxy, hr, sent, type, base, minv, verts, start, prims;
	unsigned rtw, rth, rtfmt, rtms, rtp;
	unsigned dsw, dsh, dsfmt, dsms, dsp, dssmall;
	unsigned vpx, vpy, vpw, vph, vpset, minzb, maxzb, sce, sceset;
	unsigned rs[18];
	unsigned rsset[18];
	unsigned st[4][40];
	unsigned q, tech, vd, vdout;
	unsigned fvf, vs, decl, stride, vbp, ibp, ibfmt, ibset;
};
static EdmwW12Sig g_w12_last[4];
static int g_w12_count[4];
static int g_w12_vtx_done[4];
static unsigned g_w12_gen_seen;

static const D3DRENDERSTATETYPE k_w12_rs[18] = {
	D3DRS_ZENABLE, D3DRS_ZWRITEENABLE, D3DRS_ZFUNC, D3DRS_CULLMODE,
	D3DRS_ALPHABLENDENABLE, D3DRS_SRCBLEND, D3DRS_DESTBLEND, D3DRS_BLENDOP,
	D3DRS_ALPHATESTENABLE, D3DRS_ALPHAREF, D3DRS_ALPHAFUNC, D3DRS_COLORWRITEENABLE,
	D3DRS_STENCILENABLE, D3DRS_FOGENABLE, D3DRS_LIGHTING, D3DRS_CLIPPING,
	D3DRS_CLIPPLANEENABLE, D3DRS_TEXTUREFACTOR
};
static const char *const k_w12_rs_name[18] = {
	"z", "zw", "zf", "cull", "blend", "src", "dst", "bop",
	"at", "aref", "af", "cw", "sten", "fog", "light", "clip", "cpe", "tf"
};

static int w12_fclass(unsigned bits)
{
	const unsigned exp = (bits >> 23) & 0xffu;
	const unsigned man = bits & 0x007fffffu;
	if (exp == 0xffu)
		return man ? 1 : 2;
	if (exp >= 193u)
		return 2;
	return 0;
}

static void w12_cat(char *line, int cap, int *n, const char *name, int on, unsigned v)
{
	int add;
	if (*n < 0 || *n >= cap - 8)
		return;
	if (!on)
		add = _snprintf(line + *n, static_cast<size_t>(cap - *n), " %s=-", name);
	else
		add = _snprintf(line + *n, static_cast<size_t>(cap - *n), " %s=%u", name, v);
	if (add < 0)
		*n = cap - 1;
	else
		*n += add;
}

static void w12_cat_pair(char *line, int cap, int *n, const char *name, int on, unsigned ask, unsigned sent)
{
	int add;
	if (*n < 0 || *n >= cap - 8)
		return;
	if (!on)
		add = _snprintf(line + *n, static_cast<size_t>(cap - *n), " %s=-", name);
	else
		add = _snprintf(line + *n, static_cast<size_t>(cap - *n), " %s=%u>%u", name, ask, sent);
	if (add < 0)
		*n = cap - 1;
	else
		*n += add;
}

static void w12_xf(const char *fn, int frame, const char *name, int set, const D3DMATRIX *m)
{
	const float *v;
	if (!set || m == nullptr)
	{
		edmw_log_always("waterdiag w12 xf fn=%s f=%d %s=-\r\n", fn, frame, name);
		return;
	}
	v = &m->_11;
	edmw_log_always(
		"waterdiag w12 xf fn=%s f=%d %s=%.6g,%.6g,%.6g,%.6g,%.6g,%.6g,%.6g,%.6g,%.6g,%.6g,%.6g,%.6g,%.6g,%.6g,%.6g,%.6g\r\n",
		fn, frame, name,
		v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7],
		v[8], v[9], v[10], v[11], v[12], v[13], v[14], v[15]);
}

static void edmw_w12_vtx(const char *fn, int frame, unsigned drawmin)
{
	IDirect3DVertexBuffer9 *vb = g_edmw_vb[0];
	const unsigned stride = g_edmw_vb_stride[0];
	D3DVERTEXBUFFER_DESC vd;
	D3DMATRIX wvp;
	int xform = 0;
	int i;
	if (vb == nullptr || stride == 0)
	{
		edmw_log_always("waterdiag w12 vtx fn=%s f=%d drawmin=%u vb=%08X stride=%u lock=nostream\r\n",
			fn, frame, drawmin, static_cast<unsigned>(reinterpret_cast<uintptr_t>(vb)), stride);
		return;
	}
	if (FAILED(vb->GetDesc(&vd)))
	{
		edmw_log_always("waterdiag w12 vtx fn=%s f=%d drawmin=%u stride=%u lock=nodesc\r\n",
			fn, frame, drawmin, stride);
		return;
	}
	if (g_xf_world_set && g_xf_view_set && g_xf_proj_set)
	{
		const D3DMATRIX wv = edmw_mat_mul(&g_xf_world, &g_xf_view);
		wvp = edmw_mat_mul(&wv, &g_xf_proj);
		xform = 1;
	}
	for (i = 0; i < 4; i++)
	{
		const unsigned nbyte = stride > 64u ? 64u : stride;
		const unsigned nfloat = nbyte / 4u;
		const unsigned long long off = static_cast<unsigned long long>(i) * stride;
		void *p = nullptr;
		HRESULT lhr;
		float f[16];
		char nums[320];
		int np = 0;
		int nan = 0, inf = 0, k;
		unsigned bits;
		if (nfloat == 0 || off + nbyte > vd.Size)
		{
			edmw_log_always("waterdiag w12 vtx fn=%s f=%d i=%d drawmin=%u stride=%u trunc=%d lock=oob sz=%u\r\n",
				fn, frame, i, drawmin, stride, stride > 64u ? 1 : 0, vd.Size);
			continue;
		}
		lhr = vb->Lock(static_cast<UINT>(off), nbyte, &p, D3DLOCK_READONLY);
		if (FAILED(lhr) || p == nullptr)
		{
			edmw_log_always("waterdiag w12 vtx fn=%s f=%d i=%d drawmin=%u stride=%u lock=%08X\r\n",
				fn, frame, i, drawmin, stride, static_cast<unsigned>(lhr));
			continue;
		}
		memset(f, 0, sizeof f);
		memcpy(f, p, nfloat * 4u);
		vb->Unlock();
		nums[0] = 0;
		for (k = 0; k < static_cast<int>(nfloat) && np < 280; k++)
		{
			int add;
			memcpy(&bits, &f[k], 4);
			if (w12_fclass(bits) == 1)
				nan = 1;
			else if (w12_fclass(bits) == 2)
				inf = 1;
			add = _snprintf(nums + np, sizeof nums - static_cast<size_t>(np), "%s%.6g", k ? "," : "", f[k]);
			if (add < 0)
				break;
			np += add;
		}
		if (!xform || nfloat < 3)
		{
			edmw_log_always(
				"waterdiag w12 vtx fn=%s f=%d i=%d drawmin=%u n=%u stride=%u trunc=%d nan=%d inf=%d off=- ndc=- raw=%s\r\n",
				fn, frame, i, drawmin, nfloat, stride, stride > 64u ? 1 : 0, nan, inf, nums);
		}
		else
		{
			float ox, oy, oz, ow, nx = 0.f, ny = 0.f, nz = 0.f;
			int off = 0;
			int have = 0;
			unsigned wb;
			edmw_row_mul(&wvp, f[0], f[1], f[2], 1.f, &ox, &oy, &oz, &ow);
			memcpy(&wb, &ow, 4);
			if (w12_fclass(wb) || (ow > -1.0e-4f && ow < 1.0e-4f))
				off = 1;
			else
			{
				unsigned xb, yb, zb;
				nx = ox / ow;
				ny = oy / ow;
				nz = oz / ow;
				have = 1;
				memcpy(&xb, &nx, 4);
				memcpy(&yb, &ny, 4);
				memcpy(&zb, &nz, 4);
				if (w12_fclass(xb) || w12_fclass(yb) || w12_fclass(zb) ||
					nx > 1.2f || nx < -1.2f || ny > 1.2f || ny < -1.2f || nz > 1.2f || nz < -1.2f)
					off = 1;
			}
			if (!have)
				edmw_log_always(
					"waterdiag w12 vtx fn=%s f=%d i=%d drawmin=%u n=%u stride=%u trunc=%d nan=%d inf=%d off=%d ndc=- w=%.4g raw=%s\r\n",
					fn, frame, i, drawmin, nfloat, stride, stride > 64u ? 1 : 0, nan, inf, off, ow, nums);
			else
				edmw_log_always(
					"waterdiag w12 vtx fn=%s f=%d i=%d drawmin=%u n=%u stride=%u trunc=%d nan=%d inf=%d off=%d ndc=%.4g,%.4g,%.4g w=%.4g raw=%s\r\n",
					fn, frame, i, drawmin, nfloat, stride, stride > 64u ? 1 : 0, nan, inf, off, nx, ny, nz, ow, nums);
		}
	}
}

static void edmw_w12_dip(IDirect3DDevice9 *d9, const char *proxy, int sent, HRESULT d3dhr,
	unsigned type, INT base, UINT minIndex, UINT numVerts, UINT startIndex, UINT prims, DWORD vs_handle)
{
	static const char *const k_fn[] = { "Water", "ShoreLine", "ShoreWaves", "Caustic" };
	const int layer = g_wd12_layer;
	const char *fn;
	const char *rewrite;
	char hrbuf[16];
	char scebuf[16];
	int frame, want, s, i;
	unsigned pcode;
	EdmwW12Sig sig;
	IDirect3DSurface9 *rt = nullptr;
	IDirect3DSurface9 *ds = nullptr;
	D3DSURFACE_DESC rd, dd;
	int have_rt = 0, have_ds = 0;
	if (layer < 0 || layer > 3 || !edmw_water_diag() || proxy == nullptr)
		return;
	g_w12_saw_water = 1;
	if (g_w12_gen_seen != g_wd_gen)
	{
		g_w12_gen_seen = g_wd_gen;
		memset(g_w12_count, 0, sizeof g_w12_count);
		memset(g_w12_vtx_done, 0, sizeof g_w12_vtx_done);
		memset(g_w12_last, 0, sizeof g_w12_last);
	}
	fn = k_fn[layer];
	frame = edmw_wd_frame_raw();
	memset(&sig, 0, sizeof sig);
	memset(&rd, 0, sizeof rd);
	memset(&dd, 0, sizeof dd);
	if (d9 != nullptr && SUCCEEDED(d9->GetRenderTarget(0, &rt)) && rt != nullptr)
		have_rt = SUCCEEDED(rt->GetDesc(&rd)) ? 1 : 0;
	if (d9 != nullptr && SUCCEEDED(d9->GetDepthStencilSurface(&ds)) && ds != nullptr)
		have_ds = SUCCEEDED(ds->GetDesc(&dd)) ? 1 : 0;
	pcode = 4;
	if (proxy[0] == 'd' && proxy[4] != 0)
		pcode = proxy[4] == 'A' ? 1u : proxy[4] == 'B' ? 2u : 3u;
	sig.proxy = pcode;
	sig.hr = sent ? static_cast<unsigned>(d3dhr) : 0u;
	sig.sent = sent ? 1u : 0u;
	sig.type = type;
	sig.base = static_cast<unsigned>(base);
	sig.minv = minIndex;
	sig.verts = numVerts;
	sig.start = startIndex;
	sig.prims = prims;
	sig.rtp = static_cast<unsigned>(reinterpret_cast<uintptr_t>(rt));
	if (have_rt)
	{
		sig.rtw = rd.Width;
		sig.rth = rd.Height;
		sig.rtfmt = static_cast<unsigned>(rd.Format);
		sig.rtms = static_cast<unsigned>(rd.MultiSampleType);
	}
	sig.dsp = static_cast<unsigned>(reinterpret_cast<uintptr_t>(ds));
	if (have_ds)
	{
		sig.dsw = dd.Width;
		sig.dsh = dd.Height;
		sig.dsfmt = static_cast<unsigned>(dd.Format);
		sig.dsms = static_cast<unsigned>(dd.MultiSampleType);
	}
	sig.dssmall = (have_rt && have_ds && (dd.Width < rd.Width || dd.Height < rd.Height)) ? 1u : 0u;
	if (rt != nullptr)
		rt->Release();
	if (ds != nullptr)
		ds->Release();
	rt = nullptr;
	ds = nullptr;
	sig.vpx = g_vp_x;
	sig.vpy = g_vp_y;
	sig.vpw = g_vp_w;
	sig.vph = g_vp_h;
	sig.vpset = g_vp_set ? 1u : 0u;
	memcpy(&sig.minzb, &g_vp_minz, 4);
	memcpy(&sig.maxzb, &g_vp_maxz, 4);
	if (g_w12_rs_set[D3DRS_SCISSORTESTENABLE])
	{
		sig.sceset = 1;
		sig.sce = g_w12_rs[D3DRS_SCISSORTESTENABLE];
	}
	for (i = 0; i < 18; i++)
	{
		const DWORD id = static_cast<DWORD>(k_w12_rs[i]);
		if (id < 256 && g_w12_rs_set[id])
		{
			sig.rsset[i] = 1;
			sig.rs[i] = g_w12_rs[id];
		}
	}
	for (s = 0; s < 4; s++)
	{
		struct W12Pair { const char *name; int on; unsigned ask; unsigned sent; };
		W12Pair pairs[16];
		int np = 0;
		int p;
		const unsigned char tb = g_tss_set[s];
		const unsigned char sb = g_fw_samp[s];
		const int touched = g_tss_gen[s] != 0;
		Direct3DTexture8 *tex = g_stage8[s];
#define W12P(nm, onv, askv, sentv) \
		do { \
			if (np < 16) { \
				pairs[np].name = nm; \
				pairs[np].on = (onv) ? 1 : 0; \
				pairs[np].ask = (askv); \
				pairs[np].sent = (sentv); \
				np++; \
			} \
		} while (0)
		W12P("cop", (tb & 1u) != 0, g_tss_cop[s], g_tss_cop[s]);
		W12P("ca1", (tb & 2u) != 0, g_tss_ca1[s], g_tss_ca1_sent[s]);
		W12P("ca2", (tb & 4u) != 0, g_tss_ca2[s], g_tss_ca2_sent[s]);
		W12P("aop", (tb & 8u) != 0, g_tss_aop[s], g_tss_aop[s]);
		W12P("aa1", (tb & 0x10u) != 0, g_tss_aa1[s], g_tss_aa1_sent[s]);
		W12P("aa2", (tb & 0x20u) != 0, g_tss_aa2[s], g_tss_aa2_sent[s]);
		W12P("res", g_tss_res_gen[s] != 0, g_tss_res[s], g_tss_res_sent[s]);
		W12P("tci", touched, g_tss_tci[s], g_tss_tci[s]);
		W12P("ttf", touched, g_tss_ttf[s], g_tss_ttf[s]);
		W12P("min", (sb & 2u) != 0, g_ask_min[s], g_fw_min[s]);
		W12P("mag", (sb & 1u) != 0, g_ask_mag[s], g_fw_mag[s]);
		W12P("mip", (sb & 4u) != 0, g_ask_mip[s], g_fw_mip[s]);
		W12P("an", (sb & 8u) != 0, g_ask_an[s], g_set_an[s]);
		W12P("au", touched, g_tss_au[s], g_tss_au[s]);
		W12P("av", touched, g_tss_av[s], g_tss_av[s]);
		W12P("aw", touched, g_tss_aw[s], g_tss_aw[s]);
#undef W12P
		if (tex != nullptr)
		{
			sig.st[s][33] = static_cast<unsigned>(reinterpret_cast<uintptr_t>(tex));
			sig.st[s][34] = tex->CreatedW();
			sig.st[s][35] = tex->CreatedH();
			sig.st[s][36] = tex->CreatedLevels();
			sig.st[s][37] = tex->CreatedFmt();
		}
		for (p = 0; p < np; p++)
		{
			if (pairs[p].on)
				sig.st[s][0] |= 1u << p;
			sig.st[s][1 + p * 2] = pairs[p].ask;
			sig.st[s][2 + p * 2] = pairs[p].sent;
		}
		(void)pairs;
	}
	sig.q = edmw_draw_quality ? edmw_draw_quality : edmw_vd_quality;
	sig.tech = edmw_draw_quality ? edmw_draw_tech : edmw_vd_tech;
	sig.vd = g_last_vd_hr;
	sig.vdout = g_last_vd_out;
	if ((vs_handle & 0x80000000u) != 0)
	{
		VertexShaderInfo *info = reinterpret_cast<VertexShaderInfo *>(vs_handle << 1);
		sig.vs = vs_handle;
		if (info != nullptr && info->Declaration != nullptr)
			sig.decl = static_cast<unsigned>(reinterpret_cast<uintptr_t>(info->Declaration));
	}
	else
		sig.fvf = vs_handle;
	sig.stride = g_edmw_vb_stride[0];
	sig.vbp = static_cast<unsigned>(reinterpret_cast<uintptr_t>(g_edmw_vb[0]));
	sig.ibp = static_cast<unsigned>(reinterpret_cast<uintptr_t>(g_edmw_ib));
	if (g_edmw_ib != nullptr)
	{
		D3DINDEXBUFFER_DESC idesc;
		if (SUCCEEDED(g_edmw_ib->GetDesc(&idesc)))
		{
			sig.ibset = 1;
			sig.ibfmt = static_cast<unsigned>(idesc.Format);
		}
	}
	want = g_w12_count[layer] < 20 || (frame > 0 && (frame % 100) == 0) ||
		memcmp(&sig, &g_w12_last[layer], sizeof sig) != 0;
	if (!want)
		return;
	g_w12_last[layer] = sig;
	{
		const int n = ++g_w12_count[layer];
		char line[720];
		int lp;
		const char *qtag = "q?";
		float minz = 0.f, maxz = 1.f;
		if (sig.q == 0x5Au)
			qtag = "q90";
		else if (sig.q == 0x64u)
			qtag = "q100";
		else if (sig.q == 0x4Bu)
			qtag = "q75";
		rewrite = sent ? (base != 0 ? "base" : "none") : "drop";
		if (!sent)
			lstrcpynA(hrbuf, "none", 16);
		else
			_snprintf(hrbuf, sizeof hrbuf, "%08X", static_cast<unsigned>(d3dhr));
		if (!sig.sceset)
			lstrcpynA(scebuf, "-", 16);
		else
			_snprintf(scebuf, sizeof scebuf, "%u", sig.sce);
		memcpy(&minz, &sig.minzb, 4);
		memcpy(&maxz, &sig.maxzb, 4);
		edmw_log_always(
			"waterdiag w12 dip fn=%s n=%d f=%d src=proxy proxy=%s split=0 rewrite=%s sent=%d d3d9=%s retgame=0 type=%u base=%d min=%u verts=%u start=%u prims=%u\r\n",
			fn, n, frame, proxy, rewrite, sent, hrbuf, type, base, minIndex, numVerts, startIndex, prims);
		edmw_log_always(
			"waterdiag w12 surf fn=%s f=%d rt=%08X rtw=%u rth=%u rtfmt=%u rtms=%u ds=%08X dsw=%u dsh=%u dsfmt=%u dsms=%u dssmall=%u vp=%u,%u,%u,%u vpset=%u minz=%.6g maxz=%.6g scissor=none sce=%s\r\n",
			fn, frame, sig.rtp, sig.rtw, sig.rth, sig.rtfmt, sig.rtms, sig.dsp, sig.dsw, sig.dsh, sig.dsfmt, sig.dsms,
			sig.dssmall, sig.vpx, sig.vpy, sig.vpw, sig.vph, sig.vpset, minz, maxz, scebuf);
		lp = _snprintf(line, sizeof line, "waterdiag w12 rs fn=%s f=%d", fn, frame);
		if (lp < 0)
			lp = 0;
		for (i = 0; i < 18; i++)
			w12_cat(line, (int)sizeof line, &lp, k_w12_rs_name[i], sig.rsset[i] != 0, sig.rs[i]);
		if (lp < (int)sizeof line - 3)
		{
			line[lp++] = '\r';
			line[lp++] = '\n';
			line[lp] = 0;
		}
		edmw_log_always("%s", line);
		w12_xf(fn, frame, "world", g_xf_world_set, &g_xf_world);
		w12_xf(fn, frame, "view", g_xf_view_set, &g_xf_view);
		w12_xf(fn, frame, "proj", g_xf_proj_set, &g_xf_proj);
		for (s = 0; s < 4; s++)
		{
			char tname[8];
			_snprintf(tname, sizeof tname, "t%d", s);
			w12_xf(fn, frame, tname, g_w12_tex_set[s], &g_w12_tex[s]);
		}
		for (s = 0; s < 4; s++)
		{
			struct W12Pair { const char *name; int on; unsigned ask; unsigned sent; };
			W12Pair pairs[16];
			int np = 0;
			int p;
			const unsigned char tb = g_tss_set[s];
			const unsigned char sb = g_fw_samp[s];
			const int touched = g_tss_gen[s] != 0;
#define W12P(nm, onv, askv, sentv) \
			do { \
				if (np < 16) { \
					pairs[np].name = nm; \
					pairs[np].on = (onv) ? 1 : 0; \
					pairs[np].ask = (askv); \
					pairs[np].sent = (sentv); \
					np++; \
				} \
			} while (0)
			W12P("cop", (tb & 1u) != 0, g_tss_cop[s], g_tss_cop[s]);
			W12P("ca1", (tb & 2u) != 0, g_tss_ca1[s], g_tss_ca1_sent[s]);
			W12P("ca2", (tb & 4u) != 0, g_tss_ca2[s], g_tss_ca2_sent[s]);
			W12P("aop", (tb & 8u) != 0, g_tss_aop[s], g_tss_aop[s]);
			W12P("aa1", (tb & 0x10u) != 0, g_tss_aa1[s], g_tss_aa1_sent[s]);
			W12P("aa2", (tb & 0x20u) != 0, g_tss_aa2[s], g_tss_aa2_sent[s]);
			W12P("res", g_tss_res_gen[s] != 0, g_tss_res[s], g_tss_res_sent[s]);
			W12P("tci", touched, g_tss_tci[s], g_tss_tci[s]);
			W12P("ttf", touched, g_tss_ttf[s], g_tss_ttf[s]);
			W12P("min", (sb & 2u) != 0, g_ask_min[s], g_fw_min[s]);
			W12P("mag", (sb & 1u) != 0, g_ask_mag[s], g_fw_mag[s]);
			W12P("mip", (sb & 4u) != 0, g_ask_mip[s], g_fw_mip[s]);
			W12P("an", (sb & 8u) != 0, g_ask_an[s], g_set_an[s]);
			W12P("au", touched, g_tss_au[s], g_tss_au[s]);
			W12P("av", touched, g_tss_av[s], g_tss_av[s]);
			W12P("aw", touched, g_tss_aw[s], g_tss_aw[s]);
#undef W12P
			lp = _snprintf(line, sizeof line,
				"waterdiag w12 st fn=%s f=%d s=%d tex=%08X w=%u h=%u lv=%u fmt=%u bump60=%d",
				fn, frame, s, sig.st[s][33], sig.st[s][34], sig.st[s][35], sig.st[s][36], sig.st[s][37],
				sig.st[s][37] == 60u ? 1 : 0);
			if (lp < 0)
				lp = 0;
			for (p = 0; p < np; p++)
				w12_cat_pair(line, (int)sizeof line, &lp, pairs[p].name, pairs[p].on, pairs[p].ask, pairs[p].sent);
			if (lp < (int)sizeof line - 3)
			{
				line[lp++] = '\r';
				line[lp++] = '\n';
				line[lp] = 0;
			}
			edmw_log_always("%s", line);
		}
		edmw_log_always(
			"waterdiag w12 geom fn=%s f=%d fvf=%08X vs=%08X decl=%08X vb=%08X stride=%u off=0 ib=%08X ibfmt=%u ibset=%d\r\n",
			fn, frame, sig.fvf, sig.vs, sig.decl, sig.vbp, sig.stride, sig.ibp, sig.ibfmt, sig.ibset);
		edmw_log_always(
			"waterdiag w12 tech fn=%s f=%d pick=%s q=%u tech=%08X vd=%08X vdout=%08X vdq=%u vdtech=%08X keptq=%u drawq=%u\r\n",
			fn, frame, qtag, sig.q, sig.tech, sig.vd, sig.vdout, edmw_vd_quality, edmw_vd_tech, edmw_kept_quality, edmw_draw_quality);
		if (!g_w12_vtx_done[layer])
		{
			g_w12_vtx_done[layer] = 1;
			edmw_w12_vtx(fn, frame, minIndex);
		}
	}
}

extern "C" int edmw_snowhill_tex_role(void *tex);
extern "C" unsigned edmw_snowhill_epoch(void);
extern "C" int edmw_snow_factor(unsigned *out);
extern "C" void edmw_snowground_seen(void);

/* Ground draw, captured so a winter cliff or edge tile can reuse it. */
static int g_snow_got;
static unsigned g_snow_epoch;
static Direct3DTexture8 *g_snow_tex;
static DWORD g_snow_cop, g_snow_ca1, g_snow_ca2, g_snow_aop, g_snow_aa1, g_snow_aa2;
static DWORD g_snow_min, g_snow_mag, g_snow_mip, g_snow_au, g_snow_av, g_snow_ttf;
static DWORD g_snow_blend, g_snow_src, g_snow_dst;
static DWORD g_snow_light, g_snow_cv, g_snow_tfactor, g_snow_dms;
static int g_snow_blend_set, g_snow_light_set, g_snow_cv_set, g_snow_tfactor_set, g_snow_dms_set;
static int g_snow_fit;
static float g_snow_a, g_snow_b, g_snow_e, g_snow_c, g_snow_d, g_snow_f;

static int g_sm_on;
static int g_sm_s1;
static DWORD g_sm_s1_ca1;
static int g_sm_b_tf;
static DWORD g_sm_b_tf_val;
static unsigned g_sm_b_factor;
static unsigned g_r3_epoch;
static int g_r3_did;
static Direct3DTexture8 *g_sm_tex;
static DWORD g_sm_cop, g_sm_ca1, g_sm_ca2, g_sm_aop, g_sm_aa1, g_sm_aa2;
static DWORD g_sm_min, g_sm_mag, g_sm_mip, g_sm_au, g_sm_av, g_sm_ttf;
static DWORD g_sm_blend, g_sm_src, g_sm_dst, g_sm_light, g_sm_cv, g_sm_tf, g_sm_dms;
static int g_sm_blend_set, g_sm_light_set, g_sm_cv_set, g_sm_tf_set, g_sm_dms_set;
static int g_sm_matrix;
static int g_sm_uv;
static UINT g_sm_n, g_sm_stride, g_sm_start;
static float g_sm_uvs[2048][2];

static int snow_solve(double m[3][4], float *x, float *y, float *z)
{
	int col, row, i;
	for (col = 0; col < 3; col++)
	{
		int piv = col;
		double t;
		for (row = col + 1; row < 3; row++)
		{
			if (fabs(m[row][col]) > fabs(m[piv][col]))
				piv = row;
		}
		if (fabs(m[piv][col]) < 1.0e-8)
			return 0;
		if (piv != col)
		{
			for (i = col; i < 4; i++)
			{
				t = m[col][i];
				m[col][i] = m[piv][i];
				m[piv][i] = t;
			}
		}
		t = m[col][col];
		for (i = col; i < 4; i++)
			m[col][i] /= t;
		for (row = 0; row < 3; row++)
		{
			double f;
			if (row == col)
				continue;
			f = m[row][col];
			for (i = col; i < 4; i++)
				m[row][i] -= f * m[col][i];
		}
	}
	*x = (float)m[0][3];
	*y = (float)m[1][3];
	*z = (float)m[2][3];
	return 1;
}

/* u = a*x + b*z + e, v = c*x + d*z + f. Values come from the vertices. */
static int snow_fit_uv(UINT stride, UINT start, UINT count, float *a, float *b, float *e, float *c, float *d, float *f)
{
	void *bits = nullptr;
	double ata[3][3];
	double bu[3], bv[3];
	double mu[3][4], mv[3][4];
	UINT step, n, i, row, col;
	if (g_edmw_vb[0] == nullptr || stride < 36 || count < 4)
		return 0;
	step = count > 48u ? count / 48u : 1u;
	if (!SUCCEEDED(g_edmw_vb[0]->Lock(0, 0, &bits, D3DLOCK_READONLY)) || bits == nullptr)
		return 0;
	memset(ata, 0, sizeof ata);
	memset(bu, 0, sizeof bu);
	memset(bv, 0, sizeof bv);
	n = 0;
	for (i = 0; i < count; i += step)
	{
		const float *p = reinterpret_cast<const float *>(
			static_cast<const BYTE *>(bits) + static_cast<size_t>(start + i) * stride);
		double x = p[0], z = p[2], u = p[7], v = p[8];
		double r[3];
		r[0] = x;
		r[1] = z;
		r[2] = 1.0;
		for (row = 0; row < 3; row++)
		{
			for (col = 0; col < 3; col++)
				ata[row][col] += r[row] * r[col];
			bu[row] += r[row] * u;
			bv[row] += r[row] * v;
		}
		n++;
	}
	g_edmw_vb[0]->Unlock();
	if (n < 4)
		return 0;
	for (row = 0; row < 3; row++)
	{
		for (col = 0; col < 3; col++)
		{
			mu[row][col] = ata[row][col];
			mv[row][col] = ata[row][col];
		}
		mu[row][3] = bu[row];
		mv[row][3] = bv[row];
	}
	if (!snow_solve(mu, a, b, e) || !snow_solve(mv, c, d, f))
		return 0;
	return 1;
}

static void snow_capture(void)
{
	g_snow_got = 1;
	g_snow_tex = g_stage8[0];
	g_snow_cop = g_tss_cop[0];
	g_snow_ca1 = g_tss_ca1[0];
	g_snow_ca2 = g_tss_ca2[0];
	g_snow_aop = g_tss_aop[0];
	g_snow_aa1 = g_tss_aa1[0];
	g_snow_aa2 = g_tss_aa2[0];
	g_snow_min = g_fw_min[0];
	g_snow_mag = g_fw_mag[0];
	g_snow_mip = g_fw_mip[0];
	g_snow_au = g_tss_au[0];
	g_snow_av = g_tss_av[0];
	g_snow_ttf = g_tss_ttf[0];
	g_snow_blend_set = g_fw_blend_set;
	g_snow_blend = g_fw_blend;
	g_snow_src = g_fw_src;
	g_snow_dst = g_fw_dst;
	g_snow_light_set = g_rs_light_set;
	g_snow_light = g_rs_light;
	g_snow_cv_set = g_rs_cv_set;
	g_snow_cv = g_rs_cv;
	g_snow_tfactor_set = g_rs_tfactor_set;
	g_snow_tfactor = g_rs_tfactor;
	g_snow_dms_set = g_rs_dms_set;
	g_snow_dms = g_rs_dms;
}

static void snow_tss(Direct3DDevice8 *dev, DWORD type, DWORD value)
{
	dev->SetTextureStageState(0, static_cast<D3DTEXTURESTAGESTATETYPE>(type), value);
}

static void snow_role3_log(int stage0, int stage1, unsigned factor)
{
	unsigned map = edmw_snowhill_epoch();
	if (g_r3_did && g_r3_epoch == map)
		return;
	g_r3_did = 1;
	g_r3_epoch = map;
	edmw_log_always("snowhill role3 map=%08X stage0=%d stage1=%d factor=%08X\r\n",
		map, stage0, stage1, factor);
}

static void snow_border_stage1(Direct3DDevice8 *dev)
{
	DWORD ca1 = 0;
	if (!SUCCEEDED(dev->GetTextureStageState(1, D3DTSS_COLORARG1, &ca1)))
		return;
	g_sm_s1_ca1 = ca1;
	g_sm_s1 = 1;
	dev->SetTextureStageState(1, D3DTSS_COLORARG1, D3DTA_TFACTOR);
}

static void snow_match_end(Direct3DDevice8 *dev)
{
	UINT i;
	if (g_sm_s1)
	{
		dev->SetTextureStageState(1, D3DTSS_COLORARG1, g_sm_s1_ca1);
		g_sm_s1 = 0;
	}
	if (!g_sm_on)
	{
		if (g_sm_b_tf)
		{
			dev->SetRenderState(D3DRS_TEXTUREFACTOR, g_sm_b_tf_val);
			g_sm_b_tf = 0;
		}
		return;
	}
	if (g_sm_uv && g_edmw_vb[0] != nullptr)
	{
		void *bits = nullptr;
		if (SUCCEEDED(g_edmw_vb[0]->Lock(0, 0, &bits, 0)) && bits != nullptr)
		{
			for (i = 0; i < g_sm_n; i++)
			{
				float *uv = reinterpret_cast<float *>(
					static_cast<BYTE *>(bits) + static_cast<size_t>(g_sm_start + i) * g_sm_stride + 28);
				uv[0] = g_sm_uvs[i][0];
				uv[1] = g_sm_uvs[i][1];
			}
			g_edmw_vb[0]->Unlock();
		}
	}
	if (g_sm_matrix)
	{
		snow_tss(dev, D3DTSS_TEXTURETRANSFORMFLAGS, g_sm_ttf);
		if (g_sm_ttf == 0)
		{
			D3DMATRIX id;
			memset(&id, 0, sizeof id);
			id._11 = id._22 = id._33 = id._44 = 1.f;
			dev->SetTransform(D3DTS_TEXTURE0, &id);
		}
	}
	snow_tss(dev, D3DTSS_COLOROP, g_sm_cop);
	snow_tss(dev, D3DTSS_COLORARG1, g_sm_ca1);
	snow_tss(dev, D3DTSS_COLORARG2, g_sm_ca2);
	snow_tss(dev, D3DTSS_ALPHAOP, g_sm_aop);
	snow_tss(dev, D3DTSS_ALPHAARG1, g_sm_aa1);
	snow_tss(dev, D3DTSS_ALPHAARG2, g_sm_aa2);
	snow_tss(dev, D3DTSS_MINFILTER, g_sm_min);
	snow_tss(dev, D3DTSS_MAGFILTER, g_sm_mag);
	snow_tss(dev, D3DTSS_MIPFILTER, g_sm_mip);
	snow_tss(dev, D3DTSS_ADDRESSU, g_sm_au);
	snow_tss(dev, D3DTSS_ADDRESSV, g_sm_av);
	if (g_sm_blend_set)
		dev->SetRenderState(D3DRS_ALPHABLENDENABLE, g_sm_blend);
	if (g_sm_blend_set && g_fw_src_set)
		dev->SetRenderState(D3DRS_SRCBLEND, g_sm_src);
	if (g_sm_blend_set && g_fw_dst_set)
		dev->SetRenderState(D3DRS_DESTBLEND, g_sm_dst);
	if (g_sm_light_set)
		dev->SetRenderState(D3DRS_LIGHTING, g_sm_light);
	if (g_sm_cv_set)
		dev->SetRenderState(D3DRS_COLORVERTEX, g_sm_cv);
	if (g_sm_tf_set)
		dev->SetRenderState(D3DRS_TEXTUREFACTOR, g_sm_tf);
	if (g_sm_b_tf)
	{
		dev->SetRenderState(D3DRS_TEXTUREFACTOR, g_sm_b_tf_val);
		g_sm_b_tf = 0;
	}
	if (g_sm_dms_set)
		dev->SetRenderState(D3DRS_DIFFUSEMATERIALSOURCE, g_sm_dms);
	dev->SetTexture(0, g_sm_tex);
	g_sm_on = 0;
	g_sm_uv = 0;
	g_sm_matrix = 0;
}

static void snow_match_begin(Direct3DDevice8 *dev, UINT num_verts, UINT stride, INT base_vertex, UINT min_index)
{
	unsigned epoch;
	int role;
	UINT start;
	float a = 0, b = 0, e = 0, c = 0, d = 0, f = 0;
	int role1;
	g_sm_on = 0;
	g_sm_s1 = 0;
	g_sm_b_tf = 0;
	epoch = edmw_snowhill_epoch();
	if (epoch != g_snow_epoch)
	{
		g_snow_epoch = epoch;
		g_snow_got = 0;
		g_snow_fit = 0;
		g_snow_tex = nullptr;
	}
	if (stride != 36 || num_verts < 4)
		return;
	if (g_stage8[0] == nullptr && g_stage8[1] == nullptr)
		return;
	role = (g_stage8[0] != nullptr) ? edmw_snowhill_tex_role(g_stage8[0]) : 0;
	role1 = (g_stage8[1] != nullptr) ? edmw_snowhill_tex_role(g_stage8[1]) : 0;
	if (role == 0 && role1 != 3)
		return;
	/* CliffRock border. COLOROP, COLORARG2, alpha, and the texture stay.
	   COLORARG1 becomes the snow texel. Stage 0 is the usual bind.
	   Quality 25 also puts a sheet on stage 1. */
	if (role == 3)
	{
		unsigned factor = 0;
		DWORD cur = 0;
		if (!edmw_snow_factor(&factor))
			return;
		if (!SUCCEEDED(dev->GetRenderState(D3DRS_TEXTUREFACTOR, &cur)))
			return;
		if (role1 == 3)
			snow_border_stage1(dev);
		snow_role3_log(1, g_sm_s1, factor);
		g_sm_tex = g_stage8[0];
		g_sm_cop = g_tss_cop[0];
		g_sm_ca1 = g_tss_ca1[0];
		g_sm_ca2 = g_tss_ca2[0];
		g_sm_aop = g_tss_aop[0];
		g_sm_aa1 = g_tss_aa1[0];
		g_sm_aa2 = g_tss_aa2[0];
		g_sm_min = g_fw_min[0];
		g_sm_mag = g_fw_mag[0];
		g_sm_mip = g_fw_mip[0];
		g_sm_au = g_tss_au[0];
		g_sm_av = g_tss_av[0];
		g_sm_ttf = g_tss_ttf[0];
		g_sm_blend_set = g_fw_blend_set;
		g_sm_blend = g_fw_blend;
		g_sm_src = g_fw_src;
		g_sm_dst = g_fw_dst;
		g_sm_light_set = g_rs_light_set;
		g_sm_light = g_rs_light;
		g_sm_cv_set = g_rs_cv_set;
		g_sm_cv = g_rs_cv;
		g_sm_tf_set = 1;
		g_sm_tf = cur;
		g_sm_dms_set = g_rs_dms_set;
		g_sm_dms = g_rs_dms;
		g_sm_matrix = 0;
		g_sm_uv = 0;
		snow_tss(dev, D3DTSS_COLORARG1, D3DTA_TFACTOR);
		dev->SetRenderState(D3DRS_TEXTUREFACTOR, factor);
		g_sm_on = 1;
		return;
	}
	if (role1 == 3)
	{
		unsigned factor = 0;
		DWORD cur = 0;
		if (edmw_snow_factor(&factor) &&
			SUCCEEDED(dev->GetRenderState(D3DRS_TEXTUREFACTOR, &cur)))
		{
			g_sm_b_tf_val = cur;
			g_sm_b_factor = factor;
			snow_border_stage1(dev);
			if (g_sm_s1)
			{
				g_sm_b_tf = 1;
				dev->SetRenderState(D3DRS_TEXTUREFACTOR, factor);
				snow_role3_log(0, 1, factor);
			}
		}
		if (role == 0)
			return;
	}
	start = (base_vertex >= 0) ? static_cast<UINT>(base_vertex) + min_index : 0u;
	if (role == 1)
	{
		edmw_snowground_seen();
		snow_capture();
		if (base_vertex >= 0 && !g_snow_fit &&
			snow_fit_uv(stride, start, num_verts, &g_snow_a, &g_snow_b, &g_snow_e, &g_snow_c, &g_snow_d, &g_snow_f))
			g_snow_fit = 1;
		return;
	}
	if (!g_snow_got || g_snow_tex == nullptr)
		return;
	g_sm_tex = g_stage8[0];
	g_sm_cop = g_tss_cop[0];
	g_sm_ca1 = g_tss_ca1[0];
	g_sm_ca2 = g_tss_ca2[0];
	g_sm_aop = g_tss_aop[0];
	g_sm_aa1 = g_tss_aa1[0];
	g_sm_aa2 = g_tss_aa2[0];
	g_sm_min = g_fw_min[0];
	g_sm_mag = g_fw_mag[0];
	g_sm_mip = g_fw_mip[0];
	g_sm_au = g_tss_au[0];
	g_sm_av = g_tss_av[0];
	g_sm_ttf = g_tss_ttf[0];
	g_sm_blend_set = g_fw_blend_set;
	g_sm_blend = g_fw_blend;
	g_sm_src = g_fw_src;
	g_sm_dst = g_fw_dst;
	g_sm_light_set = g_rs_light_set;
	g_sm_light = g_rs_light;
	g_sm_cv_set = g_rs_cv_set;
	g_sm_cv = g_rs_cv;
	g_sm_tf_set = g_rs_tfactor_set;
	g_sm_tf = g_rs_tfactor;
	g_sm_dms_set = g_rs_dms_set;
	g_sm_dms = g_rs_dms;
	dev->SetTexture(0, g_snow_tex);
	snow_tss(dev, D3DTSS_COLOROP, g_snow_cop);
	snow_tss(dev, D3DTSS_COLORARG1, g_snow_ca1);
	snow_tss(dev, D3DTSS_COLORARG2, g_snow_ca2);
	snow_tss(dev, D3DTSS_ALPHAOP, g_snow_aop);
	snow_tss(dev, D3DTSS_ALPHAARG1, g_snow_aa1);
	snow_tss(dev, D3DTSS_ALPHAARG2, g_snow_aa2);
	snow_tss(dev, D3DTSS_MINFILTER, g_snow_min);
	snow_tss(dev, D3DTSS_MAGFILTER, g_snow_mag);
	snow_tss(dev, D3DTSS_MIPFILTER, g_snow_mip);
	snow_tss(dev, D3DTSS_ADDRESSU, g_snow_au);
	snow_tss(dev, D3DTSS_ADDRESSV, g_snow_av);
	if (g_snow_blend_set)
	{
		dev->SetRenderState(D3DRS_ALPHABLENDENABLE, g_snow_blend);
		if (g_fw_src_set)
			dev->SetRenderState(D3DRS_SRCBLEND, g_snow_src);
		if (g_fw_dst_set)
			dev->SetRenderState(D3DRS_DESTBLEND, g_snow_dst);
	}
	if (g_snow_light_set)
		dev->SetRenderState(D3DRS_LIGHTING, g_snow_light);
	if (g_snow_cv_set)
		dev->SetRenderState(D3DRS_COLORVERTEX, g_snow_cv);
	if (g_snow_tfactor_set)
		dev->SetRenderState(D3DRS_TEXTUREFACTOR, g_snow_tfactor);
	if (g_snow_dms_set)
		dev->SetRenderState(D3DRS_DIFFUSEMATERIALSOURCE, g_snow_dms);
	g_sm_matrix = 0;
	g_sm_uv = 0;
	if (base_vertex < 0)
	{
		g_sm_on = 1;
		return;
	}
	if (g_snow_fit && role == 2 && snow_fit_uv(stride, start, num_verts, &a, &b, &e, &c, &d, &f))
	{
		/* Cliff UVs are the same axes as the ground, at the cliff repeat.
		   Scale them by the ground fit. Skip a rotated sheet. */
		if (fabsf(a) > 1.0e-6f && fabsf(d) > 1.0e-6f &&
			fabsf(b) < 0.25f * fabsf(a) && fabsf(c) < 0.25f * fabsf(d) &&
			fabsf(g_snow_b) < 0.25f * fabsf(g_snow_a) && fabsf(g_snow_c) < 0.25f * fabsf(g_snow_d))
		{
			float su = g_snow_a / a;
			float sv = g_snow_d / d;
			if (su > 0.25f && su < 4.f && sv > 0.25f && sv < 4.f)
			{
				D3DMATRIX mx;
				memset(&mx, 0, sizeof mx);
				mx._11 = su;
				mx._22 = sv;
				mx._33 = 1.f;
				mx._44 = 1.f;
				dev->SetTransform(D3DTS_TEXTURE0, &mx);
				snow_tss(dev, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_COUNT2);
				g_sm_matrix = 1;
			}
		}
	}
	else if (g_snow_fit && role == 4 && num_verts <= 2048 && g_edmw_vb[0] != nullptr)
	{
		void *bits = nullptr;
		if (SUCCEEDED(g_edmw_vb[0]->Lock(0, 0, &bits, 0)) && bits != nullptr)
		{
			UINT i;
			for (i = 0; i < num_verts; i++)
			{
				float *p = reinterpret_cast<float *>(
					static_cast<BYTE *>(bits) + static_cast<size_t>(start + i) * stride);
				g_sm_uvs[i][0] = p[7];
				g_sm_uvs[i][1] = p[8];
				p[7] = g_snow_a * p[0] + g_snow_b * p[2] + g_snow_e;
				p[8] = g_snow_c * p[0] + g_snow_d * p[2] + g_snow_f;
			}
			g_edmw_vb[0]->Unlock();
			g_sm_uv = 1;
			g_sm_n = num_verts;
			g_sm_stride = stride;
			g_sm_start = start;
		}
	}
	g_sm_on = 1;
	if (g_sm_s1)
		dev->SetRenderState(D3DRS_TEXTUREFACTOR, g_sm_b_factor);
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::DrawIndexedPrimitive(D3DPRIMITIVETYPE PrimitiveType, UINT MinIndex, UINT NumVertices, UINT StartIndex, UINT PrimitiveCount)
{
	void *const dip_ra = __builtin_return_address(0);
	edmw_resfog_dip(dip_ra, PrimitiveCount, g_edmw_vb_stride[0]);
	edmw_logobj_draw(dip_ra, PrimitiveCount, g_edmw_vb_stride[0], CurrentVertexShaderHandle);
	edmw_snow_draw(dip_ra, PrimitiveCount, MinIndex, NumVertices, StartIndex, g_edmw_vb_stride[0], CurrentVertexShaderHandle, CurrentBaseVertexIndex);
	edmw_fogtex_draw(dip_ra, PrimitiveCount, MinIndex, NumVertices, StartIndex, g_edmw_vb_stride[0], CurrentVertexShaderHandle, CurrentBaseVertexIndex);
	edmw_menu_note(PrimitiveCount, g_edmw_vb_stride[0], 1, dip_ra, CurrentVertexShaderHandle);
	edmw_farwater_note(PrimitiveCount, g_edmw_vb_stride[0]);
	edmw_nofog_count_draw(PrimitiveCount, 1, CurrentBaseVertexIndex, MinIndex, NumVertices, g_edmw_vb_stride[0]);
	edmw_offmap_draw(PrimitiveCount, 1, CurrentBaseVertexIndex, MinIndex, NumVertices, g_edmw_vb_stride[0], dip_ra, CurrentVertexShaderHandle);
	edmw_prof_add_draw();
	if (PrimitiveCount == 2 && NumVertices == 4)
		edmw_dump_hud_quad(ProxyInterface, NumVertices, CurrentBaseVertexIndex, CurrentVertexShaderHandle);
	ApplyClipPlanes();
	edmw_observe_draw(ProxyInterface, PrimitiveType, PrimitiveCount, 1, MinIndex, NumVertices, StartIndex, CurrentBaseVertexIndex);
	// The stride-36 additive sheet washes the sea flat. It stays off.
	// The big stride-44 sheet is the pale rippled water. Pale mode draws it.
	// Teal mode skips it. The smaller 44-byte batches are the black shore
	// cells and stay off either way.
	int pale_sheet = 0;
	int border_blend = 0;
	int keep_model_alpha = 0;
	int rebind_stage1 = 0;
	DWORD saved_cop = 0, saved_arg1 = 0, saved_arg2 = 0, saved_tci = 0;
	Direct3DTexture8 *saved_stage1 = nullptr;
	if (edmw_rt_is_big(ProxyInterface))
	{
		const UINT stride = g_edmw_vb_stride[0];
		DWORD blend = 0, src = 0, dst = 0, cop1 = 0;
		int stage0_water1 = 0;
		ProxyInterface->GetRenderState(D3DRS_ALPHABLENDENABLE, &blend);
		ProxyInterface->GetRenderState(D3DRS_SRCBLEND, &src);
		ProxyInterface->GetRenderState(D3DRS_DESTBLEND, &dst);
		ProxyInterface->GetTextureStageState(1, D3DTSS_COLOROP, &cop1);
		if (g_stage8[0] != nullptr)
		{
			const char *rel = g_stage8[0]->HdRel();
			stage0_water1 = rel != nullptr && strstr(rel, "water1.dds") != nullptr;
		}
		pale_sheet = g_water_pale && PrimitiveCount >= 400 && stride == 44 && blend &&
			src == D3DBLEND_SRCALPHA && dst == D3DBLEND_INVSRCALPHA &&
			cop1 == D3DTOP_BLENDCURRENTALPHA;
		// Some launches send this same sheet with stage 1 disabled. Keep it.
		if (!pale_sheet && g_keep_stage1 && g_water_pale && stage0_water1 &&
			PrimitiveCount >= 400 && stride == 44 && blend &&
			src == D3DBLEND_SRCALPHA && dst == D3DBLEND_INVSRCALPHA)
			pale_sheet = 1;
		// The big stage-1-off sheet is the far fill. Zoomed in, it covers the
		// detailed ripple batches. Leave it at the far view. Never rebind it.
		if (g_water_close_keep && pale_sheet && cop1 != D3DTOP_BLENDCURRENTALPHA &&
			PrimitiveCount >= 5000)
		{
			const float pan = *reinterpret_cast<float *>(static_cast<uintptr_t>(0x0099FB60));
			if (pan < 0.98f)
			{
				edmw_zoom_batch(ProxyInterface, PrimitiveCount, stride, cop1, "A", "SKIP");
				edmw_log_far_water(ProxyInterface, PrimitiveCount, stride, CurrentBaseVertexIndex, blend, src, dst, cop1, "A", "SKIP", "close");
				edmw_objlog_reject(static_cast<unsigned>(reinterpret_cast<uintptr_t>(dip_ra)), PrimitiveCount, stride,
					(g_stage8[0] != nullptr) ? g_stage8[0]->HdRel() : nullptr, g_vd_vs, g_vd_ps);
				edmw_menu_override("A");
				if (g_wd12_layer >= 0)
					edmw_w12_dip(ProxyInterface, "dropA", 0, D3D_OK,
						static_cast<unsigned>(PrimitiveType), CurrentBaseVertexIndex,
						MinIndex, NumVertices, StartIndex, PrimitiveCount, CurrentVertexShaderHandle);
				return D3D_OK;
			}
		}
		// The edge pass is this blend. Its pictures stay. Other big blends stay off.
		border_blend = blend && stride == 36 &&
			src == D3DBLEND_SRCALPHA && dst == D3DBLEND_INVSRCALPHA &&
			cop1 == D3DTOP_SELECTARG2;
		/* The wonder's column is a 2563-triangle alpha mesh, stride 24,
		   src SRCALPHA, dst INVSRCALPHA. Rule C was skipping every blended
		   batch of 100 or more, including that mesh. Additive sheets keep
		   dst ONE and stay skipped. */
		if (edmw_traf_fix() && stride == 24 && src == D3DBLEND_SRCALPHA &&
			dst == D3DBLEND_INVSRCALPHA)
			keep_model_alpha = 1;
		edmw_nowater_draw(PrimitiveCount, stride, cop1, blend, src, dst, pale_sheet, border_blend,
			CurrentBaseVertexIndex, MinIndex, NumVertices, dip_ra, 1);
		edmw_traf_draw(PrimitiveCount, stride, cop1, blend, src, dst, pale_sheet, border_blend,
			CurrentBaseVertexIndex, MinIndex, NumVertices, dip_ra);
		edmw_sea_batch(PrimitiveCount, stride, cop1, blend, src, dst, pale_sheet, border_blend,
			CurrentBaseVertexIndex, MinIndex, NumVertices);
		if (!pale_sheet && !border_blend && PrimitiveCount >= 800 && (stride == 36 || stride == 44) &&
			blend && src == D3DBLEND_SRCALPHA &&
			((stride == 36 && dst == D3DBLEND_ONE) || (stride == 44 && dst == D3DBLEND_INVSRCALPHA)))
		{
			/* wide_rt_fix keeps the stride-44 water sheets. The wash stays dropped. */
			if (!g_wide_rt_fix || edmw_wide_rt_wash(PrimitiveCount, stride, blend, src, dst))
			{
				edmw_zoom_batch(ProxyInterface, PrimitiveCount, stride, cop1, "B", "SKIP");
				edmw_log_far_water(ProxyInterface, PrimitiveCount, stride, CurrentBaseVertexIndex, blend, src, dst, cop1, "B", "SKIP", "off");
				edmw_objlog_reject(static_cast<unsigned>(reinterpret_cast<uintptr_t>(dip_ra)), PrimitiveCount, stride,
					(g_stage8[0] != nullptr) ? g_stage8[0]->HdRel() : nullptr, g_vd_vs, g_vd_ps);
				edmw_menu_override("B");
				if (g_wd12_layer >= 0)
					edmw_w12_dip(ProxyInterface, "dropB", 0, D3D_OK,
						static_cast<unsigned>(PrimitiveType), CurrentBaseVertexIndex,
						MinIndex, NumVertices, StartIndex, PrimitiveCount, CurrentVertexShaderHandle);
				return D3D_OK;
			}
		}
		// Forcing water2 on while COLOROP is off samples the other UV set and
		// draws a square grid over the sea and the beach. Only fill stage 1
		// when the game already asked for the ripple blend and left it empty.
		if (pale_sheet && g_keep_stage1 && cop1 == D3DTOP_BLENDCURRENTALPHA &&
			g_stage8[1] == nullptr && (g_water2_file != nullptr || g_water2 != nullptr))
		{
			rebind_stage1 = 1;
			edmw_menu_override("s1");
		}
		edmw_zoom_batch(ProxyInterface, PrimitiveCount, stride, cop1,
			pale_sheet ? "A" : (border_blend ? "border" : "-"),
			(pale_sheet || border_blend) ? "KEEP" : "DRAW");
		edmw_log_far_water(ProxyInterface, PrimitiveCount, stride, CurrentBaseVertexIndex, blend, src, dst, cop1,
			pale_sheet ? "A" : (border_blend ? "border" : "-"),
			(pale_sheet || border_blend) ? "KEEP" : "DRAW",
			rebind_stage1 ? (g_water2_file != nullptr ? "file" : "game") : "off");
	}
	else if (g_nw_open)
	{
		const DWORD cop1 = (g_tss_set[1] & 1u) != 0 ? g_tss_cop[1] : 0u;
		edmw_nowater_draw(PrimitiveCount, g_edmw_vb_stride[0], cop1, 0xFFFFFFFFu, 0, 0, 0, 0,
			CurrentBaseVertexIndex, MinIndex, NumVertices, dip_ra, 0);
	}
	// Blended batches of 100 triangles or more are the dark shore line.
	// The pale sea sheet is the one exception. Small sprites stay.
	if (!pale_sheet && !border_blend && !keep_model_alpha && PrimitiveCount >= 100 && edmw_rt_is_big(ProxyInterface))
	{
		DWORD blend = 0;
		ProxyInterface->GetRenderState(D3DRS_ALPHABLENDENABLE, &blend);
		if (blend)
		{
			DWORD src = 0, dst = 0, cop1 = 0;
			ProxyInterface->GetRenderState(D3DRS_SRCBLEND, &src);
			ProxyInterface->GetRenderState(D3DRS_DESTBLEND, &dst);
			ProxyInterface->GetTextureStageState(1, D3DTSS_COLOROP, &cop1);
			if (edmw_fow_keep(dip_ra, src, dst))
			{
				static int kept = 0;
				if (kept < 3)
				{
					char caller[96];
					edmw_mod_off(dip_ra, caller, (int)sizeof caller);
					kept++;
					edmw_log_always("fow keep n=%d ra=%s prims=%u blend=%u src=%u dst=%u s0=none\r\n",
						kept, caller[0] ? caller : "unavailable", PrimitiveCount, blend, src, dst);
				}
			}
			else if (!g_wide_rt_fix || edmw_wide_rt_wash(PrimitiveCount, g_edmw_vb_stride[0], blend, src, dst))
			{
				edmw_zoom_batch(ProxyInterface, PrimitiveCount, g_edmw_vb_stride[0], cop1, "C", "SKIP");
				edmw_log_far_water(ProxyInterface, PrimitiveCount, g_edmw_vb_stride[0], CurrentBaseVertexIndex, blend, src, dst, cop1, "C", "SKIP", "off");
				edmw_objlog_reject(static_cast<unsigned>(reinterpret_cast<uintptr_t>(dip_ra)), PrimitiveCount, g_edmw_vb_stride[0],
					(g_stage8[0] != nullptr) ? g_stage8[0]->HdRel() : nullptr, g_vd_vs, g_vd_ps);
				edmw_menu_override("C");
				if (g_wd12_layer >= 0)
					edmw_w12_dip(ProxyInterface, "dropC", 0, D3D_OK,
						static_cast<unsigned>(PrimitiveType), CurrentBaseVertexIndex,
						MinIndex, NumVertices, StartIndex, PrimitiveCount, CurrentVertexShaderHandle);
				return D3D_OK;
			}
		}
	}
	const BYTE *gap = edmw_gap_map(CurrentVertexShaderHandle);
	if (gap != nullptr)
		edmw_apply_stream_map(ProxyInterface, gap, 0);
	if ((CurrentVertexShaderHandle & 0x80000000u) != 0)
	{
		VertexShaderInfo *info = reinterpret_cast<VertexShaderInfo *>(CurrentVertexShaderHandle << 1);
		if (info->Declaration != nullptr)
			ProxyInterface->SetVertexDeclaration(info->Declaration);
	}
	if (rebind_stage1)
	{
		saved_stage1 = g_stage8[1];
		ProxyInterface->GetTextureStageState(1, D3DTSS_COLOROP, &saved_cop);
		ProxyInterface->GetTextureStageState(1, D3DTSS_COLORARG1, &saved_arg1);
		ProxyInterface->GetTextureStageState(1, D3DTSS_COLORARG2, &saved_arg2);
		ProxyInterface->GetTextureStageState(1, D3DTSS_TEXCOORDINDEX, &saved_tci);
		if (g_water2_file != nullptr)
			ProxyInterface->SetTexture(1, g_water2_file);
		else
			SetTexture(1, g_water2);
		ProxyInterface->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_BLENDCURRENTALPHA);
		ProxyInterface->SetTextureStageState(1, D3DTSS_COLORARG1, D3DTA_TEXTURE);
		ProxyInterface->SetTextureStageState(1, D3DTSS_COLORARG2, D3DTA_CURRENT);
		ProxyInterface->SetTextureStageState(1, D3DTSS_TEXCOORDINDEX, 1);
	}
	EdmwTintSave tint;
	edmw_tint_begin(ProxyInterface, PrimitiveCount, &tint);
	const int offmap_skirt = edmw_offmap_skirt(PrimitiveCount, g_edmw_vb_stride[0], dip_ra);
	{
		const unsigned off = edmw_fow_off(dip_ra);
		if (off == 0x1DAFDu || off == 0x1DFFFu || off == 0x1E252u || off == 0x1AAF2u)
		{
			static unsigned seen = 0;
			const unsigned bit = (off == 0x1DAFDu) ? 1u : (off == 0x1DFFFu) ? 2u : (off == 0x1E252u) ? 4u : 8u;
			if ((seen & bit) == 0)
			{
				VertexShaderInfo *info = nullptr;
				float start = 0.f, end = 0.f, zoom = 0.f, clip = 0.f;
				const float *c22 = g_edmw_c[22];
				unsigned sent_en;
				seen |= bit;
				if ((CurrentVertexShaderHandle & 0x80000000u) != 0)
					info = reinterpret_cast<VertexShaderInfo *>(CurrentVertexShaderHandle << 1);
				if (g_fog_start_set)
					memcpy(&start, &g_fog_start_bits, 4);
				if (g_fog_end_set)
					memcpy(&end, &g_fog_end_bits, 4);
				memcpy(&zoom, reinterpret_cast<void *>(0x007EE8A0), 4);
				memcpy(&clip, reinterpret_cast<void *>(0x007EE8A4), 4);
				sent_en = (edmw_nofog_fix() && !offmap_skirt &&
					!(edmw_fow_vis() && info && info->ofog == 1u &&
					  (off == 0x1DAFDu || (off == 0x1E252u && edmw_fow_vis_water()))))
					? 0u : (g_fog_en_set ? g_fog_en : 0u);
				edmw_log_always(
					"fogdraw off=%X h=%08X hash=%08X ofog=%u v2u=%d v2i=%d v2t=%d v2o=%d ask_en=%d:%u sent_en=%u color=%d:%08X table=%d:%u vmode=%d:%u range=%d:%u start=%.3f end=%.3f c22=%.3f,%.3f,%.3f,%.3f zoom=%.2f clip=%.2f\r\n",
					off, CurrentVertexShaderHandle,
					info ? info->code_hash : 0u, info ? info->ofog : 0u,
					info ? info->v2_usage : -1, info ? info->v2_index : -1,
					info ? info->v2_type : -1, info ? info->v2_off : -1,
					g_fog_en_set, g_fog_en_set ? g_fog_en : 0u, sent_en,
					g_fog_color_set, g_fog_color_set ? g_fog_color : 0u,
					g_fog_table_set, g_fog_table_set ? g_fog_table : 0u,
					g_fog_vmode_set, g_fog_vmode_set ? g_fog_vmode : 0u,
					g_fog_range_set, g_fog_range_set ? g_fog_range : 0u,
					start, end,
					c22[0], c22[1], c22[2], c22[3], zoom, clip);
			}
		}
	}
	if (edmw_fow_probe())
		edmw_fow_probe_begin(ProxyInterface, edmw_fow_off(dip_ra));
	int fow_vis_fog = 0;
	{
		const unsigned vis_off = edmw_fow_off(dip_ra);
		const int vis_draw = vis_off == 0x1DAFDu ||
			(vis_off == 0x1E252u && edmw_fow_vis_water());
		if (edmw_fow_vis() && edmw_nofog_fix() && vis_draw &&
		    g_fog_en_set && g_fog_en && (CurrentVertexShaderHandle & 0x80000000u) != 0)
		{
			VertexShaderInfo *info = reinterpret_cast<VertexShaderInfo *>(CurrentVertexShaderHandle << 1);
			if (info->ofog == 1u)
			{
				ProxyInterface->SetRenderState(D3DRS_FOGENABLE, g_fog_en);
				fow_vis_fog = 1;
			}
		}
	}
	if (offmap_skirt)
		ProxyInterface->SetRenderState(D3DRS_FOGENABLE, 1);
	/* At the stock horizon clip the water quads pick the mip the ripple
	   art was drawn for. Past that clip the same quads are smaller on
	   screen by clip/53, so the chosen mip is log2 of that many levels
	   higher and the ripple averages to a flat sheet. Shift the LOD back
	   by that many levels on the water draw only. */
	int water_lod = 0;
	if (edmw_waterlod())
	{
		char caller[96];
		unsigned off = 0;
		const char *plus;
		edmw_mod_off(dip_ra, caller, (int)sizeof caller);
		plus = strstr(caller, "+0x");
		if (plus != nullptr && sscanf(plus + 3, "%x", &off) == 1 && off == 0x1E252u)
		{
			float clip = 0.f;
			float bias = 0.f;
			DWORD bits = 0;
			memcpy(&clip, reinterpret_cast<void *>(0x007EE8A4), 4);
			if (clip > 53.f)
				bias = -log2f(clip / 53.f);
			if (bias != 0.f)
			{
				memcpy(&bits, &bias, 4);
				ProxyInterface->SetSamplerState(0, D3DSAMP_MIPMAPLODBIAS, bits);
				ProxyInterface->SetSamplerState(1, D3DSAMP_MIPMAPLODBIAS, bits);
				water_lod = 1;
			}
		}
	}
	snow_match_begin(this, NumVertices, g_edmw_vb_stride[0], CurrentBaseVertexIndex, MinIndex);
	const HRESULT hr = ProxyInterface->DrawIndexedPrimitive(PrimitiveType, CurrentBaseVertexIndex, MinIndex, NumVertices, StartIndex, PrimitiveCount);
	snow_match_end(this);
	if (g_wd12_layer >= 0)
		edmw_w12_dip(ProxyInterface, "call", 1, hr,
			static_cast<unsigned>(PrimitiveType), CurrentBaseVertexIndex,
			MinIndex, NumVertices, StartIndex, PrimitiveCount, CurrentVertexShaderHandle);
	if (water_lod)
	{
		ProxyInterface->SetSamplerState(0, D3DSAMP_MIPMAPLODBIAS, g_fw_lod_set[0] ? g_fw_lod[0] : 0u);
		ProxyInterface->SetSamplerState(1, D3DSAMP_MIPMAPLODBIAS, g_fw_lod_set[1] ? g_fw_lod[1] : 0u);
	}
	edmw_fow_probe_end(ProxyInterface);
	if (offmap_skirt || fow_vis_fog)
		ProxyInterface->SetRenderState(D3DRS_FOGENABLE, 0);
	edmw_tint_end(ProxyInterface, &tint);
	if (rebind_stage1)
	{
		SetTexture(1, saved_stage1);
		ProxyInterface->SetTextureStageState(1, D3DTSS_COLOROP, saved_cop);
		ProxyInterface->SetTextureStageState(1, D3DTSS_COLORARG1, saved_arg1);
		ProxyInterface->SetTextureStageState(1, D3DTSS_COLORARG2, saved_arg2);
		ProxyInterface->SetTextureStageState(1, D3DTSS_TEXCOORDINDEX, saved_tci);
	}
	if (gap != nullptr)
		edmw_apply_stream_map(ProxyInterface, gap, 1);
	if (FAILED(hr))
	{
		static int fails = 0;
		if (fails < 4)
		{
			fails++;
			edmw_logf("dip fail hr=%08X prims=%u\r\n", static_cast<unsigned>(hr), PrimitiveCount);
		}
	}
	edmw_wd_fail("DrawIndexedPrimitive", hr, dip_ra);
	edmw_wd_draw(ProxyInterface, "dip", PrimitiveType, CurrentBaseVertexIndex, MinIndex, NumVertices, StartIndex, PrimitiveCount, 0, 0, hr, dip_ra);
	return D3D_OK;
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::DrawPrimitiveUP(D3DPRIMITIVETYPE PrimitiveType, UINT PrimitiveCount, const void *pVertexStreamZeroData, UINT VertexStreamZeroStride)
{
	edmw_menu_note(PrimitiveCount, VertexStreamZeroStride, 0, __builtin_return_address(0), CurrentVertexShaderHandle);
	ApplyClipPlanes();
	{
		const HRESULT draw_hr = ProxyInterface->DrawPrimitiveUP(PrimitiveType, PrimitiveCount, pVertexStreamZeroData, VertexStreamZeroStride);
		edmw_wd_fail("DrawPrimitiveUP", draw_hr, __builtin_return_address(0));
		edmw_wd_draw(ProxyInterface, "up", PrimitiveType, 0, 0, 0, 0, PrimitiveCount, 0, 0, draw_hr, __builtin_return_address(0));
	}
	return D3D_OK;
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::DrawIndexedPrimitiveUP(D3DPRIMITIVETYPE PrimitiveType, UINT MinVertexIndex, UINT NumVertexIndices, UINT PrimitiveCount, const void *pIndexData, D3DFORMAT IndexDataFormat, const void *pVertexStreamZeroData, UINT VertexStreamZeroStride)
{
	edmw_menu_note(PrimitiveCount, VertexStreamZeroStride, 1, __builtin_return_address(0), CurrentVertexShaderHandle);
	ApplyClipPlanes();
	{
		const HRESULT draw_hr = ProxyInterface->DrawIndexedPrimitiveUP(PrimitiveType, MinVertexIndex, NumVertexIndices, PrimitiveCount, pIndexData, IndexDataFormat, pVertexStreamZeroData, VertexStreamZeroStride);
		edmw_wd_fail("DrawIndexedPrimitiveUP", draw_hr, __builtin_return_address(0));
		edmw_wd_draw(ProxyInterface, "iup", PrimitiveType, 0, MinVertexIndex, NumVertexIndices, 0, PrimitiveCount, static_cast<unsigned>(IndexDataFormat), 1, draw_hr, __builtin_return_address(0));
	}
	return D3D_OK;
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::ProcessVertices(UINT SrcStartIndex, UINT DestIndex, UINT VertexCount, IDirect3DVertexBuffer8 *pDestBuffer, DWORD Flags)
{
	if (pDestBuffer == nullptr)
		return D3DERR_INVALIDCALL;

	Direct3DVertexBuffer8 *pDestBufferImpl = static_cast<Direct3DVertexBuffer8 *>(pDestBuffer);
	return ProxyInterface->ProcessVertices(SrcStartIndex, DestIndex, VertexCount, pDestBufferImpl->GetProxyInterface(), nullptr, Flags);
}
static void objlog_shader(const char *what, unsigned hr, unsigned ver, void *ra)
{
	static int ok_vs = 0, ok_ps = 0, fails = 0;
	char mod[96];
	if (!edmw_objlog_on() || what == nullptr)
		return;
	if (hr != 0)
	{
		if (fails >= 8)
			return;
		fails++;
	}
	else if (what[0] == 'v')
	{
		if (ok_vs >= 2)
			return;
		ok_vs++;
	}
	else
	{
		if (ok_ps >= 2)
			return;
		ok_ps++;
	}
	edmw_objlog_mod(static_cast<unsigned>(reinterpret_cast<uintptr_t>(ra)), mod, (int)sizeof mod);
	edmw_objlog_line("shader %s hr=%08X ver=%08X ra=%s\r\n", what, hr, ver, mod);
}

HRESULT STDMETHODCALLTYPE Direct3DDevice8::CreateVertexShader(const DWORD *pDeclaration, const DWORD *pFunction, DWORD *pHandle, DWORD Usage)
{
	UNREFERENCED_PARAMETER(Usage);

	if (pDeclaration == nullptr || pHandle == nullptr)
		return D3DERR_INVALIDCALL;

	*pHandle = 0;

	EdmwDecl decl;
	if (!edmw_parse_decl(pDeclaration, &decl))
	{
		edmw_logf("shader vs decl_fail\r\n");
		objlog_shader("vs_decl_fail", static_cast<unsigned>(D3DERR_INVALIDCALL), 0, __builtin_return_address(0));
		return D3DERR_INVALIDCALL;
	}
	{
		static int shown = 0;
		if (shown < 2)
		{
			char line[600];
			int pos = 0;
			shown++;
			pos += wsprintfA(line, "rawdecl");
			for (int t = 0; t < 12 && pDeclaration[t] != 0xFFFFFFFF && pos < 520; t++)
				pos += wsprintfA(line + pos, " %08X", pDeclaration[t]);
			edmw_logf("%s\r\n", line);
			pos = wsprintfA(line, "parsed");
			for (UINT e = 0; e < decl.count && pos < 520; e++)
				pos += wsprintfA(line + pos, " u%u.%u t%u s%u o%u",
					decl.elems[e].Usage, decl.elems[e].UsageIndex, decl.elems[e].Type,
					decl.elems[e].Stream, decl.elems[e].Offset);
			edmw_logf("%s\r\n", line);
		}
	}

	VertexShaderInfo *ShaderInfo = new VertexShaderInfo();
	ShaderInfo->Shader = nullptr;
	memcpy(ShaderInfo->d3d9_stream, decl.d3d9_stream, sizeof ShaderInfo->d3d9_stream);
	if (pFunction != nullptr)
		edmw_vs_describe(pFunction, &ShaderInfo->code_hash, &ShaderInfo->ofog);
	for (UINT e = 0; e < decl.count; e++)
	{
		if (decl.inputs[e] != 2)
			continue;
		ShaderInfo->v2_usage = decl.elems[e].Usage;
		ShaderInfo->v2_index = decl.elems[e].UsageIndex;
		ShaderInfo->v2_type = decl.elems[e].Type;
		ShaderInfo->v2_off = static_cast<int>(decl.elems[e].Offset);
		break;
	}
	HRESULT hr = D3D_OK;

	if (pFunction != nullptr)
	{
		std::vector<DWORD> bytecode;
		if (!edmw_translate_vs(&decl, pFunction, bytecode))
		{
			edmw_logf("shader vs translate_fail ver=%08X\r\n", *pFunction);
			objlog_shader("vs_translate_fail", static_cast<unsigned>(D3DERR_INVALIDCALL), *pFunction, __builtin_return_address(0));
			delete ShaderInfo;
			return D3DERR_INVALIDCALL;
		}
		hr = ProxyInterface->CreateVertexShader(bytecode.data(), &ShaderInfo->Shader);
		if (FAILED(hr))
		{
			static int dumped = 0;
			if (!dumped)
			{
				char dump_dir[MAX_PATH];
				char dump_path[MAX_PATH];
				DWORD dump_n = GetTempPathA(static_cast<DWORD>(sizeof dump_dir), dump_dir);
				HANDLE file = INVALID_HANDLE_VALUE;
				if (dump_n > 0 && dump_n < sizeof dump_dir &&
					wsprintfA(dump_path, "%sedmw_vs_fail.bin", dump_dir) > 0)
					file = CreateFileA(dump_path, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
				if (file != INVALID_HANDLE_VALUE)
				{
					DWORD wrote = 0;
					WriteFile(file, bytecode.data(), static_cast<DWORD>(bytecode.size() * sizeof(DWORD)), &wrote, nullptr);
					CloseHandle(file);
				}
				dumped = 1;
			}
			objlog_shader("vs_create_fail", static_cast<unsigned>(hr), bytecode.empty() ? 0u : bytecode[0], __builtin_return_address(0));
			edmw_logf("shader vs create_fail hr=%08X ver=%08X dwords=%u dcl=%u def=%u t=%08X %08X %08X %08X %08X %08X %08X %08X\r\n",
				static_cast<unsigned>(hr), bytecode[0], static_cast<unsigned>(bytecode.size()), decl.count, decl.def_count,
				bytecode.size() > 1 ? bytecode[1] : 0, bytecode.size() > 2 ? bytecode[2] : 0,
				bytecode.size() > 3 ? bytecode[3] : 0, bytecode.size() > 4 ? bytecode[4] : 0,
				bytecode.size() > 5 ? bytecode[5] : 0, bytecode.size() > 6 ? bytecode[6] : 0,
				bytecode.size() > 7 ? bytecode[7] : 0, bytecode.size() > 8 ? bytecode[8] : 0);
			delete ShaderInfo;
			return hr;
		}
		edmw_logf("shader vs ok ver=%08X\r\n", bytecode[0]);
		objlog_shader("vs_ok", 0, bytecode[0], __builtin_return_address(0));
	}

	hr = ProxyInterface->CreateVertexDeclaration(decl.elems, &ShaderInfo->Declaration);
	if (SUCCEEDED(hr))
	{
		assert((reinterpret_cast<DWORD>(ShaderInfo) & 1) == 0);
		const DWORD ShaderMagic = reinterpret_cast<DWORD>(ShaderInfo) >> 1;
		*pHandle = ShaderMagic | 0x80000000;
		VertexShaderHandles.insert(*pHandle);
		{
			static int shown = 0;
			if (shown < 64)
			{
				shown++;
				edmw_log_always("vsrec h=%08X hash=%08X ofog=%u v2u=%d v2i=%d v2t=%d v2o=%d\r\n",
					*pHandle, ShaderInfo->code_hash, ShaderInfo->ofog,
					ShaderInfo->v2_usage, ShaderInfo->v2_index, ShaderInfo->v2_type, ShaderInfo->v2_off);
			}
		}
		VertexShaderAndDeclarationCount++;
		if (ShaderInfo->Shader)
			VertexShaderAndDeclarationCount++;
	}
	else
	{
		edmw_logf("shader vs decl9_fail hr=%08X\r\n", static_cast<unsigned>(hr));
		if (ShaderInfo->Shader != nullptr)
			ShaderInfo->Shader->Release();
		delete ShaderInfo;
	}

	return hr;
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::SetVertexShader(DWORD Handle)
{
	HRESULT hr;

	if ((Handle & 0x80000000) == 0)
	{
		ProxyInterface->SetVertexShader(nullptr);
		ProxyInterface->SetVertexDeclaration(nullptr);
		hr = ProxyInterface->SetFVF(Handle);
		g_vd_vs = Handle;

		CurrentVertexShaderHandle = 0;
	}
	else
	{
		const DWORD handleMagic = Handle << 1;
		VertexShaderInfo *const ShaderInfo = reinterpret_cast<VertexShaderInfo *>(handleMagic);

		hr = ProxyInterface->SetVertexShader(ShaderInfo->Shader);
		const HRESULT decl_hr = ProxyInterface->SetVertexDeclaration(ShaderInfo->Declaration);
		if (FAILED(hr) || FAILED(decl_hr))
		{
			edmw_logf("shader set_vs hr=%08X decl=%08X\r\n", static_cast<unsigned>(hr), static_cast<unsigned>(decl_hr));
			objlog_shader("vs_set_fail", static_cast<unsigned>(FAILED(hr) ? hr : decl_hr), 0, __builtin_return_address(0));
		}

		if (SUCCEEDED(hr))
		{
			CurrentVertexShaderHandle = Handle;
			g_vd_vs = Handle;
		}
	}

	return hr;
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::GetVertexShader(DWORD *pHandle)
{
	if (pHandle == nullptr)
		return D3DERR_INVALIDCALL;

	if (CurrentVertexShaderHandle == 0)
	{
		return ProxyInterface->GetFVF(pHandle);
	}
	else
	{
		*pHandle = CurrentVertexShaderHandle;
		return D3D_OK;
	}
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::DeleteVertexShader(DWORD Handle)
{
	if ((Handle & 0x80000000) == 0)
		return D3DERR_INVALIDCALL;

	if (VertexShaderHandles.erase(Handle) == 0)
		return D3DERR_INVALIDCALL;

	if (CurrentVertexShaderHandle == Handle)
	{
		ProxyInterface->SetVertexShader(nullptr);
		ProxyInterface->SetVertexDeclaration(nullptr);
		CurrentVertexShaderHandle = 0;
	}

	const DWORD HandleMagic = Handle << 1;
	VertexShaderInfo *const ShaderInfo = reinterpret_cast<VertexShaderInfo *>(HandleMagic);

	if (ShaderInfo->Shader != nullptr) 
	{
		ShaderInfo->Shader->Release();
		VertexShaderAndDeclarationCount--;
	}
	if (ShaderInfo->Declaration != nullptr)
	{
		ShaderInfo->Declaration->Release();
		VertexShaderAndDeclarationCount--;
	}
	if (ShaderInfo->Merged != nullptr)
	{
		ShaderInfo->Merged->Release();
		ShaderInfo->Merged = nullptr;
		if (g_edmw_merge_decls > 0)
			g_edmw_merge_decls--;
	}

	delete ShaderInfo;

	return D3D_OK;
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::SetVertexShaderConstant(DWORD Register, const void *pConstantData, DWORD ConstantCount)
{
	if (pConstantData != nullptr && Register < 96)
	{
		DWORD n = ConstantCount;
		if (Register + n > 96)
			n = 96 - Register;
		if (Register <= 25 && Register + n > 25)
			g_edmw_c25_sets++;
		memcpy(g_edmw_c[Register], pConstantData, n * sizeof(float) * 4);
	}
	return ProxyInterface->SetVertexShaderConstantF(Register, static_cast<const float *>(pConstantData), ConstantCount);
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::GetVertexShaderConstant(DWORD Register, void *pConstantData, DWORD ConstantCount)
{
	return ProxyInterface->GetVertexShaderConstantF(Register, static_cast<float *>(pConstantData), ConstantCount);
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::GetVertexShaderDeclaration(DWORD Handle, void *pData, DWORD *pSizeOfData)
{
	UNREFERENCED_PARAMETER(Handle);
	UNREFERENCED_PARAMETER(pData);
	UNREFERENCED_PARAMETER(pSizeOfData);

#ifndef D3D8TO9NOLOG
	LOG << "Redirecting '" << "IDirect3DDevice8::GetVertexShaderDeclaration" << "(" << this << ", " << Handle << ", " << pData << ", " << pSizeOfData << ")' ..." << std::endl;
	LOG << "> 'IDirect3DDevice8::GetVertexShaderDeclaration' is not implemented!" << std::endl;
#endif

	return D3DERR_INVALIDCALL;
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::GetVertexShaderFunction(DWORD Handle, void *pData, DWORD *pSizeOfData)
{
#ifndef D3D8TO9NOLOG
	LOG << "Redirecting '" << "IDirect3DDevice8::GetVertexShaderFunction" << "(" << this << ", " << Handle << ", " << pData << ", " << pSizeOfData << ")' ..." << std::endl;
#endif

	if ((Handle & 0x80000000) == 0)
		return D3DERR_INVALIDCALL;

	const DWORD HandleMagic = Handle << 1;
	IDirect3DVertexShader9 *VertexShaderInterface = reinterpret_cast<VertexShaderInfo *>(HandleMagic)->Shader;

	if (VertexShaderInterface == nullptr)
		return D3DERR_INVALIDCALL;

#ifndef D3D8TO9NOLOG
	LOG << "> Returning translated shader byte code." << std::endl;
#endif

	return VertexShaderInterface->GetFunction(pData, reinterpret_cast<UINT *>(pSizeOfData));
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::SetStreamSource(UINT StreamNumber, IDirect3DVertexBuffer8 *pStreamData, UINT Stride)
{
	IDirect3DVertexBuffer9 *pStreamDataImpl = nullptr;
	if (pStreamData != nullptr)
		pStreamDataImpl = static_cast<Direct3DVertexBuffer8 *>(pStreamData)->GetProxyInterface();

	if (StreamNumber < 4)
	{
		g_edmw_vb[StreamNumber] = pStreamDataImpl;
		g_edmw_vb_stride[StreamNumber] = Stride;
		if (StreamNumber == 2)
			g_edmw_s2_sets++;
	}

	return ProxyInterface->SetStreamSource(StreamNumber, pStreamDataImpl, 0, Stride);
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::GetStreamSource(UINT StreamNumber, IDirect3DVertexBuffer8 **ppStreamData, UINT *pStride)
{
	if (ppStreamData == nullptr)
		return D3DERR_INVALIDCALL;

	*ppStreamData = nullptr;

	UINT StreamOffset = 0;
	IDirect3DVertexBuffer9 *VertexBufferInterface = nullptr;

	const HRESULT hr = ProxyInterface->GetStreamSource(StreamNumber, &VertexBufferInterface, &StreamOffset, pStride);
	if (FAILED(hr))
		return hr;

	if (VertexBufferInterface != nullptr)
		*ppStreamData = ProxyAddressLookupTable->FindAddress<Direct3DVertexBuffer8>(VertexBufferInterface);

	return D3D_OK;
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::SetIndices(IDirect3DIndexBuffer8 *pIndexData, UINT BaseVertexIndex)
{
	if (BaseVertexIndex > 0x7FFFFFFF)
		return D3DERR_INVALIDCALL;

	IDirect3DIndexBuffer9 *pIndexDataImpl = nullptr;
	if (pIndexData != nullptr)
		pIndexDataImpl = static_cast<Direct3DIndexBuffer8 *>(pIndexData)->GetProxyInterface();

	const HRESULT hr = ProxyInterface->SetIndices(pIndexDataImpl);
	if (FAILED(hr))
		return hr;

	g_edmw_ib = pIndexDataImpl;
	CurrentBaseVertexIndex = static_cast<INT>(BaseVertexIndex);

	return D3D_OK;
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::GetIndices(IDirect3DIndexBuffer8 **ppIndexData, UINT *pBaseVertexIndex)
{
	if (ppIndexData == nullptr)
		return D3DERR_INVALIDCALL;

	*ppIndexData = nullptr;

	if (pBaseVertexIndex != nullptr)
		*pBaseVertexIndex = static_cast<UINT>(CurrentBaseVertexIndex);

	IDirect3DIndexBuffer9 *IntexBufferInterface = nullptr;

	const HRESULT hr = ProxyInterface->GetIndices(&IntexBufferInterface);
	if (FAILED(hr))
		return hr;

	if (IntexBufferInterface != nullptr)
		*ppIndexData = ProxyAddressLookupTable->FindAddress<Direct3DIndexBuffer8>(IntexBufferInterface);

	return D3D_OK;
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::CreatePixelShader(const DWORD *pFunction, DWORD *pHandle)
{
	if (pFunction == nullptr || pHandle == nullptr)
		return D3DERR_INVALIDCALL;

	*pHandle = 0;

	std::vector<DWORD> bytecode;
	if (!edmw_translate_ps(pFunction, bytecode))
	{
		edmw_logf("shader ps translate_fail ver=%08X\r\n", *pFunction);
		objlog_shader("ps_translate_fail", static_cast<unsigned>(D3DERR_INVALIDCALL), *pFunction, __builtin_return_address(0));
		return D3DERR_INVALIDCALL;
	}

	const HRESULT hr = ProxyInterface->CreatePixelShader(bytecode.data(), reinterpret_cast<IDirect3DPixelShader9 **>(pHandle));
	if (FAILED(hr))
	{
		edmw_logf("shader ps create_fail hr=%08X ver=%08X\r\n", static_cast<unsigned>(hr), bytecode.empty() ? 0 : bytecode[0]);
		objlog_shader("ps_create_fail", static_cast<unsigned>(hr), bytecode.empty() ? 0u : bytecode[0], __builtin_return_address(0));
		return hr;
	}

	edmw_logf("shader ps ok ver=%08X\r\n", bytecode[0]);
	objlog_shader("ps_ok", 0, bytecode[0], __builtin_return_address(0));
	PixelShaderHandles.insert(*pHandle);
	return hr;
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::SetPixelShader(DWORD Handle)
{
	const HRESULT hr = ProxyInterface->SetPixelShader(reinterpret_cast<IDirect3DPixelShader9 *>(Handle));
	if (SUCCEEDED(hr))
		g_vd_ps = Handle;
	if (FAILED(hr))
	{
		objlog_shader("ps_set_fail", static_cast<unsigned>(hr), 0, __builtin_return_address(0));
		return hr;
	}

	CurrentPixelShaderHandle = Handle;

	return D3D_OK;
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::GetPixelShader(DWORD *pHandle)
{
	if (pHandle == nullptr)
		return D3DERR_INVALIDCALL;

	*pHandle = CurrentPixelShaderHandle;

	return D3D_OK;
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::DeletePixelShader(DWORD Handle)
{
	if (Handle == 0)
		return D3DERR_INVALIDCALL;

	if (PixelShaderHandles.erase(Handle) == 0)
		return D3DERR_INVALIDCALL;

	if (CurrentPixelShaderHandle == Handle)
		SetPixelShader(0);

	reinterpret_cast<IDirect3DPixelShader9 *>(Handle)->Release();

	return D3D_OK;
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::SetPixelShaderConstant(DWORD Register, const void *pConstantData, DWORD ConstantCount)
{
	return ProxyInterface->SetPixelShaderConstantF(Register, static_cast<const float *>(pConstantData), ConstantCount);
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::GetPixelShaderConstant(DWORD Register, void *pConstantData, DWORD ConstantCount)
{
	return ProxyInterface->GetPixelShaderConstantF(Register, static_cast<float *>(pConstantData), ConstantCount);
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::GetPixelShaderFunction(DWORD Handle, void *pData, DWORD *pSizeOfData)
{
#ifndef D3D8TO9NOLOG
	LOG << "Redirecting '" << "IDirect3DDevice8::GetPixelShaderFunction" << "(" << this << ", " << Handle << ", " << pData << ", " << pSizeOfData << ")' ..." << std::endl;
#endif

	if (Handle == 0)
		return D3DERR_INVALIDCALL;

	IDirect3DPixelShader9 *const PixelShaderInterface = reinterpret_cast<IDirect3DPixelShader9 *>(Handle);

#ifndef D3D8TO9NOLOG
	LOG << "> Returning translated shader byte code." << std::endl;
#endif

	return PixelShaderInterface->GetFunction(pData, reinterpret_cast<UINT *>(pSizeOfData));
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::DrawRectPatch(UINT Handle, const float *pNumSegs, const D3DRECTPATCH_INFO *pRectPatchInfo)
{
	return ProxyInterface->DrawRectPatch(Handle, pNumSegs, pRectPatchInfo);
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::DrawTriPatch(UINT Handle, const float *pNumSegs, const D3DTRIPATCH_INFO *pTriPatchInfo)
{
	return ProxyInterface->DrawTriPatch(Handle, pNumSegs, pTriPatchInfo);
}
HRESULT STDMETHODCALLTYPE Direct3DDevice8::DeletePatch(UINT Handle)
{
	return ProxyInterface->DeletePatch(Handle);
}

void Direct3DDevice8::ApplyClipPlanes()
{
	DWORD index = 0;
	for (const auto plane : StoredClipPlanes)
	{
		if ((ClipPlaneRenderState & (1 << index)) != 0)
			ProxyInterface->SetClipPlane(index, plane);

		index++;
	}
}

void Direct3DDevice8::ReleaseShadersAndStateBlocks()
{
	while (!PixelShaderHandles.empty())
	{
		DWORD Handle = *PixelShaderHandles.begin();
		DeletePixelShader(Handle);
	}

	while (!VertexShaderHandles.empty())
	{
		DWORD Handle = *VertexShaderHandles.begin();
		DeleteVertexShader(Handle);
	}

	VertexShaderAndDeclarationCount = 0;

	while (!StateBlockTokens.empty())
	{
		DWORD Token = *StateBlockTokens.begin();
		DeleteStateBlock(Token);
	}
}
