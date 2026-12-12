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

#define QIT_VER L"1.0.1"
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
    const wchar_t *cands[] = {
        L"%LOCALAPPDATA%\\Android\\Sdk\\platform-tools\\adb.exe", /* placeholder, replaced below */
        NULL
    };
    (void)cands;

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

/* ---------------- unzip ---------------- */

static int cmd_unzip(int argc, wchar_t **argv)
{
    wchar_t zip[MAX_PATH * 2], cwd[MAX_PATH * 2];
    wchar_t seven[MAX_PATH * 2], cmd[MAX_PATH * 8];
    char listing[1024 * 512];
    long long total = 0;
    int files = 0, rc, started;
    char *p;

    if (argc < 3) {
        outw(L"用法: quiddreQIT unzip 文件名.zip\n");
        return 2;
    }
    wcsncpy(zip, argv[2], MAX_PATH * 2);
    zip[MAX_PATH * 2 - 1] = 0;
    if (zip[0] == L'"') {
        size_t l = wcslen(zip);
        if (l && zip[l - 1] == L'"') { memmove(zip, zip + 1, (l - 2) * sizeof(wchar_t)); zip[l - 2] = 0; }
    }
    if (!exists_w(zip)) {
        outw(L"找不到文件: %s\n", zip);
        return 1;
    }
    if (!find_7z(seven, MAX_PATH * 2)) {
        outw(L"未找到 7-Zip 内核，且内嵌副本释放失败\n");
        return 1;
    }
    GetCurrentDirectoryW(MAX_PATH * 2, cwd);

    /* header pass: file count + unpacked size */
    listing[0] = 0;
    _snwprintf(cmd, MAX_PATH * 8, L"\"%s\" l -slt \"%s\"", seven, zip);
    run_cap(cmd, listing, sizeof(listing));
    if (listing[0]) {
        int inlist = 0;
        p = strtok(listing, "\n");
        while (p) {
            trim_crlf(p);
            if (strncmp(p, "----------", 10) == 0) inlist = 1;
            else if (inlist && strncmp(p, "Path = ", 7) == 0) files++;
            else if (inlist && strncmp(p, "Size = ", 7) == 0) total += _strtoi64(p + 7, NULL, 10);
            p = strtok(NULL, "\n");
        }
    }

    _snwprintf(cmd, MAX_PATH * 8, L"\"%s\" x \"%s\" -y -o\"%s\" -bso0 -bsp0", seven, zip, cwd);
    started = GetTickCount();
    rc = run_quiet(cmd);
    if (rc != 0) {
        outw(L"解压失败 (7z code %d)\n", rc);
        return 1;
    }
    outw(L"ok  %s  ->  %s\n", PathFindFileNameW(zip), cwd);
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

static int cmd_clean(int argc, wchar_t **argv)
{
    wchar_t self[MAX_PATH * 2], params[64];
    unsigned long long before, after, delta;
    wchar_t tmp[MAX_PATH * 2];
    int i;
    const wchar_t *fixed[] = {
        L"C:\\Windows\\Temp",
        L"C:\\Windows\\Prefetch",
        L"C:\\Windows\\SoftwareDistribution\\Download",
        L"C:\\Windows\\Minidump",
        L"C:\\Windows\\LiveKernelReports",
        L"C:\\ProgramData\\Microsoft\\Windows\\WER\\ReportArchive",
        L"C:\\ProgramData\\Microsoft\\Windows\\WER\\ReportQueue",
        L"C:\\ProgramData\\Microsoft\\Windows\\WER\\Temp"
    };
    (void)argc;
    for (i = 2; i < argc; i++)
        if (!_wcsicmp(argv[i], L"--dry")) g_dry = 1;

    if (!g_dry && !is_admin() && !GetEnvironmentVariableW(L"QIT_NO_ELEVATE", NULL, 0)) {
        SHELLEXECUTEINFOW sei;
        ZeroMemory(&sei, sizeof(sei));
        sei.cbSize = sizeof(sei);
        sei.fMask = SEE_MASK_NOCLOSEPROCESS;
        sei.lpVerb = L"runas";
        GetModuleFileNameW(NULL, self, MAX_PATH * 2);
        sei.lpFile = self;
        wcscpy(params, L"clean");
        sei.lpParameters = params;
        sei.nShow = SW_SHOWNORMAL;
        if (!ShellExecuteExW(&sei)) {
            outw(L"清理需要管理员权限，提权被取消\n");
            return 5;
        }
        WaitForSingleObject(sei.hProcess, INFINITE);
        CloseHandle(sei.hProcess);
        return 0;
    }

    before = free_bytes(L"C:\\");

    for (i = 0; i < (int)(sizeof(fixed) / sizeof(fixed[0])); i++)
        del_tree(fixed[i]);

    if (GetEnvironmentVariableW(L"TEMP", tmp, MAX_PATH * 2)) del_tree(tmp);
    if (GetEnvironmentVariableW(L"LOCALAPPDATA", tmp, MAX_PATH * 2)) {
        wchar_t d[MAX_PATH * 2];
        _snwprintf(d, MAX_PATH * 2, L"%s\\Temp", tmp); d[MAX_PATH*2-1]=0; del_tree(d);
        _snwprintf(d, MAX_PATH * 2, L"%s\\CrashDumps", tmp); d[MAX_PATH*2-1]=0; del_tree(d);
        _snwprintf(d, MAX_PATH * 2, L"%s\\D3DSCache", tmp); d[MAX_PATH*2-1]=0; del_tree(d);
        _snwprintf(d, MAX_PATH * 2, L"%s\\Microsoft\\Windows\\INetCache", tmp); d[MAX_PATH*2-1]=0; del_tree(d);
        _snwprintf(d, MAX_PATH * 2, L"%s\\Microsoft\\Windows\\Explorer", tmp); d[MAX_PATH*2-1]=0;
        del_pattern(d, L"thumbcache_*.db");
        del_pattern(d, L"iconcache_*.db");
    }
    if (GetEnvironmentVariableW(L"ProgramData", tmp, MAX_PATH * 2)) {
        wchar_t d[MAX_PATH * 2];
        _snwprintf(d, MAX_PATH * 2, L"%s\\Microsoft\\Windows\\WER", tmp); d[MAX_PATH*2-1]=0; del_tree(d);
    }

    if (!g_dry) {
        wchar_t rb[MAX_PATH * 2];
        int d;
        for (d = 'C'; d <= 'G'; d++) {
            _snwprintf(rb, MAX_PATH * 2, L"%c:\\$Recycle.Bin", (wchar_t)d);
            rb[MAX_PATH * 2 - 1] = 0;
            if (exists_w(rb)) del_tree(rb);
        }
        if (exists_w(L"C:\\hiberfil.sys"))
            run_quiet(L"powercfg.exe /h off");
    }

    after = free_bytes(L"C:\\");
    delta = (after > before) ? (after - before) : g_bytes;

    if (g_dry) {
        outw(L"可清理 %llu 个文件  %.0f MB\n", g_files, (double)g_bytes / 1048576.0);
        outw(L"（预演，未删除）\n");
        return 0;
    }
    outw(L"ok  清理 %llu 个文件\n", g_files);
    outw(L"    释放 %.0f MB  (C盘可用 %.1f GB)\n",
         (double)delta / 1048576.0, (double)after / 1073741824.0);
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
    if (n <= 0) n = MultiByteToWideChar(CP_ACP, 0, buf, -1, dst, (int)cch - 1);
    if (n > 0) {
        dst[n - 1] = 0;
        n--;
        while (n > 0 && (dst[n - 1] == L'\r' || dst[n - 1] == L'\n' || dst[n - 1] == L' ' ||
                         dst[n - 1] == L'\t')) dst[--n] = 0;
    } else dst[0] = 0;
}

/* decode hex utf-16 dump from "service call iphonesubinfo 1" */
static void decode_imei(char *src, wchar_t *dst, size_t cch)
{
    char *p = src;
    size_t k = 0;
    dst[0] = 0;
    while (*p) {
        if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) {
            p += 2;
            continue;
        }
        if (isxdigit((unsigned char)p[0]) && isxdigit((unsigned char)p[1]) &&
            isxdigit((unsigned char)p[2]) && isxdigit((unsigned char)p[3])) {
            char h[5] = { p[0], p[1], p[2], p[3], 0 };
            unsigned int v = (unsigned int)strtoul(h, NULL, 16);
            p += 4;
            if ((v >= '0' && v <= '9') && k + 1 < cch) dst[k++] = (wchar_t)v;
            continue;
        }
        p++;
    }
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

static int cmd_info(int argc, wchar_t **argv)
{
    wchar_t adb[MAX_PATH * 2];
    char buf[65536];
    wchar_t serials[8][128];
    int count = 0, i;
    const char *p;
    (void)argc; (void)argv;

    if (!find_adb(adb, MAX_PATH * 2)) {
        outw(L"未找到 adb\n请设置 QIT_ADB 指向 adb.exe\n");
        return 1;
    }
    {
        wchar_t cmd[MAX_PATH * 4];
        _snwprintf(cmd, MAX_PATH * 4, L"\"%s\" devices", adb);
        if (run_cap(cmd, buf, sizeof(buf)) < 0) {
            outw(L"adb 启动失败\n");
            return 1;
        }
    }
    if (strstr(buf, "unauthorized")) {
        outw(L"设备未授权，请在手机上点“允许 USB 调试”\n");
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
                    { char *st = sp + 1; trim_crlf(st);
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
        return 3;
    }

    for (i = 0; i < count; i++) {
        wchar_t v_brand[256], v_model[256], v_market[256], v_rel[64], v_sdk[64], v_build[256];
        wchar_t v_serial[128], v_abi[64];
        wchar_t cmd[MAX_PATH * 4];
        wchar_t tmp[MAX_PATH * 2];

        outw(L"\n[%d/%d] %s\n", i + 1, count, serials[i]);

        adb_getprop(adb, serials[i], L"ro.product.brand", v_brand, 256);
        adb_getprop(adb, serials[i], L"ro.product.model", v_model, 256);
        adb_getprop(adb, serials[i], L"ro.product.marketname", v_market, 256);
        if (!v_market[0]) adb_getprop(adb, serials[i], L"ro.config.marketing_name", v_market, 256);
        adb_getprop(adb, serials[i], L"ro.build.version.release", v_rel, 64);
        adb_getprop(adb, serials[i], L"ro.build.version.sdk", v_sdk, 64);
        adb_getprop(adb, serials[i], L"ro.build.display.id", v_build, 256);
        adb_getprop(adb, serials[i], L"ro.product.cpu.abi", v_abi, 64);

        v_serial[0] = 0;
        _snwprintf(cmd, MAX_PATH * 4, L"\"%s\" -s %s get-serialno", adb, serials[i]);
        if (run_cap(cmd, buf, sizeof(buf)) == 0) {
            trim_crlf(buf);
            if (buf[0] && strcmp(buf, "unknown")) {
                MultiByteToWideChar(CP_UTF8, 0, buf, -1, v_serial, 128);
                trim_crlf((char *)v_serial);
            }
        }
        if (!v_serial[0]) adb_getprop(adb, serials[i], L"ro.serialno", v_serial, 128);
        if (!v_serial[0]) adb_getprop(adb, serials[i], L"ro.boot.serialno", v_serial, 128);

        outw(L"型号: %s", v_model[0] ? v_model : L"未知");
        if (v_market[0] && wcscmp(v_market, v_model)) outw(L"  %s", v_market);
        if (v_brand[0]) outw(L"  (%s)", v_brand);
        outw(L"\n");
        outw(L"系统: Android %s  SDK %s\n", v_rel[0] ? v_rel : L"?", v_sdk[0] ? v_sdk : L"?");
        if (v_build[0]) outw(L"固件: %s\n", v_build);
        outw(L"串号: %s\n", v_serial[0] ? v_serial : L"未知");
        outw(L"架构: %s\n", v_abi[0] ? v_abi : L"未知");

        /* IMEI */
        {
            wchar_t imei[64];
            imei[0] = 0;
            _snwprintf(cmd, MAX_PATH * 4, L"\"%s\" -s %s shell dumpsys iphonesubinfo", adb, serials[i]);
            if (run_cap(cmd, buf, sizeof(buf)) == 0) {
                char *d = strstr(buf, "Device ID");
                if (d) {
                    char *eq = strchr(d, '=');
                    if (eq) {
                        char *pp = eq + 1;
                        int k = 0;
                        while (*pp == ' ' || *pp == '\'') pp++;
                        while ((*pp >= '0' && *pp <= '9') && k < 30) imei[k++] = (wchar_t)*pp++;
                        imei[k] = 0;
                    }
                }
            }
            if (!imei[0]) {
                _snwprintf(cmd, MAX_PATH * 4, L"\"%s\" -s %s shell service call iphonesubinfo 1", adb, serials[i]);
                if (run_cap(cmd, buf, sizeof(buf)) == 0) decode_imei(buf, imei, 64);
            }
            if (!imei[0]) adb_getprop(adb, serials[i], L"persist.radio.imei", imei, 64);
            outw(L"IMEI: %s\n", imei[0] ? imei : L"未获取（Android 10+ 需 root）");
        }

        /* battery */
        {
            wchar_t level[16], health[16], status[16], volt[16], temp[16];
            int hv = 0;
            level[0] = health[0] = status[0] = volt[0] = temp[0] = 0;
            _snwprintf(cmd, MAX_PATH * 4, L"\"%s\" -s %s shell dumpsys battery", adb, serials[i]);
            if (run_cap(cmd, buf, sizeof(buf)) == 0) {
                first_int(buf, "level:", level, 16);
                first_int(buf, "health:", health, 16);
                first_int(buf, "status:", status, 16);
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
            /* capacity health */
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
                    _snwprintf(cmd, MAX_PATH * 4, L"\"%s\" -s %s shell cat %s", adb, serials[i], paths[k][0]);
                    if (run_cap(cmd, buf, sizeof(buf)) == 0 && buf[0] >= '0' && buf[0] <= '9') {
                        trim_crlf(buf);
                        MultiByteToWideChar(CP_ACP, 0, buf, -1, full, 32);
                    } else full[0] = 0;
                    _snwprintf(cmd, MAX_PATH * 4, L"\"%s\" -s %s shell cat %s", adb, serials[i], paths[k][1]);
                    if (run_cap(cmd, buf, sizeof(buf)) == 0 && buf[0] >= '0' && buf[0] <= '9') {
                        trim_crlf(buf);
                        MultiByteToWideChar(CP_ACP, 0, buf, -1, design, 32);
                    } else design[0] = 0;
                    if (full[0] && design[0] && _wtoi(design) > 0) got = 1;
                }
                if (got) {
                    outw(L"容量: %d/%d mAh  健康 %d%%\n",
                         _wtoi(full) / 1000, _wtoi(design) / 1000,
                         (int)(_wtoi(full) * 100 / _wtoi(design)));
                } else {
                    outw(L"容量: 不可读（系统未开放节点）\n");
                }
            }
        }

        /* screen */
        _snwprintf(cmd, MAX_PATH * 4, L"\"%s\" -s %s shell wm size", adb, serials[i]);
        if (run_cap(cmd, buf, sizeof(buf)) == 0) {
            char *q = strstr(buf, "size:");
            if (q) {
                char line[64];
                int k = 0;
                q += 5;
                while (*q == ' ') q++;
                while (*q && *q != '\r' && *q != '\n' && k < 60) line[k++] = *q++;
                line[k] = 0;
                if (k) outw(L"屏幕: %S\n", line);
            }
        }
    }
    outw(L"\n");
    return 0;
}

/* ---------------- entry ---------------- */

static void usage(void)
{
    outw(L"quiddreQIT %s\n", QIT_VER);
    outw(L"  quiddreQIT unzip <文件.zip>   解压到当前目录\n");
    outw(L"  quiddreQIT clean              清理 C 盘垃圾\n");
    outw(L"  quiddreQIT info               读取已连接手机信息\n");
}

int wmain(int argc, wchar_t **argv)
{
    DWORD cmode = 0;
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    g_console = out;
    if (!GetConsoleMode(g_console, &cmode))
        g_console = INVALID_HANDLE_VALUE;   /* redirected: use UTF-8 bytes */
    SetConsoleOutputCP(CP_UTF8);

    /* 重定向到磁盘文件时补 UTF-8 BOM，记事本、Excel 都能直接认；
       管道不加，避免污染给下游程序的字节流 */
    if (g_console == INVALID_HANDLE_VALUE && GetFileType(out) == FILE_TYPE_DISK) {
        fwrite("\xEF\xBB\xBF", 1, 3, stdout);
        fflush(stdout);
    }

    if (argc < 2) { usage(); return 0; }

    if (!_wcsicmp(argv[1], L"unzip")) return cmd_unzip(argc, argv);
    if (!_wcsicmp(argv[1], L"clean")) return cmd_clean(argc, argv);
    if (!_wcsicmp(argv[1], L"info")) return cmd_info(argc, argv);
    if (!_wcsicmp(argv[1], L"-h") || !_wcsicmp(argv[1], L"--help") || !_wcsicmp(argv[1], L"help")) {
        usage(); return 0;
    }
    if (!_wcsicmp(argv[1], L"-v") || !_wcsicmp(argv[1], L"--version")) {
        outw(L"%s\n", QIT_VER);
        outw(L"© 2026 Quiddre (LZM). All Rights Reserved.\n");
        outw(L"本软件为 Quiddre 生态系统的一部分，遵循开源协议，30年不闭源。\n"); return 0;
    }
    outw(L"未知命令: %s\n\n", argv[1]);
    usage();
    return 2;
}
