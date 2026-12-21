/* Shared verify code for the proxy and EDMWVerify.exe.
   One SHA-256. The code is the first 4 digest bytes, shown as 8 hex digits.
   Order:
     EDMW1\n
     for each file, sorted by lowercase backslash path:
       F\n  path\n  uint64-le size  file bytes
     I\n
     for each edmw_d3d.ini key=value, sorted, except the display allowlist:
       key=value\n
   Files: Empires_DMW.exe, Low-Level Engine.dll, DX8HRTnLDisplay.dll,
   Data\db gameplay tables, every Data\Random Map Scripts\*.rmv,
   Data\Models\res_snow*.cem, Data\Campaigns\*.ssa.
   Not hashed: textures, edmw_hd.idx, logs, saves, backup, the .orig DLL.
*/
#include <windows.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    uint32_t s[8];
    uint64_t bits;
    unsigned char buf[64];
    unsigned n;
} Sha256;

static uint32_t rotr(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }

static void sha_block(Sha256 *c, const unsigned char *p) {
    static const uint32_t k[64] = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
        0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
        0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
        0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
        0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
        0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
        0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
        0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
    uint32_t w[64], a, b, c0, d, e, f, g, h, t1, t2;
    int i;
    for (i = 0; i < 16; i++)
        w[i] = ((uint32_t)p[i * 4] << 24) | ((uint32_t)p[i * 4 + 1] << 16) |
               ((uint32_t)p[i * 4 + 2] << 8) | p[i * 4 + 3];
    for (i = 16; i < 64; i++) {
        uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    a = c->s[0]; b = c->s[1]; c0 = c->s[2]; d = c->s[3];
    e = c->s[4]; f = c->s[5]; g = c->s[6]; h = c->s[7];
    for (i = 0; i < 64; i++) {
        uint32_t S1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
        uint32_t ch = (e & f) ^ (~e & g);
        uint32_t S0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
        uint32_t maj = (a & b) ^ (a & c0) ^ (b & c0);
        t1 = h + S1 + ch + k[i] + w[i];
        t2 = S0 + maj;
        h = g; g = f; f = e; e = d + t1; d = c0; c0 = b; b = a; a = t1 + t2;
    }
    c->s[0] += a; c->s[1] += b; c->s[2] += c0; c->s[3] += d;
    c->s[4] += e; c->s[5] += f; c->s[6] += g; c->s[7] += h;
}

static void sha_init(Sha256 *c) {
    c->s[0] = 0x6a09e667; c->s[1] = 0xbb67ae85; c->s[2] = 0x3c6ef372; c->s[3] = 0xa54ff53a;
    c->s[4] = 0x510e527f; c->s[5] = 0x9b05688c; c->s[6] = 0x1f83d9ab; c->s[7] = 0x5be0cd19;
    c->bits = 0;
    c->n = 0;
}

static void sha_update(Sha256 *c, const void *data, unsigned len) {
    const unsigned char *p = (const unsigned char *)data;
    c->bits += (uint64_t)len * 8u;
    while (len) {
        unsigned take = 64u - c->n;
        if (take > len)
            take = len;
        memcpy(c->buf + c->n, p, take);
        c->n += take;
        p += take;
        len -= take;
        if (c->n == 64) {
            sha_block(c, c->buf);
            c->n = 0;
        }
    }
}

static void sha_final(Sha256 *c, unsigned char out[32]) {
    unsigned i;
    uint64_t bits = c->bits;
    c->buf[c->n++] = 0x80;
    if (c->n > 56) {
        while (c->n < 64)
            c->buf[c->n++] = 0;
        sha_block(c, c->buf);
        c->n = 0;
    }
    while (c->n < 56)
        c->buf[c->n++] = 0;
    for (i = 0; i < 8; i++)
        c->buf[63 - i] = (unsigned char)(bits >> (8 * i));
    sha_block(c, c->buf);
    for (i = 0; i < 8; i++) {
        out[i * 4] = (unsigned char)(c->s[i] >> 24);
        out[i * 4 + 1] = (unsigned char)(c->s[i] >> 16);
        out[i * 4 + 2] = (unsigned char)(c->s[i] >> 8);
        out[i * 4 + 3] = (unsigned char)c->s[i];
    }
}

int edmw_sha256_file(const wchar_t *path, unsigned char out[32]) {
    HANDLE file;
    unsigned char *buf;
    DWORD got;
    Sha256 c;
    file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                        FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE)
        return -1;
    buf = (unsigned char *)HeapAlloc(GetProcessHeap(), 0, 1024 * 1024);
    if (!buf) {
        CloseHandle(file);
        return -1;
    }
    sha_init(&c);
    for (;;) {
        if (!ReadFile(file, buf, 1024 * 1024, &got, NULL)) {
            HeapFree(GetProcessHeap(), 0, buf);
            CloseHandle(file);
            return -1;
        }
        if (!got)
            break;
        sha_update(&c, buf, got);
    }
    HeapFree(GetProcessHeap(), 0, buf);
    CloseHandle(file);
    sha_final(&c, out);
    return 0;
}

int edmw_verify_selftest(void) {
    Sha256 c;
    unsigned char out[32];
    static const unsigned char want[32] = {
        0xba, 0x78, 0x16, 0xbf, 0x8f, 0x01, 0xcf, 0xea, 0x41, 0x41, 0x40, 0xde, 0x5d, 0xae, 0x22, 0x23,
        0xb0, 0x03, 0x61, 0xa3, 0x96, 0x17, 0x7a, 0x9c, 0xb4, 0x10, 0xff, 0x61, 0xf2, 0x00, 0x15, 0xad};
    sha_init(&c);
    sha_update(&c, "abc", 3);
    sha_final(&c, out);
    return memcmp(out, want, 32) == 0;
}

static const char *k_db[] = {
    "Data\\db\\dbaiunittargeting.dat",
    "Data\\db\\dbanimals.dat",
    "Data\\db\\dbareaeffect.dat",
    "Data\\db\\dbcalamity.dat",
    "Data\\db\\dbcivspecai.dat",
    "Data\\db\\dbeffects.dat",
    "Data\\db\\dbevents.dat",
    "Data\\db\\dbfamily.dat",
    "Data\\db\\dbobjects.dat",
    "Data\\db\\dbphoenixcivtable.dat",
    "Data\\db\\dbpremadecivs.dat",
    "Data\\db\\dbrandommap.dat",
    "Data\\db\\dbspecialunittable.dat",
    "Data\\db\\dbtechtree.dat",
    "Data\\db\\dbterrain.dat",
    "Data\\db\\dbterraintype.dat",
    "Data\\db\\dbunitset.dat",
    "Data\\db\\dbupgrade.dat",
    "Data\\db\\dbweapontohit.dat",
    "Data\\db\\dbworld.dat",
};
static const char *k_root[] = {
    "Empires_DMW.exe",
    "Low-Level Engine.dll",
    "DX8HRTnLDisplay.dll",
};

#define VMAX 512
static char g_paths[VMAX][260];
static int g_npaths;

static void path_lower(char *s) {
    for (; *s; s++) {
        if (*s >= 'A' && *s <= 'Z')
            *s = (char)(*s - 'A' + 'a');
    }
}

static int path_add(const char *rel) {
    if (g_npaths >= VMAX || lstrlenA(rel) >= 260)
        return -1;
    lstrcpyA(g_paths[g_npaths], rel);
    path_lower(g_paths[g_npaths]);
    g_npaths++;
    return 0;
}

static int ends_with(const char *s, const char *suf) {
    int n = lstrlenA(s), m = lstrlenA(suf);
    if (n < m)
        return 0;
    return lstrcmpiA(s + n - m, suf) == 0;
}

static int walk_ext(wchar_t *dir, int dir_len, const char *rel, const char *ext) {
    wchar_t pattern[MAX_PATH];
    WIN32_FIND_DATAW fd;
    HANDLE find;
    if (dir_len + 2 >= MAX_PATH)
        return -1;
    lstrcpyW(pattern, dir);
    lstrcatW(pattern, L"*");
    find = FindFirstFileW(pattern, &fd);
    if (find == INVALID_HANDLE_VALUE)
        return 0;
    do {
        char name[260];
        char child[260];
        if (fd.cFileName[0] == L'.' &&
            (fd.cFileName[1] == 0 || (fd.cFileName[1] == L'.' && fd.cFileName[2] == 0)))
            continue;
        WideCharToMultiByte(CP_ACP, 0, fd.cFileName, -1, name, 260, NULL, NULL);
        if (lstrlenA(rel) + lstrlenA(name) + 2 >= 260)
            continue;
        lstrcpyA(child, rel);
        if (child[0])
            lstrcatA(child, "\\");
        lstrcatA(child, name);
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            wchar_t sub[MAX_PATH];
            int n;
            lstrcpyW(sub, dir);
            lstrcatW(sub, fd.cFileName);
            lstrcatW(sub, L"\\");
            n = lstrlenW(sub);
            if (walk_ext(sub, n, child, ext) != 0) {
                FindClose(find);
                return -1;
            }
        } else if (ends_with(name, ext)) {
            if (lstrcmpiA(ext, ".cem") == 0 &&
                CompareStringA(LOCALE_INVARIANT, NORM_IGNORECASE, name, 8, "res_snow", 8) != CSTR_EQUAL)
                continue;
            if (path_add(child) != 0) {
                FindClose(find);
                return -1;
            }
        }
    } while (FindNextFileW(find, &fd));
    FindClose(find);
    return 0;
}

static int cmp_path(const void *a, const void *b) {
    return lstrcmpA((const char *)a, (const char *)b);
}

static int hash_file(Sha256 *sha, const wchar_t *root, const char *rel) {
    wchar_t path[MAX_PATH];
    HANDLE file;
    LARGE_INTEGER sz;
    unsigned char *buf;
    DWORD got;
    uint64_t n;
    char hdr[300];
    int hl;
    lstrcpyW(path, root);
    if (MultiByteToWideChar(CP_ACP, 0, rel, -1, path + lstrlenW(path),
                            MAX_PATH - lstrlenW(path)) <= 0)
        return -1;
    file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                        FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE)
        return -1;
    if (!GetFileSizeEx(file, &sz)) {
        CloseHandle(file);
        return -1;
    }
    hl = wsprintfA(hdr, "F\n%s\n", rel);
    sha_update(sha, hdr, (unsigned)hl);
    n = (uint64_t)sz.QuadPart;
    sha_update(sha, &n, 8);
    buf = (unsigned char *)HeapAlloc(GetProcessHeap(), 0, 1024 * 1024);
    if (!buf) {
        CloseHandle(file);
        return -1;
    }
    for (;;) {
        if (!ReadFile(file, buf, 1024 * 1024, &got, NULL)) {
            HeapFree(GetProcessHeap(), 0, buf);
            CloseHandle(file);
            return -1;
        }
        if (got == 0)
            break;
        sha_update(sha, buf, got);
    }
    HeapFree(GetProcessHeap(), 0, buf);
    CloseHandle(file);
    return 0;
}

static const char *k_allow[] = {
    "hd", "hd_set", "menu_tex_fix", "log_tex_fix", "zoom_slider", "window_fix",
};

static int allowed_key(const char *key) {
    int i;
    for (i = 0; i < (int)(sizeof k_allow / sizeof k_allow[0]); i++) {
        if (lstrcmpA(key, k_allow[i]) == 0)
            return 1;
    }
    return 0;
}

#define IMAX 128

static int hash_ini2(Sha256 *sha, const wchar_t *root) {
    wchar_t path[MAX_PATH];
    HANDLE file;
    DWORD n, got;
    char *text, *p;
    char rows[IMAX][160];
    int nrow = 0, i;
    lstrcpyW(path, root);
    lstrcatW(path, L"edmw_d3d.ini");
    file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                        FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE)
        return -1;
    n = GetFileSize(file, NULL);
    if (n > 256 * 1024) {
        CloseHandle(file);
        return -1;
    }
    text = (char *)HeapAlloc(GetProcessHeap(), 0, n + 1);
    if (!text) {
        CloseHandle(file);
        return -1;
    }
    if (!ReadFile(file, text, n, &got, NULL)) {
        HeapFree(GetProcessHeap(), 0, text);
        CloseHandle(file);
        return -1;
    }
    CloseHandle(file);
    text[got] = 0;
    p = text;
    while (*p) {
        char *end = strchr(p, '\n');
        char *line = p;
        char *eq;
        char key[64], val[96], row[160];
        int k, v;
        if (!end)
            end = p + lstrlenA(p);
        while (line < end && (*line == ' ' || *line == '\t' || *line == '\r'))
            line++;
        if (line < end && *line != ';' && *line != '#' && *line != '[') {
            eq = line;
            while (eq < end && *eq != '=')
                eq++;
            if (eq > line && eq < end) {
                k = (int)(eq - line);
                while (k > 0 && (line[k - 1] == ' ' || line[k - 1] == '\t'))
                    k--;
                eq++;
                while (eq < end && (*eq == ' ' || *eq == '\t'))
                    eq++;
                v = (int)(end - eq);
                while (v > 0 && (eq[v - 1] == '\r' || eq[v - 1] == ' ' || eq[v - 1] == '\t'))
                    v--;
                if (k > 0 && k < 63 && v >= 0 && v < 95) {
                    memcpy(key, line, (size_t)k);
                    key[k] = 0;
                    memcpy(val, eq, (size_t)v);
                    val[v] = 0;
                    if (!allowed_key(key)) {
                        wsprintfA(row, "%s=%s", key, val);
                        for (i = 0; i < nrow; i++) {
                            char *e2 = strchr(rows[i], '=');
                            int kn = e2 ? (int)(e2 - rows[i]) : 0;
                            if (kn == k && memcmp(rows[i], key, (size_t)k) == 0) {
                                lstrcpynA(rows[i], row, 160);
                                break;
                            }
                        }
                        if (i == nrow && nrow < IMAX)
                            lstrcpynA(rows[nrow++], row, 160);
                    }
                }
            }
        }
        if (*end == 0)
            break;
        p = end + 1;
    }
    HeapFree(GetProcessHeap(), 0, text);
    qsort(rows, (size_t)nrow, 160, cmp_path);
    sha_update(sha, "I\n", 2);
    for (i = 0; i < nrow; i++) {
        sha_update(sha, rows[i], (unsigned)lstrlenA(rows[i]));
        sha_update(sha, "\n", 1);
    }
    return 0;
}

int edmw_verify_code(const wchar_t *root, unsigned *code_out) {
    Sha256 sha;
    unsigned char dig[32];
    wchar_t dir[MAX_PATH];
    int i, n;
    if (!root || !code_out)
        return -1;
    lstrcpyW(dir, root);
    n = lstrlenW(dir);
    if (n <= 0 || n + 2 >= MAX_PATH)
        return -1;
    if (dir[n - 1] != L'\\') {
        dir[n] = L'\\';
        dir[n + 1] = 0;
    }
    g_npaths = 0;
    for (i = 0; i < (int)(sizeof k_root / sizeof k_root[0]); i++) {
        if (path_add(k_root[i]) != 0)
            return -1;
    }
    for (i = 0; i < (int)(sizeof k_db / sizeof k_db[0]); i++) {
        if (path_add(k_db[i]) != 0)
            return -1;
    }
    {
        wchar_t sub[MAX_PATH];
        lstrcpyW(sub, dir);
        lstrcatW(sub, L"Data\\Random Map Scripts\\");
        if (walk_ext(sub, lstrlenW(sub), "Data\\Random Map Scripts", ".rmv") != 0)
            return -1;
        lstrcpyW(sub, dir);
        lstrcatW(sub, L"Data\\Models\\");
        if (walk_ext(sub, lstrlenW(sub), "Data\\Models", ".cem") != 0)
            return -1;
        lstrcpyW(sub, dir);
        lstrcatW(sub, L"Data\\Campaigns\\");
        if (walk_ext(sub, lstrlenW(sub), "Data\\Campaigns", ".ssa") != 0)
            return -1;
    }
    qsort(g_paths, (size_t)g_npaths, 260, cmp_path);
    sha_init(&sha);
    sha_update(&sha, "EDMW1\n", 6);
    for (i = 0; i < g_npaths; i++) {
        if (i > 0 && lstrcmpA(g_paths[i], g_paths[i - 1]) == 0)
            continue;
        if (hash_file(&sha, dir, g_paths[i]) != 0)
            return -1;
    }
    if (hash_ini2(&sha, dir) != 0)
        return -1;
    sha_final(&sha, dig);
    *code_out = (unsigned)dig[0] | ((unsigned)dig[1] << 8) |
                ((unsigned)dig[2] << 16) | ((unsigned)dig[3] << 24);
    return 0;
}

void edmw_verify_hex(unsigned code, char out[9]) {
    static const char *h = "0123456789ABCDEF";
    int i;
    for (i = 0; i < 4; i++) {
        unsigned b = (code >> (8 * i)) & 0xFFu;
        out[i * 2] = h[b >> 4];
        out[i * 2 + 1] = h[b & 15];
    }
    out[8] = 0;
}
