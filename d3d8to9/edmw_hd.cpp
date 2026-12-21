#include "edmw_hd.h"
#include "d3d8to9.hpp"
#include "edmw_log.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <windows.h>
#include <psapi.h>

extern "C" void edmw_remember_water2(Direct3DTexture8 *tex);
extern "C" int edmw_caller_log_on(void);
extern "C" int edmw_log_tex_fix(void);

static int g_enabled = 0;
static int g_which = 2;
static int g_aniso16 = 0;
static int g_msaa = 0;
static wchar_t g_root[MAX_PATH];

static CRITICAL_SECTION g_lock;
static int g_lock_ready = 0;

struct HdRec {
	unsigned char hash[8];
	unsigned off;
	unsigned short len;
	unsigned short pad;
};

static HdRec *g_recs = nullptr;
static int g_nrecs = 0;
static char *g_blob = nullptr;
static int g_index_loaded = 0;

static Direct3DTexture8 *g_live[4096];
static int g_nlive = 0;
static Direct3DTexture8 *g_relock[256];
static int g_nrelock = 0;
// Textures the game rewrites every frame. Two misses and we stop hashing them.
static Direct3DTexture8 *g_miss_tex[256];
static unsigned char g_miss_n[256];
static int g_nmiss = 0;

static unsigned g_hits = 0;
static unsigned g_miss = 0;
static unsigned g_fail = 0;
static unsigned g_peak_ws = 0;
static unsigned g_peak_commit = 0;

struct FirstImg {
	char rel[260];
	unsigned char *bytes;
	unsigned nbytes;
	unsigned w, h, fmt;
};
static FirstImg g_first[192];
static int g_nfirst = 0;

static void lock_init(void);

static int g_dump = -1;
static int g_collect = 0;

extern "C" void edmw_hd_set_collect(int on)
{
	g_collect = on ? 1 : 0;
}

static int want_dump(void)
{
	if (g_dump < 0)
	{
		char buf[8];
		DWORD n = GetEnvironmentVariableA("EDMW_DUMP_MISS", buf, (DWORD)sizeof buf);
		g_dump = (n == 1 && buf[0] == '1') ? 1 : 0;
	}
	return g_collect || g_dump;
}

// Named world uploads only. Interface sheets and frames that change every
// launch stay out of the collect folder.
static int collect_rel(const char *rel)
{
	const char *base;
	if (!rel || !rel[0])
		return 0;
	base = rel;
	for (const char *p = rel; *p; p++)
		if (*p == '/' || *p == '\\')
			base = p + 1;
	if (_strnicmp(base, "but_", 4) == 0 || _strnicmp(base, "ui_", 3) == 0 ||
		_strnicmp(base, "cur_", 4) == 0 || _strnicmp(base, "act_", 4) == 0 ||
		_strnicmp(base, "font", 4) == 0)
		return 0;
	if (strstr(base, "fire") || strstr(base, "cannonball") || strstr(base, "envmap hazy"))
		return 0;
	return 1;
}

static void census_line(const char *line)
{
	wchar_t dir[MAX_PATH];
	wchar_t path[MAX_PATH];
	lstrcpyW(dir, g_root);
	if (g_collect)
		lstrcatW(dir, L"hd_collect");
	else
	{
		lstrcatW(dir, L"tools\\edmw_view\\debug");
		CreateDirectoryW(dir, nullptr);
		lstrcatW(dir, L"\\miss");
	}
	CreateDirectoryW(dir, nullptr);
	lstrcpyW(path, dir);
	lstrcatW(path, L"\\census.txt");
	HANDLE file = CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (file == INVALID_HANDLE_VALUE)
		return;
	DWORD wrote = 0;
	WriteFile(file, line, (DWORD)lstrlenA(line), &wrote, nullptr);
	CloseHandle(file);
}

// Finished upload that is not in the index. The file name is the hash, so a
// second upload of the same bytes is skipped.
static void dump_image(const char *kind, const char *rel, const unsigned char *bytes, unsigned n,
	unsigned w, unsigned h, unsigned fmt, const unsigned char digest[32])
{
	if (!want_dump() || !collect_rel(rel) || !bytes || !digest || n < 16 || n > 4 * 1024 * 1024)
		return;
	lock_init();
	EnterCriticalSection(&g_lock);
	wchar_t dir[MAX_PATH];
	lstrcpyW(dir, g_root);
	if (g_collect)
		lstrcatW(dir, L"hd_collect");
	else
	{
		lstrcatW(dir, L"tools\\edmw_view\\debug");
		CreateDirectoryW(dir, nullptr);
		lstrcatW(dir, L"\\miss");
	}
	CreateDirectoryW(dir, nullptr);
	wchar_t path[MAX_PATH];
	wsprintfW(path, L"%s\\%02x%02x%02x%02x%02x%02x%02x%02x.bin", dir,
		digest[0], digest[1], digest[2], digest[3], digest[4], digest[5], digest[6], digest[7]);
	HANDLE file = CreateFileW(path, GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (file == INVALID_HANDLE_VALUE)
	{
		LeaveCriticalSection(&g_lock);
		return;
	}
	char relbuf[260];
	memset(relbuf, 0, sizeof relbuf);
	if (rel && rel[0])
		lstrcpynA(relbuf, rel, 260);
	DWORD wrote = 0;
	WriteFile(file, "MIS1", 4, &wrote, nullptr);
	WriteFile(file, &w, 4, &wrote, nullptr);
	WriteFile(file, &h, 4, &wrote, nullptr);
	WriteFile(file, &fmt, 4, &wrote, nullptr);
	WriteFile(file, &n, 4, &wrote, nullptr);
	WriteFile(file, relbuf, 260, &wrote, nullptr);
	WriteFile(file, digest, 32, &wrote, nullptr);
	WriteFile(file, bytes, n, &wrote, nullptr);
	CloseHandle(file);
	char line[640];
	wsprintfA(line, "%s\t%s\t%u\t%u\t%u\t%02x%02x%02x%02x%02x%02x%02x%02x\r\n",
		kind, relbuf[0] ? relbuf : "-", w, h, fmt,
		digest[0], digest[1], digest[2], digest[3], digest[4], digest[5], digest[6], digest[7]);
	census_line(line);
	LeaveCriticalSection(&g_lock);
}

static void census_hit(const char *rel, unsigned w, unsigned h)
{
	if (!want_dump() || !rel || !rel[0])
		return;
	char line[400];
	wsprintfA(line, "hit\t%s\t%u\t%u\r\n", rel, w, h);
	lock_init();
	EnterCriticalSection(&g_lock);
	census_line(line);
	LeaveCriticalSection(&g_lock);
}

static void lock_init(void)
{
	if (!g_lock_ready)
	{
		InitializeCriticalSection(&g_lock);
		g_lock_ready = 1;
	}
}

extern "C" void edmw_hd_set_root(const wchar_t *dir)
{
	if (!dir)
		return;
	lstrcpynW(g_root, dir, MAX_PATH);
}

extern "C" void edmw_hd_set_enabled(int on) { g_enabled = on ? 1 : 0; }
extern "C" void edmw_hd_set_which(int which) { g_which = (which == 4) ? 4 : 2; }
extern "C" void edmw_hd_set_aniso16(int on) { g_aniso16 = on ? 1 : 0; }
extern "C" void edmw_hd_set_msaa(int samples)
{
	g_msaa = (samples == 2 || samples == 4) ? samples : 0;
}
extern "C" int edmw_hd_enabled(void) { return g_enabled; }
extern "C" int edmw_aniso16(void) { return g_aniso16; }
extern "C" int edmw_msaa(void) { return g_msaa; }

static void sha256(const unsigned char *msg, size_t len, unsigned char out[32])
{
	static const unsigned k[64] = {
		0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
		0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
		0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
		0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
		0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
		0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
		0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
		0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
	unsigned h0 = 0x6a09e667, h1 = 0xbb67ae85, h2 = 0x3c6ef372, h3 = 0xa54ff53a;
	unsigned h4 = 0x510e527f, h5 = 0x9b05688c, h6 = 0x1f83d9ab, h7 = 0x5be0cd19;
	unsigned long long bits = (unsigned long long)len * 8ull;
	size_t padded = ((len + 9 + 63) / 64) * 64;
	unsigned char *buf = (unsigned char *)HeapAlloc(GetProcessHeap(), 0, padded ? padded : 64);
	if (!buf)
		return;
	memset(buf, 0, padded);
	if (len)
		memcpy(buf, msg, len);
	buf[len] = 0x80;
	for (int i = 0; i < 8; i++)
		buf[padded - 1 - i] = (unsigned char)(bits >> (i * 8));
	for (size_t off = 0; off < padded; off += 64)
	{
		unsigned w[64];
		for (int i = 0; i < 16; i++)
			w[i] = ((unsigned)buf[off + i * 4] << 24) | ((unsigned)buf[off + i * 4 + 1] << 16) |
				((unsigned)buf[off + i * 4 + 2] << 8) | buf[off + i * 4 + 3];
		for (int i = 16; i < 64; i++)
		{
			unsigned s0 = (w[i - 15] >> 7 | w[i - 15] << 25) ^ (w[i - 15] >> 18 | w[i - 15] << 14) ^ (w[i - 15] >> 3);
			unsigned s1 = (w[i - 2] >> 17 | w[i - 2] << 15) ^ (w[i - 2] >> 19 | w[i - 2] << 13) ^ (w[i - 2] >> 10);
			w[i] = w[i - 16] + s0 + w[i - 7] + s1;
		}
		unsigned a = h0, b = h1, c = h2, d = h3, e = h4, f = h5, g = h6, hh = h7;
		for (int i = 0; i < 64; i++)
		{
			unsigned S1 = (e >> 6 | e << 26) ^ (e >> 11 | e << 21) ^ (e >> 25 | e << 7);
			unsigned ch = (e & f) ^ (~e & g);
			unsigned t1 = hh + S1 + ch + k[i] + w[i];
			unsigned S0 = (a >> 2 | a << 30) ^ (a >> 13 | a << 19) ^ (a >> 22 | a << 10);
			unsigned maj = (a & b) ^ (a & c) ^ (b & c);
			unsigned t2 = S0 + maj;
			hh = g;
			g = f;
			f = e;
			e = d + t1;
			d = c;
			c = b;
			b = a;
			a = t1 + t2;
		}
		h0 += a; h1 += b; h2 += c; h3 += d; h4 += e; h5 += f; h6 += g; h7 += hh;
	}
	HeapFree(GetProcessHeap(), 0, buf);
	unsigned hs[8] = {h0, h1, h2, h3, h4, h5, h6, h7};
	for (int i = 0; i < 8; i++)
	{
		out[i * 4] = (unsigned char)(hs[i] >> 24);
		out[i * 4 + 1] = (unsigned char)(hs[i] >> 16);
		out[i * 4 + 2] = (unsigned char)(hs[i] >> 8);
		out[i * 4 + 3] = (unsigned char)hs[i];
	}
}

static int load_index(void)
{
	if (g_index_loaded)
		return g_nrecs > 0;
	g_index_loaded = 1;
	wchar_t path[MAX_PATH];
	lstrcpyW(path, g_root);
	lstrcatW(path, L"edmw_hd.idx");
	HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (file == INVALID_HANDLE_VALUE)
	{
		edmw_log_always("hd index missing\r\n");
		return 0;
	}
	DWORD sz = GetFileSize(file, nullptr);
	unsigned char *buf = (unsigned char *)HeapAlloc(GetProcessHeap(), 0, sz);
	DWORD n = 0;
	BOOL ok = buf && ReadFile(file, buf, sz, &n, nullptr);
	CloseHandle(file);
	if (!ok || n < 8 || memcmp(buf, "EDH1", 4) != 0)
	{
		if (buf)
			HeapFree(GetProcessHeap(), 0, buf);
		edmw_log_always("hd index bad\r\n");
		return 0;
	}
	unsigned count = *(unsigned *)(buf + 4);
	if (8 + count * sizeof(HdRec) > n)
	{
		HeapFree(GetProcessHeap(), 0, buf);
		return 0;
	}
	g_nrecs = (int)count;
	g_recs = (HdRec *)HeapAlloc(GetProcessHeap(), 0, count * sizeof(HdRec));
	memcpy(g_recs, buf + 8, count * sizeof(HdRec));
	unsigned blob = n - (8 + count * sizeof(HdRec));
	g_blob = (char *)HeapAlloc(GetProcessHeap(), 0, blob + 1);
	memcpy(g_blob, buf + 8 + count * sizeof(HdRec), blob);
	g_blob[blob] = 0;
	HeapFree(GetProcessHeap(), 0, buf);
	edmw_log_always("hd index %u set=%d\r\n", count, g_which);
	return 1;
}

static int edmw_edge_is_black_hd(const char *rel)
{
	static const char *bad[] = {
		"textures/3du_yi_water.dds",
		"textures/3du_yiterrain.dds",
		"textures/advancedfogofwar.dds",
		"textures/advancedshorewave.dds",
		"textures/amb_xfarmgrounddeadt.dds",
		"textures/amb_xfarmgroundt.dds",
		"textures/amb_xfarmpattygrounddeadt.dds",
		"textures/amb_xfarmpattygroundt.dds",
		"textures/amb_xgrassplane.dds",
		"textures/amb_xlillypads_00t.dds",
		"textures/amb_xox_00t.dds",
		"textures/bld_sprcastle.dds",
		"textures/bld_xaatower_09t.dds",
		"textures/bld_xcbarracks_06t.dds",
		"textures/bld_xchouse_06t.dds",
		"textures/bld_xkbuildingdamage02_06t.dds",
		"textures/cav_xspysamurai_07t.dds",
		"textures/cliffbase border.dds",
		"textures/cliffbase.dds",
		"textures/coral transition border.dds",
		"textures/fx_missile_00t.dds",
		"textures/fx_xaatowergrounding_09t.dds",
		"textures/fx_xboobytrapground_00t.dds",
		"textures/fx_xcgroundinghouse_06t.dds",
		"textures/fx_xcloaking_01t.dds",
		"textures/fx_xcowprojectile_00.dds",
		"textures/grassysand border bump.dds",
		"textures/grassysand border.dds",
		"textures/grassysand bump.dds",
		"textures/grassysand.dds",
		"textures/gravelsand border bump.dds",
		"textures/gravelsand border bumpold.dds",
		"textures/gravelsand border.dds",
		"textures/gravelsand border2.dds",
		"textures/gravelsand border4.dds",
		"textures/gravelsand bumpold.dds",
		"textures/gravelsand.dds",
		"textures/gravelsandborder.dds",
		"textures/gravelsandborderold.dds",
		"textures/gun_xcforkcart_06t.dds",
		"textures/gun_xcrocketcart_06t.dds",
		"textures/gun_xcsiege_07t.dds",
		"textures/gun_xcsiegecrossbow_08t.dds",
		"textures/gun_xe_at37mm_09t.dds",
		"textures/gun_xenglishculvern_07t.dds",
		"textures/gun_xetrebuchet_06t.dds",
		"textures/nav_xebattleship_07t.dds",
		"textures/nav_xebattleship_08t.dds",
		"textures/nav_xefishing_06t.dds",
		"textures/nav_xerepairship_07t.dds",
		"textures/nav_xffishing_09t.dds",
		"textures/nav_xfrbattleship_06t.dds",
		"textures/res_dogwood_12t.dds",
		"textures/res_downyhawthorn_12.dds",
		"textures/res_elm12t.dds",
		"textures/res_juniper12t.dds",
		"textures/res_maple34t.dds",
		"textures/sfx_bloodsplatter.dds",
		"textures/sfx_bloodsplatter_green.dds",
		"textures/sfx_firecloud2.dds",
		"textures/sfx_xburnedballoon.dds",
		"textures/sfx_xburnedouttank.dds",
		"textures/sfx_xcaltropground.dds",
		"textures/sfx_xclockface2.dds",
		"textures/sfx_xconfirmationring.dds",
		"textures/sfx_xfortressshadow_06t.dds",
		"textures/sfx_xgrenade_09t.dds",
		"textures/sfx_xgv1and2t.dds",
		"textures/sfx_xmeteor.dds",
		"textures/sfx_xmeteorcrater.dds",
		"textures/sfx_xmgteamgrounding.dds",
		"textures/sfx_xoil3.dds",
		"textures/sfx_xplaguerat.dds",
		"textures/sfx_xskybox_nightt.dds",
		"textures/underwater_1.dds",
		nullptr
	};
	if (!rel)
		return 0;
	for (int i = 0; bad[i] != nullptr; i++)
	{
		if (lstrcmpA(rel, bad[i]) == 0)
			return 1;
	}
	return 0;
}

extern "C" unsigned edmw_live_map(void);
extern "C" int edmw_map_is_winter(void);

void Direct3DTexture8::SetHdRel(const char *rel)
{
	if (!rel || lstrcmpA(m_rel, rel) == 0)
		return;
	lstrcpynA(m_rel, rel, (int)sizeof m_rel);
	DropHd(false);
}

static Direct3DTexture8 *g_cliff_tex[48];
static char g_cliff_orig[48][64];
static int g_ncliff;
static unsigned g_snow_map;
static int g_snow_winter;
static int g_snow_checks;
static int g_snow_logged_tex;
static int g_snowhill_adjust;
static int g_snowhill_plains;
static int g_snowhill_match;
static int g_snowdds;
static int g_diag_sent;
static int g_cliff_seen;
static int g_cliff_match;
static int g_cliff_retarget;
static char g_cliff_names[5][64];

extern "C" void edmw_set_snowhill_adjust(int on)
{
	g_snowhill_adjust = on ? 1 : 0;
}

extern "C" void edmw_set_snowhill_plains(int on)
{
	g_snowhill_plains = on ? 1 : 0;
}

extern "C" void edmw_set_snowhill_match(int on)
{
	g_snowhill_match = on ? 1 : 0;
}

/* The border sheet is the game's transition atlas (DXT1 punch-through).
   The color sheet is the opaque cliff face. */
static int snow_has(const char *rel, const char *tok)
{
	char buf[260];
	char key[32];
	int i, n, k;
	if (rel == nullptr || tok == nullptr)
		return 0;
	for (i = 0; rel[i] && i < 259; i++)
	{
		char c = rel[i];
		if (c >= 'A' && c <= 'Z')
			c = (char)(c - 'A' + 'a');
		buf[i] = c;
	}
	buf[i] = 0;
	for (k = 0; tok[k] && k < 31; k++)
	{
		char c = tok[k];
		if (c >= 'A' && c <= 'Z')
			c = (char)(c - 'A' + 'a');
		key[k] = c;
	}
	key[k] = 0;
	n = (int)strlen(key);
	if (n == 0)
		return 0;
	for (i = 0; buf[i]; i++)
	{
		if (buf[i] == key[0] && strncmp(buf + i, key, n) == 0)
			return 1;
	}
	return 0;
}

static int snowhill_is_border(const char *rel)
{
	if (rel == nullptr)
		return 0;
	return snow_has(rel, "border") || snow_has(rel, "bump");
}

/* CliffRock's blend sheet only. Bump maps and any other border stay put. */
static int snowhill_cliff_border(const char *rel)
{
	if (!snow_has(rel, "paintedrockcliff"))
		return 0;
	if (!snow_has(rel, "border"))
		return 0;
	if (snow_has(rel, "bump"))
		return 0;
	return 1;
}

static Direct3DTexture8 *g_edge_tex[32];
static int g_nedge;
static int g_edge_loading;
static char g_border_slot[64];
static int g_border_on;

extern "C" void edmw_snowhill_border_begin(const char *name)
{
	g_border_on = 0;
	g_border_slot[0] = 0;
	if (!snowhill_cliff_border(name))
		return;
	lstrcpynA(g_border_slot, name, (int)sizeof g_border_slot);
	g_border_on = 1;
}

extern "C" void edmw_snowhill_border_end(void)
{
	g_border_on = 0;
	g_border_slot[0] = 0;
}

extern "C" void edmw_snowhill_edge_loading(int on)
{
	g_edge_loading = on ? 1 : 0;
}

static void edge_remember(Direct3DTexture8 *tex)
{
	int i;
	if (tex == nullptr)
		return;
	for (i = 0; i < g_nedge; i++)
	{
		if (g_edge_tex[i] == tex)
			return;
	}
	if (g_nedge >= 32)
		return;
	g_edge_tex[g_nedge++] = tex;
}

extern "C" int edmw_snowhill_match_on(void)
{
	return (g_snowhill_adjust && g_snowhill_match && g_snow_winter) ? 1 : 0;
}

extern "C" unsigned edmw_snowhill_epoch(void)
{
	return g_snow_map;
}

/* 1 ground color, 2 cliff color, 3 cliff border (the game's blend), 4 edge. */
extern "C" int edmw_snowhill_tex_role(void *p)
{
	Direct3DTexture8 *tex = static_cast<Direct3DTexture8 *>(p);
	const char *rel;
	int i;
	if (!edmw_snowhill_match_on() || tex == nullptr)
		return 0;
	for (i = 0; i < g_nedge; i++)
	{
		if (g_edge_tex[i] == tex)
			return 4;
	}
	for (i = 0; i < g_ncliff; i++)
	{
		if (g_cliff_tex[i] != tex)
			continue;
		if (snowhill_cliff_border(g_cliff_orig[i]))
			return 3;
		if (snowhill_is_border(g_cliff_orig[i]))
			return 0;
		return 2;
	}
	rel = tex->HdRel();
	if (snowhill_cliff_border(rel))
		return 3;
	if (rel != nullptr && strstr(rel, "snowground.dds") != nullptr)
		return 1;
	return 0;
}

/* Plains cliffs are GrasslandsCliff (//) and GrasslandsCliff2 (\\).
   Those match paintedrockcliff01 and paintedrockcliff02. */
static const char *snowhill_dest(const char *rel)
{
	if (!g_snowhill_plains)
		return "textures/snowground.dds";
	if (rel != nullptr && strstr(rel, "paintedrockcliff02") != nullptr)
		return "textures/grasslandscliff2.dds";
	return "textures/grasslandscliff.dds";
}

extern "C" void edmw_snowhill_diag(unsigned map, int winter, int snowdds,
	int seen, int matched, int retargeted,
	const char *n0, const char *n1, const char *n2,
	const char *n3, const char *n4);
extern "C" void edmw_snowhill_edge_log(unsigned map, int winter);
extern "C" void edmw_snowtree_reset_counts(void);

static void cliff_note(const char *rel)
{
	int i;
	if (rel == nullptr || strstr(rel, "paintedrockcliff") == nullptr)
		return;
	g_cliff_seen++;
	for (i = 0; i < 5; i++)
	{
		if (!g_cliff_names[i][0])
		{
			lstrcpynA(g_cliff_names[i], rel, 64);
			return;
		}
		if (lstrcmpA(g_cliff_names[i], rel) == 0)
			return;
	}
}

static void snowhill_diag_send(unsigned map, int winter)
{
	if (g_diag_sent || !map)
		return;
	g_diag_sent = 1;
	edmw_snowhill_diag(map, winter, g_snowdds, g_cliff_seen, g_cliff_match,
		g_cliff_retarget, g_cliff_names[0], g_cliff_names[1], g_cliff_names[2],
		g_cliff_names[3], g_cliff_names[4]);
	edmw_snowhill_edge_log(map, winter);
}

static void snowhill_restore(void)
{
	int i, n = 0;
	for (i = 0; i < g_ncliff; i++)
	{
		if (g_cliff_tex[i] == nullptr)
			continue;
		/* A preload tags the border before the map pointer exists.
		   Keep that pointer. Restoring its name would not put the
		   atlas back, and the next map reset would drop the tag. */
		if (snowhill_cliff_border(g_cliff_orig[i]))
		{
			if (n != i)
			{
				g_cliff_tex[n] = g_cliff_tex[i];
				lstrcpynA(g_cliff_orig[n], g_cliff_orig[i], (int)sizeof g_cliff_orig[0]);
			}
			n++;
			continue;
		}
		g_cliff_tex[i]->SetHdRel(g_cliff_orig[i]);
	}
	g_ncliff = n;
}

static void snowhill_remember(Direct3DTexture8 *tex, const char *orig)
{
	int i;
	if (!tex || !orig)
		return;
	for (i = 0; i < g_ncliff; i++)
	{
		if (g_cliff_tex[i] == tex)
			return;
	}
	if (g_ncliff >= 48)
		return;
	lstrcpynA(g_cliff_orig[g_ncliff], orig, (int)sizeof g_cliff_orig[0]);
	g_cliff_tex[g_ncliff++] = tex;
}

/* The 0x52049D slot is set for this unlock, hit or miss. Remember the
   pointer under the load name. Do not point the atlas at snowground. */
static void snowhill_border_tag(Direct3DTexture8 *tex)
{
	int n;
	if (!g_border_on || tex == nullptr || !g_border_slot[0])
		return;
	n = g_ncliff;
	snowhill_remember(tex, g_border_slot);
	if (g_ncliff == n)
		return;
	edmw_log_always("snowhill border tag %s\r\n", g_border_slot);
}

static void snowhill_retarget_live(void)
{
	int i;
	for (i = 0; i < g_nlive; i++)
	{
		Direct3DTexture8 *tex = g_live[i];
		const char *cur;
		if (tex == nullptr)
			continue;
		cur = tex->HdRel();
		if (cur == nullptr || strstr(cur, "paintedrockcliff") == nullptr)
			continue;
		if (g_snowhill_match && snowhill_is_border(cur))
			continue;
		cliff_note(cur);
		g_cliff_match++;
		g_cliff_retarget++;
		snowhill_remember(tex, cur);
		tex->SetHdRel(snowhill_dest(cur));
	}
}

static void snowhill_sync(void)
{
	unsigned map = edmw_live_map();
	if (map != g_snow_map)
	{
		if (g_snow_map && !g_diag_sent)
			snowhill_diag_send(g_snow_map, g_snow_winter);
		snowhill_restore();
		g_snow_map = map;
		g_snow_winter = 0;
		g_snow_checks = 0;
		g_snow_logged_tex = 0;
		g_diag_sent = 0;
		g_cliff_seen = 0;
		g_cliff_match = 0;
		g_cliff_retarget = 0;
		memset(g_cliff_names, 0, sizeof g_cliff_names);
		g_nedge = 0;
		edmw_snowtree_reset_counts();
		edmw_log_always("snowhill reset map=%08X\r\n", map);
	}
	/* Tiles can fill a moment after the map pointer. Keep reading the
	   terrain index after the swap is already on, so the scan log is
	   the painted map and not the empty grid. */
	if (!map || g_snow_checks >= 90)
		return;
	g_snow_checks++;
	if (edmw_map_is_winter())
	{
		if (!g_snow_winter)
		{
			g_snow_winter = 1;
			edmw_log_always("snowhill winter map=%08X checks=%d\r\n", map, g_snow_checks);
			snowhill_retarget_live();
		}
	}
	else if (!g_snow_winter && g_snow_checks == 90)
		edmw_log_always("snowhill not winter map=%08X\r\n", map);
	if (!g_diag_sent && g_snow_map && g_snow_checks >= 30)
		snowhill_diag_send(g_snow_map, g_snow_winter);
}

extern "C" int edmw_snowhill_is_winter(void)
{
	return g_snow_winter;
}

/* Set once a snowground sheet is bound while a map exists. The file
   itself is also loaded before 0x99EF20, and that preload does not count. */
static unsigned g_snow_on_map;

extern "C" void edmw_snowground_seen(void)
{
	unsigned map = edmw_live_map();
	if (map)
		g_snow_on_map = map;
}

extern "C" int edmw_snowground_on_map(unsigned map)
{
	return map != 0 && g_snow_on_map == map;
}

extern "C" void edmw_snowhill_tick(void)
{
	if (!g_snowhill_adjust)
		return;
	snowhill_sync();
}

static void snowhill_on_match(Direct3DTexture8 *tex, char *rel, int rel_cap)
{
	if (!g_snowhill_adjust)
		return;
	snowhill_sync();
	if (g_edge_loading && tex != nullptr)
		edge_remember(tex);
	if (rel != nullptr && strstr(rel, "snowground.dds") != nullptr &&
		!snow_has(rel, "border") && !snow_has(rel, "bump"))
	{
		edmw_snowground_seen();
		if (!g_snow_logged_tex)
		{
			g_snow_logged_tex = 1;
			edmw_log_always("snowhill saw snowground winter=%d map=%08X\r\n",
				g_snow_winter, g_snow_map);
		}
	}
	if (rel != nullptr)
		cliff_note(rel);
	/* Remember the CliffRock border so the draw can find it. Do not
	   retarget the name: the atlas alpha is the punch-through mask. */
	if (snowhill_cliff_border(rel))
	{
		snowhill_remember(tex, rel);
		return;
	}
	if (!g_snow_winter || rel == nullptr || strstr(rel, "paintedrockcliff") == nullptr)
		return;
	/* Keep every other border and the bump sheet. */
	if (g_snowhill_match && snowhill_is_border(rel))
		return;
	g_cliff_match++;
	g_cliff_retarget++;
	snowhill_remember(tex, rel);
	if (g_ncliff <= 4)
		edmw_log_always("snowhill remap %s -> %s map=%08X\r\n",
			rel, snowhill_dest(rel), g_snow_map);
	lstrcpynA(rel, snowhill_dest(rel), rel_cap);
}

bool edmw_hd_find(const unsigned char hash[8], char *rel, int rel_cap)
{
	lock_init();
	EnterCriticalSection(&g_lock);
	if (!g_index_loaded)
		load_index();
	int lo = 0, hi = g_nrecs;
	while (lo < hi)
	{
		int mid = lo + (hi - lo) / 2;
		int cmp = memcmp(g_recs[mid].hash, hash, 8);
		if (cmp < 0)
			lo = mid + 1;
		else if (cmp > 0)
			hi = mid;
		else
		{
			unsigned off = g_recs[mid].off;
			unsigned len = g_recs[mid].len;
			if ((int)len >= rel_cap)
				len = rel_cap - 1;
			memcpy(rel, g_blob + off, len);
			rel[len] = 0;
			if (edmw_edge_is_black_hd(rel))
			{
				rel[0] = 0;
				LeaveCriticalSection(&g_lock);
				return false;
			}
			LeaveCriticalSection(&g_lock);
			return true;
		}
	}
	LeaveCriticalSection(&g_lock);
	return false;
}

static D3DFORMAT fourcc_fmt(const unsigned char *p)
{
	if (memcmp(p, "DXT1", 4) == 0)
		return D3DFMT_DXT1;
	if (memcmp(p, "DXT3", 4) == 0)
		return D3DFMT_DXT3;
	if (memcmp(p, "DXT5", 4) == 0)
		return D3DFMT_DXT5;
	return D3DFMT_UNKNOWN;
}

static unsigned level_bytes(D3DFORMAT fmt, UINT w, UINT h)
{
	UINT bw = (w + 3) / 4;
	UINT bh = (h + 3) / 4;
	if (bw < 1)
		bw = 1;
	if (bh < 1)
		bh = 1;
	if (fmt == D3DFMT_DXT1)
		return bw * bh * 8;
	if (fmt == D3DFMT_DXT3 || fmt == D3DFMT_DXT5)
		return bw * bh * 16;
	return 0;
}

/* The shipped amb_xlog color files are static, not wood. The override is a
   4x (or 2x) Lanczos of the archive planks, encoded the same way as the
   other HD colors. Only those three names, color and normal. */
static int edmw_log_tex_name(const char *rel)
{
	const char *s = strrchr(rel, '/');
	if (s == nullptr)
		s = rel;
	else
		s++;
	if (strncmp(s, "amb_xlog", 8) != 0)
		return 0;
	if (s[8] < '1' || s[8] > '3')
		return 0;
	if (strcmp(s + 9, "_06t.dds") == 0 || strcmp(s + 9, "_06t_n.dds") == 0)
		return 1;
	return 0;
}

IDirect3DTexture9 *edmw_hd_load(IDirect3DDevice9 *dev, const char *rel)
{
	if (!dev || !rel || !rel[0] || !g_enabled)
		return nullptr;
	wchar_t path[MAX_PATH];
	wchar_t wrel[MAX_PATH];
	const char *base = strrchr(rel, '/');
	int use_fix = edmw_log_tex_fix() && edmw_log_tex_name(rel);
	if (base == nullptr)
		base = rel;
	else
		base++;
	lstrcpyW(path, g_root);
	if (use_fix)
		lstrcatW(path, g_which == 4 ? L"tools\\edmw_d3d8\\log_tex\\4\\" : L"tools\\edmw_d3d8\\log_tex\\2\\");
	else
		lstrcatW(path, g_which == 4 ? L"textures_hd\\" : L"textures_hd_2x\\");
	MultiByteToWideChar(CP_UTF8, 0, use_fix ? base : rel, -1, wrel, MAX_PATH);
	for (wchar_t *p = wrel; *p; p++)
		if (*p == L'/')
			*p = L'\\';
	lstrcatW(path, wrel);
	HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (file == INVALID_HANDLE_VALUE && use_fix)
	{
		lstrcpyW(path, g_root);
		lstrcatW(path, g_which == 4 ? L"textures_hd\\" : L"textures_hd_2x\\");
		MultiByteToWideChar(CP_UTF8, 0, rel, -1, wrel, MAX_PATH);
		for (wchar_t *p = wrel; *p; p++)
			if (*p == L'/')
				*p = L'\\';
		lstrcatW(path, wrel);
		file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
	}
	if (file == INVALID_HANDLE_VALUE)
	{
		g_fail++;
		return nullptr;
	}
	DWORD sz = GetFileSize(file, nullptr);
	unsigned char *buf = (unsigned char *)HeapAlloc(GetProcessHeap(), 0, sz);
	DWORD n = 0;
	BOOL rd = buf && sz > 128 && ReadFile(file, buf, sz, &n, nullptr);
	CloseHandle(file);
	if (!rd || n < 128 || memcmp(buf, "DDS ", 4) != 0)
	{
		if (buf)
			HeapFree(GetProcessHeap(), 0, buf);
		g_fail++;
		return nullptr;
	}
	UINT height = *(UINT *)(buf + 12);
	UINT width = *(UINT *)(buf + 16);
	UINT mips = *(UINT *)(buf + 28);
	D3DFORMAT fmt = fourcc_fmt(buf + 84);
	if (!mips)
		mips = 1;
	if (fmt == D3DFMT_UNKNOWN || width == 0 || height == 0 || width > 4096 || height > 4096)
	{
		HeapFree(GetProcessHeap(), 0, buf);
		g_fail++;
		return nullptr;
	}
	IDirect3DTexture9 *gpu = nullptr;
	IDirect3DTexture9 *sys = nullptr;
	HRESULT hr = dev->CreateTexture(width, height, mips, 0, fmt, D3DPOOL_DEFAULT, &gpu, nullptr);
	if (FAILED(hr))
		hr = dev->CreateTexture(width, height, 0, 0, fmt, D3DPOOL_DEFAULT, &gpu, nullptr);
	if (FAILED(hr) || !gpu)
	{
		HeapFree(GetProcessHeap(), 0, buf);
		g_fail++;
		if (g_fail < 8)
			edmw_log_always("hd gpu fail %s hr=%08X\r\n", rel, (unsigned)hr);
		return nullptr;
	}
	D3DSURFACE_DESC desc;
	gpu->GetLevelDesc(0, &desc);
	UINT levels = gpu->GetLevelCount();
	hr = dev->CreateTexture(desc.Width, desc.Height, levels, 0, desc.Format, D3DPOOL_SYSTEMMEM, &sys, nullptr);
	if (FAILED(hr) || !sys)
	{
		gpu->Release();
		HeapFree(GetProcessHeap(), 0, buf);
		g_fail++;
		return nullptr;
	}
	unsigned cursor = 128;
	UINT lw = desc.Width, lh = desc.Height;
	bool filled = true;
	for (UINT level = 0; level < levels; level++)
	{
		unsigned bytes = level_bytes(desc.Format, lw, lh);
		if (!bytes || cursor + bytes > n)
		{
			filled = false;
			break;
		}
		D3DLOCKED_RECT lr;
		if (FAILED(sys->LockRect(level, &lr, nullptr, 0)) || !lr.pBits)
		{
			filled = false;
			break;
		}
		unsigned row = bytes / ((lh + 3) / 4);
		unsigned rows = (lh + 3) / 4;
		if (rows < 1)
			rows = 1;
		if ((int)lr.Pitch == (int)row)
			memcpy(lr.pBits, buf + cursor, bytes);
		else
		{
			for (unsigned y = 0; y < rows; y++)
				memcpy((unsigned char *)lr.pBits + y * lr.Pitch, buf + cursor + y * row, row);
		}
		sys->UnlockRect(level);
		cursor += bytes;
		lw = lw > 1 ? lw / 2 : 1;
		lh = lh > 1 ? lh / 2 : 1;
	}
	if (!filled || FAILED(dev->UpdateTexture(sys, gpu)))
	{
		sys->Release();
		gpu->Release();
		HeapFree(GetProcessHeap(), 0, buf);
		g_fail++;
		return nullptr;
	}
	sys->Release();
	HeapFree(GetProcessHeap(), 0, buf);
	g_hits++;
	if (rel != nullptr && strstr(rel, "snowground.dds") != nullptr)
		g_snowdds = 1;
	if (g_hits <= 16)
		edmw_log_always("hd %s %ux%u\r\n", rel, width, height);
	return gpu;
}

void edmw_hd_track(Direct3DTexture8 *tex)
{
	lock_init();
	EnterCriticalSection(&g_lock);
	for (int i = 0; i < g_nlive; i++)
		if (g_live[i] == tex)
		{
			LeaveCriticalSection(&g_lock);
			return;
		}
	if (g_nlive < 4096)
		g_live[g_nlive++] = tex;
	LeaveCriticalSection(&g_lock);
}

void edmw_hd_untrack(Direct3DTexture8 *tex)
{
	if (!g_lock_ready)
		return;
	EnterCriticalSection(&g_lock);
	for (int i = 0; i < g_nlive; i++)
		if (g_live[i] == tex)
		{
			g_live[i] = g_live[g_nlive - 1];
			g_nlive--;
			break;
		}
	LeaveCriticalSection(&g_lock);
}

void edmw_hd_lose_default(void)
{
	if (!g_lock_ready)
		return;
	EnterCriticalSection(&g_lock);
	int n = g_nlive;
	Direct3DTexture8 *copy[4096];
	memcpy(copy, g_live, n * sizeof(copy[0]));
	LeaveCriticalSection(&g_lock);
	for (int i = 0; i < n; i++)
		copy[i]->DropHd(false);
	edmw_log_always("hd lose n=%d\r\n", n);
}

extern "C" void edmw_apply_msaa(IDirect3D9 *d3d, UINT adapter, D3DDEVTYPE type, D3DPRESENT_PARAMETERS *pp)
{
	int want = g_msaa;
	if (!d3d || !pp || (want != 2 && want != 4))
		return;
	if (pp->Flags & D3DPRESENTFLAG_LOCKABLE_BACKBUFFER)
	{
		pp->Flags &= ~D3DPRESENTFLAG_LOCKABLE_BACKBUFFER;
		edmw_log_always("msaa cleared lockable backbuffer\r\n");
	}
	int chosen = 0;
	for (int samples = want; samples >= 2; samples -= 2)
	{
		DWORD quality = 0;
		HRESULT hr = d3d->CheckDeviceMultiSampleType(adapter, type, pp->BackBufferFormat, pp->Windowed,
			(D3DMULTISAMPLE_TYPE)samples, &quality);
		if (FAILED(hr) || quality == 0)
			continue;
		if (pp->EnableAutoDepthStencil)
		{
			hr = d3d->CheckDeviceMultiSampleType(adapter, type, pp->AutoDepthStencilFormat, pp->Windowed,
				(D3DMULTISAMPLE_TYPE)samples, &quality);
			if (FAILED(hr) || quality == 0)
				continue;
		}
		chosen = samples;
		break;
	}
	if (!chosen)
	{
		edmw_log_always("msaa unsupported\r\n");
		return;
	}
	pp->MultiSampleType = (D3DMULTISAMPLE_TYPE)chosen;
	pp->MultiSampleQuality = 0;
	pp->SwapEffect = D3DSWAPEFFECT_DISCARD;
	edmw_log_always("msaa %d\r\n", chosen);
}

extern "C" void edmw_hd_tick_memory(void)
{
	if (!g_enabled)
		return;
	PROCESS_MEMORY_COUNTERS_EX info;
	memset(&info, 0, sizeof info);
	info.cb = sizeof info;
	if (!GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS *)&info, sizeof info))
		return;
	unsigned ws = (unsigned)(info.WorkingSetSize / (1024 * 1024));
	unsigned commit = (unsigned)(info.PrivateUsage / (1024 * 1024));
	if (ws > g_peak_ws || commit > g_peak_commit)
	{
		if (ws > g_peak_ws)
			g_peak_ws = ws;
		if (commit > g_peak_commit)
			g_peak_commit = commit;
		edmw_log_always("mem peak_ws=%uMB peak_commit=%uMB hd_hits=%u miss=%u fail=%u kept=%d\r\n",
			g_peak_ws, g_peak_commit, g_hits, g_miss, g_fail, g_nlive);
	}
}

static int lock_span(D3DFORMAT fmt, unsigned w, unsigned h, unsigned *row, unsigned *rows)
{
	*row = 0;
	*rows = 0;
	if (fmt == D3DFMT_DXT1)
	{
		*row = ((w + 3) / 4) * 8;
		*rows = (h + 3) / 4;
		return 1;
	}
	if (fmt == D3DFMT_DXT3 || fmt == D3DFMT_DXT5)
	{
		*row = ((w + 3) / 4) * 16;
		*rows = (h + 3) / 4;
		return 1;
	}
	if (fmt == D3DFMT_A8R8G8B8 || fmt == D3DFMT_X8R8G8B8)
	{
		*row = w * 4;
		*rows = h;
		return 1;
	}
	if (fmt == D3DFMT_R8G8B8)
	{
		*row = w * 3;
		*rows = h;
		return 1;
	}
	if (fmt == D3DFMT_R5G6B5 || fmt == D3DFMT_X1R5G5B5 || fmt == D3DFMT_A1R5G5B5 ||
		fmt == D3DFMT_A4R4G4B4 || fmt == D3DFMT_X4R4G4B4 || fmt == D3DFMT_V8U8 || fmt == D3DFMT_A8L8)
	{
		*row = w * 2;
		*rows = h;
		return 1;
	}
	if (fmt == D3DFMT_A8 || fmt == D3DFMT_L8 || fmt == D3DFMT_P8)
	{
		*row = w;
		*rows = h;
		return 1;
	}
	return 0;
}

static int hash_bits(const void *bits, int pitch, D3DFORMAT fmt, unsigned w, unsigned h, unsigned char digest[32], unsigned *nbytes)
{
	unsigned row = 0, rows = 0;
	if (!bits || !lock_span(fmt, w, h, &row, &rows))
		return 0;
	if (row < 1)
		row = 1;
	if (rows < 1)
		rows = 1;
	if (pitch < (int)row)
		return -1;
	if (pitch == (int)row)
		sha256((const unsigned char *)bits, (size_t)row * rows, digest);
	else
	{
		unsigned char *tight = (unsigned char *)HeapAlloc(GetProcessHeap(), 0, (size_t)row * rows);
		if (!tight)
			return 0;
		for (unsigned y = 0; y < rows; y++)
			memcpy(tight + y * row, (const unsigned char *)bits + (size_t)y * pitch, row);
		sha256(tight, (size_t)row * rows, digest);
		HeapFree(GetProcessHeap(), 0, tight);
	}
	if (nbytes)
		*nbytes = row * rows;
	return 1;
}

static unsigned char *copy_tight(const void *bits, int pitch, D3DFORMAT fmt, unsigned w, unsigned h, unsigned *nbytes)
{
	unsigned row = 0, rows = 0;
	if (!bits || !lock_span(fmt, w, h, &row, &rows))
		return nullptr;
	if (row < 1)
		row = 1;
	if (rows < 1)
		rows = 1;
	if (pitch < (int)row)
		return nullptr;
	unsigned n = row * rows;
	if (n < 16 || n > 4 * 1024 * 1024)
		return nullptr;
	unsigned char *tight = (unsigned char *)HeapAlloc(GetProcessHeap(), 0, n);
	if (!tight)
		return nullptr;
	for (unsigned y = 0; y < rows; y++)
		memcpy(tight + y * row, (const unsigned char *)bits + (size_t)y * pitch, row);
	*nbytes = n;
	return tight;
}

static void remember_first(const char *rel, const void *bits, int pitch, D3DFORMAT fmt, unsigned w, unsigned h)
{
	if (!rel || !rel[0] || g_nfirst >= 192)
		return;
	unsigned n = 0;
	unsigned char *copy = copy_tight(bits, pitch, fmt, w, h, &n);
	if (!copy)
		return;
	for (int i = 0; i < g_nfirst; i++)
		if (g_first[i].nbytes == n && lstrcmpA(g_first[i].rel, rel) == 0)
		{
			HeapFree(GetProcessHeap(), 0, copy);
			return;
		}
	lstrcpynA(g_first[g_nfirst].rel, rel, 260);
	g_first[g_nfirst].bytes = copy;
	g_first[g_nfirst].nbytes = n;
	g_first[g_nfirst].w = w;
	g_first[g_nfirst].h = h;
	g_first[g_nfirst].fmt = (unsigned)fmt;
	g_nfirst++;
}

static void miss_clear(Direct3DTexture8 *tex)
{
	for (int i = 0; i < g_nmiss; i++)
		if (g_miss_tex[i] == tex)
		{
			g_miss_tex[i] = g_miss_tex[g_nmiss - 1];
			g_miss_n[i] = g_miss_n[g_nmiss - 1];
			g_nmiss--;
			return;
		}
}

static Direct3DTexture8 *g_fresh_tex[1024];
static int g_nfresh = 0;

static void mark_fresh(Direct3DTexture8 *tex, int on)
{
	int found = -1;
	for (int i = 0; i < g_nfresh; i++)
		if (g_fresh_tex[i] == tex)
		{
			found = i;
			break;
		}
	if (on)
	{
		if (found < 0 && g_nfresh < 1024)
			g_fresh_tex[g_nfresh++] = tex;
	}
	else if (found >= 0)
	{
		g_fresh_tex[found] = g_fresh_tex[g_nfresh - 1];
		g_nfresh--;
	}
}

static int is_fresh(Direct3DTexture8 *tex)
{
	for (int i = 0; i < g_nfresh; i++)
		if (g_fresh_tex[i] == tex)
			return 1;
	return 0;
}

static Direct3DTexture8 *g_after = nullptr;
static int g_after_drop = 0;
static int g_after_load = 0;

void edmw_hd_detach(Direct3DTexture8 *tex)
{
	int i;
	if (tex == nullptr)
		return;
	miss_clear(tex);
	mark_fresh(tex, 0);
	i = 0;
	while (i < g_nrelock)
	{
		if (g_relock[i] == tex)
			g_relock[i] = g_relock[--g_nrelock];
		else
			i++;
	}
	if (g_after == tex)
	{
		g_after = nullptr;
		g_after_drop = 0;
		g_after_load = 0;
	}
}

static void queue_after(Direct3DTexture8 *tex, int drop, int load)
{
	g_after = tex;
	g_after_drop = drop;
	g_after_load = load;
}

static int miss_bump(Direct3DTexture8 *tex)
{
	for (int i = 0; i < g_nmiss; i++)
		if (g_miss_tex[i] == tex)
		{
			if (g_miss_n[i] < 255)
				g_miss_n[i]++;
			return g_miss_n[i];
		}
	if (g_nmiss >= 256)
		return 2;
	g_miss_tex[g_nmiss] = tex;
	g_miss_n[g_nmiss] = 1;
	g_nmiss++;
	return 1;
}

static FirstImg *find_first(const char *rel, unsigned nbytes)
{
	if (!rel || !rel[0])
		return nullptr;
	for (int i = 0; i < g_nfirst; i++)
		if (g_first[i].bytes && g_first[i].nbytes == nbytes && lstrcmpA(g_first[i].rel, rel) == 0)
			return &g_first[i];
	return nullptr;
}

static void dxt_color(unsigned c0, unsigned c1, int punch, unsigned char col[4][4])
{
	auto expand = [](unsigned c, unsigned char *o) {
		o[0] = (unsigned char)(((c >> 11) & 31) * 255 / 31);
		o[1] = (unsigned char)(((c >> 5) & 63) * 255 / 63);
		o[2] = (unsigned char)((c & 31) * 255 / 31);
		o[3] = 255;
	};
	expand(c0, col[0]);
	expand(c1, col[1]);
	if (c0 > c1 || !punch)
	{
		for (int i = 0; i < 3; i++)
		{
			col[2][i] = (unsigned char)((2 * col[0][i] + col[1][i]) / 3);
			col[3][i] = (unsigned char)((col[0][i] + 2 * col[1][i]) / 3);
		}
		col[2][3] = col[3][3] = 255;
	}
	else
	{
		for (int i = 0; i < 3; i++)
			col[2][i] = (unsigned char)((col[0][i] + col[1][i]) / 2);
		col[2][3] = 255;
		col[3][0] = col[3][1] = col[3][2] = col[3][3] = 0;
	}
}

static int decode_level(const unsigned char *src, D3DFORMAT fmt, unsigned w, unsigned h, unsigned char *rgba)
{
	if (fmt == D3DFMT_A8R8G8B8 || fmt == D3DFMT_X8R8G8B8)
	{
		for (unsigned i = 0; i < w * h; i++)
		{
			rgba[i * 4] = src[i * 4 + 2];
			rgba[i * 4 + 1] = src[i * 4 + 1];
			rgba[i * 4 + 2] = src[i * 4];
			rgba[i * 4 + 3] = fmt == D3DFMT_X8R8G8B8 ? 255 : src[i * 4 + 3];
		}
		return 1;
	}
	int dxt = fmt == D3DFMT_DXT1 || fmt == D3DFMT_DXT3 || fmt == D3DFMT_DXT5;
	if (!dxt)
		return 0;
	unsigned bw = (w + 3) / 4, bh = (h + 3) / 4;
	unsigned block = fmt == D3DFMT_DXT1 ? 8 : 16;
	for (unsigned by = 0; by < bh; by++)
	{
		for (unsigned bx = 0; bx < bw; bx++)
		{
			const unsigned char *blk = src + (by * bw + bx) * block;
			unsigned char col[4][4];
			const unsigned char *color = blk;
			unsigned long long abits = 0;
			unsigned char ap[8];
			if (fmt == D3DFMT_DXT3)
			{
				abits = 0;
				for (int i = 0; i < 8; i++)
					abits |= (unsigned long long)blk[i] << (8 * i);
				color = blk + 8;
			}
			else if (fmt == D3DFMT_DXT5)
			{
				ap[0] = blk[0];
				ap[1] = blk[1];
				abits = 0;
				for (int i = 0; i < 6; i++)
					abits |= (unsigned long long)blk[2 + i] << (8 * i);
				if (ap[0] > ap[1])
					for (int i = 1; i <= 6; i++)
						ap[i + 1] = (unsigned char)(((7 - i) * ap[0] + i * ap[1]) / 7);
				else
				{
					for (int i = 1; i <= 4; i++)
						ap[i + 1] = (unsigned char)(((5 - i) * ap[0] + i * ap[1]) / 5);
					ap[6] = 0;
					ap[7] = 255;
				}
				color = blk + 8;
			}
			unsigned c0 = color[0] | (color[1] << 8);
			unsigned c1 = color[2] | (color[3] << 8);
			unsigned idx = color[4] | (color[5] << 8) | (color[6] << 16) | (color[7] << 24);
			dxt_color(c0, c1, fmt == D3DFMT_DXT1, col);
			for (int py = 0; py < 4; py++)
			{
				for (int px = 0; px < 4; px++)
				{
					unsigned x = bx * 4 + px, y = by * 4 + py;
					if (x >= w || y >= h)
						continue;
					int pi = py * 4 + px;
					unsigned char *o = rgba + (y * w + x) * 4;
					unsigned ci = (idx >> (pi * 2)) & 3;
					o[0] = col[ci][0];
					o[1] = col[ci][1];
					o[2] = col[ci][2];
					if (fmt == D3DFMT_DXT3)
						o[3] = (unsigned char)(((abits >> (pi * 4)) & 15) * 17);
					else if (fmt == D3DFMT_DXT5)
						o[3] = ap[(abits >> (pi * 3)) & 7];
					else
						o[3] = col[ci][3];
				}
			}
		}
	}
	return 1;
}

/* Average of the opaque texels in the uploaded snowground image.
   0 until that image has been locked; never a stand-in color. */
extern "C" int edmw_snow_factor(unsigned *out)
{
	static int ready;
	static unsigned factor;
	int i;
	unsigned pixels, n, r, g, b;
	unsigned char *rgba;
	const FirstImg *img = nullptr;
	if (out == nullptr)
		return 0;
	if (ready)
	{
		*out = factor;
		return 1;
	}
	for (i = 0; i < g_nfirst; i++)
	{
		if (!g_first[i].bytes || !g_first[i].rel[0])
			continue;
		if (!snow_has(g_first[i].rel, "snowground.dds"))
			continue;
		if (snow_has(g_first[i].rel, "border") || snow_has(g_first[i].rel, "bump"))
			continue;
		img = &g_first[i];
		break;
	}
	if (img == nullptr || img->w == 0 || img->h == 0 || img->w > 2048 || img->h > 2048)
		return 0;
	pixels = img->w * img->h;
	rgba = (unsigned char *)HeapAlloc(GetProcessHeap(), 0, pixels * 4);
	if (rgba == nullptr)
		return 0;
	if (!decode_level(img->bytes, (D3DFORMAT)img->fmt, img->w, img->h, rgba))
	{
		HeapFree(GetProcessHeap(), 0, rgba);
		return 0;
	}
	n = 0;
	r = g = b = 0;
	for (i = 0; (unsigned)i < pixels; i += 16)
	{
		unsigned char *p = rgba + (unsigned)i * 4;
		if (p[3] < 128)
			continue;
		r += p[0];
		g += p[1];
		b += p[2];
		n++;
	}
	HeapFree(GetProcessHeap(), 0, rgba);
	if (n == 0)
		return 0;
	factor = 0xFF000000u | ((r / n) << 16) | ((g / n) << 8) | (b / n);
	ready = 1;
	*out = factor;
	return 1;
}

// Lit texels, or -1 if the image cannot be read.
static int lit_count(const unsigned char *src, D3DFORMAT fmt, unsigned w, unsigned h)
{
	unsigned pixels = w * h;
	if (!src || pixels == 0 || pixels > 1024 * 1024)
		return -1;
	unsigned char *rgba = (unsigned char *)HeapAlloc(GetProcessHeap(), 0, pixels * 4);
	if (!rgba || !decode_level(src, fmt, w, h, rgba))
	{
		if (rgba)
			HeapFree(GetProcessHeap(), 0, rgba);
		return -1;
	}
	unsigned lit = 0;
	for (unsigned i = 0; i < pixels; i++)
	{
		unsigned char *p = rgba + i * 4;
		if (p[0] >= 16 || p[1] >= 16 || p[2] >= 16)
			lit++;
	}
	HeapFree(GetProcessHeap(), 0, rgba);
	return (int)lit;
}

// 1 when the finished upload changes texels that already had a picture.
// Filling empty (near black or near white) texels is the engine's filter pad.
static int content_rewritten(const unsigned char *before, const unsigned char *after, D3DFORMAT fmt, unsigned w, unsigned h)
{
	unsigned pixels = w * h;
	if (pixels == 0 || pixels > 1024 * 1024)
		return 1;
	unsigned char *a = (unsigned char *)HeapAlloc(GetProcessHeap(), 0, pixels * 4);
	unsigned char *b = (unsigned char *)HeapAlloc(GetProcessHeap(), 0, pixels * 4);
	if (!a || !b || !decode_level(before, fmt, w, h, a) || !decode_level(after, fmt, w, h, b))
	{
		if (a)
			HeapFree(GetProcessHeap(), 0, a);
		if (b)
			HeapFree(GetProcessHeap(), 0, b);
		return 1;
	}
	unsigned content = 0, moved = 0;
	for (unsigned i = 0; i < pixels; i++)
	{
		unsigned char *pa = a + i * 4;
		unsigned char *pb = b + i * 4;
		int empty = (pa[0] < 16 && pa[1] < 16 && pa[2] < 16) || (pa[0] > 240 && pa[1] > 240 && pa[2] > 240);
		if (empty)
			continue;
		content++;
		int d = 0;
		for (int c = 0; c < 3; c++)
		{
			int dd = (int)pa[c] - (int)pb[c];
			if (dd < 0)
				dd = -dd;
			if (dd > d)
				d = dd;
		}
		if (d > 24)
			moved++;
	}
	HeapFree(GetProcessHeap(), 0, a);
	HeapFree(GetProcessHeap(), 0, b);
	if (content < 16)
		return 0;
	return moved * 20 > content;
}

extern "C" int edmw_menu_tex_fix(void);
extern "C" void edmw_tex_life_rec(const char *kind, void *d8, void *d9,
	unsigned w, unsigned h, unsigned fmt, unsigned pool, const char *rel,
	unsigned stage, unsigned stale);

static void life_hd(Direct3DTexture8 *tex)
{
	if (tex == nullptr)
		return;
	edmw_tex_life_rec("hd", tex, tex->GetProxyInterface(), tex->CreatedW(), tex->CreatedH(),
		tex->CreatedFmt(), tex->CreatedPool(), tex->HdRel(), 0, 0);
}

void Direct3DTexture8::NoteCreated(UINT width, UINT height, DWORD usage, D3DFORMAT format, UINT levels, DWORD pool)
{
	edmw_tex_life_rec("create", this, ProxyInterface, width, height,
		static_cast<unsigned>(format), pool, m_rel, 0, m_rel[0] ? 1u : 0u);
	if (edmw_menu_tex_fix())
	{
		/* The lookup returns this same wrapper when Direct3D reuses the
		   address. Drop the previous picture before the new pixels arrive.
		   The HD name is chosen later, from the upload. */
		edmw_hd_detach(this);
		DropHd(true);
		m_rel[0] = 0;
		m_hashed = false;
		memset(m_digest, 0, sizeof m_digest);
		m_forbid = false;
		m_lock = nullptr;
		m_lock_pitch = 0;
		m_w = 0;
		m_h = 0;
		m_levels = 1;
		m_usage = 0;
		m_pool = 0;
		m_fmt = D3DFMT_UNKNOWN;
	}
	m_w = width;
	m_h = height;
	m_levels = levels ? levels : 1;
	m_usage = usage;
	m_fmt = format;
	m_pool = pool;
	if (usage & (D3DUSAGE_RENDERTARGET | D3DUSAGE_DEPTHSTENCIL))
		m_forbid = true;
}

void Direct3DTexture8::InvalidateHd(void)
{
	if (!m_hd && !m_rel[0])
		return;
	DropHd(true);
	m_rel[0] = 0;
	m_hashed = true;
	mark_fresh(this, 0);
}

void Direct3DTexture8::NotePartial(void)
{
	if (m_forbid || !edmw_hd_enabled())
		return;
	if (!m_hd && !m_rel[0])
		return;
	// A sub-rectangle write is a new picture. The HD image matched the
	// previous full upload, which is how a fish sheet ended up on the
	// town center and how deep water covered the winter paint.
	DropHd(true);
	m_rel[0] = 0;
	m_hashed = true;
	mark_fresh(this, 0);
}

void Direct3DTexture8::NoteLock(D3DLOCKED_RECT *locked, DWORD flags)
{
	m_lock = nullptr;
	if (m_forbid || !locked || !locked->pBits)
		return;
	if (flags & D3DLOCK_READONLY)
	{
		m_forbid = true;
		DropHd(true);
		return;
	}
	if (m_hashed)
	{
		// The lock contents are not the finished image. Compare on unlock.
		if (g_nrelock < 256)
			g_relock[g_nrelock++] = this;
		m_lock = locked->pBits;
		m_lock_pitch = locked->Pitch;
		return;
	}
	m_lock = locked->pBits;
	m_lock_pitch = locked->Pitch;
}

static void log_bump_bytes(const char *rel, D3DFORMAT fmt, unsigned w, unsigned h, const void *bits, int pitch)
{
	const int is60 = static_cast<unsigned>(fmt) == 60;
	const int adv = rel != nullptr && strstr(rel, "advancedwater") != nullptr;
	if (!edmw_caller_log_on() || (!is60 && !adv))
		return;
	static int n = 0;
	if (n >= 16)
		return;
	n++;
	unsigned char b[16];
	memset(b, 0, sizeof b);
	if (bits != nullptr && pitch > 0)
		memcpy(b, bits, pitch < 16 ? static_cast<size_t>(pitch) : 16);
	edmw_log_always("bumpbytes rel=%s %ux%u fmt=%u pitch=%d %02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X\r\n",
		rel != nullptr && rel[0] ? rel : "-", w, h, static_cast<unsigned>(fmt), pitch,
		b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7],
		b[8], b[9], b[10], b[11], b[12], b[13], b[14], b[15]);
}

void Direct3DTexture8::NoteUnlock(void)
{
	if (g_edge_loading && m_lock != nullptr)
		edge_remember(this);
	if (m_lock != nullptr)
		snowhill_border_tag(this);
	if (!m_lock || m_forbid || !edmw_hd_enabled())
	{
		m_lock = nullptr;
		return;
	}
	const void *bits = m_lock;
	int pitch = m_lock_pitch;
	m_lock = nullptr;
	if (static_cast<unsigned>(m_fmt) == 60)
		log_bump_bytes(m_rel, m_fmt, m_w, m_h, bits, pitch);
	int relock = 0;
	for (int i = 0; i < g_nrelock; i++)
	{
		if (g_relock[i] != this)
			continue;
		g_relock[i] = g_relock[--g_nrelock];
		relock = 1;
		break;
	}
	unsigned char digest[32];
	unsigned nbytes = 0;
	if (relock)
	{
		int hashed = hash_bits(bits, pitch, m_fmt, m_w, m_h, digest, &nbytes);
		if (hashed != 1)
			return;
		if (memcmp(digest, m_digest, 8) == 0)
			return;
		char rel[260];
		// One system-memory texture is filled, copied, then filled again.
		// The new bytes are a different file, so the previous HD must not
		// follow them onto the next surface.
		if (edmw_hd_find(digest, rel, (int)sizeof rel))
		{
			snowhill_on_match(this, rel, (int)sizeof rel);
			miss_clear(this);
			lstrcpynA(m_rel, rel, (int)sizeof m_rel);
			life_hd(this);
			memcpy(m_digest, digest, 8);
			m_hashed = true;
			log_bump_bytes(m_rel, m_fmt, m_w, m_h, bits, pitch);
			edmw_remember_water2(this);
			remember_first(m_rel, bits, pitch, m_fmt, m_w, m_h);
			mark_fresh(this, 1);
			census_hit(m_rel, m_w, m_h);
			queue_after(this, 1, 1);
			return;
		}
		// Nothing is bound. One more fill might be a real file. After that
		// this is an animation, and hashing it every frame costs the match.
		if (!m_rel[0])
		{
			if (miss_bump(this) >= 2)
				m_forbid = true;
			memcpy(m_digest, digest, 8);
			mark_fresh(this, 0);
			return;
		}
		unsigned n = 0;
		unsigned char *second = copy_tight(bits, pitch, m_fmt, m_w, m_h, &n);
		FirstImg *first = second ? find_first(m_rel, n) : nullptr;
		// A discard lock comes back black, sometimes with a few sparkles.
		// That is not a new picture. Keep the HD image already matched.
		int la = second ? lit_count(second, m_fmt, m_w, m_h) : -1;
		int lb = (first && second) ? lit_count(first->bytes, first->fmt ? (D3DFORMAT)first->fmt : m_fmt, m_w, m_h) : -1;
		unsigned pixels = m_w * m_h;
		int discarded = la >= 0 && ((unsigned)la * 8 < pixels || (lb > 64 && la * 4 < lb));
		if (discarded)
		{
			if (second)
				HeapFree(GetProcessHeap(), 0, second);
			memcpy(m_digest, digest, 8);
			// The bytes no longer match the file. A later copy must not
			// keep painting this HD over the new picture.
			mark_fresh(this, 0);
			return;
		}
		int pad = first && second && !content_rewritten(first->bytes, second, m_fmt, m_w, m_h);
		if (pad)
		{
			if (second)
				HeapFree(GetProcessHeap(), 0, second);
			memcpy(m_digest, digest, 8);
			mark_fresh(this, 0);
			return;
		}
		if (second)
		{
			dump_image("drop", m_rel, second, n, m_w, m_h, (unsigned)m_fmt, digest);
			HeapFree(GetProcessHeap(), 0, second);
		}
		// A new frame or a recolor. The upscale would not match it.
		edmw_log_always("hd edit drop %s\r\n", m_rel);
		m_rel[0] = 0;
		memcpy(m_digest, digest, 8);
		m_hashed = true;
		m_forbid = true;
		mark_fresh(this, 0);
		queue_after(this, 1, 0);
		return;
	}
	miss_clear(this);
	nbytes = 0;
	int hashed = hash_bits(bits, pitch, m_fmt, m_w, m_h, digest, &nbytes);
	if (hashed == 0)
	{
		unsigned char one = bits ? *(const unsigned char *)bits : 0;
		sha256(&one, 1, digest);
		nbytes = 1;
	}
	else if (hashed < 0)
		return;
	m_hashed = true;
	memcpy(m_digest, digest, 8);
	char rel[260];
	if (!edmw_hd_find(digest, rel, (int)sizeof rel))
	{
		g_miss++;
		if (g_miss <= 8 && m_w >= 128)
			edmw_log_always("hd miss %ux%u fmt=%u\r\n", m_w, m_h, (unsigned)m_fmt);
		if (want_dump() && hashed == 1)
		{
			unsigned dn = 0;
			unsigned char *copy = copy_tight(bits, pitch, m_fmt, m_w, m_h, &dn);
			if (copy)
			{
				dump_image("miss", "", copy, dn, m_w, m_h, (unsigned)m_fmt, digest);
				HeapFree(GetProcessHeap(), 0, copy);
			}
		}
		mark_fresh(this, 0);
		return;
	}
	snowhill_on_match(this, rel, (int)sizeof rel);
	lstrcpynA(m_rel, rel, (int)sizeof m_rel);
	life_hd(this);
	log_bump_bytes(m_rel, m_fmt, m_w, m_h, bits, pitch);
	edmw_remember_water2(this);
	remember_first(m_rel, bits, pitch, m_fmt, m_w, m_h);
	mark_fresh(this, 1);
	census_hit(m_rel, m_w, m_h);
	queue_after(this, 0, 1);
}

void Direct3DTexture8::FlushAfterUnlock(void)
{
	if (g_after != this)
		return;
	int drop = g_after_drop;
	int load = g_after_load;
	g_after = nullptr;
	g_after_drop = 0;
	g_after_load = 0;
	if (drop)
		DropHd(true);
	if (load)
		TryLoad();
}

void Direct3DTexture8::TryLoad(void)
{
	if (m_forbid || !m_rel[0] || !edmw_hd_enabled() || !Device)
		return;
	if (m_hd)
		return;
	IDirect3DTexture9 *hd = edmw_hd_load(Device->GetProxyInterface(), m_rel);
	if (!hd)
		return;
	m_hd = hd;
	edmw_hd_track(this);
	if (edmw_caller_log_on() && (strstr(m_rel, "advancedwater") != nullptr || strstr(m_rel, "water2.dds") != nullptr))
	{
		static int nbind = 0;
		if (nbind < 16)
		{
			nbind++;
			D3DSURFACE_DESC sd = {};
			unsigned hw = 0, hh = 0, hf = 0;
			if (SUCCEEDED(m_hd->GetLevelDesc(0, &sd)))
			{
				hw = sd.Width;
				hh = sd.Height;
				hf = static_cast<unsigned>(sd.Format);
			}
			edmw_log_always("hd bind %s game=%ux%u fmt=%u hd=%ux%u fmt=%u\r\n",
				m_rel, m_w, m_h, static_cast<unsigned>(m_fmt), hw, hh, hf);
		}
	}
}

void Direct3DTexture8::DropHd(bool untrack)
{
	if (m_hd)
	{
		static int n = 0;
		if (n < 20)
		{
			n++;
			edmw_log_always("hd drop n=%d rel=%s %ux%u\r\n", n,
				m_rel[0] ? m_rel : "-", m_w, m_h);
		}
		m_hd->Release();
		m_hd = nullptr;
	}
	if (untrack)
		edmw_hd_untrack(this);
}

void Direct3DTexture8::Forbid(void)
{
	m_forbid = true;
	DropHd(true);
}

void Direct3DTexture8::AdoptMatch(Direct3DTexture8 *src)
{
	if (!src || m_forbid)
		return;
	if (m_w != src->m_w || m_h != src->m_h || m_fmt != src->m_fmt)
		return;
	D3DSURFACE_DESC desc;
	if (FAILED(ProxyInterface->GetLevelDesc(0, &desc)))
		return;
	if (desc.Pool == D3DPOOL_SYSTEMMEM)
		return;
	// Match the bytes being copied. A reused source keeps its old file name
	// after the game has painted over it (the winter ground is one of those).
	char found[260];
	unsigned char digest[32];
	const char *rel = nullptr;
	const unsigned char *dig = nullptr;
	// Only read a lock the game already holds. Taking our own lock here
	// was replacing the winter paint and the town center with empty bytes
	// on some launches. Copying the source's old file name was also wrong:
	// that name belongs to the previous image on a reused staging texture.
	const void *bits = src->m_lock;
	int pitch = src->m_lock_pitch;
	if (!bits)
	{
		// The copy already moved the source bytes. Keep an HD image only
		// when those bytes were still the indexed file. Otherwise the old
		// HD covers the winter paint, or the town center stays black.
		if (is_fresh(src) && src->m_rel[0] && !src->m_forbid)
		{
			if (m_rel[0] && lstrcmpA(m_rel, src->m_rel) == 0)
				return;
			DropHd(true);
			lstrcpynA(m_rel, src->m_rel, (int)sizeof m_rel);
			life_hd(this);
			edmw_remember_water2(this);
			memcpy(m_digest, src->m_digest, 8);
			m_hashed = true;
			mark_fresh(this, 1);
			return;
		}
		if (m_hd || m_rel[0])
		{
			DropHd(true);
			m_rel[0] = 0;
			m_hashed = true;
			mark_fresh(this, 0);
		}
		return;
	}
	if (!src->m_forbid)
	{
		unsigned nbytes = 0;
		if (hash_bits(bits, pitch, src->m_fmt, src->m_w, src->m_h, digest, &nbytes) == 1
			&& edmw_hd_find(digest, found, (int)sizeof found))
		{
			snowhill_on_match(this, found, (int)sizeof found);
			rel = found;
			dig = digest;
		}
	}
	if (!rel)
	{
		if (m_hd || m_rel[0])
		{
			DropHd(true);
			m_rel[0] = 0;
			m_hashed = true;
			mark_fresh(this, 0);
		}
		return;
	}
	if (m_rel[0] && lstrcmpA(m_rel, rel) == 0)
		return;
	DropHd(true);
	lstrcpynA(m_rel, rel, (int)sizeof m_rel);
	life_hd(this);
	edmw_remember_water2(this);
	memcpy(m_digest, dig, 8);
	m_hashed = true;
	mark_fresh(this, 1);
}

IDirect3DTexture9 *Direct3DTexture8::HdForBind(void)
{
	if (m_forbid || !edmw_hd_enabled())
		return nullptr;
	if (!m_hd && m_rel[0])
		TryLoad();
	return m_hd;
}

// Exclusive fullscreen drops the picture when focus leaves, and Alt+Tab cannot
// bring it back. A borderless window of the same size stays on the desktop.
static HWND g_border_hwnd = nullptr;
static UINT g_border_w = 0;
static UINT g_border_h = 0;
static int g_placing = 0;
static int g_border_placed = 0;

static void place_borderless(HWND hwnd)
{
	LONG style;
	LONG ex;
	HMONITOR mon;
	MONITORINFO mi;
	int x, y, w, h;
	if (!hwnd || g_placing)
		return;
	g_placing = 1;
	style = GetWindowLongW(hwnd, GWL_STYLE);
	style &= ~(WS_CAPTION | WS_THICKFRAME | WS_BORDER | WS_DLGFRAME | WS_MINIMIZE);
	style |= WS_POPUP | WS_VISIBLE | WS_CLIPSIBLINGS;
	SetWindowLongW(hwnd, GWL_STYLE, style);
	ex = GetWindowLongW(hwnd, GWL_EXSTYLE);
	ex &= ~(WS_EX_DLGMODALFRAME | WS_EX_WINDOWEDGE | WS_EX_CLIENTEDGE | WS_EX_STATICEDGE | WS_EX_TOPMOST | WS_EX_TOOLWINDOW);
	ex |= WS_EX_APPWINDOW;
	SetWindowLongW(hwnd, GWL_EXSTYLE, ex);
	mi.cbSize = sizeof(mi);
	mon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTOPRIMARY);
	x = 0;
	y = 0;
	w = (int)g_border_w;
	h = (int)g_border_h;
	if (GetMonitorInfoW(mon, &mi))
	{
		x = mi.rcMonitor.left;
		y = mi.rcMonitor.top;
		if (w <= 0)
			w = mi.rcMonitor.right - mi.rcMonitor.left;
		if (h <= 0)
			h = mi.rcMonitor.bottom - mi.rcMonitor.top;
	}
	if (IsIconic(hwnd))
		ShowWindow(hwnd, SW_RESTORE);
	SetWindowPos(hwnd, HWND_NOTOPMOST, x, y, w, h, SWP_FRAMECHANGED | SWP_SHOWWINDOW | SWP_NOOWNERZORDER);
	g_placing = 0;
}

static int g_win_master = 0;
static int g_win_modes = 0;
static int g_win_inject = 0;
static int g_win_borderless = 0;
static int g_win_parsec = 0;
static int g_win_adapter = 0;
static int g_win_checkfmt = 0;
static int g_win_devretry = 0;

extern "C" void edmw_set_window_fix(int on) { g_win_master = on ? 1 : 0; }
extern "C" void edmw_set_win_modes(int on) { g_win_modes = on ? 1 : 0; }
extern "C" void edmw_set_win_inject(int on) { g_win_inject = on ? 1 : 0; }
extern "C" void edmw_set_win_borderless(int on) { g_win_borderless = on ? 1 : 0; }
extern "C" void edmw_set_win_parsec(int on) { g_win_parsec = on ? 1 : 0; }
extern "C" void edmw_set_win_adapter(int on) { g_win_adapter = on ? 1 : 0; }
extern "C" void edmw_set_win_checkfmt(int on) { g_win_checkfmt = on ? 1 : 0; }
extern "C" void edmw_set_win_devretry(int on) { g_win_devretry = on ? 1 : 0; }

extern "C" int edmw_win_modes(void) { return g_win_master || g_win_modes; }
extern "C" int edmw_win_inject(void) { return g_win_master || g_win_inject; }
extern "C" int edmw_win_borderless(void) { return g_win_master || g_win_borderless; }
extern "C" int edmw_win_parsec(void) { return g_win_master || g_win_parsec; }
extern "C" int edmw_win_adapter(void) { return g_win_master || g_win_adapter; }
extern "C" int edmw_win_checkfmt(void) { return g_win_master || g_win_checkfmt; }
extern "C" int edmw_win_devretry(void) { return g_win_master || g_win_devretry; }

extern "C" void edmw_borderless(HWND focus, D3DPRESENT_PARAMETERS *pp)
{
	if (!edmw_win_borderless() || !pp || pp->Windowed)
		return;
	pp->Windowed = TRUE;
	pp->FullScreen_RefreshRateInHz = 0;
	g_border_w = pp->BackBufferWidth;
	g_border_h = pp->BackBufferHeight;
	g_border_hwnd = pp->hDeviceWindow ? pp->hDeviceWindow : focus;
	g_border_placed = 0;
	edmw_log_always("borderless %ux%u hwnd=%p\r\n", g_border_w, g_border_h, g_border_hwnd);
}

extern "C" void edmw_borderless_tick(void)
{
	if (!edmw_win_borderless() || !g_border_hwnd)
		return;
	if (!g_border_placed)
	{
		place_borderless(g_border_hwnd);
		g_border_placed = 1;
		return;
	}
	if (GetForegroundWindow() == g_border_hwnd && IsIconic(g_border_hwnd))
		ShowWindow(g_border_hwnd, SW_RESTORE);
}
