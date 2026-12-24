/*
 * quiddreQIT - Quiddre QIT command line toolkit
 * modules: unzip / clean / info / apk / shot / pull / dev / big / hash
 * build: see build.bat (mingw gcc, static, single exe)
 */

#define _CRT_SECURE_NO_WARNINGS
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <wincrypt.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <wchar.h>
#include <ctype.h>

#define QIT_VER L"1.2.0"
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
