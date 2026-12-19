/*
 * quiddreQIT - Quiddre QIT command line toolkit
 * modules: unzip / clean / info
 * build: see build.bat (mingw gcc, static, single exe)
 */

#define _CRT_SECURE_NO_WARNINGS
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <wchar.h>
#include <ctype.h>

#define QIT_VER L"1.1.0"
#define MAXBUF 8192

/* ---------------- console ---------------- */

/*
 * 中文输出：优先用 WriteConsoleW 直写 Unicode。
 * 控制台（CMD / PowerShell）走这条路，不受代码页影响，
 * 只要字体带中文字形就能正常显示。
 * 输出被重定向到文件或管道时 WriteConsoleW 失败，
 * 自动退回到 UTF-8 字节写入，文件仍是 UTF-8。
 */
static HANDLE g_console = INVALID_HANDLE_VALUE;

/* 颜色默认关闭，控制台支持 VT 时打开；重定向后自动关 */
static const wchar_t *CL_OK = L"";
static const wchar_t *CL_ERR = L"";
static const wchar_t *CL_DIM = L"";
static const wchar_t *CL_OFF = L"";

static void colour_on(void)
{
    if (GetEnvironmentVariableW(L"QIT_NO_COLOR", NULL, 0)) return;
    CL_OK = L"\x1b[32m";
    CL_ERR = L"\x1b[31m";
    CL_DIM = L"\x1b[90m";
    CL_OFF = L"\x1b[0m";
}

static void colour_off(void)
{
    CL_OK = CL_ERR = CL_DIM = CL_OFF = L"";
}

static void outw(const wchar_t *fmt, ...)
{
    wchar_t buf[MAXBUF];
    char u8[MAXBUF * 3];
    va_list ap;
    int n;
    va_start(ap, fmt);
    _vsnwprintf(buf, MAXBUF - 1, fmt, ap);
    va_end(ap);
    buf[MAXBUF - 1] = 0;

    if (g_console != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        if (WriteConsoleW(g_console, buf, (DWORD)wcslen(buf), &written, NULL)) return;
        g_console = INVALID_HANDLE_VALUE;
    }

    n = WideCharToMultiByte(CP_UTF8, 0, buf, -1, u8, sizeof(u8), NULL, NULL);
    if (n > 1) fwrite(u8, 1, (size_t)n - 1, stdout);
    fflush(stdout);
}

/* 终端里的显示宽度：中日韩全角算 2 列，其余算 1 列 */
static int disp_w(const wchar_t *s)
{
    int w = 0;
    for (; *s; s++) {
        unsigned int c = (unsigned int)*s;
        if (c >= 0x1100 && (c <= 0x115F ||
                            (c >= 0x2E80 && c <= 0xA4CF) ||
                            (c >= 0xAC00 && c <= 0xD7A3) ||
                            (c >= 0xF900 && c <= 0xFAFF) ||
                            (c >= 0xFE30 && c <= 0xFE6F) ||
                            (c >= 0xFF00 && c <= 0xFF60) ||
                            (c >= 0xFFE0 && c <= 0xFFE6))) w += 2;
        else w += 1;
    }
    return w;
}

static void fmt_size(unsigned long long b, wchar_t *out, size_t cch)
{
    if (b >= 1073741824ULL) _snwprintf(out, cch, L"%.2f GB", (double)b / 1073741824.0);
    else if (b >= 1048576ULL) _snwprintf(out, cch, L"%.0f MB", (double)b / 1048576.0);
    else if (b >= 1024ULL) _snwprintf(out, cch, L"%.0f KB", (double)b / 1024.0);
    else _snwprintf(out, cch, L"%llu 字节", b);
    out[cch - 1] = 0;
}

/* ---------------- process helpers ---------------- */

/* run command, capture stdout+stderr into out (utf8 raw), return exit code */
static int run_cap(const wchar_t *cmd, char *out, DWORD cap)
{
    SECURITY_ATTRIBUTES sa;
    HANDLE rd = NULL, wr = NULL;
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    wchar_t *line;
    DWORD got = 0, total = 0;
    DWORD code = 0;
    int ok;

    if (out && cap) out[0] = 0;
    sa.nLength = sizeof(sa);
    sa.lpSecurityDescriptor = NULL;
    sa.bInheritHandle = TRUE;
    if (!CreatePipe(&rd, &wr, &sa, 0)) return -1;
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);

    ZeroMemory(&si, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = wr;
    si.hStdError = wr;
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    ZeroMemory(&pi, sizeof(pi));

    line = _wcsdup(cmd);
    ok = CreateProcessW(NULL, line, NULL, NULL, TRUE,
                        CREATE_NO_WINDOW, NULL, NULL, &si, &pi);
    free(line);
    CloseHandle(wr);
    if (!ok) {
        CloseHandle(rd);
        return -1;
    }
    for (;;) {
        char tmp[2048];
        if (!ReadFile(rd, tmp, sizeof(tmp), &got, NULL) || got == 0) break;
        if (out && total + got < cap) {
            memcpy(out + total, tmp, got);
            total += got;
            out[total] = 0;
        }
    }
    WaitForSingleObject(pi.hProcess, INFINITE);
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(rd);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return (int)code;
}

/* run command fully silent (output to nul), return exit code */
static int run_quiet(const wchar_t *cmd)
{
    return run_cap(cmd, NULL, 0);
}

/* ---------------- misc ---------------- */

static void trim_crlf(char *s)
{
    size_t n;
    if (!s) return;
    n = strlen(s);
    while (n && (s[n - 1] == '\r' || s[n - 1] == '\n' || s[n - 1] == ' ')) s[--n] = 0;
    while (*s == ' ' || *s == '\t') memmove(s, s + 1, strlen(s));
}

static int exists_w(const wchar_t *p)
{
    return GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES;
}

static void exe_dir(wchar_t *buf, DWORD cch)
{
    DWORD n = GetModuleFileNameW(NULL, buf, cch);
    wchar_t *p;
    if (!n) { buf[0] = 0; return; }
    p = wcsrchr(buf, L'\\');
    if (p) *p = 0;
}

static unsigned long long free_bytes(const wchar_t *drive)
{
    ULARGE_INTEGER a, b, c;
    if (!GetDiskFreeSpaceExW(drive, &a, &b, &c)) return 0;
    return a.QuadPart;
}

static int is_admin(void)
{
    HANDLE tok = NULL;
    TOKEN_ELEVATION el;
    DWORD sz = sizeof(el);
    int r = 0;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok)) return 0;
    if (GetTokenInformation(tok, TokenElevation, &el, sz, &sz)) r = el.TokenIsElevated ? 1 : 0;
    CloseHandle(tok);
    return r;
}

/* wide -> utf8, for anything we hand to adb */
static void w2u8(const wchar_t *src, char *dst, int cch)
{
    int n = WideCharToMultiByte(CP_UTF8, 0, src, -1, dst, cch, NULL, NULL);
    if (n <= 0 && cch > 0) dst[0] = 0;
}

/* ---------------- 7-zip ---------------- */

#define RES_TYPE L"BIN"
#define RES_NAME L"SEVENZA"

static int dump_resource(const wchar_t *resname, const wchar_t *dst)
{
    HRSRC hr;
    HGLOBAL hg;
    void *data;
    DWORD size;
    HANDLE f;
    DWORD wrote = 0;

    hr = FindResourceW(NULL, resname, RES_TYPE);
    if (!hr) return 0;
    hg = LoadResource(NULL, hr);
    if (!hg) return 0;
    data = LockResource(hg);
    size = SizeofResource(NULL, hr);
    if (!data || !size) return 0;
    f = CreateFileW(dst, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return 0;
    WriteFile(f, data, size, &wrote, NULL);
    CloseHandle(f);
    return wrote == size;
}

static int reg_7z(const wchar_t *value, wchar_t *out, DWORD cch)
{
    wchar_t dir[MAX_PATH * 2];
    DWORD sz = sizeof(dir);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\7-Zip", value,
                     RRF_RT_REG_SZ, NULL, dir, &sz) != ERROR_SUCCESS) return 0;
    _snwprintf(out, cch, L"%s\\7z.exe", dir);
    out[cch - 1] = 0;
    return exists_w(out);
}

/* find a usable 7z executable; returns 1 and fills path */
static int find_7z(wchar_t *path, DWORD cch)
{
    wchar_t dir[MAX_PATH * 2], tmp[MAX_PATH * 2];
    DWORD n;

    n = GetEnvironmentVariableW(L"QIT_7Z", tmp, MAX_PATH * 2);
    if (n && exists_w(tmp)) { wcsncpy(path, tmp, cch); return 1; }

    exe_dir(dir, MAX_PATH * 2);
    _snwprintf(path, cch, L"%s\\7za.exe", dir);
    path[cch - 1] = 0;
    if (exists_w(path)) return 1;
    _snwprintf(path, cch, L"%s\\7z.exe", dir);
    path[cch - 1] = 0;
    if (exists_w(path)) return 1;

    if (SearchPathW(NULL, L"7z.exe", NULL, cch, path, NULL)) return 1;
    if (SearchPathW(NULL, L"7za.exe", NULL, cch, path, NULL)) return 1;

    if (reg_7z(L"Path64", path, cch)) return 1;
    if (reg_7z(L"Path", path, cch)) return 1;

    if (exists_w(L"C:\\Program Files\\7-Zip\\7z.exe")) {
        wcsncpy(path, L"C:\\Program Files\\7-Zip\\7z.exe", cch); return 1;
    }
    if (exists_w(L"C:\\Program Files (x86)\\7-Zip\\7z.exe")) {
        wcsncpy(path, L"C:\\Program Files (x86)\\7-Zip\\7z.exe", cch); return 1;
    }

    /* last resort: embedded copy */
    n = GetEnvironmentVariableW(L"LOCALAPPDATA", tmp, MAX_PATH * 2);
    if (n) {
        wchar_t dir2[MAX_PATH * 2];
        _snwprintf(dir2, MAX_PATH * 2, L"%s\\Quiddre\\QIT", tmp);
        CreateDirectoryW(dir2, NULL);
        wcscat(dir2, L"\\7za.exe");
        if (!exists_w(dir2)) {
            if (!dump_resource(RES_NAME, dir2)) return 0;
            SetFileAttributesW(dir2, FILE_ATTRIBUTE_READONLY);
        }
        wcsncpy(path, dir2, cch);
        return 1;
    }
    return 0;
}

/*
 * 老 zip 的文件名编码嗅探。
 * Windows 自带压缩、WinRAR 的 zip、Linux 上打的中文包，常见情况是
 * 文件名用 GBK 存，且不置 UTF-8 标志位（通用标志 bit 11）。
 * 7-Zip 默认按 OEM/UTF-8 猜，就会变成乱码。
 * 这里读中央目录，只判断两件事：有没有非 ASCII 名字、有没有 UTF-8 标志。
 * 返回 1 表示按 GBK 解更稳。
 */
#define ZIP_CD_SIG   0x02014b50u
#define ZIP_EOCD_SIG 0x06054b50u

static unsigned int le32(const unsigned char *p)
{
    return (unsigned int)p[0] | ((unsigned int)p[1] << 8) |
           ((unsigned int)p[2] << 16) | ((unsigned int)p[3] << 24);
}
static unsigned int le16(const unsigned char *p)
{
    return (unsigned int)p[0] | ((unsigned int)p[1] << 8);
}

static int zip_legacy_names(const wchar_t *path)
{
    HANDLE f;
    LARGE_INTEGER size;
    unsigned char *tail = NULL, *cd = NULL;
    DWORD rd = 0;
    int legacy = 0;
    long long tail_len;

    f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                    OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return 0;
    if (!GetFileSizeEx(f, &size) || size.QuadPart < 22) { CloseHandle(f); return 0; }

    tail_len = size.QuadPart < 65557 + 22 ? size.QuadPart : 65557 + 22;
    tail = (unsigned char *)malloc((size_t)tail_len);
    if (!tail) { CloseHandle(f); return 0; }
    {
        LARGE_INTEGER off;
        off.QuadPart = size.QuadPart - tail_len;
        SetFilePointerEx(f, off, NULL, FILE_BEGIN);
        if (!ReadFile(f, tail, (DWORD)tail_len, &rd, NULL) || rd == 0) { free(tail); CloseHandle(f); return 0; }
    }
    {
        long long i, eocd = -1;
        unsigned int cd_size, cd_off, entries;
        for (i = (long long)rd - 22; i >= 0; i--) {
            if (le32(tail + i) == ZIP_EOCD_SIG) { eocd = i; break; }
        }
        if (eocd < 0) { free(tail); CloseHandle(f); return 0; }
        entries = le16(tail + eocd + 10);
        cd_size = le32(tail + eocd + 12);
        cd_off = le32(tail + eocd + 16);
        free(tail);
        tail = NULL;
        if (!entries || cd_off == 0xFFFFFFFFu || cd_size == 0 || cd_size > (16u << 20)) {
            CloseHandle(f);
            return 0;
        }
        cd = (unsigned char *)malloc(cd_size);
        if (!cd) { CloseHandle(f); return 0; }
        {
            LARGE_INTEGER off;
            off.QuadPart = (long long)cd_off;
            SetFilePointerEx(f, off, NULL, FILE_BEGIN);
            if (!ReadFile(f, cd, cd_size, &rd, NULL) || rd == 0) { free(cd); CloseHandle(f); return 0; }
        }
        {
            unsigned int p = 0, n;
            for (n = 0; n < entries && p + 46 <= rd; n++) {
                unsigned int flags, namelen, extralen, comlen, k;
                if (le32(cd + p) != ZIP_CD_SIG) break;
                flags = le16(cd + p + 8);
                namelen = le16(cd + p + 28);
                extralen = le16(cd + p + 30);
                comlen = le16(cd + p + 32);
                if (p + 46 + namelen > rd) break;
                if (!(flags & 0x0800)) {
                    for (k = 0; k < namelen; k++) {
                        if (cd[p + 46 + k] >= 0x80) { legacy = 1; break; }
                    }
                }
                if (legacy) break;
                p += 46 + namelen + extralen + comlen;
            }
        }
        free(cd);
    }
    CloseHandle(f);
    return legacy;
}

/* ---------------- unzip ---------------- */

static int is_zip_name(const wchar_t *p)
{
    size_t n = wcslen(p);
    size_t i;
    for (i = n; i > 0; i--) {
        wchar_t c = p[i - 1];
        if (c == L'.') return n - i == 3 &&
                             (p[i] == L'z' || p[i] == L'Z') &&
                             (p[i + 1] == L'i' || p[i + 1] == L'I') &&
                             (p[i + 2] == L'p' || p[i + 2] == L'P');
        if (c == L'\\' || c == L'/') break;
    }
    return 0;
}

static int cmd_unzip(int argc, wchar_t **argv)
{
    wchar_t zip[MAX_PATH * 2], cwd[MAX_PATH * 2];
    wchar_t seven[MAX_PATH * 2], cmd[MAX_PATH * 8];
    char listing[1024 * 512];
    long long total = 0;
    int files = 0, rc, started, gbk = 0;
    char *p;

    if (argc < 3) {
        outw(L"用法: quiddreQIT unzip <压缩包>\n");
        outw(L"      支持 zip / 7z / rar / tar / gz / iso 等 7-Zip 能处理的格式\n");
        return 2;
    }
    wcsncpy(zip, argv[2], MAX_PATH * 2);
    zip[MAX_PATH * 2 - 1] = 0;
    if (zip[0] == L'"') {
        size_t l = wcslen(zip);
        if (l && zip[l - 1] == L'"') { memmove(zip, zip + 1, (l - 2) * sizeof(wchar_t)); zip[l - 2] = 0; }
    }
    if (!exists_w(zip)) {
        outw(L"%s找不到文件%s: %s\n", CL_ERR, CL_OFF, zip);
        return 1;
    }
    if (!find_7z(seven, MAX_PATH * 2)) {
        outw(L"%s未找到 7-Zip 内核%s，且内嵌副本释放失败\n", CL_ERR, CL_OFF);
        return 1;
    }
    GetCurrentDirectoryW(MAX_PATH * 2, cwd);

    if (is_zip_name(zip) && zip_legacy_names(zip)) gbk = 1;

    /* header pass: file count + unpacked size */
    listing[0] = 0;
    _snwprintf(cmd, MAX_PATH * 8, L"\"%s\" l -slt %s\"%s\"", seven, gbk ? L"-mcp=936 " : L"", zip);
    run_cap(cmd, listing, sizeof(listing));
    if (listing[0]) {
        int inlist = 0, have = 0, isdir = 0;
        long long csize = 0;
        p = strtok(listing, "\n");
        while (p) {
            trim_crlf(p);
            if (!inlist) {
                if (strncmp(p, "----------", 10) == 0) inlist = 1;
            } else if (strncmp(p, "Path = ", 7) == 0) {
                if (have && !isdir) { files++; total += csize; }
                have = 1;
                isdir = 0;
                csize = 0;
            } else if (strncmp(p, "Size = ", 7) == 0) {
                csize = _strtoi64(p + 7, NULL, 10);
            } else if (strncmp(p, "Attributes = ", 13) == 0) {
                if (p[13] == 'D') isdir = 1;
            }
            p = strtok(NULL, "\n");
        }
        if (have && !isdir) { files++; total += csize; }
    }

    _snwprintf(cmd, MAX_PATH * 8, L"\"%s\" x %s\"%s\" -y -o\"%s\" -bso0 -bsp0",
               seven, gbk ? L"-mcp=936 " : L"", zip, cwd);
    started = GetTickCount();
    rc = run_quiet(cmd);
    if (rc != 0) {
        outw(L"%s解压失败%s (7z code %d)\n", CL_ERR, CL_OFF, rc);
        return 1;
    }
    outw(L"%sok%s  %s  ->  %s\n", CL_OK, CL_OFF, PathFindFileNameW(zip), cwd);
    if (gbk) outw(L"    %s文件名按 GBK 解码%s\n", CL_DIM, CL_OFF);
    if (total >= 1048576)
        outw(L"    %d 个文件  %.1f MB  %.1f 秒\n", files, (double)total / 1048576.0,
             (GetTickCount() - started) / 1000.0);
    else if (total >= 1024)
        outw(L"    %d 个文件  %.0f KB  %.1f 秒\n", files, (double)total / 1024.0,
             (GetTickCount() - started) / 1000.0);
    else
        outw(L"    %d 个文件  %lld 字节  %.1f 秒\n", files, total,
             (GetTickCount() - started) / 1000.0);
    return 0;
}

/* ---------------- clean ---------------- */

static unsigned long long g_files = 0, g_bytes = 0;
static int g_dry = 0;

static void del_tree(const wchar_t *dir)
{
    wchar_t pat[MAX_PATH * 2];
    WIN32_FIND_DATAW fd;
    HANDLE h;

    if (!exists_w(dir)) return;
    _snwprintf(pat, MAX_PATH * 2, L"%s\\*", dir);
    pat[MAX_PATH * 2 - 1] = 0;
    h = FindFirstFileW(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        wchar_t full[MAX_PATH * 2];
        if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
        _snwprintf(full, MAX_PATH * 2, L"%s\\%s", dir, fd.cFileName);
        full[MAX_PATH * 2 - 1] = 0;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
                del_tree(full);
                RemoveDirectoryW(full);
            }
        } else {
            DWORD attr = fd.dwFileAttributes;
            if (g_dry) {
                g_files++;
                g_bytes += ((unsigned long long)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
                continue;
            }
            if (attr & FILE_ATTRIBUTE_READONLY) SetFileAttributesW(full, FILE_ATTRIBUTE_NORMAL);
            if (DeleteFileW(full)) {
                g_files++;
                g_bytes += ((unsigned long long)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
            }
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

static void del_pattern(const wchar_t *dir, const wchar_t *mask)
{
    wchar_t pat[MAX_PATH * 2];
    WIN32_FIND_DATAW fd;
    HANDLE h;
    if (!exists_w(dir)) return;
    _snwprintf(pat, MAX_PATH * 2, L"%s\\%s", dir, mask);
    pat[MAX_PATH * 2 - 1] = 0;
    h = FindFirstFileW(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        wchar_t full[MAX_PATH * 2];
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        _snwprintf(full, MAX_PATH * 2, L"%s\\%s", dir, fd.cFileName);
        full[MAX_PATH * 2 - 1] = 0;
        if (g_dry) {
            g_files++;
            g_bytes += ((unsigned long long)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
            continue;
        }
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_READONLY) SetFileAttributesW(full, FILE_ATTRIBUTE_NORMAL);
        if (DeleteFileW(full)) {
            g_files++;
            g_bytes += ((unsigned long long)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

static void del_one(const wchar_t *file)
{
    WIN32_FILE_ATTRIBUTE_DATA ad;
    unsigned long long sz;
    if (!GetFileAttributesExW(file, GetFileExInfoStandard, &ad)) return;
    if (ad.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) return;
    sz = ((unsigned long long)ad.nFileSizeHigh << 32) | ad.nFileSizeLow;
    if (g_dry) { g_files++; g_bytes += sz; return; }
    if (ad.dwFileAttributes & FILE_ATTRIBUTE_READONLY) SetFileAttributesW(file, FILE_ATTRIBUTE_NORMAL);
    if (DeleteFileW(file)) { g_files++; g_bytes += sz; }
}

/* 逐个 profile 子目录清缓存 */
static void clean_profiles(const wchar_t *root, const wchar_t *const *subs, int nsubs)
{
    wchar_t pat[MAX_PATH * 2];
    WIN32_FIND_DATAW fd;
    HANDLE h;
    int i;
    if (!exists_w(root)) return;
    _snwprintf(pat, MAX_PATH * 2, L"%s\\*", root);
    pat[MAX_PATH * 2 - 1] = 0;
    h = FindFirstFileW(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
        if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
        for (i = 0; i < nsubs; i++) {
            wchar_t d[MAX_PATH * 2];
            _snwprintf(d, MAX_PATH * 2, L"%s\\%s\\%s", root, fd.cFileName, subs[i]);
            d[MAX_PATH * 2 - 1] = 0;
            del_tree(d);
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

typedef struct { wchar_t name[32]; unsigned long long files, bytes; int counted; } Row;
static Row g_rows[16];
static int g_rowc = 0;
static unsigned long long g_tot_files = 0, g_tot_bytes = 0;

static void row_begin(void)
{
    g_files = 0;
    g_bytes = 0;
}

static void row_end(const wchar_t *name)
{
    if (g_rowc < 16) {
        Row *r = &g_rows[g_rowc];
        if (!g_files && !g_bytes) return;
        wcsncpy(r->name, name, 31);
        r->name[31] = 0;
        r->files = g_files;
        r->bytes = g_bytes;
        r->counted = 1;
        g_tot_files += g_files;
        g_tot_bytes += g_bytes;
        g_rowc++;
    }
}

static void row_print_all(void)
{
    int i;
    for (i = 0; i < g_rowc; i++) {
        wchar_t sz[32];
        int pad;
        fmt_size(g_rows[i].bytes, sz, 32);
        pad = 16 - disp_w(g_rows[i].name);
        outw(L"    %s%s%s", CL_DIM, g_rows[i].name, CL_OFF);
        while (pad-- > 0) outw(L" ");
        outw(L"%s\n", sz);
    }
}

static int cmd_clean(int argc, wchar_t **argv)
{
    wchar_t self[MAX_PATH * 2], params[64];
    unsigned long long before, after, delta;
    wchar_t tmp[MAX_PATH * 2], d[MAX_PATH * 2];
    int i, deep = 0;
    const wchar_t *fixed[] = {
        L"C:\\Windows\\Temp",
        L"C:\\Windows\\Prefetch",
        L"C:\\Windows\\SoftwareDistribution\\Download",
        L"C:\\Windows\\Minidump",
        L"C:\\Windows\\LiveKernelReports",
        L"C:\\Windows\\Panther",
        L"C:\\Windows\\Logs"
    };
    const wchar_t *chrome_subs[] = {
        L"Cache", L"Code Cache", L"GPUCache",
        L"Service Worker\\CacheStorage", L"Service Worker\\ScriptCache"
    };
    const wchar_t *edge_subs[] = {
        L"Cache", L"Code Cache", L"GPUCache",
        L"Service Worker\\CacheStorage", L"Service Worker\\ScriptCache"
    };

    for (i = 2; i < argc; i++) {
        if (!_wcsicmp(argv[i], L"--dry")) g_dry = 1;
        if (!_wcsicmp(argv[i], L"--deep")) deep = 1;
    }

    if (!g_dry && !is_admin() && !GetEnvironmentVariableW(L"QIT_NO_ELEVATE", NULL, 0)) {
        SHELLEXECUTEINFOW sei;
        ZeroMemory(&sei, sizeof(sei));
        sei.cbSize = sizeof(sei);
        sei.fMask = SEE_MASK_NOCLOSEPROCESS;
        sei.lpVerb = L"runas";
        GetModuleFileNameW(NULL, self, MAX_PATH * 2);
        sei.lpFile = self;
        wcscpy(params, deep ? L"clean --deep" : L"clean");
        sei.lpParameters = params;
        sei.nShow = SW_SHOWNORMAL;
        if (!ShellExecuteExW(&sei)) {
            outw(L"%s清理需要管理员权限，提权被取消%s\n", CL_ERR, CL_OFF);
            return 5;
        }
        WaitForSingleObject(sei.hProcess, INFINITE);
        CloseHandle(sei.hProcess);
        return 0;
    }

    before = free_bytes(L"C:\\");

    /* 1 系统与用户临时文件 */
    row_begin();
    for (i = 0; i < (int)(sizeof(fixed) / sizeof(fixed[0])); i++)
        del_tree(fixed[i]);
    if (GetEnvironmentVariableW(L"TEMP", tmp, MAX_PATH * 2)) del_tree(tmp);
    if (GetEnvironmentVariableW(L"LOCALAPPDATA", tmp, MAX_PATH * 2)) {
        _snwprintf(d, MAX_PATH * 2, L"%s\\Temp", tmp); d[MAX_PATH * 2 - 1] = 0; del_tree(d);
        _snwprintf(d, MAX_PATH * 2, L"%s\\CrashDumps", tmp); d[MAX_PATH * 2 - 1] = 0; del_tree(d);
        _snwprintf(d, MAX_PATH * 2, L"%s\\D3DSCache", tmp); d[MAX_PATH * 2 - 1] = 0; del_tree(d);
        _snwprintf(d, MAX_PATH * 2, L"%s\\Microsoft\\Windows\\INetCache", tmp); d[MAX_PATH * 2 - 1] = 0; del_tree(d);
    }
    row_end(L"系统与临时");

    /* 2 缩略图与图标缓存 */
    row_begin();
    if (GetEnvironmentVariableW(L"LOCALAPPDATA", tmp, MAX_PATH * 2)) {
        _snwprintf(d, MAX_PATH * 2, L"%s\\Microsoft\\Windows\\Explorer", tmp); d[MAX_PATH * 2 - 1] = 0;
        del_pattern(d, L"thumbcache_*.db");
        del_pattern(d, L"iconcache_*.db");
    }
    row_end(L"缩略图缓存");

    /* 3 错误报告与日志 */
    row_begin();
    if (GetEnvironmentVariableW(L"ProgramData", tmp, MAX_PATH * 2)) {
        _snwprintf(d, MAX_PATH * 2, L"%s\\Microsoft\\Windows\\WER", tmp); d[MAX_PATH * 2 - 1] = 0; del_tree(d);
    }
    del_one(L"C:\\Windows\\MEMORY.DMP");
    del_pattern(L"C:\\Windows", L"*.dmp");
    row_end(L"错误报告");

    /* 4 浏览器缓存 */
    row_begin();
    if (GetEnvironmentVariableW(L"LOCALAPPDATA", tmp, MAX_PATH * 2)) {
        _snwprintf(d, MAX_PATH * 2, L"%s\\Google\\Chrome\\User Data", tmp); d[MAX_PATH * 2 - 1] = 0;
        clean_profiles(d, chrome_subs, 5);
        _snwprintf(d, MAX_PATH * 2, L"%s\\Microsoft\\Edge\\User Data", tmp); d[MAX_PATH * 2 - 1] = 0;
        clean_profiles(d, edge_subs, 5);
        _snwprintf(d, MAX_PATH * 2, L"%s\\Mozilla\\Firefox\\Profiles", tmp); d[MAX_PATH * 2 - 1] = 0;
        clean_profiles(d, (const wchar_t *const[]){ L"cache2", L"startupCache" }, 2);
    }
    row_end(L"浏览器缓存");

    /* 5 微信 / QQ 缓存 */
    row_begin();
    {
        wchar_t up[MAX_PATH * 2];
        if (GetEnvironmentVariableW(L"USERPROFILE", up, MAX_PATH * 2)) {
            _snwprintf(d, MAX_PATH * 2, L"%s\\Documents\\WeChat Files", up); d[MAX_PATH * 2 - 1] = 0;
            clean_profiles(d, (const wchar_t *const[]){ L"FileStorage\\Cache", L"FileStorage\\Video" }, 2);
            _snwprintf(d, MAX_PATH * 2, L"%s\\Documents\\xwechat_files", up); d[MAX_PATH * 2 - 1] = 0;
            clean_profiles(d, (const wchar_t *const[]){ L"cache", L"temp" }, 2);
            _snwprintf(d, MAX_PATH * 2, L"%s\\AppData\\Roaming\\Tencent\\WeChat\\log", up); d[MAX_PATH * 2 - 1] = 0;
            del_tree(d);
        }
    }
    row_end(L"微信缓存");

    /* 6 回收站 */
    if (!g_dry) {
        int dr;
        row_begin();
        for (dr = 'C'; dr <= 'G'; dr++) {
            wchar_t rb[MAX_PATH * 2];
            _snwprintf(rb, MAX_PATH * 2, L"%c:\\$Recycle.Bin", (wchar_t)dr);
            rb[MAX_PATH * 2 - 1] = 0;
            del_tree(rb);
        }
        row_end(L"回收站");
    }

    /* 7 旧系统 */
    row_begin();
    del_tree(L"C:\\Windows.old");
    row_end(L"旧系统备份");

    /* 8 休眠文件 */
    row_begin();
    if (exists_w(L"C:\\hiberfil.sys")) {
        WIN32_FILE_ATTRIBUTE_DATA ad;
        if (GetFileAttributesExW(L"C:\\hiberfil.sys", GetFileExInfoStandard, &ad)) {
            unsigned long long sz = ((unsigned long long)ad.nFileSizeHigh << 32) | ad.nFileSizeLow;
            if (g_dry) { g_files++; g_bytes += sz; }
            else if (run_quiet(L"powercfg.exe /h off") == 0) { g_files++; g_bytes += sz; }
        }
    }
    row_end(L"休眠文件");

    after = free_bytes(L"C:\\");
    delta = (after > before) ? (after - before) : g_tot_bytes;

    if (g_dry) {
        row_print_all();
        outw(L"%s可清理 %llu 个文件  %.0f MB%s\n", CL_DIM, g_tot_files, (double)g_tot_bytes / 1048576.0, CL_OFF);
        outw(L"（预演，未删除）\n");
        return 0;
    }

    row_print_all();

    if (deep) {
        outw(L"    %s组件存储清理中，可能要几分钟…%s\n", CL_DIM, CL_OFF);
        if (run_quiet(L"dism.exe /online /cleanup-image /startcomponentcleanup") == 0)
            outw(L"    %s组件存储清理完成（不单独计量）%s\n", CL_DIM, CL_OFF);
        else
            outw(L"    %s组件存储清理失败，可跳过 %s\n", CL_DIM, CL_OFF);
        after = free_bytes(L"C:\\");
        delta = (after > before) ? (after - before) : g_tot_bytes;
    }

    outw(L"%sok%s  %llu 个文件  释放 %.1f MB  (C盘可用 %.1f GB)\n",
         CL_OK, CL_OFF, g_tot_files, (double)delta / 1048576.0,
         (double)after / 1073741824.0);
    return 0;
}

/* ---------------- info ---------------- */

static int find_adb(wchar_t *path, DWORD cch)
{
    wchar_t tmp[MAX_PATH * 2], dir[MAX_PATH * 2];
    DWORD n;
    n = GetEnvironmentVariableW(L"QIT_ADB", tmp, MAX_PATH * 2);
    if (n && exists_w(tmp)) { wcsncpy(path, tmp, cch); return 1; }

    exe_dir(dir, MAX_PATH * 2);
    _snwprintf(path, cch, L"%s\\adb.exe", dir); path[cch - 1] = 0;
    if (exists_w(path)) return 1;

    if (SearchPathW(NULL, L"adb.exe", NULL, cch, path, NULL)) return 1;

    if (GetEnvironmentVariableW(L"LOCALAPPDATA", tmp, MAX_PATH * 2)) {
        _snwprintf(path, cch, L"%s\\Android\\Sdk\\platform-tools\\adb.exe", tmp);
        path[cch - 1] = 0;
        if (exists_w(path)) return 1;
    }
    {
        const wchar_t *c[] = {
            L"C:\\android-sdk\\platform-tools\\adb.exe",
            L"C:\\platform-tools\\adb.exe",
            L"D:\\platform-tools\\adb.exe",
            L"D:\\ApkStart\\resources\\runtime\\platform-tools\\adb.exe"
        };
        int i;
        for (i = 0; i < 4; i++) if (exists_w(c[i])) { wcsncpy(path, c[i], cch); return 1; }
    }
    return 0;
}

/* 单值属性 */
static void adb_getprop(const wchar_t *adb, const wchar_t *serial, const wchar_t *prop,
                        wchar_t *dst, size_t cch)
{
    wchar_t cmd[MAX_PATH * 4];
    char buf[4096];
    int n;
    dst[0] = 0;
    _snwprintf(cmd, MAX_PATH * 4, L"\"%s\" -s %s shell getprop %s", adb, serial, prop);
    cmd[MAX_PATH * 4 - 1] = 0;
    if (run_cap(cmd, buf, sizeof(buf)) != 0) return;
    n = MultiByteToWideChar(CP_UTF8, 0, buf, -1, dst, (int)cch - 1);
    n = n > 0 ? n : 1;              /* 单字节也要把结尾算进来 */
    dst[n - 1] = 0;
    n--;
    while (n > 0 && (dst[n - 1] == L'\r' || dst[n - 1] == L'\n' || dst[n - 1] == L' ' ||
                     dst[n - 1] == L'\t')) dst[--n] = 0;
}

/* 跑一条 shell 命令，取第一行（utf8 -> wide） */
static void adb_lines(const wchar_t *adb, const wchar_t *serial, const wchar_t *shellcmd,
                      char *buf, DWORD cap)
{
    wchar_t cmd[MAX_PATH * 4];
    _snwprintf(cmd, MAX_PATH * 4, L"\"%s\" -s %s shell %s", adb, serial, shellcmd);
    cmd[MAX_PATH * 4 - 1] = 0;
    if (run_cap(cmd, buf, cap) != 0) buf[0] = 0;
}

static void u8_line(const char *buf, wchar_t *dst, size_t cch)
{
    int n;
    dst[0] = 0;
    if (!buf[0]) return;
    n = MultiByteToWideChar(CP_UTF8, 0, buf, -1, dst, (int)cch - 1);
    if (n > 0) {
        dst[n - 1] = 0;
        n--;
        while (n > 0 && (dst[n - 1] == L'\r' || dst[n - 1] == L'\n' || dst[n - 1] == L' ')) dst[--n] = 0;
    } else dst[0] = 0;
}

/* decode hex utf-16 dump from "service call iphonesubinfo N"
 * 只解析冒号之后的 4 位十六进制组，行首的 0x00000030 地址不能被当成字符
 */
static void decode_imei(char *src, wchar_t *dst, size_t cch)
{
    char *line = src;
    size_t k = 0;
    dst[0] = 0;
    while (line && *line) {
        char *nl = strchr(line, '\n');
        char *colon = strchr(line, ':');
        if (colon && (!nl || colon < nl)) {
            char *p = colon + 1;
            while (*p && (!nl || p < nl)) {
                if (p[0] == ' ' || p[0] == '\t') { p++; continue; }
                if (!(isxdigit((unsigned char)p[0]) && isxdigit((unsigned char)p[1]) &&
                      isxdigit((unsigned char)p[2]) && isxdigit((unsigned char)p[3]))) break;
                {
                    char h[5] = { p[0], p[1], p[2], p[3], 0 };
                    unsigned int v = (unsigned int)strtoul(h, NULL, 16);
                    p += 4;
                    if (v >= '0' && v <= '9' && k + 1 < cch) dst[k++] = (wchar_t)v;
                }
            }
        }
        line = nl ? nl + 1 : NULL;
    }
    /* 少数机型会把结尾的 0 也带出来，IMEI 固定 15 位，多出来的从尾部截掉 */
    while (k > 15) dst[--k] = 0;
    dst[k] = 0;
}

static void first_int(const char *buf, const char *key, wchar_t *dst, size_t cch)
{
    const char *p = strstr(buf, key);
    dst[0] = 0;
    if (!p) return;
    p += strlen(key);
    while (*p == ' ') p++;
    { int i = 0; while (*p >= '0' && *p <= '9' && i < (int)cch - 1) dst[i++] = (wchar_t)*p++; dst[i] = 0; }
}

/* 数字位数判断，过滤掉解析残渣 */
static int digits_only(const wchar_t *s)
{
    int n = 0;
    if (!s || !*s) return 0;
    for (; *s; s++) {
        if (*s < L'0' || *s > L'9') return 0;
        n++;
    }
    return n;
}

static void print_device(const wchar_t *adb, const wchar_t *serial, int idx, int total)
{
    char buf[65536];
    wchar_t cmd[MAX_PATH * 4];
    wchar_t v_brand[256], v_model[256], v_market[256], v_rel[64], v_sdk[64];
    wchar_t v_build[256], v_serial[128], v_abi[64];
    int wireless = wcschr(serial, L':') != NULL;

    outw(L"\n[%d/%d] ", idx + 1, total);
    outw(L"%s", serial);
    if (wireless) outw(L"  %s(无线 adb)%s", CL_DIM, CL_OFF);
    outw(L"\n");

    adb_getprop(adb, serial, L"ro.product.brand", v_brand, 256);
    adb_getprop(adb, serial, L"ro.product.model", v_model, 256);
    adb_getprop(adb, serial, L"ro.product.marketname", v_market, 256);
    if (!v_market[0]) adb_getprop(adb, serial, L"ro.config.marketing_name", v_market, 256);
    adb_getprop(adb, serial, L"ro.build.version.release", v_rel, 64);
    adb_getprop(adb, serial, L"ro.build.version.sdk", v_sdk, 64);
    adb_getprop(adb, serial, L"ro.build.display.id", v_build, 256);
    adb_getprop(adb, serial, L"ro.product.cpu.abi", v_abi, 64);

    v_serial[0] = 0;
    _snwprintf(cmd, MAX_PATH * 4, L"\"%s\" -s %s get-serialno", adb, serial);
    if (run_cap(cmd, buf, sizeof(buf)) == 0) {
        trim_crlf(buf);
        if (buf[0] && strcmp(buf, "unknown")) u8_line(buf, v_serial, 128);
    }
    if (!v_serial[0]) adb_getprop(adb, serial, L"ro.serialno", v_serial, 128);
    if (!v_serial[0]) adb_getprop(adb, serial, L"ro.boot.serialno", v_serial, 128);

    outw(L"型号: %s", v_model[0] ? v_model : L"未知");
    if (v_market[0] && wcscmp(v_market, v_model)) outw(L"  %s", v_market);
    if (v_brand[0]) outw(L"  %s(%s)%s", CL_DIM, v_brand, CL_OFF);
    outw(L"\n");
    outw(L"系统: Android %s  SDK %s\n", v_rel[0] ? v_rel : L"?", v_sdk[0] ? v_sdk : L"?");
    if (v_build[0]) outw(L"固件: %s\n", v_build);
    outw(L"串号: %s\n", v_serial[0] ? v_serial : L"未知");
    outw(L"架构: %s\n", v_abi[0] ? v_abi : L"未知");

    /* IMEI：dumpsys -> service call 各槽位 -> 属性 */
    {
        wchar_t imei[3][32];
        int nimei = 0, slot;
        imei[0][0] = imei[1][0] = imei[2][0] = 0;

        _snwprintf(cmd, MAX_PATH * 4, L"\"%s\" -s %s shell dumpsys iphonesubinfo", adb, serial);
        if (run_cap(cmd, buf, sizeof(buf)) == 0) {
            char *dd = strstr(buf, "Device ID");
            if (dd) {
                char *eq = strchr(dd, '=');
                if (eq) {
                    char *pp = eq + 1;
                    int k = 0;
                    while (*pp == ' ' || *pp == '\'') pp++;
                    while (*pp >= '0' && *pp <= '9' && k < 30) imei[0][k++] = (wchar_t)*pp++;
                    imei[0][k] = 0;
                    if (digits_only(imei[0]) >= 14) nimei = 1; else imei[0][0] = 0;
                }
            }
        }
        for (slot = 1; slot <= 3; slot++) {
            wchar_t got[32];
            int k, dup = 0;
            _snwprintf(cmd, MAX_PATH * 4, L"\"%s\" -s %s shell service call iphonesubinfo %d",
                       adb, serial, slot);
            if (run_cap(cmd, buf, sizeof(buf)) != 0) continue;
            decode_imei(buf, got, 32);
            if (digits_only(got) < 14) continue;
            for (k = 0; k < nimei; k++) if (!wcscmp(imei[k], got)) dup = 1;
            if (dup) continue;
            if (nimei >= 3) break;
            wcscpy(imei[nimei], got);
            nimei++;
        }
        if (!nimei) {
            wchar_t p[32];
            adb_getprop(adb, serial, L"persist.radio.imei", p, 32);
            if (digits_only(p) >= 14) { wcscpy(imei[0], p); nimei = 1; }
        }
        if (nimei) {
            int k;
            for (k = 0; k < nimei; k++) {
                if (k == 0) outw(L"IMEI: %s\n", imei[k]);
                else outw(L"IMEI%d: %s\n", k + 1, imei[k]);
            }
        } else {
            outw(L"IMEI: %s未获取（Android 10+ 需 root）%s\n", CL_DIM, CL_OFF);
        }
    }

    /* WiFi / 蓝牙 MAC */
    {
        wchar_t mac[64];
        adb_lines(adb, serial, L"cat /sys/class/net/wlan0/address", buf, sizeof(buf));
        u8_line(buf, mac, 64);
        if (mac[0]) outw(L"WiFi MAC: %s\n", mac);

        adb_lines(adb, serial, L"settings get secure bluetooth_address", buf, sizeof(buf));
        u8_line(buf, mac, 64);
        if (!mac[0] || !wcscmp(mac, L"null")) {
            adb_lines(adb, serial, L"cat /sys/class/bluetooth/hci0/address", buf, sizeof(buf));
            u8_line(buf, mac, 64);
        }
        if (mac[0] && wcscmp(mac, L"null")) outw(L"蓝牙 MAC: %s\n", mac);
    }

    /* 电池 */
    {
        wchar_t level[16], health[16], volt[16], temp[16];
        int hv = 0;
        level[0] = health[0] = volt[0] = temp[0] = 0;
        _snwprintf(cmd, MAX_PATH * 4, L"\"%s\" -s %s shell dumpsys battery", adb, serial);
        if (run_cap(cmd, buf, sizeof(buf)) == 0) {
            first_int(buf, "level:", level, 16);
            first_int(buf, "health:", health, 16);
            first_int(buf, "voltage:", volt, 16);
            first_int(buf, "temperature:", temp, 16);
        }
        hv = level[0] ? _wtoi(health) : 0;
        {
            const wchar_t *hs = L"?";
            switch (hv) {
            case 2: hs = L"良好"; break;
            case 3: hs = L"过热"; break;
            case 4: hs = L"损坏"; break;
            case 5: hs = L"过压"; break;
            case 6: hs = L"故障"; break;
            case 7: hs = L"过冷"; break;
            case 1: hs = L"未知"; break;
            }
            outw(L"电池: %s%%  %s  %.2fV  %.1f℃\n",
                 level[0] ? level : L"?", hs,
                 volt[0] ? _wtoi(volt) / 1000.0 : 0.0,
                 temp[0] ? _wtoi(temp) / 10.0 : 0.0);
        }
        {
            wchar_t full[32], design[32];
            const wchar_t *paths[3][2] = {
                { L"/sys/class/power_supply/battery/charge_full", L"/sys/class/power_supply/battery/charge_full_design" },
                { L"/sys/class/power_supply/bms/charge_full", L"/sys/class/power_supply/bms/charge_full_design" },
                { L"/sys/class/power_supply/battery/charge_counter", L"/sys/class/power_supply/battery/charge_full_design" }
            };
            int k, got = 0;
            full[0] = design[0] = 0;
            for (k = 0; k < 3 && !got; k++) {
                wchar_t sc[MAX_PATH * 2];
                _snwprintf(sc, MAX_PATH * 2, L"cat %s", paths[k][0]);
                sc[MAX_PATH * 2 - 1] = 0;
                adb_lines(adb, serial, sc, buf, sizeof(buf));
                trim_crlf(buf);
                if (buf[0] >= '0' && buf[0] <= '9') u8_line(buf, full, 32);
                else full[0] = 0;
                _snwprintf(sc, MAX_PATH * 2, L"cat %s", paths[k][1]);
                sc[MAX_PATH * 2 - 1] = 0;
                adb_lines(adb, serial, sc, buf, sizeof(buf));
                trim_crlf(buf);
                if (buf[0] >= '0' && buf[0] <= '9') u8_line(buf, design, 32);
                else design[0] = 0;
                if (full[0] && design[0] && _wtoi(design) > 0) got = 1;
            }
            if (got) {
                outw(L"容量: %d/%d mAh  健康 %d%%\n",
                     _wtoi(full) / 1000, _wtoi(design) / 1000,
                     (int)(_wtoi(full) * 100 / _wtoi(design)));
            } else {
                outw(L"容量: %s不可读（系统未开放节点）%s\n", CL_DIM, CL_OFF);
            }
        }
    }

    /* 存储占用 */
    {
        adb_lines(adb, serial, L"df /data", buf, sizeof(buf));
        {
            char *p = strstr(buf, "/data");
            if (p) {
                char *line = p;
                unsigned long long total_k = 0, used_k = 0;
                /* 从 /data 往回找行首，再解析这一行的第 2、3 个字段 */
                while (line > buf && line[-1] != '\n') line--;
                {
                    char row[512];
                    int n = 0;
                    while (line[n] && line[n] != '\n' && n < 500) { row[n] = line[n]; n++; }
                    row[n] = 0;
                    {
                        char *save = NULL, *tok;
                        int idx = 0;
                        for (tok = strtok(row, " \t"); tok; tok = strtok(NULL, " \t"), idx++) {
                            if (idx == 1) total_k = _strtoui64(tok, NULL, 10);
                            if (idx == 2) used_k = _strtoui64(tok, NULL, 10);
                        }
                        (void)save;
                    }
                }
                if (total_k > 0)
                    outw(L"存储: 已用 %.1f/%.1f GB\n",
                         (double)used_k / 1048576.0, (double)total_k / 1048576.0);
            }
        }
    }

    /* 屏幕与密度 */
    {
        wchar_t wm_size[64] = L"", wm_dpi[32] = L"";
        adb_lines(adb, serial, L"wm size", buf, sizeof(buf));
        {
            char *q = strstr(buf, "size:");
            if (q) {
                char line[64];
                int k = 0;
                q += 5;
                while (*q == ' ') q++;
                while (*q && *q != '\r' && *q != '\n' && k < 60) line[k++] = *q++;
                line[k] = 0;
                u8_line(line, wm_size, 64);
            }
        }
        adb_lines(adb, serial, L"wm density", buf, sizeof(buf));
        {
            char *q = strstr(buf, "density:");
            if (q) {
                char line[32];
                int k = 0;
                q += 8;
                while (*q == ' ') q++;
                while (*q >= '0' && *q <= '9' && k < 30) line[k++] = *q++;
                line[k] = 0;
                u8_line(line, wm_dpi, 32);
            }
        }
        if (wm_size[0]) {
            if (wm_dpi[0]) outw(L"屏幕: %s  %sdpi\n", wm_size, wm_dpi);
            else outw(L"屏幕: %s\n", wm_size);
        }
    }

    /* root 状态 */
    {
        const wchar_t *rs = L"未 root";
        adb_lines(adb, serial, L"id", buf, sizeof(buf));
        if (strstr(buf, "uid=0")) rs = L"已 root";
        else {
            adb_lines(adb, serial, L"which su", buf, sizeof(buf));
            trim_crlf(buf);
            if (buf[0] == '/') rs = L"有 su 命令（未授权）";
        }
        outw(L"Root: %s\n", rs);
    }
}

/* adb 没设备时，看是不是停在 fastboot */
static void try_fastboot(const wchar_t *adb)
{
    wchar_t fb[MAX_PATH * 2], dir[MAX_PATH * 2];
    char buf[8192];
    exe_dir(dir, MAX_PATH * 2);
    _snwprintf(fb, MAX_PATH * 2, L"%s\\fastboot.exe", dir);
    fb[MAX_PATH * 2 - 1] = 0;
    if (!exists_w(fb)) {
        if (!SearchPathW(NULL, L"fastboot.exe", NULL, MAX_PATH * 2, fb, NULL)) return;
    }
    {
        wchar_t cmd[MAX_PATH * 4];
        _snwprintf(cmd, MAX_PATH * 4, L"\"%s\" devices", fb);
        if (run_cap(cmd, buf, sizeof(buf)) != 0) return;
    }
    {
        char *p = buf;
        while (*p) {
            char line[256];
            int n = 0;
            while (*p && *p != '\n' && n < 200) line[n++] = *p++;
            line[n] = 0;
            if (*p == '\n') p++;
            trim_crlf(line);
            if (n > 8 && strstr(line, "fastboot")) {
                outw(L"%s设备在 fastboot 模式%s: %.*s\n", CL_DIM, CL_OFF, (int)(strstr(line, "fastboot") - line), line);
            }
        }
    }
    (void)adb;
}

static int cmd_info(int argc, wchar_t **argv)
{
    wchar_t adb[MAX_PATH * 2];
    char buf[65536];
    wchar_t serials[8][128];
    int count = 0, i;
    const char *p;
    (void)argc; (void)argv;

    if (!find_adb(adb, MAX_PATH * 2)) {
        outw(L"%s未找到 adb%s\n请设置 QIT_ADB 指向 adb.exe\n", CL_ERR, CL_OFF);
        return 1;
    }
    {
        wchar_t cmd[MAX_PATH * 4];
        _snwprintf(cmd, MAX_PATH * 4, L"\"%s\" devices", adb);
        if (run_cap(cmd, buf, sizeof(buf)) < 0) {
            outw(L"%sadb 启动失败%s\n", CL_ERR, CL_OFF);
            return 1;
        }
    }
    if (strstr(buf, "unauthorized")) {
        outw(L"%s设备未授权%s，请在手机上点“允许 USB 调试”\n", CL_ERR, CL_OFF);
    }
    p = strstr(buf, "List of devices");
    if (p) p = strchr(p, '\n');
    else p = buf;
    while (p && *p && count < 8) {
        char line[256];
        int n = 0;
        while (*p && *p != '\n' && n < 200) line[n++] = *p++;
        line[n] = 0;
        if (*p == '\n') p++;
        if (n > 3) {
            char ser[128];
            char *sp = strchr(line, '\t');
            if (!sp) sp = strchr(line, ' ');
            if (sp) {
                size_t sl = (size_t)(sp - line);
                if (sl < 120) {
                    memcpy(ser, line, sl);
                    ser[sl] = 0;
                    trim_crlf(ser);
                    {
                        char *st = sp + 1;
                        trim_crlf(st);
                        if (strncmp(st, "device", 6) == 0) {
                            MultiByteToWideChar(CP_UTF8, 0, ser, -1, serials[count], 128);
                            count++;
                        }
                    }
                }
            }
        }
    }

    if (count == 0) {
        outw(L"未检测到设备\n");
        try_fastboot(adb);
        return 3;
    }

    for (i = 0; i < count; i++) print_device(adb, serials[i], i, count);
    outw(L"\n");
    return 0;
}

/* ---------------- help ---------------- */

static void usage(void)
{
    outw(L"quiddreQIT %s\n\n", QIT_VER);
    outw(L"  quiddreQIT unzip <压缩包>   解压到当前目录\n");
    outw(L"  quiddreQIT clean [--dry]   清理 C 盘垃圾（--deep 加清组件存储）\n");
    outw(L"  quiddreQIT info            读取已连接手机信息\n");
    outw(L"  quiddreQIT about           版权与开源说明\n\n");
    outw(L"%s中文别名：解压 / 清理 / 信息 / 关于%s\n", CL_DIM, CL_OFF);
    outw(L"%squiddreQIT help <命令> 看单个命令说明%s\n", CL_DIM, CL_OFF);
}

static void help_unzip(void)
{
    outw(L"quiddreQIT unzip <压缩包>\n\n");
    outw(L"  解压到当前目录，覆盖同名文件，全程静默。\n");
    outw(L"  走 7-Zip，zip / 7z / rar / tar / gz / xz / iso 都能开。\n\n");
    outw(L"  7-Zip 查找顺序：QIT_7Z 环境变量 -> exe 同目录 -> PATH\n");
    outw(L"  -> 注册表 -> 默认安装路径 -> 内嵌副本\n\n");
    outw(L"  文件名是 GBK 的老 zip（Windows 自带压缩、部分 WinRAR 产物）\n");
    outw(L"  会自动按 GBK 解码，不会解出乱码目录名。\n");
}

static void help_clean(void)
{
    outw(L"quiddreQIT clean [--dry] [--deep]\n\n");
    outw(L"  清理 C 盘垃圾，按类别报释放量。需要管理员权限，\n");
    outw(L"  非管理员启动会自己弹 UAC 提权。\n\n");
    outw(L"  清理项：系统与用户 Temp、Prefetch、Windows 更新缓存、\n");
    outw(L"  缩略图与图标缓存、错误报告与转储、浏览器缓存（Chrome/\n");
    outw(L"  Edge/Firefox）、微信缓存、各盘回收站、Windows.old、\n");
    outw(L"  休眠文件。\n\n");
    outw(L"  --dry   只统计不删除，非管理员可跑\n");
    outw(L"  --deep  额外跑 DISM 清组件存储，耗时几分钟\n\n");
    outw(L"  关休眠文件会同时关掉快速启动，这是 Windows 的行为。\n");
}

static void help_info(void)
{
    outw(L"quiddreQIT info\n\n");
    outw(L"  读取已连接手机的硬件信息，无参数。\n\n");
    outw(L"  adb 查找顺序：QIT_ADB 环境变量 -> exe 同目录 -> PATH\n");
    outw(L"  -> %%LOCALAPPDATA%%\\Android\\Sdk\\platform-tools -> 常见路径\n\n");
    outw(L"  字段：型号 / 品牌 / 系统版本 / 固件 / 串号 / 架构 /\n");
    outw(L"  IMEI（双卡分列）/ WiFi 与蓝牙 MAC / 电池 / 容量健康 /\n");
    outw(L"  存储占用 / 屏幕与密度 / root 状态。\n\n");
    outw(L"  Android 10 起普通权限读不到 IMEI，读不到就写“未获取”，\n");
    outw(L"  不会编造数字。\n");
}

static void about(void)
{
    outw(L"quiddreQIT %s\n", QIT_VER);
    outw(L"© 2026 Quiddre (LZM). All Rights Reserved.\n");
    outw(L"本软件为 Quiddre 生态系统的一部分，遵循开源协议，30年不闭源。\n");
}

/* ---------------- entry ---------------- */

static const wchar_t *canon(const wchar_t *s)
{
    if (!_wcsicmp(s, L"unzip") || !_wcsicmp(s, L"x") || !_wcsicmp(s, L"解压")) return L"unzip";
    if (!_wcsicmp(s, L"clean") || !_wcsicmp(s, L"清理")) return L"clean";
    if (!_wcsicmp(s, L"info") || !_wcsicmp(s, L"信息")) return L"info";
    if (!_wcsicmp(s, L"about") || !_wcsicmp(s, L"关于")) return L"about";
    if (!_wcsicmp(s, L"help") || !_wcsicmp(s, L"帮助")) return L"help";
    if (!_wcsicmp(s, L"-h") || !_wcsicmp(s, L"--help")) return L"help";
    if (!_wcsicmp(s, L"-v") || !_wcsicmp(s, L"--version") || !_wcsicmp(s, L"version")) return L"version";
    return NULL;
}

int wmain(int argc, wchar_t **argv)
{
    DWORD cmode = 0;
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    g_console = out;
    if (!GetConsoleMode(g_console, &cmode)) {
        g_console = INVALID_HANDLE_VALUE;   /* redirected: use UTF-8 bytes */
        colour_off();
    } else {
        DWORD om = 0;
        if (GetConsoleMode(g_console, &om) &&
            SetConsoleMode(g_console, om | ENABLE_VIRTUAL_TERMINAL_PROCESSING))
            colour_on();
        else
            colour_off();
    }
    SetConsoleOutputCP(CP_UTF8);

    /* 重定向到磁盘文件时补 UTF-8 BOM，记事本、Excel 都能直接认；
       管道不加，避免污染给下游程序的字节流 */
    if (g_console == INVALID_HANDLE_VALUE && GetFileType(out) == FILE_TYPE_DISK) {
        fwrite("\xEF\xBB\xBF", 1, 3, stdout);
        fflush(stdout);
    }

    if (argc < 2) { usage(); return 0; }

    {
        const wchar_t *c = canon(argv[1]);
        if (!c) {
            outw(L"%s未知命令%s: %s\n\n", CL_ERR, CL_OFF, argv[1]);
            usage();
            return 2;
        }
        if (!wcscmp(c, L"unzip")) return cmd_unzip(argc, argv);
        if (!wcscmp(c, L"clean")) return cmd_clean(argc, argv);
        if (!wcscmp(c, L"info")) return cmd_info(argc, argv);
        if (!wcscmp(c, L"about")) { about(); return 0; }
        if (!wcscmp(c, L"version")) { outw(L"%s\n", QIT_VER); return 0; }
        /* help */
        if (argc >= 3) {
            const wchar_t *t = canon(argv[2]);
            if (t && !wcscmp(t, L"unzip")) { help_unzip(); return 0; }
            if (t && !wcscmp(t, L"clean")) { help_clean(); return 0; }
            if (t && !wcscmp(t, L"info")) { help_info(); return 0; }
        }
        usage();
        return 0;
    }
}