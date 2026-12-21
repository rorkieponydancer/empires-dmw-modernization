/**
 * Copyright (C) 2015 Patrick Mours. All rights reserved.
 * License: https://github.com/crosire/d3d8to9#license
 */

#include "d3d8to9.hpp"
#include "edmw_log.h"
#include "edmw_hd.h"
#include <algorithm>
#include <cstring>

static UINT g_real_adapter[8] = {0, 1, 2, 3, 4, 5, 6, 7};

extern "C" void patch_water_index_cap(void);
extern "C" int edmw_flat2(void);
extern "C" int edmw_water_diag(void);
extern "C" void edmw_water_diag_reset_counts(void);
extern "C" void edmw_water_diag_new_device(void);
extern "C" void edmw_flat2_arm(void);
extern "C" void edmw_sea_arm(void);
void edmw_filt_identity(IDirect3D9 *d3d, UINT adapter, D3DDEVTYPE type, D3DFORMAT fmt);

// DX8Screen stores modes as width, height, refresh, bit depth, table index.
// Its GetModeCount/GetMode are what the exe searches. A virtual display whose
// format is outside that table (A8B8G8R8) makes the real list miss the saved
// 3840 mode, and the game raises theNewMode < theModeCount. Hand the exe the
// same records the table would have produced. Leave the TV path alone.
struct EdmwEngineMode {
	unsigned width;
	unsigned height;
	unsigned refresh;
	unsigned depth;
	unsigned index;
};
static_assert(sizeof(EdmwEngineMode) == 0x14, "DX8Screen mode row");
static EdmwEngineMode g_engine_modes[96];
static unsigned g_engine_mode_count = 0;
static int g_engine_modes_hooked = 0;
static unsigned char *g_count_site = nullptr;
static unsigned char *g_get_site = nullptr;
static unsigned char g_count_saved[8];
static unsigned char g_get_saved[8];

static bool edmw_primary_is_parsec();
static bool edmw_engine_depth(D3DFORMAT format, unsigned *depth, unsigned *index);

extern "C" int edmw_spare_display(void)
{
	return (edmw_win_parsec() && edmw_primary_is_parsec()) ? 1 : 0;
}

extern "C" void edmw_unhook_engine_modes(void)
{
	if (g_engine_modes_hooked != 1 || g_count_site == nullptr || g_get_site == nullptr)
		return;
	DWORD old = 0;
	VirtualProtect(g_count_site, 8, PAGE_EXECUTE_READWRITE, &old);
	memcpy(g_count_site, g_count_saved, 8);
	VirtualProtect(g_count_site, 8, old, &old);
	VirtualProtect(g_get_site, 8, PAGE_EXECUTE_READWRITE, &old);
	memcpy(g_get_site, g_get_saved, 8);
	VirtualProtect(g_get_site, 8, old, &old);
	g_engine_modes_hooked = 2;
	edmw_log_always("present screen hook removed\r\n");
}

static int g_engine_mode_logs = 0;
static int g_mode_log = 0;
static int g_mode_get_logs = 0;
static int g_extra_dumped = 0;
static int g_menu_res_fix = 0;
static int g_menu_mem_hooked = 0;
extern "C" unsigned char *g_menu_mem_resume = nullptr;

/* [ebp-5] and [ebp-0x14] are already written when the menu reaches
   0x5A43FA. flag is 1 when DX8Rasterizer's memory query returns 0, which
   it always does. mem is the byte budget that query stored. */
extern "C" void edmw_menu_mem_log(void *frame)
{
	if (!g_mode_log || frame == nullptr)
		return;
	const auto *ebp = static_cast<const unsigned char *>(frame);
	const unsigned flag = ebp[static_cast<int>(-5)];
	const unsigned mem = *reinterpret_cast<const unsigned *>(ebp - 0x14);
	static int n = 0;
	if (n >= 8)
		return;
	n++;
	edmw_log_always("mode menu mem flag=%u mem=%u\r\n", flag, mem);
}

__attribute__((naked)) static void edmw_menu_mem_hook(void)
{
	__asm__ __volatile__(
		"pushal\n\t"
		"pushl %ebp\n\t"
		"call _edmw_menu_mem_log\n\t"
		"addl $4, %esp\n\t"
		"popal\n\t"
		"movl (%ebx), %eax\n\t"
		"andl $0, -12(%ebp)\n\t"
		"jmp *_g_menu_mem_resume\n\t");
}

static unsigned char *edmw_exe_base(void)
{
	return reinterpret_cast<unsigned char *>(GetModuleHandleW(nullptr));
}

static void edmw_install_menu_mem_log(void)
{
	if (!g_mode_log || g_menu_mem_hooked)
		return;
	unsigned char *exe = edmw_exe_base();
	if (exe == nullptr)
		return;
	unsigned char *site = exe + 0x1A43FA;
	static const unsigned char expect[6] = {0x8B, 0x03, 0x83, 0x65, 0xF4, 0x00};
	if (memcmp(site, expect, 6) != 0) {
		edmw_log_always("mode menu mem bytes differ %02X%02X%02X%02X%02X%02X\r\n",
			site[0], site[1], site[2], site[3], site[4], site[5]);
		return;
	}
	DWORD old = 0;
	if (!VirtualProtect(site, 6, PAGE_EXECUTE_READWRITE, &old))
		return;
	g_menu_mem_resume = site + 6;
	site[0] = 0xE9;
	*reinterpret_cast<int *>(site + 1) = static_cast<int>(
		reinterpret_cast<unsigned char *>(edmw_menu_mem_hook) - (site + 5));
	site[5] = 0x90;
	VirtualProtect(site, 6, old, &old);
	FlushInstructionCache(GetCurrentProcess(), site, 6);
	g_menu_mem_hooked = 1;
	edmw_log_always("mode menu mem hook site=%p\r\n", site);
}

static void edmw_patch_menu_res(unsigned max_w, unsigned max_h)
{
	if (!g_menu_res_fix)
		return;
	unsigned char *exe = edmw_exe_base();
	if (exe == nullptr || max_w == 0 || max_h == 0) {
		edmw_log_always("mode menu cap skip base=%p max=%ux%u\r\n", exe, max_w, max_h);
		return;
	}
	unsigned char *width = exe + 0x1A44A7;
	unsigned char *height = exe + 0x1A44C2;
	static const unsigned char expect_w[6] = {0x81, 0xFA, 0x40, 0x06, 0x00, 0x00};
	static const unsigned char expect_h[6] = {0x81, 0xF9, 0xB0, 0x04, 0x00, 0x00};
	const unsigned have_w = *reinterpret_cast<unsigned *>(width + 2);
	const unsigned have_h = *reinterpret_cast<unsigned *>(height + 2);
	if (width[0] == 0x81 && width[1] == 0xFA && have_w == max_w &&
		height[0] == 0x81 && height[1] == 0xF9 && have_h == max_h)
		return;
	if (memcmp(width, expect_w, 6) != 0 || memcmp(height, expect_h, 6) != 0) {
		edmw_log_always("mode menu cap bytes differ w=%02X%02X%02X%02X%02X%02X h=%02X%02X%02X%02X%02X%02X\r\n",
			width[0], width[1], width[2], width[3], width[4], width[5],
			height[0], height[1], height[2], height[3], height[4], height[5]);
		return;
	}
	DWORD old_w = 0;
	DWORD old_h = 0;
	if (!VirtualProtect(width, 6, PAGE_EXECUTE_READWRITE, &old_w)) {
		edmw_log_always("mode menu cap protect failed\r\n");
		return;
	}
	if (!VirtualProtect(height, 6, PAGE_EXECUTE_READWRITE, &old_h)) {
		VirtualProtect(width, 6, old_w, &old_w);
		edmw_log_always("mode menu cap protect failed\r\n");
		return;
	}
	*reinterpret_cast<unsigned *>(width + 2) = max_w;
	*reinterpret_cast<unsigned *>(height + 2) = max_h;
	VirtualProtect(width, 6, old_w, &old_w);
	VirtualProtect(height, 6, old_h, &old_h);
	FlushInstructionCache(GetCurrentProcess(), width, 6);
	FlushInstructionCache(GetCurrentProcess(), height, 6);
	edmw_log_always("mode menu cap %ux%u from enum wbytes=%02X%02X%02X%02X hbytes=%02X%02X%02X%02X\r\n",
		max_w, max_h, width[2], width[3], width[4], width[5],
		height[2], height[3], height[4], height[5]);
}

extern "C" void edmw_set_menu_res_fix(int on)
{
	g_menu_res_fix = on ? 1 : 0;
}

extern "C" void edmw_set_mode_log(int on)
{
	g_mode_log = on ? 1 : 0;
	if (!g_mode_log)
		return;
	HMODULE tnl = GetModuleHandleW(L"DX8HRTnLDisplay.dll");
	HMODULE orig = GetModuleHandleW(L"DX8HRTnLDisplay.orig");
	HMODULE hr = GetModuleHandleW(L"DX8HRDisplay.dll");
	edmw_log_always("mode proxy load tnl=%p orig=%p hrdisplay=%p tick=%lu\r\n",
		tnl, orig, hr, GetTickCount());
}

struct EdmwRealMode {
	unsigned width;
	unsigned height;
	unsigned refresh;
	D3DFORMAT format;
};
static EdmwRealMode g_real_modes[256];
static unsigned g_real_count = 0;
static EdmwEngineMode g_extra_modes[64];
static unsigned g_extra_count = 0;

static unsigned live_mode_count(void *self)
{
	auto *begin = *reinterpret_cast<EdmwEngineMode **>(static_cast<unsigned char *>(self) + 0x10);
	auto *end = *reinterpret_cast<EdmwEngineMode **>(static_cast<unsigned char *>(self) + 0x14);
	if (begin == nullptr || end <= begin)
		return 0;
	return static_cast<unsigned>(end - begin);
}

static EdmwEngineMode *live_mode_at(void *self, unsigned index)
{
	auto *begin = *reinterpret_cast<EdmwEngineMode **>(static_cast<unsigned char *>(self) + 0x10);
	return begin + index;
}

static unsigned build_extra_modes(void *self)
{
	const unsigned n = live_mode_count(self);
	g_extra_count = 0;
	if (n == 0) {
		if (g_mode_log && g_engine_mode_logs < 8)
			edmw_log_always("mode extra skipped live=0\r\n");
		return 0;
	}
	unsigned long long max_area = 0;
	for (unsigned i = 0; i < n; i++) {
		const EdmwEngineMode *row = live_mode_at(self, i);
		const unsigned long long area = static_cast<unsigned long long>(row->width) * row->height;
		if (area > max_area)
			max_area = area;
	}
	for (unsigned r = 0; r < g_real_count && g_extra_count < 64; r++) {
		unsigned depth = 0;
		unsigned index = 0;
		if (!edmw_engine_depth(g_real_modes[r].format, &depth, &index)) {
			if (g_mode_log && !g_extra_dumped)
				edmw_log_always("mode reject %ux%u rate=%u fmt=%u reason=format\r\n",
					g_real_modes[r].width, g_real_modes[r].height, g_real_modes[r].refresh,
					static_cast<unsigned>(g_real_modes[r].format));
			continue;
		}
		const unsigned long long area =
			static_cast<unsigned long long>(g_real_modes[r].width) * g_real_modes[r].height;
		if (area <= max_area) {
			if (g_mode_log && !g_extra_dumped)
				edmw_log_always("mode reject %ux%u rate=%u fmt=%u area=%llu max=%llu reason=not_larger\r\n",
					g_real_modes[r].width, g_real_modes[r].height, g_real_modes[r].refresh,
					static_cast<unsigned>(g_real_modes[r].format), area, max_area);
			continue;
		}
		bool depth_used = false;
		bool already = false;
		for (unsigned i = 0; i < n; i++) {
			const EdmwEngineMode *row = live_mode_at(self, i);
			if (row->depth == depth) {
				depth_used = true;
				index = row->index;
			}
			if (row->width == g_real_modes[r].width && row->height == g_real_modes[r].height &&
				row->refresh == g_real_modes[r].refresh && row->depth == depth)
				already = true;
		}
		if (!depth_used || already) {
			if (g_mode_log && !g_extra_dumped)
				edmw_log_always("mode reject %ux%u rate=%u fmt=%u area=%llu max=%llu depth_used=%d already=%d depth=%u\r\n",
					g_real_modes[r].width, g_real_modes[r].height, g_real_modes[r].refresh,
					static_cast<unsigned>(g_real_modes[r].format), area, max_area,
					depth_used ? 1 : 0, already ? 1 : 0, depth);
			continue;
		}
		for (unsigned e = 0; e < g_extra_count; e++) {
			if (g_extra_modes[e].width == g_real_modes[r].width &&
				g_extra_modes[e].height == g_real_modes[r].height &&
				g_extra_modes[e].refresh == g_real_modes[r].refresh &&
				g_extra_modes[e].depth == depth)
				already = true;
		}
		if (already)
			continue;
		EdmwEngineMode &out = g_extra_modes[g_extra_count++];
		out.width = g_real_modes[r].width;
		out.height = g_real_modes[r].height;
		out.refresh = g_real_modes[r].refresh;
		out.depth = depth;
		out.index = index;
		if (g_mode_log && !g_extra_dumped)
			edmw_log_always("mode append %ux%u rate=%u depth=%u idx=%u\r\n",
				out.width, out.height, out.refresh, out.depth, out.index);
	}
	if (g_mode_log && !g_extra_dumped) {
		g_extra_dumped = 1;
		edmw_log_always("mode live n=%u max_area=%llu real=%u extra=%u\r\n",
			n, max_area, g_real_count, g_extra_count);
		for (unsigned i = 0; i < n && i < 80; i++) {
			const EdmwEngineMode *row = live_mode_at(self, i);
			edmw_log_always("mode live i=%u %08X %08X %08X %08X %08X\r\n",
				i, row->width, row->height, row->refresh, row->depth, row->index);
		}
	}
	return g_extra_count;
}

static unsigned __attribute__((thiscall)) edmw_engine_mode_count(void *self)
{
	const unsigned live = live_mode_count(self);
	const unsigned n = live + build_extra_modes(self);
	if (g_mode_log)
		edmw_log_always("mode GetModeCount self=%p live=%u extra=%u ret=%u tick=%lu\r\n",
			self, live, g_extra_count, n, GetTickCount());
	if (g_engine_mode_logs < 8) {
		g_engine_mode_logs++;
		edmw_log_always("present screen count=%u extra=%u\r\n", n, g_extra_count);
		for (unsigned i = 0; i < g_extra_count; i++)
			edmw_log_always("present screen add %ux%u depth=%u rate=%u idx=%u\r\n",
				g_extra_modes[i].width, g_extra_modes[i].height,
				g_extra_modes[i].depth, g_extra_modes[i].refresh, g_extra_modes[i].index);
	}
	return n;
}

static EdmwEngineMode *__attribute__((thiscall)) edmw_engine_mode_get(void *self, unsigned index)
{
	const unsigned n = live_mode_count(self);
	EdmwEngineMode *row;
	if (index < n)
		row = live_mode_at(self, index);
	else {
		build_extra_modes(self);
		if (g_extra_count == 0)
			row = n ? live_mode_at(self, n - 1) : &g_extra_modes[0];
		else {
			const unsigned extra = index - n;
			row = &g_extra_modes[extra < g_extra_count ? extra : g_extra_count - 1];
		}
	}
	if (g_mode_log && g_mode_get_logs < 2000) {
		g_mode_get_logs++;
		edmw_log_always("mode GetMode self=%p index=%u ret=%p %ux%u rate=%u depth=%u idx=%u\r\n",
			self, index, row, row->width, row->height, row->refresh, row->depth, row->index);
	} else if (g_mode_log && g_mode_get_logs == 2000) {
		g_mode_get_logs++;
		edmw_log_always("mode GetMode suppressed after 2000\r\n");
	}
	return row;
}

static bool edmw_engine_depth(D3DFORMAT format, unsigned *depth, unsigned *index)
{
	switch (format) {
	case D3DFMT_A8R8G8B8: *depth = 32; *index = 0; return true;
	case D3DFMT_X8R8G8B8: *depth = 32; *index = 1; return true;
	case D3DFMT_A4R4G4B4: *depth = 16; *index = 2; return true;
	case D3DFMT_A1R5G5B5: *depth = 16; *index = 3; return true;
	case D3DFMT_X1R5G5B5: *depth = 16; *index = 4; return true;
	case D3DFMT_R5G6B5: *depth = 16; *index = 5; return true;
	default: return false;
	}
}

static void edmw_write_jmp_n(void *site, void *dest, unsigned n)
{
	DWORD old = 0;
	VirtualProtect(site, n, PAGE_EXECUTE_READWRITE, &old);
	auto *p = static_cast<unsigned char *>(site);
	p[0] = 0xE9;
	*reinterpret_cast<int *>(p + 1) = static_cast<int>(reinterpret_cast<unsigned char *>(dest) - (p + 5));
	for (unsigned i = 5; i < n; i++)
		p[i] = 0x90;
	VirtualProtect(site, n, old, &old);
}

static void edmw_write_jmp(void *site, void *dest)
{
	edmw_write_jmp_n(site, dest, 5);
}

static bool edmw_primary_is_parsec()
{
	DISPLAY_DEVICEW device;
	ZeroMemory(&device, sizeof(device));
	device.cb = sizeof(device);
	for (DWORD i = 0; EnumDisplayDevicesW(nullptr, i, &device, 0); ++i)
	{
		if ((device.StateFlags & DISPLAY_DEVICE_PRIMARY_DEVICE) == 0)
			continue;
		DISPLAY_DEVICEW monitor;
		ZeroMemory(&monitor, sizeof(monitor));
		monitor.cb = sizeof(monitor);
		if (!EnumDisplayDevicesW(device.DeviceName, 0, &monitor, 0))
			return false;
		return wcsstr(monitor.DeviceID, L"PSCCDD") != nullptr;
	}
	return false;
}

static void edmw_remember_real_mode(const D3DDISPLAYMODE &mode)
{
	unsigned depth = 0;
	unsigned index = 0;
	if (g_real_count >= 256 || !edmw_engine_depth(mode.Format, &depth, &index))
		return;
	for (unsigned i = 0; i < g_real_count; i++) {
		if (g_real_modes[i].width == mode.Width && g_real_modes[i].height == mode.Height &&
			g_real_modes[i].refresh == mode.RefreshRate && g_real_modes[i].format == mode.Format)
			return;
	}
	g_real_modes[g_real_count].width = mode.Width;
	g_real_modes[g_real_count].height = mode.Height;
	g_real_modes[g_real_count].refresh = mode.RefreshRate;
	g_real_modes[g_real_count].format = mode.Format;
	g_real_count++;
}

static void edmw_install_engine_modes(const std::vector<D3DDISPLAYMODE> &enumerated, const D3DDISPLAYMODE &desktop)
{
	if (g_engine_modes_hooked)
		return;
	g_real_count = 0;
	for (const D3DDISPLAYMODE &mode : enumerated)
		edmw_remember_real_mode(mode);
	edmw_remember_real_mode(desktop);

	HMODULE mod = GetModuleHandleW(L"DX8HRTnLDisplay.orig");
	HMODULE tnl = GetModuleHandleW(L"DX8HRTnLDisplay.dll");
	HMODULE hr = GetModuleHandleW(L"DX8HRDisplay.dll");
	edmw_log_always("mode install caller=%p tick=%lu tnl=%p orig=%p hrdisplay=%p real=%u desktop=%ux%u rate=%u fmt=%u\r\n",
		__builtin_return_address(0), GetTickCount(), tnl, mod, hr, g_real_count,
		desktop.Width, desktop.Height, desktop.RefreshRate, static_cast<unsigned>(desktop.Format));
	if (mod == nullptr) {
		edmw_log_always("mode install fail orig module missing\r\n");
		return;
	}
	auto *base = reinterpret_cast<unsigned char *>(mod);
	const auto span = 0x60000u;
	const unsigned char count_pat[] = {0x8B, 0x51, 0x10, 0x85, 0xD2, 0x75, 0x03, 0x33, 0xC0, 0xC3, 0x8B, 0x41, 0x14, 0x2B, 0xC2, 0x6A, 0x14};
	const unsigned char get_pat[] = {0xFF, 0x74, 0x24, 0x04, 0x83, 0xC1, 0x0C};
	unsigned char *count_site = nullptr;
	unsigned char *get_site = nullptr;
	for (unsigned i = 0; i + sizeof(count_pat) < span; i++) {
		if (memcmp(base + i, count_pat, sizeof(count_pat)) == 0)
			count_site = base + i;
		if (memcmp(base + i, get_pat, sizeof(get_pat)) == 0)
			get_site = base + i;
	}
	if (count_site == nullptr || get_site == nullptr) {
		edmw_log_always("mode install fail pattern base=%p count=%p get=%p\r\n", base, count_site, get_site);
		edmw_log_always("present screen hook missing count=%p get=%p\r\n", count_site, get_site);
		return;
	}
	edmw_log_always("mode base=%p preferred=10000000 count=%p rva=%X before=%02X%02X%02X%02X%02X%02X%02X%02X get=%p rva=%X before=%02X%02X%02X%02X%02X%02X%02X\r\n",
		base,
		count_site, static_cast<unsigned>(count_site - base),
		count_site[0], count_site[1], count_site[2], count_site[3], count_site[4], count_site[5], count_site[6], count_site[7],
		get_site, static_cast<unsigned>(get_site - base),
		get_site[0], get_site[1], get_site[2], get_site[3], get_site[4], get_site[5], get_site[6]);
	memcpy(g_count_saved, count_site, 8);
	memcpy(g_get_saved, get_site, 8);
	g_count_site = count_site;
	g_get_site = get_site;
	edmw_write_jmp(count_site, reinterpret_cast<void *>(edmw_engine_mode_count));
	edmw_write_jmp_n(get_site, reinterpret_cast<void *>(edmw_engine_mode_get), 7);
	edmw_log_always("mode hooked count_after=%02X%02X%02X%02X%02X get_after=%02X%02X%02X%02X%02X%02X%02X\r\n",
		count_site[0], count_site[1], count_site[2], count_site[3], count_site[4],
		get_site[0], get_site[1], get_site[2], get_site[3], get_site[4], get_site[5], get_site[6]);
	g_engine_modes_hooked = 1;
	edmw_log_always("present screen hook real=%u desktop=%ux%u fmt=%u\r\n",
		g_real_count, desktop.Width, desktop.Height, static_cast<unsigned>(desktop.Format));
}

static const D3DFORMAT AdapterFormats[] = {
	D3DFMT_A8R8G8B8,
	D3DFMT_X8R8G8B8,
	D3DFMT_R5G6B5,
	D3DFMT_X1R5G5B5,
	D3DFMT_A1R5G5B5
};

Direct3D8::Direct3D8(IDirect3D9 *ProxyInterface) :
	ProxyInterface(ProxyInterface)
{
	D3DDISPLAYMODE pMode;
	std::vector<D3DDISPLAYMODE> enumerated;

	CurrentAdapterCount = ProxyInterface->GetAdapterCount();
	if (CurrentAdapterCount > MAX_ADAPTERS)
		CurrentAdapterCount = MAX_ADAPTERS;

	for (UINT Adapter = 0; Adapter < CurrentAdapterCount; Adapter++)
	{
		for (D3DFORMAT Format : AdapterFormats)
		{
			const UINT ModeCount = ProxyInterface->GetAdapterModeCount(Adapter, Format);

			for (UINT Mode = 0; Mode < ModeCount; Mode++)
			{
				ProxyInterface->EnumAdapterModes(Adapter, Format, Mode, &pMode);
				CurrentAdapterModes[Adapter].push_back(pMode);
				CurrentAdapterModeCount[Adapter]++;
				if (Adapter == 0)
					enumerated.push_back(pMode);
				if (g_mode_log)
					edmw_log_always("mode enum adapter=%u %ux%u rate=%u fmt=%u\r\n",
						Adapter, pMode.Width, pMode.Height, pMode.RefreshRate,
						static_cast<unsigned>(pMode.Format));
			}
		}
		// win_modes only hooks GetMode and GetModeCount. It does not add rows.
		// win_inject may notice the desktop mode, and only when EnumAdapterModes
		// already returned that exact width, height, format, and refresh. Those
		// rows are already in CurrentAdapterModes, so nothing is appended.
		// A desktop mode the driver did not enumerate is not added.
		if (edmw_win_inject())
		{
			D3DDISPLAYMODE current = {};
			if (SUCCEEDED(ProxyInterface->GetAdapterDisplayMode(Adapter, &current))
				&& current.Width >= 640 && current.Height >= 480)
			{
				bool enumerated_exact = false;
				for (const D3DDISPLAYMODE &have : CurrentAdapterModes[Adapter])
				{
					if (have.Width == current.Width && have.Height == current.Height
						&& have.Format == current.Format
						&& have.RefreshRate == current.RefreshRate)
					{
						enumerated_exact = true;
						break;
					}
				}
				if (!enumerated_exact)
					edmw_log_always("mode inject skip %ux%u fmt=%u refresh=%u not enumerated\r\n",
						current.Width, current.Height,
						static_cast<unsigned>(current.Format), current.RefreshRate);
				else if (g_mode_log)
					edmw_log_always("mode inject already enumerated %ux%u fmt=%u refresh=%u\r\n",
						current.Width, current.Height,
						static_cast<unsigned>(current.Format), current.RefreshRate);
			}
		}
	}

	// The spare display lists dozens of refresh rates. The game's mode picker
	// aborts unless the list looks like the old NVIDIA list: a few sizes at
	// 60 and 75 Hz, including the saved 3840x2160. The TV already has that
	// list, so leave it alone.
	if (edmw_win_parsec() && edmw_primary_is_parsec())
	for (UINT Adapter = 0; Adapter < CurrentAdapterCount && Adapter < 8; Adapter++)
	{
		std::vector<D3DDISPLAYMODE> kept;
		for (const D3DDISPLAYMODE &mode : CurrentAdapterModes[Adapter])
		{
			if (mode.RefreshRate != 60 && mode.RefreshRate != 75)
				continue;
			if (mode.Format != D3DFMT_X8R8G8B8 && mode.Format != D3DFMT_A8R8G8B8 &&
				mode.Format != D3DFMT_R5G6B5 && mode.Format != D3DFMT_A8B8G8R8 &&
				mode.Format != D3DFMT_X8B8G8R8)
				continue;
			const bool known =
				(mode.Width == 3840 && mode.Height == 2160) ||
				(mode.Width == 2560 && mode.Height == 1600) ||
				(mode.Width == 2560 && mode.Height == 1440) ||
				(mode.Width == 1920 && mode.Height == 1440) ||
				(mode.Width == 1920 && mode.Height == 1080) ||
				(mode.Width == 1600 && mode.Height == 1200) ||
				(mode.Width == 1280 && mode.Height == 1024) ||
				(mode.Width == 1280 && mode.Height == 960) ||
				(mode.Width == 1024 && mode.Height == 768) ||
				(mode.Width == 800 && mode.Height == 600) ||
				(mode.Width == 640 && mode.Height == 480);
			if (known)
				kept.push_back(mode);
		}
		const D3DFORMAT color[] = {D3DFMT_X8R8G8B8, D3DFMT_A8R8G8B8, D3DFMT_R5G6B5,
			D3DFMT_A8B8G8R8, D3DFMT_X8B8G8R8};
		const UINT rates[] = {60u, 75u};
		for (D3DFORMAT format : color)
		{
			for (UINT rate : rates)
			{
				bool found = false;
				for (const D3DDISPLAYMODE &mode : kept)
				{
					if (mode.Width == 3840 && mode.Height == 2160 && mode.Format == format &&
						mode.RefreshRate == rate)
					{
						found = true;
						break;
					}
				}
				if (found)
					continue;
				D3DDISPLAYMODE add = {};
				add.Width = 3840;
				add.Height = 2160;
				add.RefreshRate = rate;
				add.Format = format;
				kept.push_back(add);
				edmw_log_always("present force %ux%u fmt=%u rate=%u\r\n",
					add.Width, add.Height, static_cast<unsigned>(add.Format), add.RefreshRate);
			}
		}
		CurrentAdapterModes[Adapter].swap(kept);
		CurrentAdapterModeCount[Adapter] = static_cast<UINT>(CurrentAdapterModes[Adapter].size());
	}

	// The spare display is a second adapter. The game only looks at adapter 0.
	// Put the largest desktop first so 3840x2160 is the one it resets to.
	UINT best = 0;
	UINT best_area = 0;
	for (UINT Adapter = 0; Adapter < CurrentAdapterCount && Adapter < 8; Adapter++)
	{
		D3DDISPLAYMODE mode = {};
		if (FAILED(ProxyInterface->GetAdapterDisplayMode(Adapter, &mode)))
			continue;
		const UINT area = mode.Width * mode.Height;
		if (area > best_area)
		{
			best_area = area;
			best = Adapter;
		}
	}
	if (edmw_win_adapter() && best != 0 && best < CurrentAdapterCount)
	{
		std::swap(CurrentAdapterModes[0], CurrentAdapterModes[best]);
		std::swap(CurrentAdapterModeCount[0], CurrentAdapterModeCount[best]);
		std::swap(g_real_adapter[0], g_real_adapter[best]);
		edmw_log_always("present adapter0 is d3d9 adapter %u (%u modes)\r\n",
			g_real_adapter[0], CurrentAdapterModeCount[0]);
	}
	edmw_log_always("present adapters=%u best=%u modes0=%u real0=%u\r\n",
		CurrentAdapterCount, best, CurrentAdapterModeCount[0], g_real_adapter[0]);

	unsigned enum_max_w = 0;
	unsigned enum_max_h = 0;
	for (const D3DDISPLAYMODE &mode : enumerated) {
		if (mode.Width > enum_max_w)
			enum_max_w = mode.Width;
		if (mode.Height > enum_max_h)
			enum_max_h = mode.Height;
	}
	edmw_patch_menu_res(enum_max_w, enum_max_h);
	edmw_install_menu_mem_log();

	D3DDISPLAYMODE desktop = {};
	const UINT real = g_real_adapter[0] < CurrentAdapterCount ? g_real_adapter[0] : 0;
	if (g_mode_log)
		edmw_log_always("mode ctor win_modes=%d win_inject=%d tick=%lu enumerated=%u\r\n",
			edmw_win_modes(), edmw_win_inject(), GetTickCount(),
			static_cast<unsigned>(enumerated.size()));
	if (edmw_win_modes() && SUCCEEDED(ProxyInterface->GetAdapterDisplayMode(real, &desktop)))
		edmw_install_engine_modes(enumerated, desktop);
	else if (g_mode_log)
		edmw_log_always("mode ctor install skipped win_modes=%d\r\n", edmw_win_modes());
}
Direct3D8::~Direct3D8()
{
}

HRESULT STDMETHODCALLTYPE Direct3D8::QueryInterface(REFIID riid, void **ppvObj)
{
	if (ppvObj == nullptr)
		return E_POINTER;

	if (riid == __uuidof(IDirect3D8) ||
		riid == __uuidof(IUnknown))
	{
		AddRef();
		*ppvObj = static_cast<IDirect3D8 *>(this);

		return S_OK;
	}

	return ProxyInterface->QueryInterface(ConvertREFIID(riid), ppvObj);
}
ULONG STDMETHODCALLTYPE Direct3D8::AddRef()
{
	return ProxyInterface->AddRef();
}
ULONG STDMETHODCALLTYPE Direct3D8::Release()
{
	const ULONG LastRefCount = ProxyInterface->Release();

	if (LastRefCount == 0)
		delete this;

	return LastRefCount;
}

HRESULT STDMETHODCALLTYPE Direct3D8::RegisterSoftwareDevice(void *pInitializeFunction)
{
	return ProxyInterface->RegisterSoftwareDevice(pInitializeFunction);
}
UINT STDMETHODCALLTYPE Direct3D8::GetAdapterCount()
{
	return CurrentAdapterCount;
}
HRESULT STDMETHODCALLTYPE Direct3D8::GetAdapterIdentifier(UINT Adapter, DWORD Flags, D3DADAPTER_IDENTIFIER8 *pIdentifier)
{
	if (pIdentifier == nullptr)
		return D3DERR_INVALIDCALL;

	D3DADAPTER_IDENTIFIER9 AdapterIndentifier;

	if ((Flags & D3DENUM_NO_WHQL_LEVEL) == 0)
	{
		Flags |= D3DENUM_WHQL_LEVEL;
	}
	else
	{
		Flags ^= D3DENUM_NO_WHQL_LEVEL;
	}

	const HRESULT hr = ProxyInterface->GetAdapterIdentifier(Adapter, Flags, &AdapterIndentifier);
	if (FAILED(hr))
		return hr;

	ConvertAdapterIdentifier(AdapterIndentifier, *pIdentifier);

	return D3D_OK;
}
UINT STDMETHODCALLTYPE Direct3D8::GetAdapterModeCount(UINT Adapter)
{
	const UINT count = Adapter < MAX_ADAPTERS ? CurrentAdapterModeCount[Adapter] : 0;
	const unsigned want_w = *reinterpret_cast<unsigned *>(0x0099EA2C);
	const unsigned want_h = *reinterpret_cast<unsigned *>(0x0099EA0C);
	const unsigned want_f = *reinterpret_cast<unsigned *>(0x0099EA08);
	edmw_log_always("present modecount adapter=%u -> %u want=%ux%u fmt=%u\r\n",
		Adapter, count, want_w, want_h, want_f);
	return count;
}
HRESULT STDMETHODCALLTYPE Direct3D8::EnumAdapterModes(UINT Adapter, UINT Mode, D3DDISPLAYMODE *pMode)
{
	if (pMode == nullptr || !(Adapter < CurrentAdapterCount && Mode < CurrentAdapterModeCount[Adapter]))
		return D3DERR_INVALIDCALL;

	pMode->Format = CurrentAdapterModes[Adapter].at(Mode).Format;
	pMode->Height = CurrentAdapterModes[Adapter].at(Mode).Height;
	pMode->RefreshRate = CurrentAdapterModes[Adapter].at(Mode).RefreshRate;
	pMode->Width = CurrentAdapterModes[Adapter].at(Mode).Width;
	if (Mode < 20)
		edmw_log_always("present enum %u %ux%u fmt=%u rate=%u\r\n",
			Mode, pMode->Width, pMode->Height, static_cast<unsigned>(pMode->Format), pMode->RefreshRate);

	return D3D_OK;
}
HRESULT STDMETHODCALLTYPE Direct3D8::GetAdapterDisplayMode(UINT Adapter, D3DDISPLAYMODE *pMode)
{
	return ProxyInterface->GetAdapterDisplayMode(Adapter, pMode);
}
HRESULT STDMETHODCALLTYPE Direct3D8::CheckDeviceType(UINT Adapter, D3DDEVTYPE CheckType, D3DFORMAT DisplayFormat, D3DFORMAT BackBufferFormat, BOOL bWindowed)
{
	const HRESULT hr = ProxyInterface->CheckDeviceType(Adapter, CheckType, DisplayFormat, BackBufferFormat, bWindowed);
	if (SUCCEEDED(hr) || !edmw_win_checkfmt())
		return hr;

	// DX8Screen keeps a mode only when CheckDeviceType succeeds and the format
	// is in its table (A8R8G8B8, X8R8G8B8, R5G6B5, ...). A virtual display often
	// exposes only A8B8G8R8, so every saved 3840 mode is dropped and the game
	// aborts with "theNewMode < theModeCount". Accept the table format when any
	// 32-bit format of the same size is usable. The TV path already succeeds above.
	const bool game_format =
		DisplayFormat == D3DFMT_X8R8G8B8 || DisplayFormat == D3DFMT_A8R8G8B8 || DisplayFormat == D3DFMT_R5G6B5 ||
		BackBufferFormat == D3DFMT_X8R8G8B8 || BackBufferFormat == D3DFMT_A8R8G8B8 || BackBufferFormat == D3DFMT_R5G6B5;
	if (!game_format)
		return hr;

	const D3DFORMAT alts[] = {
		D3DFMT_X8R8G8B8, D3DFMT_A8R8G8B8, D3DFMT_A8B8G8R8, D3DFMT_X8B8G8R8, D3DFMT_R5G6B5
	};
	for (D3DFORMAT fmt : alts)
	{
		if (SUCCEEDED(ProxyInterface->CheckDeviceType(Adapter, CheckType, fmt, fmt, bWindowed)) ||
			SUCCEEDED(ProxyInterface->CheckDeviceType(Adapter, CheckType, fmt, BackBufferFormat, bWindowed)))
		{
			edmw_log_always("present CheckDeviceType accept fmt=%u via %u windowed=%u\r\n",
				static_cast<unsigned>(DisplayFormat), static_cast<unsigned>(fmt), bWindowed ? 1u : 0u);
			return D3D_OK;
		}
	}
	edmw_log_always("present CheckDeviceType fail fmt=%u hr=%08X windowed=%u\r\n",
		static_cast<unsigned>(DisplayFormat), static_cast<unsigned>(hr), bWindowed ? 1u : 0u);
	return hr;
}
extern "C" int edmw_caller_log_on(void);

static int g_texture_depth_32 = 1;
static int g_water_no_bump = 1;

extern "C" void edmw_set_texture_depth_32(int on)
{
	g_texture_depth_32 = on ? 1 : 0;
}

extern "C" void edmw_set_water_no_bump(int on)
{
	g_water_no_bump = on ? 1 : 0;
}

static int g_mipaniso_fix = 1;

extern "C" void edmw_set_mipaniso_fix(int on)
{
	g_mipaniso_fix = on ? 1 : 0;
}

extern "C" int edmw_mipaniso_fix(void)
{
	return g_mipaniso_fix;
}

extern "C" int edmw_water_no_bump(void)
{
	return g_water_no_bump;
}

HRESULT STDMETHODCALLTYPE Direct3D8::CheckDeviceFormat(UINT Adapter, D3DDEVTYPE DeviceType, D3DFORMAT AdapterFormat, DWORD Usage, D3DRESOURCETYPE RType, D3DFORMAT CheckFormat)
{
	if (CheckFormat == D3DFMT_UYVY ||
		CheckFormat == D3DFMT_YUY2 ||
		CheckFormat == MAKEFOURCC('Y', 'V', '1', '2') ||
		CheckFormat == MAKEFOURCC('N', 'V', '1', '2'))
	{
		return D3DERR_NOTAVAILABLE;
	}

	/* VerifyPixelFormatSupport tries bump formats in this order and keeps the
	   first one that passes: 60 V8U8, 64 V16U16, 62 X8L8V8U8, 61 L6V5U5,
	   63 Q8W8V8U8, 65. CheckEMBMFormat stores that answer in screen+0xCA.
	   CreateSurface of engine format 11 is refused when the byte is clear,
	   and Quality75Validate then fails. Refusing the whole list, not only
	   V8U8, is what makes the game leave the bump technique. */
	if (g_water_no_bump && CheckFormat >= 60 && CheckFormat <= 65)
	{
		static int once = 0;
		if (!once)
		{
			once = 1;
			edmw_log_always("bumpfmt refused fmt=%u\r\n", static_cast<unsigned>(CheckFormat));
		}
		return D3DERR_NOTAVAILABLE;
	}

	HRESULT hr = ProxyInterface->CheckDeviceFormat(Adapter, DeviceType, AdapterFormat, Usage, RType, CheckFormat);
	if (edmw_caller_log_on() && (CheckFormat == 25 || CheckFormat == 60 || CheckFormat == 61 || CheckFormat == 62 || CheckFormat == 63))
	{
		static int nfmt = 0;
		if (nfmt < 80)
		{
			nfmt++;
			edmw_log_always("fmtcheck fmt=%u adapter=%u usage=%08X rtype=%u hr=%08X t=%lu\r\n",
				static_cast<unsigned>(CheckFormat), static_cast<unsigned>(AdapterFormat), Usage,
				static_cast<unsigned>(RType), static_cast<unsigned>(hr), GetTickCount());
		}
	}
	/* D3D9 rejects A8R8G8B8 as an adapter format. CheckDeviceType already
	   keeps those modes by substituting X8R8G8B8, and DX8Screen then asks
	   every kept mode for a 32-bit texture. One refusal clears the flag
	   and the game stores Texture Bit Depth 16. Ask again as X8R8G8B8. */
	if (FAILED(hr) && g_texture_depth_32 && AdapterFormat == D3DFMT_A8R8G8B8)
	{
		const HRESULT alt = ProxyInterface->CheckDeviceFormat(Adapter, DeviceType, D3DFMT_X8R8G8B8, Usage, RType, CheckFormat);
		if (SUCCEEDED(alt))
		{
			static int logged = 0;
			if (!logged)
			{
				logged = 1;
				edmw_log_always("present CheckDeviceFormat accept adapterFmt=21 via 22 check=%u usage=%08X rtype=%u\r\n",
					static_cast<unsigned>(CheckFormat), Usage, static_cast<unsigned>(RType));
			}
			return D3D_OK;
		}
	}
	if (edmw_flat2())
		edmw_flat2_arm();
	edmw_sea_arm();
	if (FAILED(hr) && edmw_flat2() && CheckFormat < 60)
	{
		static int nfail = 0;
		if (nfail < 20)
		{
			nfail++;
			edmw_log_always("fail fmt hr=%08X check=%u adapter=%u usage=%08X ra=%p\r\n",
				static_cast<unsigned>(hr), static_cast<unsigned>(CheckFormat),
				static_cast<unsigned>(AdapterFormat), Usage, __builtin_return_address(0));
		}
	}
	return hr;
}
HRESULT STDMETHODCALLTYPE Direct3D8::CheckDeviceMultiSampleType(UINT Adapter, D3DDEVTYPE DeviceType, D3DFORMAT SurfaceFormat, BOOL Windowed, D3DMULTISAMPLE_TYPE MultiSampleType)
{
	return ProxyInterface->CheckDeviceMultiSampleType(Adapter, DeviceType, SurfaceFormat, Windowed, MultiSampleType, nullptr);
}
HRESULT STDMETHODCALLTYPE Direct3D8::CheckDepthStencilMatch(UINT Adapter, D3DDEVTYPE DeviceType, D3DFORMAT AdapterFormat, D3DFORMAT RenderTargetFormat, D3DFORMAT DepthStencilFormat)
{
	return ProxyInterface->CheckDepthStencilMatch(Adapter, DeviceType, AdapterFormat, RenderTargetFormat, DepthStencilFormat);
}
HRESULT STDMETHODCALLTYPE Direct3D8::GetDeviceCaps(UINT Adapter, D3DDEVTYPE DeviceType, D3DCAPS8 *pCaps)
{
	if (pCaps == nullptr)
		return D3DERR_INVALIDCALL;

	D3DCAPS9 DeviceCaps;

	const HRESULT hr = ProxyInterface->GetDeviceCaps(Adapter, DeviceType, &DeviceCaps);
	if (FAILED(hr))
		return hr;

	ConvertCaps(DeviceCaps, *pCaps);
	if (edmw_water_diag())
		edmw_log_always("waterdiag caps d3d hr=%08X maxtex=%ux%u aspect=%u vol=%u texcaps=%08X repeat=%u prim=%u\r\n",
			static_cast<unsigned>(hr),
			static_cast<unsigned>(pCaps->MaxTextureWidth),
			static_cast<unsigned>(pCaps->MaxTextureHeight),
			static_cast<unsigned>(pCaps->MaxTextureAspectRatio),
			static_cast<unsigned>(pCaps->MaxVolumeExtent),
			static_cast<unsigned>(pCaps->TextureCaps),
			static_cast<unsigned>(pCaps->MaxTextureRepeat),
			static_cast<unsigned>(pCaps->MaxPrimitiveCount));

	return D3D_OK;
}
HMONITOR STDMETHODCALLTYPE Direct3D8::GetAdapterMonitor(UINT Adapter)
{
	return ProxyInterface->GetAdapterMonitor(Adapter);
}
HRESULT STDMETHODCALLTYPE Direct3D8::CreateDevice(UINT Adapter, D3DDEVTYPE DeviceType, HWND hFocusWindow, DWORD BehaviorFlags, D3DPRESENT_PARAMETERS8 *pPresentationParameters, IDirect3DDevice8 **ppReturnedDeviceInterface)
{
#ifndef D3D8TO9NOLOG
	LOG << "Redirecting '" << "IDirect3D8::CreateDevice" << "(" << this << ", " << Adapter << ", " << DeviceType << ", " << hFocusWindow << ", " << BehaviorFlags << ", " << pPresentationParameters << ", " << ppReturnedDeviceInterface << ")' ..." << std::endl;
#endif

	if (pPresentationParameters == nullptr || ppReturnedDeviceInterface == nullptr)
		return D3DERR_INVALIDCALL;

	*ppReturnedDeviceInterface = nullptr;

	{
		/* DX8HRDisplay.dll may load after our ini read. The patch is a no-op
		   once the 0x4800 immediates are already 0x8000. */
		static int patched = 0;
		if (!patched) {
			patched = 1;
			patch_water_index_cap();
		}
	}
	edmw_log_always("present CreateDevice share=%d windowed=%u refresh=%u interval=%08X %ux%u format=%u count=%u samples=%u swap=%u flags=%08X behavior=%08X\r\n",
		g_edmw_device != nullptr, pPresentationParameters->Windowed, pPresentationParameters->FullScreen_RefreshRateInHz,
		pPresentationParameters->FullScreen_PresentationInterval, pPresentationParameters->BackBufferWidth,
		pPresentationParameters->BackBufferHeight, pPresentationParameters->BackBufferFormat,
		pPresentationParameters->BackBufferCount, pPresentationParameters->MultiSampleType,
		pPresentationParameters->SwapEffect, pPresentationParameters->Flags, BehaviorFlags);

	if (g_edmw_device != nullptr)
	{
		const HRESULT hr = g_edmw_device->Reset(pPresentationParameters);
		if (FAILED(hr))
			return hr;
		g_edmw_device->AddRef();
		*ppReturnedDeviceInterface = g_edmw_device;
		return D3D_OK;
	}

	D3DPRESENT_PARAMETERS PresentParams;
	ConvertPresentParameters(*pPresentationParameters, PresentParams);
	if (Adapter < 8)
		Adapter = g_real_adapter[Adapter];
	edmw_apply_msaa(ProxyInterface, Adapter, DeviceType, &PresentParams);
	edmw_borderless(hFocusWindow, &PresentParams);

	IDirect3DDevice9 *DeviceInterface = nullptr;

	HRESULT hr = ProxyInterface->CreateDevice(Adapter, DeviceType, hFocusWindow, BehaviorFlags, &PresentParams, &DeviceInterface);
	if (edmw_win_devretry() && FAILED(hr) && !PresentParams.Windowed)
	{
		// The spare display is 60 Hz and may not list 640x480. A 75 Hz or
		// missing-size fullscreen create returns INVALIDCALL. Retry the desktop
		// rate, then the desktop size. The game's own present params stay as asked.
		D3DDISPLAYMODE desktop = {};
		if (SUCCEEDED(ProxyInterface->GetAdapterDisplayMode(Adapter, &desktop)) &&
			desktop.Width >= 640 && desktop.Height >= 480)
		{
			const D3DFORMAT asked_fmt = PresentParams.BackBufferFormat;
			const UINT asked_w = PresentParams.BackBufferWidth;
			const UINT asked_h = PresentParams.BackBufferHeight;
			const UINT rate = desktop.RefreshRate >= 30 ? desktop.RefreshRate : 60u;
			const D3DFORMAT fmts[] = { asked_fmt, desktop.Format, D3DFMT_X8R8G8B8, D3DFMT_A8B8G8R8 };
			const UINT widths[] = { asked_w, desktop.Width };
			const UINT heights[] = { asked_h, desktop.Height };
			for (UINT pass = 0; FAILED(hr) && pass < 2; pass++)
			{
				for (D3DFORMAT fmt : fmts)
				{
					PresentParams.BackBufferWidth = widths[pass];
					PresentParams.BackBufferHeight = heights[pass];
					PresentParams.BackBufferFormat = fmt;
					PresentParams.FullScreen_RefreshRateInHz = rate;
					hr = ProxyInterface->CreateDevice(Adapter, DeviceType, hFocusWindow, BehaviorFlags, &PresentParams, &DeviceInterface);
					edmw_log_always("present CreateDevice retry %ux%u fmt=%u rate=%u hr=%08X\r\n",
						widths[pass], heights[pass], static_cast<unsigned>(fmt), rate, static_cast<unsigned>(hr));
					if (SUCCEEDED(hr))
						break;
				}
			}
		}
	}
	if (edmw_water_diag())
	{
		edmw_water_diag_new_device();
		edmw_water_diag_reset_counts();
		edmw_log_always("waterdiag CreateDevice %ux%u fmt=%u depth=%u auto=%u sentfmt=%u sentdepth=%u hr=%08X%s\r\n",
			pPresentationParameters->BackBufferWidth, pPresentationParameters->BackBufferHeight,
			static_cast<unsigned>(pPresentationParameters->BackBufferFormat),
			static_cast<unsigned>(pPresentationParameters->AutoDepthStencilFormat),
			pPresentationParameters->EnableAutoDepthStencil ? 1u : 0u,
			static_cast<unsigned>(PresentParams.BackBufferFormat),
			static_cast<unsigned>(PresentParams.AutoDepthStencilFormat),
			static_cast<unsigned>(hr), hr == D3D_OK ? "" : " FAIL");
	}
	edmw_log_always("present CreateDevice hr=%08X d3d9_interval=%08X behavior=%08X fpu=%u hwvp=%u swvp=%u mixed=%u pure=%u mt=%u\r\n",
		static_cast<unsigned>(hr), PresentParams.PresentationInterval, BehaviorFlags,
		(BehaviorFlags & D3DCREATE_FPU_PRESERVE) ? 1u : 0u,
		(BehaviorFlags & D3DCREATE_HARDWARE_VERTEXPROCESSING) ? 1u : 0u,
		(BehaviorFlags & D3DCREATE_SOFTWARE_VERTEXPROCESSING) ? 1u : 0u,
		(BehaviorFlags & D3DCREATE_MIXED_VERTEXPROCESSING) ? 1u : 0u,
		(BehaviorFlags & D3DCREATE_PUREDEVICE) ? 1u : 0u,
		(BehaviorFlags & D3DCREATE_MULTITHREADED) ? 1u : 0u);
	if (FAILED(hr))
		return hr;

	edmw_objlog_mark_device();
	edmw_filt_identity(ProxyInterface, Adapter, DeviceType, PresentParams.BackBufferFormat);
	*ppReturnedDeviceInterface = new Direct3DDevice8(this, DeviceInterface, BehaviorFlags, PresentParams.EnableAutoDepthStencil ? PresentParams.AutoDepthStencilFormat : D3DFMT_UNKNOWN, (PresentParams.Flags & D3DPRESENTFLAG_DISCARD_DEPTHSTENCIL) != 0);
	g_edmw_device = static_cast<Direct3DDevice8 *>(*ppReturnedDeviceInterface);

	// Set default vertex declaration
	DeviceInterface->SetFVF(D3DFVF_XYZ);
	edmw_unhook_engine_modes();

	return D3D_OK;
}
