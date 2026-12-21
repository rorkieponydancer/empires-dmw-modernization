#include "edmw_log.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <wincrypt.h>
#include <stdio.h>
#include <stdarg.h>
#ifndef PROV_RSA_AES
#define PROV_RSA_AES 24
#endif
#ifndef CALG_SHA_256
#define CALG_SHA_256 0x800c
#endif

static int g_edmw_log_diag = 0;
static int g_edmw_vsync = 0;
static unsigned g_prof_merge_n = 0;
static unsigned g_prof_merge_us = 0;
static unsigned g_prof_draws = 0;
static unsigned g_prof_copies = 0;
static unsigned g_prof_vlocks = 0;
static unsigned g_prof_dstrip = 0;

void edmw_set_vsync(int mode)
{
	g_edmw_vsync = mode;
}

int edmw_vsync_mode(void)
{
	return g_edmw_vsync;
}

void edmw_prof_add_draw(void)
{
	g_prof_draws++;
}

void edmw_prof_add_copy(void)
{
	g_prof_copies++;
}

void edmw_prof_add_vlock(void)
{
	g_prof_vlocks++;
}

void edmw_prof_add_dstrip(void)
{
	g_prof_dstrip++;
}

void edmw_prof_add_merge(unsigned us)
{
	g_prof_merge_n++;
	g_prof_merge_us += us;
}

void edmw_prof_take(unsigned *merge_n, unsigned *merge_us, unsigned *draws, unsigned *copies, unsigned *vlocks, unsigned *dstrip)
{
	if (merge_n)
		*merge_n = g_prof_merge_n;
	if (merge_us)
		*merge_us = g_prof_merge_us;
	if (draws)
		*draws = g_prof_draws;
	if (copies)
		*copies = g_prof_copies;
	if (vlocks)
		*vlocks = g_prof_vlocks;
	if (dstrip)
		*dstrip = g_prof_dstrip;
	g_prof_merge_n = 0;
	g_prof_merge_us = 0;
	g_prof_draws = 0;
	g_prof_copies = 0;
	g_prof_vlocks = 0;
	g_prof_dstrip = 0;
}

void edmw_set_log_diag(int on)
{
	g_edmw_log_diag = on ? 1 : 0;
}

int edmw_log_diag_on(void)
{
	return g_edmw_log_diag;
}

static void edmw_write(const char *fmt, va_list ap)
{
	char buf[768];
	wchar_t path[MAX_PATH];
	HMODULE mod = nullptr;
	wchar_t *slash;
	HANDLE file;
	DWORD n = 0;
	int len;

	len = _vsnprintf(buf, sizeof buf - 1, fmt, ap);
	if (len < 0)
		len = (int)sizeof buf - 1;
	buf[len] = 0;

	if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
	                        reinterpret_cast<LPCWSTR>(&edmw_log_always), &mod))
		return;
	if (!GetModuleFileNameW(mod, path, MAX_PATH))
		return;
	slash = wcsrchr(path, L'\\');
	if (!slash)
		return;
	slash[1] = 0;
	lstrcatW(path, L"edmw_present.log");
	file = CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS,
	                   FILE_ATTRIBUTE_NORMAL | FILE_FLAG_WRITE_THROUGH, nullptr);
	if (file == INVALID_HANDLE_VALUE)
		return;
	WriteFile(file, buf, (DWORD)len, &n, nullptr);
	CloseHandle(file);
}

void edmw_log_always(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	edmw_write(fmt, ap);
	va_end(ap);
}

void edmw_logf(const char *fmt, ...)
{
	va_list ap;
	if (!g_edmw_log_diag)
		return;
	va_start(ap, fmt);
	edmw_write(fmt, ap);
	va_end(ap);
}

static HANDLE g_obj_file = INVALID_HANDLE_VALUE;
static int g_obj_on = 0;
static DWORD g_obj_dev_tick = 0;
static int g_obj_dev_set = 0;
static DWORD g_obj_rst_tick = 0;
static int g_obj_rst_set = 0;
static unsigned g_obj_tech = 0;

int edmw_objlog_on(void)
{
	return g_obj_on;
}

static void objlog_write(const char *s)
{
	DWORD n = 0;
	if (g_obj_file == INVALID_HANDLE_VALUE || s == nullptr)
		return;
	WriteFile(g_obj_file, s, (DWORD)lstrlenA(s), &n, nullptr);
	FlushFileBuffers(g_obj_file);
}

static int file_sha256(const wchar_t *path, char *out, int cap)
{
	HCRYPTPROV prov = 0;
	HCRYPTHASH hash = 0;
	HANDLE file;
	BYTE buf[8192];
	BYTE dig[32];
	DWORD n = 0;
	DWORD diglen = 32;
	int i;
	int ok = 0;
	int failed = 0;
	if (cap < 65)
		return 0;
	file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
	                   OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (file == INVALID_HANDLE_VALUE)
		return 0;
	if (!CryptAcquireContextW(&prov, nullptr, nullptr, PROV_RSA_AES, CRYPT_VERIFYCONTEXT))
	{
		CloseHandle(file);
		return 0;
	}
	if (!CryptCreateHash(prov, CALG_SHA_256, 0, 0, &hash))
	{
		CryptReleaseContext(prov, 0);
		CloseHandle(file);
		return 0;
	}
	while (ReadFile(file, buf, sizeof buf, &n, nullptr) && n != 0)
	{
		if (!CryptHashData(hash, buf, n, 0))
		{
			failed = 1;
			break;
		}
	}
	if (!failed && CryptGetHashParam(hash, HP_HASHVAL, dig, &diglen, 0) && diglen == 32)
	{
		for (i = 0; i < 32; i++)
			wsprintfA(out + i * 2, "%02X", dig[i]);
		out[64] = 0;
		ok = 1;
	}
	CryptDestroyHash(hash);
	CryptReleaseContext(prov, 0);
	CloseHandle(file);
	return ok;
}

static void objlog_prune(const wchar_t *dir)
{
	wchar_t pat[MAX_PATH];
	wchar_t names[128][80];
	int n = 0;
	int i, j;
	WIN32_FIND_DATAW fd;
	HANDLE find;
	lstrcpynW(pat, dir, MAX_PATH);
	lstrcatW(pat, L"\\obj-*.log");
	find = FindFirstFileW(pat, &fd);
	if (find == INVALID_HANDLE_VALUE)
		return;
	do
	{
		if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
			continue;
		if (n < 128)
			lstrcpynW(names[n], fd.cFileName, 80);
		n++;
	} while (FindNextFileW(find, &fd));
	FindClose(find);
	if (n > 128)
		n = 128;
	for (i = 0; i < n; i++)
	{
		for (j = i + 1; j < n; j++)
		{
			if (lstrcmpW(names[j], names[i]) < 0)
			{
				wchar_t tmp[80];
				lstrcpynW(tmp, names[i], 80);
				lstrcpynW(names[i], names[j], 80);
				lstrcpynW(names[j], tmp, 80);
			}
		}
	}
	while (n > 19)
	{
		wchar_t full[MAX_PATH];
		lstrcpynW(full, dir, MAX_PATH);
		lstrcatW(full, L"\\");
		lstrcatW(full, names[0]);
		DeleteFileW(full);
		for (i = 1; i < n; i++)
			lstrcpynW(names[i - 1], names[i], 80);
		n--;
	}
}

static void objlog_flags(const char *ini, char *out, int cap)
{
	int n = 0;
	out[0] = 0;
	if (ini == nullptr)
	{
		lstrcpynA(out, "unavailable", cap);
		return;
	}
	while (*ini && n < cap - 1)
	{
		const char *end = ini;
		int blank = 1;
		while (*end && *end != '\n' && *end != '\r')
			end++;
		if (end > ini && *ini != ';' && *ini != '[')
		{
			const char *p;
			for (p = ini; p < end; p++)
			{
				if (*p != ' ' && *p != '\t')
				{
					blank = 0;
					break;
				}
			}
			if (!blank)
			{
				if (n > 0 && n < cap - 1)
					out[n++] = ' ';
				while (ini < end && n < cap - 1)
					out[n++] = *ini++;
			}
		}
		ini = end;
		if (*ini == '\r')
			ini++;
		if (*ini == '\n')
			ini++;
	}
	out[n] = 0;
	if (n == 0)
		lstrcpynA(out, "unavailable", cap);
}

void edmw_objlog_mod(unsigned addr, char *out, int cap)
{
	MEMORY_BASIC_INFORMATION info;
	wchar_t path[MAX_PATH];
	wchar_t *slash;
	char name[64];
	if (out == nullptr || cap < 16)
		return;
	if (addr == 0 || VirtualQuery(reinterpret_cast<void *>(static_cast<uintptr_t>(addr)), &info, sizeof info) != sizeof info ||
	    info.AllocationBase == nullptr ||
	    !GetModuleFileNameW(static_cast<HMODULE>(info.AllocationBase), path, MAX_PATH))
	{
		lstrcpynA(out, "unavailable", cap);
		return;
	}
	slash = wcsrchr(path, L'\\');
	if (WideCharToMultiByte(CP_UTF8, 0, slash != nullptr ? slash + 1 : path, -1, name, (int)sizeof name, nullptr, nullptr) <= 0)
	{
		lstrcpynA(out, "unavailable", cap);
		return;
	}
	_snprintf(out, (size_t)cap, "%s+0x%X", name, addr - static_cast<unsigned>(reinterpret_cast<uintptr_t>(info.AllocationBase)));
	out[cap - 1] = 0;
}

void edmw_objlog_start(const char *ini_text)
{
	wchar_t dir[MAX_PATH];
	wchar_t path[MAX_PATH];
	wchar_t dllpath[MAX_PATH];
	wchar_t exepath[MAX_PATH];
	HMODULE mod = nullptr;
	SYSTEMTIME st;
	char flags[700];
	char dllhash[80];
	char exehash[80];
	char line[1200];
	wchar_t *slash;
	if (g_obj_on)
		return;
	if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
	                        reinterpret_cast<LPCWSTR>(&edmw_objlog_start), &mod) ||
	    !GetModuleFileNameW(mod, dllpath, MAX_PATH))
		return;
	lstrcpynW(dir, dllpath, MAX_PATH);
	slash = wcsrchr(dir, L'\\');
	if (slash == nullptr)
		return;
	slash[1] = 0;
	lstrcatW(dir, L"debug\\objlog");
	CreateDirectoryW(dir, nullptr);
	/* debug\ may not exist yet. Create both. */
	{
		wchar_t parent[MAX_PATH];
		lstrcpynW(parent, dllpath, MAX_PATH);
		slash = wcsrchr(parent, L'\\');
		if (slash != nullptr)
		{
			slash[1] = 0;
			lstrcatW(parent, L"debug");
			CreateDirectoryW(parent, nullptr);
			lstrcatW(parent, L"\\objlog");
			CreateDirectoryW(parent, nullptr);
			lstrcpynW(dir, parent, MAX_PATH);
		}
	}
	objlog_prune(dir);
	GetLocalTime(&st);
	_snwprintf(path, MAX_PATH, L"%s\\obj-%04u%02u%02u-%02u%02u%02u-%lu.log", dir,
	           st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, GetCurrentProcessId());
	path[MAX_PATH - 1] = 0;
	g_obj_file = CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
	                         CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (g_obj_file == INVALID_HANDLE_VALUE)
		return;
	g_obj_on = 1;
	objlog_flags(ini_text, flags, (int)sizeof flags);
	if (!file_sha256(dllpath, dllhash, (int)sizeof dllhash))
		lstrcpynA(dllhash, "unavailable", (int)sizeof dllhash);
	lstrcpynW(exepath, dllpath, MAX_PATH);
	slash = wcsrchr(exepath, L'\\');
	if (slash != nullptr)
	{
		slash[1] = 0;
		lstrcatW(exepath, L"Empires_DMW.exe");
	}
	if (slash == nullptr || !file_sha256(exepath, exehash, (int)sizeof exehash))
		lstrcpynA(exehash, "unavailable", (int)sizeof exehash);
	_snprintf(line, sizeof line,
	          "t=pre rst=pre start %04u-%02u-%02u %02u:%02u:%02u dll=%s exe=%s flags=%s\r\n",
	          st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond,
	          dllhash, exehash, flags);
	line[sizeof line - 1] = 0;
	objlog_write(line);
}

void edmw_objlog_mark_device(void)
{
	if (g_obj_dev_set)
		return;
	g_obj_dev_tick = GetTickCount();
	g_obj_dev_set = 1;
}

void edmw_objlog_mark_reset(void)
{
	g_obj_rst_tick = GetTickCount();
	g_obj_rst_set = 1;
}

void edmw_objlog_set_tech(unsigned tech)
{
	g_obj_tech = tech;
}

unsigned edmw_objlog_tech(void)
{
	return g_obj_tech;
}

void edmw_objlog_line(const char *fmt, ...)
{
	char body[640];
	char line[720];
	va_list ap;
	int len;
	DWORD now;
	if (!g_obj_on || fmt == nullptr)
		return;
	va_start(ap, fmt);
	len = _vsnprintf(body, sizeof body - 1, fmt, ap);
	va_end(ap);
	if (len < 0)
		len = (int)sizeof body - 1;
	body[len] = 0;
	now = GetTickCount();
	if (!g_obj_dev_set)
		_snprintf(line, sizeof line, "t=pre rst=pre %s", body);
	else if (!g_obj_rst_set)
		_snprintf(line, sizeof line, "t=%lu rst=pre %s", now - g_obj_dev_tick, body);
	else
		_snprintf(line, sizeof line, "t=%lu rst=%lu %s", now - g_obj_dev_tick, now - g_obj_rst_tick, body);
	line[sizeof line - 1] = 0;
	objlog_write(line);
}

static int obj_readable(unsigned a)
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

void edmw_objlog_vd(unsigned hr, unsigned passes, int have_passes, unsigned tech, unsigned ra)
{
	static int n = 0;
	static int oks = 0;
	static int fails = 0;
	char mod[96];
	char techs[16];
	char vt[16];
	char q[16];
	char ps[16];
	if (!g_obj_on)
		return;
	if (hr == 0)
	{
		if (oks >= 32)
			return;
		oks++;
	}
	else
	{
		if (fails >= 32)
			return;
		fails++;
	}
	n++;
	edmw_objlog_mod(ra, mod, (int)sizeof mod);
	if (tech == 0)
		lstrcpynA(techs, "none", (int)sizeof techs);
	else
		_snprintf(techs, sizeof techs, "%08X", tech);
	if (tech != 0 && obj_readable(tech))
	{
		_snprintf(vt, sizeof vt, "%08X",
		          *reinterpret_cast<volatile unsigned *>(static_cast<uintptr_t>(tech)));
		if (obj_readable(tech + 0xCu))
			_snprintf(q, sizeof q, "%08X",
			          *reinterpret_cast<volatile unsigned *>(static_cast<uintptr_t>(tech + 0xCu)));
		else
			lstrcpynA(q, "unavailable", (int)sizeof q);
	}
	else
	{
		lstrcpynA(vt, "unavailable", (int)sizeof vt);
		lstrcpynA(q, "unavailable", (int)sizeof q);
	}
	vt[sizeof vt - 1] = 0;
	q[sizeof q - 1] = 0;
	if (have_passes)
		_snprintf(ps, sizeof ps, "%u", passes);
	else
		lstrcpynA(ps, "unavailable", (int)sizeof ps);
	ps[sizeof ps - 1] = 0;
	edmw_objlog_line("vd n=%d hr=%08X passes=%s tech=%s vt=%s q=%s ra=%s\r\n",
	                 n, hr, ps, techs, vt, q, mod);
}

void edmw_objlog_reject(unsigned ra, unsigned prims, unsigned stride, const char *s0, unsigned vs, unsigned ps)
{
	static int n = 0;
	char mod[96];
	int objectish = (stride == 24);
	if (!g_obj_on || n >= 8)
		return;
	if (s0 != nullptr && s0[0] != 0)
	{
		if (strstr(s0, "water") != nullptr || strstr(s0, "caust") != nullptr)
			objectish = 0;
		else if (strstr(s0, "bld") != nullptr || strstr(s0, "men_") != nullptr || strstr(s0, "tree") != nullptr ||
		         strstr(s0, "palm") != nullptr || strstr(s0, "amb_") != nullptr || strstr(s0, "cav_") != nullptr ||
		         strstr(s0, "air_") != nullptr || strstr(s0, "nav_") != nullptr || strstr(s0, "gun_") != nullptr ||
		         strstr(s0, "sha_") != nullptr)
			objectish = 1;
	}
	if (!objectish)
		return;
	n++;
	edmw_objlog_mod(ra, mod, (int)sizeof mod);
	edmw_objlog_line("reject n=%d ra=%s prims=%u stride=%u vs=%08X ps=%08X s0=%s\r\n",
	                 n, mod, prims, stride, vs, ps, (s0 != nullptr && s0[0] != 0) ? s0 : "null");
}
