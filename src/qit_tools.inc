/* ---------------- extra: shared helpers ---------------- */

/*
 * 二进制落盘。adb exec-out 出来的 PNG 不能走文本缓冲，
 * 这条路径直接把子进程字节写进文件，不做任何转换。
 */
static int run_to_file(const wchar_t *cmd, const wchar_t *dst, unsigned long long *size)
{
    SECURITY_ATTRIBUTES sa;
    HANDLE rd = NULL, wr = NULL, f;
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    wchar_t *line;
    DWORD got = 0, code = 0;
    unsigned long long total = 0;
    int ok;

    if (size) *size = 0;
    sa.nLength = sizeof(sa);
    sa.lpSecurityDescriptor = NULL;
    sa.bInheritHandle = TRUE;
    if (!CreatePipe(&rd, &wr, &sa, 0)) return -1;
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);

    f = CreateFileW(dst, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) { CloseHandle(rd); CloseHandle(wr); return -1; }

    ZeroMemory(&si, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = wr;
    si.hStdError = NULL;            /* 别让 stderr 混进图片 */
    si.hStdInput = NULL;
    ZeroMemory(&pi, sizeof(pi));

    line = _wcsdup(cmd);
    ok = CreateProcessW(NULL, line, NULL, NULL, TRUE,
                        CREATE_NO_WINDOW, NULL, NULL, &si, &pi);
    free(line);
    CloseHandle(wr);
    if (!ok) { CloseHandle(rd); CloseHandle(f); DeleteFileW(dst); return -1; }

    for (;;) {
        char tmp[8192];
        if (!ReadFile(rd, tmp, sizeof(tmp), &got, NULL) || got == 0) break;
        WriteFile(f, tmp, got, NULL, NULL);
        total += got;
    }
    WaitForSingleObject(pi.hProcess, INFINITE);
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    CloseHandle(rd);
    CloseHandle(f);

    if (size) *size = total;
    if (code != 0 || total == 0) { DeleteFileW(dst); return code ? (int)code : -1; }
    return 0;
}

/* SHA256 / MD5，返回无冒号小写 hex；md5=1 表示 MD5 */
static int hash_file(const wchar_t *path, int md5, wchar_t *hex, size_t cch)
{
    HCRYPTPROV prov = 0;
    HCRYPTHASH h = 0;
    HANDLE f;
    unsigned char buf[65536], dig[32];
    DWORD rd = 0, i, dl = sizeof(dig);
    ALG_ID alg = md5 ? CALG_MD5 : CALG_SHA_256;
    int ok = 0;

    if (!hex || cch < 40) return 0;
    hex[0] = 0;
    f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return 0;
    if (!CryptAcquireContextW(&prov, NULL, NULL, PROV_RSA_AES, CRYPT_VERIFYCONTEXT)) {
        CloseHandle(f);
        return 0;
    }
    if (CryptCreateHash(prov, alg, 0, 0, &h)) {
        ok = 1;
        while (ReadFile(f, buf, sizeof(buf), &rd, NULL) && rd > 0) {
            if (!CryptHashData(h, buf, rd, 0)) { ok = 0; break; }
        }
        if (ok && CryptGetHashParam(h, HP_HASHVAL, dig, &dl, 0)) {
            dl = md5 ? 16 : 32;
            if (dl >= cch / 2) dl = (DWORD)(cch / 2 - 1);
            for (i = 0; i < dl; i++)
                _snwprintf(hex + i * 2, 3, L"%02x", dig[i]);
            hex[dl * 2] = 0;
        } else ok = 0;
    }
    if (h) CryptDestroyHash(h);
    CryptReleaseContext(prov, 0);
    CloseHandle(f);
    return ok;
}

/* 列出 adb 里状态为 device 的设备，返回数量 */
static int list_dev(const wchar_t *adb, wchar_t serials[][128], int max)
{
    wchar_t cmd[MAX_PATH * 4];
    char buf[8192];
    const char *p;
    int count = 0;

    _snwprintf(cmd, MAX_PATH * 4, L"\"%s\" devices", adb);
    cmd[MAX_PATH * 4 - 1] = 0;
    if (run_cap(cmd, buf, sizeof(buf)) < 0) return -1;

    p = strstr(buf, "List of devices");
    p = p ? strchr(p, '\n') : buf;
    while (p && *p && count < max) {
        char line[256], ser[128];
        int n = 0;
        char *sp;
        while (*p && *p != '\n' && n < 200) line[n++] = *p++;
        line[n] = 0;
        if (*p == '\n') p++;
        sp = strchr(line, '\t');
        if (!sp) sp = strchr(line, ' ');
        if (!sp) continue;
        {
            size_t sl = (size_t)(sp - line);
            char *st;
            if (sl >= 120) continue;
            memcpy(ser, line, sl);
            ser[sl] = 0;
            trim_crlf(ser);
            st = sp + 1;
            trim_crlf(st);
            if (strncmp(st, "device", 6) != 0) continue;
            MultiByteToWideChar(CP_UTF8, 0, ser, -1, serials[count], 128);
            serials[count][127] = 0;
            count++;
        }
    }
    return count;
}

/* 选一台设备：want 为空取唯一那台。返回 0 成功 / 3 无设备 / 4 需指定 */
static int pick_device(const wchar_t *adb, const wchar_t *want, wchar_t *serial, size_t cch)
{
    wchar_t serials[8][128];
    int n, i;
    n = list_dev(adb, serials, 8);
    if (n < 0) { outw(L"%sadb 启动失败%s\n", CL_ERR, CL_OFF); return 1; }
    if (n == 0) {
        outw(L"未检测到设备\n");
        try_fastboot(adb);
        return 3;
    }
    if (want && want[0]) {
        for (i = 0; i < n; i++) {
            if (!wcscmp(serials[i], want)) { wcsncpy(serial, want, cch); return 0; }
        }
        outw(L"%s没有这台设备%s: %s\n", CL_ERR, CL_OFF, want);
        for (i = 0; i < n; i++) outw(L"  %s\n", serials[i]);
        return 4;
    }
    if (n > 1) {
        outw(L"%s连着 %d 台设备，用 --serial 指定一台%s\n\n", CL_ERR, n, CL_OFF);
        for (i = 0; i < n; i++) outw(L"  %s\n", serials[i]);
        return 4;
    }
    wcsncpy(serial, serials[0], cch);
    return 0;
}

/* 参数取下一个值 */
static int arg_next(wchar_t **argv, int argc, int *i, wchar_t *dst, size_t cch)
{
    if (*i + 1 >= argc) return 0;
    wcsncpy(dst, argv[++(*i)], cch);
    dst[cch - 1] = 0;
    return 1;
}

/* ---------------- shot ---------------- */

/* 从 PNG 头读宽高，失败返回 0 */
static void png_size(const wchar_t *path, int *w, int *h)
{
    unsigned char b[33];
    HANDLE f;
    DWORD rd = 0;
    *w = *h = 0;
    f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return;
    if (ReadFile(f, b, 33, &rd, NULL) && rd >= 24 && b[0] == 0x89 && b[1] == 'P') {
        *w = (int)(((unsigned int)b[16] << 24) | ((unsigned int)b[17] << 16) |
                  ((unsigned int)b[18] << 8) | (unsigned int)b[19]);
        *h = (int)(((unsigned int)b[20] << 24) | ((unsigned int)b[21] << 16) |
                  ((unsigned int)b[22] << 8) | (unsigned int)b[23]);
    }
    CloseHandle(f);
}

static int cmd_shot(int argc, wchar_t **argv)
{
    wchar_t adb[MAX_PATH * 2], serial[128], dir[MAX_PATH * 2], dst[MAX_PATH * 2];
    wchar_t cmd[MAX_PATH * 4], want[128];
    int i, n = 1, got = 0, rc, total_ms;
    unsigned long long sz = 0;
    SYSTEMTIME st;

    serial[0] = want[0] = 0;
    GetCurrentDirectoryW(MAX_PATH * 2, dir);
    for (i = 2; i < argc; i++) {
        if (!_wcsicmp(argv[i], L"--n")) {
            wchar_t v[16];
            if (arg_next(argv, argc, &i, v, 16)) n = _wtoi(v);
        } else if (!_wcsicmp(argv[i], L"--serial")) {
            arg_next(argv, argc, &i, want, 128);
        } else if (!_wcsicmp(argv[i], L"--out")) {
            arg_next(argv, argc, &i, dir, MAX_PATH * 2);
        }
    }
    if (n < 1) n = 1;
    if (n > 50) n = 50;
    if (!exists_w(dir)) {
        outw(L"%s目录不存在%s: %s\n", CL_ERR, CL_OFF, dir);
        return 1;
    }
    if (!find_adb(adb, MAX_PATH * 2)) {
        outw(L"%s未找到 adb%s\n请设置 QIT_ADB 指向 adb.exe\n", CL_ERR, CL_OFF);
        return 1;
    }
    rc = pick_device(adb, want, serial, 128);
    if (rc != 0) return rc;

    total_ms = GetTickCount();
    for (i = 0; i < n; i++) {
        int w = 0, h = 0;
        GetLocalTime(&st);
        if (n == 1)
            _snwprintf(dst, MAX_PATH * 2, L"%s\\shot_%04d%02d%02d_%02d%02d%02d.png",
                       dir, st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
        else
            _snwprintf(dst, MAX_PATH * 2, L"%s\\shot_%04d%02d%02d_%02d%02d%02d_%d.png",
                       dir, st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, i + 1);
        dst[MAX_PATH * 2 - 1] = 0;
        _snwprintf(cmd, MAX_PATH * 4, L"\"%s\" -s %s exec-out screencap -p", adb, serial);
        cmd[MAX_PATH * 4 - 1] = 0;
        if (run_to_file(cmd, dst, &sz) == 0) {
            png_size(dst, &w, &h);
            got++;
            if (w && h) outw(L"  %s  %dx%d  %.2f MB\n", PathFindFileNameW(dst), w, h, (double)sz / 1048576.0);
            else outw(L"  %s  %.2f MB\n", PathFindFileNameW(dst), (double)sz / 1048576.0);
        } else {
            outw(L"  %s第 %d 张失败%s\n", CL_ERR, i + 1, CL_OFF);
        }
        if (i + 1 < n) Sleep(300);
    }
    outw(L"%sok%s  %d/%d 张  %.1f 秒  ->  %s\n", CL_OK, CL_OFF, got, n,
         (GetTickCount() - total_ms) / 1000.0, dir);
    return got ? 0 : 1;
}

/* ---------------- dev ---------------- */

static int cmd_dev(int argc, wchar_t **argv)
{
    wchar_t adb[MAX_PATH * 2], serial[128], want[128], cmd[MAX_PATH * 4], mode[32];
    const wchar_t *target = NULL, *label = NULL;
    int rc;

    if (argc < 3) {
        outw(L"用法: quiddreQIT dev <bootloader|edl|recovery|sideload|reboot|download>\n");
        return 2;
    }
    wcsncpy(mode, argv[2], 32);
    mode[31] = 0;
    if (!_wcsicmp(mode, L"bootloader") || !_wcsicmp(mode, L"fastboot") || !_wcsicmp(mode, L"刷机")) {
        target = L"bootloader"; label = L"bootloader（fastboot）";
    } else if (!_wcsicmp(mode, L"edl") || !_wcsicmp(mode, L"9008")) {
        target = L"edl"; label = L"EDL 9008";
    } else if (!_wcsicmp(mode, L"download") || !_wcsicmp(mode, L"odin")) {
        target = L"download"; label = L"download（Odin）";
    } else if (!_wcsicmp(mode, L"recovery") || !_wcsicmp(mode, L"rec")) {
        target = L"recovery"; label = L"recovery";
    } else if (!_wcsicmp(mode, L"sideload")) {
        target = L"sideload"; label = L"sideload";
    } else if (!_wcsicmp(mode, L"reboot") || !_wcsicmp(mode, L"normal") || !_wcsicmp(mode, L"重启")) {
        target = NULL; label = L"正常重启";
    } else {
        outw(L"%s不认识的目标%s: %s\n", CL_ERR, CL_OFF, mode);
        outw(L"  bootloader / edl / download / recovery / sideload / reboot\n");
        return 2;
    }

    want[0] = 0;
    {
        int i;
        for (i = 3; i < argc; i++) {
            if (!_wcsicmp(argv[i], L"--serial")) arg_next(argv, argc, &i, want, 128);
        }
    }
    if (!find_adb(adb, MAX_PATH * 2)) {
        outw(L"%s未找到 adb%s\n请设置 QIT_ADB 指向 adb.exe\n", CL_ERR, CL_OFF);
        return 1;
    }
    rc = pick_device(adb, want, serial, 128);
    if (rc != 0) return rc;

    if (target)
        _snwprintf(cmd, MAX_PATH * 4, L"\"%s\" -s %s reboot %s", adb, serial, target);
    else
        _snwprintf(cmd, MAX_PATH * 4, L"\"%s\" -s %s reboot", adb, serial);
    cmd[MAX_PATH * 4 - 1] = 0;
    if (run_quiet(cmd) != 0) {
        outw(L"%s切换失败%s，设备可能不支持这个目标\n", CL_ERR, CL_OFF);
        return 1;
    }
    outw(L"%sok%s  已下发  ->  %s\n", CL_OK, CL_OFF, label);
    return 0;
}

/* ---------------- pull ---------------- */

static int cmd_pull(int argc, wchar_t **argv)
{
    wchar_t adb[MAX_PATH * 2], serial[128], want[128], cmd[MAX_PATH * 8];
    wchar_t src[MAX_PATH * 2], dst[MAX_PATH * 2];
    char buf[8192];
    SYSTEMTIME st;
    int i, rc, files = -1;
    double speed = 0.0;

    wcsncpy(src, L"/sdcard/DCIM/Camera", MAX_PATH * 2);
    src[MAX_PATH * 2 - 1] = 0;
    dst[0] = 0;
    want[0] = 0;
    /* 非选项参数按顺序当作 远端、本地 */
    {
        int seen = 0;
        for (i = 2; i < argc; i++) {
            if (!_wcsicmp(argv[i], L"--serial")) { i++; continue; }
            if (argv[i][0] == L'-') continue;
            if (seen == 0) {
                wcsncpy(src, argv[i], MAX_PATH * 2);
                src[MAX_PATH * 2 - 1] = 0;
                seen = 1;
            } else if (seen == 1) {
                wcsncpy(dst, argv[i], MAX_PATH * 2);
                dst[MAX_PATH * 2 - 1] = 0;
                seen = 2;
            }
        }
    }
    if (!dst[0]) {
        GetLocalTime(&st);
        GetCurrentDirectoryW(MAX_PATH * 2, dst);
        _snwprintf(dst + wcslen(dst), MAX_PATH * 2 - wcslen(dst),
                   L"\\手机文件_%04d%02d%02d_%02d%02d", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute);
        dst[MAX_PATH * 2 - 1] = 0;
    }
    if (!find_adb(adb, MAX_PATH * 2)) {
        outw(L"%s未找到 adb%s\n请设置 QIT_ADB 指向 adb.exe\n", CL_ERR, CL_OFF);
        return 1;
    }
    rc = pick_device(adb, want, serial, 128);
    if (rc != 0) return rc;

    outw(L"  拉取 %s  ->  %s\n", src, dst);
    _snwprintf(cmd, MAX_PATH * 8, L"\"%s\" -s %s pull \"%s\" \"%s\"", adb, serial, src, dst);
    cmd[MAX_PATH * 8 - 1] = 0;
    rc = run_cap(cmd, buf, sizeof(buf));
    if (rc != 0) {
        outw(L"%s拉取失败%s (code %d)\n", CL_ERR, CL_OFF, rc);
        return 1;
    }
    {
        char *p = strstr(buf, "files pulled");
        if (!p) p = strstr(buf, "file pulled");
        if (p) {
            char *q = p;
            while (q > buf && (q[-1] == ' ' || q[-1] == '\t')) q--;
            while (q > buf && isdigit((unsigned char)q[-1])) q--;
            files = (int)strtol(q, NULL, 10);
        }
        {
            char *s = strstr(buf, "MB/s");
            if (s) {
                char *q = s;
                int k = 0;
                while (q > buf && q[-1] == ' ') q--;
                while (q > buf && (isdigit((unsigned char)q[-1]) || q[-1] == '.') && k < 20) { q--; k++; }
                speed = atof(q);
            }
        }
    }
    outw(L"%sok%s  %d 个文件  %.1f MB/s  ->  %s\n", CL_OK, CL_OFF,
         files > 0 ? files : 0, speed, dst);
    return 0;
}

/* ---------------- big ---------------- */

typedef struct { wchar_t *path; unsigned long long size; } BigItem;
static BigItem *g_big = NULL;
static int g_bigc = 0, g_bigcap = 0;
static unsigned long long g_scan_n = 0;

static void big_push(const wchar_t *path, unsigned long long sz)
{
    if (g_bigc >= g_bigcap) {
        int nc = g_bigcap ? g_bigcap * 2 : 256;
        BigItem *p = (BigItem *)realloc(g_big, (size_t)nc * sizeof(BigItem));
        if (!p) return;
        g_big = p;
        g_bigcap = nc;
    }
    g_big[g_bigc].path = _wcsdup(path);
    g_big[g_bigc].size = sz;
    g_bigc++;
}

static int big_cmp(const void *a, const void *b)
{
    const BigItem *x = (const BigItem *)a, *y = (const BigItem *)b;
    if (x->size < y->size) return 1;
    if (x->size > y->size) return -1;
    return 0;
}

static int big_skip(const wchar_t *name)
{
    return !_wcsicmp(name, L"$Recycle.Bin") ||
           !_wcsicmp(name, L"System Volume Information") ||
           !_wcsicmp(name, L"$WinREAgent");
}

static void big_scan(const wchar_t *dir, unsigned long long minb)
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
        if (fd.cFileName[0] == L'.' &&
            (fd.cFileName[1] == 0 || (fd.cFileName[1] == L'.' && fd.cFileName[2] == 0))) continue;
        _snwprintf(full, MAX_PATH * 2, L"%s\\%s", dir, fd.cFileName);
        full[MAX_PATH * 2 - 1] = 0;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) continue;
            if (big_skip(fd.cFileName)) continue;
            big_scan(full, minb);
        } else {
            unsigned long long sz = ((unsigned long long)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
            g_scan_n++;
            if (sz >= minb) big_push(full, sz);
            if (g_console != INVALID_HANDLE_VALUE && (g_scan_n % 20000) == 0)
                outw(L"\r    扫描 %llu 个文件  命中 %d  ", g_scan_n, g_bigc);
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

static int cmd_big(int argc, wchar_t **argv)
{
    wchar_t root[MAX_PATH * 2] = L"C:\\";
    int i, n = 20, shown;
    double minmb = 100.0;
    unsigned long long minb;
    int seen = 0;
    unsigned long long total_hit = 0;

    for (i = 2; i < argc; i++) {
        if (!_wcsicmp(argv[i], L"--n")) {
            wchar_t v[16];
            if (arg_next(argv, argc, &i, v, 16)) n = _wtoi(v);
        } else if (!_wcsicmp(argv[i], L"--min")) {
            wchar_t v[16];
            if (arg_next(argv, argc, &i, v, 16)) minmb = _wtof(v);
        } else if (argv[i][0] != L'-' && !seen) {
            wcsncpy(root, argv[i], MAX_PATH * 2);
            root[MAX_PATH * 2 - 1] = 0;
            seen = 1;
        }
    }
    if (n < 1) n = 20;
    if (n > 200) n = 200;
    if (minmb < 1) minmb = 100;
    minb = (unsigned long long)(minmb * 1048576.0);

    outw(L"  扫描 %s  阈值 %.0f MB\n", root, minmb);
    big_scan(root, minb);
    if (g_console != INVALID_HANDLE_VALUE) outw(L"\r                                                  \r");

    if (!g_bigc) {
        outw(L"没找到大于 %.0f MB 的文件（共扫 %llu 个）\n", minmb, g_scan_n);
        return 0;
    }
    qsort(g_big, (size_t)g_bigc, sizeof(BigItem), big_cmp);
    shown = g_bigc < n ? g_bigc : n;
    for (i = 0; i < shown; i++) {
        wchar_t sz[32];
        fmt_size(g_big[i].size, sz, 32);
        outw(L"    %8s  %s\n", sz, g_big[i].path);
    }
    for (i = 0; i < g_bigc; i++) total_hit += g_big[i].size;
    {
        wchar_t sz[32];
        fmt_size(total_hit, sz, 32);
        outw(L"%s共 %d 个  合计 %s  扫了 %llu 个文件%s\n", CL_DIM,
             g_bigc, sz, g_scan_n, CL_OFF);
    }
    return 0;
}

/* ---------------- hash ---------------- */

static int hash_one(const wchar_t *path, int md5)
{
    wchar_t hex[80];
    if (!hash_file(path, md5, hex, 80)) {
        outw(L"%s读取失败%s: %s\n", CL_ERR, CL_OFF, path);
        return 0;
    }
    outw(L"%s  %s\n", hex, PathFindFileNameW(path));
    return 1;
}

static int hash_pattern(const wchar_t *pat, int md5, int *ok)
{
    WIN32_FIND_DATAW fd;
    HANDLE h;
    int hit = 0;

    h = FindFirstFileW(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return 0;
    do {
        wchar_t full[MAX_PATH * 2];
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        _snwprintf(full, MAX_PATH * 2, L"%s\\%s", pat, fd.cFileName);
        /* pat 里带通配符，取目录前缀 */
        {
            wchar_t dir[MAX_PATH * 2];
            wchar_t *slash;
            wcsncpy(dir, pat, MAX_PATH * 2);
            dir[MAX_PATH * 2 - 1] = 0;
            slash = wcsrchr(dir, L'\\');
            if (slash) *slash = 0; else dir[0] = 0;
            if (dir[0]) _snwprintf(full, MAX_PATH * 2, L"%s\\%s", dir, fd.cFileName);
            else wcsncpy(full, fd.cFileName, MAX_PATH * 2);
        }
        full[MAX_PATH * 2 - 1] = 0;
        if (hash_one(full, md5)) hit++;
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    (void)ok;
    return hit;
}

static int cmd_hash(int argc, wchar_t **argv)
{
    int i, md5 = 0, files = 0, done = 0;

    for (i = 2; i < argc; i++) {
        if (!_wcsicmp(argv[i], L"--md5")) md5 = 1;
        else if (argv[i][0] != L'-') files++;
    }
    if (!files) {
        outw(L"用法: quiddreQIT hash <文件...> [--md5]\n");
        return 2;
    }
    for (i = 2; i < argc; i++) {
        if (!_wcsicmp(argv[i], L"--md5") || argv[i][0] == L'-') continue;
        if (wcschr(argv[i], L'*') || wcschr(argv[i], L'?')) {
            done += hash_pattern(argv[i], md5, NULL);
        } else if (!exists_w(argv[i])) {
            outw(L"%s找不到%s: %s\n", CL_ERR, CL_OFF, argv[i]);
        } else if (PathIsDirectoryW(argv[i])) {
            outw(L"%s是目录，只处理文件%s: %s\n", CL_ERR, CL_OFF, argv[i]);
        } else {
            done += hash_one(argv[i], md5);
        }
    }
    return done ? 0 : 1;
}

/* ---------------- apk ---------------- */

/* 版本号按点分段比较：a>b 返回 1 */
static int ver_cmp(const wchar_t *a, const wchar_t *b)
{
    const wchar_t *pa = a, *pb = b;
    for (;;) {
        long x = 0, y = 0;
        while (*pa >= L'0' && *pa <= L'9') x = x * 10 + (*pa++ - L'0');
        while (*pb >= L'0' && *pb <= L'9') y = y * 10 + (*pb++ - L'0');
        if (x != y) return x > y ? 1 : -1;
        if (*pa == L'.' && *pb == L'.') { pa++; pb++; continue; }
        if (*pa == L'.') return 1;
        if (*pb == L'.') return -1;
        return 0;
    }
}

/* 在 sdk 根的 build-tools 下挑最高版本目录里的指定工具 */
static int pick_buildtool(const wchar_t *sdkroot, const wchar_t *exe, wchar_t *out, DWORD cch)
{
    wchar_t pat[MAX_PATH * 2], cand[MAX_PATH * 2], best[MAX_PATH * 2], bestver[64];
    WIN32_FIND_DATAW fd;
    HANDLE h;

    best[0] = 0;
    bestver[0] = 0;
    _snwprintf(pat, MAX_PATH * 2, L"%s\\build-tools\\*", sdkroot);
    pat[MAX_PATH * 2 - 1] = 0;
    h = FindFirstFileW(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return 0;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
        if (fd.cFileName[0] == L'.') continue;
        _snwprintf(cand, MAX_PATH * 2, L"%s\\build-tools\\%s\\%s", sdkroot, fd.cFileName, exe);
        cand[MAX_PATH * 2 - 1] = 0;
        if (!exists_w(cand)) continue;
        if (!best[0] || ver_cmp(fd.cFileName, bestver) > 0) {
            wcsncpy(best, cand, MAX_PATH * 2);
            best[MAX_PATH * 2 - 1] = 0;
            wcsncpy(bestver, fd.cFileName, 63);
            bestver[63] = 0;
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    if (!best[0]) return 0;
    wcsncpy(out, best, cch);
    out[cch - 1] = 0;
    return 1;
}

static int find_apk_tool(const wchar_t *envname, const wchar_t *exe, wchar_t *out, DWORD cch)
{
    wchar_t tmp[MAX_PATH * 2], dir[MAX_PATH * 2];
    DWORD n;

    n = GetEnvironmentVariableW(envname, tmp, MAX_PATH * 2);
    if (n && exists_w(tmp)) { wcsncpy(out, tmp, cch); out[cch - 1] = 0; return 1; }

    exe_dir(dir, MAX_PATH * 2);
    _snwprintf(out, cch, L"%s\\%s", dir, exe);
    out[cch - 1] = 0;
    if (exists_w(out)) return 1;

    if (SearchPathW(NULL, exe, NULL, cch, out, NULL)) return 1;

    if (GetEnvironmentVariableW(L"ANDROID_HOME", tmp, MAX_PATH * 2) &&
        pick_buildtool(tmp, exe, out, cch)) return 1;
    if (GetEnvironmentVariableW(L"ANDROID_SDK_ROOT", tmp, MAX_PATH * 2) &&
        pick_buildtool(tmp, exe, out, cch)) return 1;
    if (GetEnvironmentVariableW(L"LOCALAPPDATA", tmp, MAX_PATH * 2)) {
        _snwprintf(dir, MAX_PATH * 2, L"%s\\Android\\Sdk", tmp);
        dir[MAX_PATH * 2 - 1] = 0;
        if (pick_buildtool(dir, exe, out, cch)) return 1;
    }
    if (pick_buildtool(L"C:\\android-sdk", exe, out, cch)) return 1;
    if (pick_buildtool(L"C:\\Android\\Sdk", exe, out, cch)) return 1;
    return 0;
}

/*
 * apksigner.bat 靠 JAVA_HOME 启动 java。这台机器上 JAVA_HOME 可能是坏的，
 * 所以先验一遍，坏了就用 PATH 里的 java 反推一个有效目录塞回去。
 */
static int ensure_java(void)
{
    wchar_t jh[MAX_PATH * 2], jx[MAX_PATH * 2];

    if (GetEnvironmentVariableW(L"JAVA_HOME", jh, MAX_PATH * 2) && jh[0]) {
        _snwprintf(jx, MAX_PATH * 2, L"%s\\bin\\java.exe", jh);
        jx[MAX_PATH * 2 - 1] = 0;
        if (exists_w(jx)) return 1;
    }
    if (SearchPathW(NULL, L"java.exe", NULL, MAX_PATH * 2, jx, NULL)) {
        wchar_t p[MAX_PATH * 2];
        wcsncpy(p, jx, MAX_PATH * 2);
        p[MAX_PATH * 2 - 1] = 0;
        PathRemoveFileSpecW(p);         /* 去掉 java.exe -> bin */
        PathRemoveFileSpecW(p);         /* 去掉 bin -> jdk 根 */
        SetEnvironmentVariableW(L"JAVA_HOME", p);
        return 1;
    }
    return 0;
}

/* 不回显读口令 */
static int read_pass(const wchar_t *prompt, wchar_t *dst, size_t cch)
{
    HANDLE in = GetStdHandle(STD_INPUT_HANDLE);
    DWORD mode = 0, n = 0;
    int have;

    dst[0] = 0;
    have = GetConsoleMode(in, &mode) ? 1 : 0;
    outw(L"%s", prompt);
    if (have) SetConsoleMode(in, mode & ~ENABLE_ECHO_INPUT);
    if (!ReadConsoleW(in, dst, (DWORD)(cch - 1), &n, NULL)) n = 0;
    if (have) SetConsoleMode(in, mode);
    outw(L"\n");
    while (n > 0 && (dst[n - 1] == L'\r' || dst[n - 1] == L'\n')) n--;
    dst[n] = 0;
    return n > 0;
}

static void save_err(const char *msg)
{
    wchar_t td[MAX_PATH * 2], p[MAX_PATH * 2];
    HANDLE f;
    DWORD w = 0;
    if (!GetEnvironmentVariableW(L"TEMP", td, MAX_PATH * 2)) return;
    _snwprintf(p, MAX_PATH * 2, L"%s\\qit_apk_err.txt", td);
    p[MAX_PATH * 2 - 1] = 0;
    f = CreateFileW(p, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return;
    WriteFile(f, msg, (DWORD)strlen(msg), &w, NULL);    CloseHandle(f);
    outw(L"    详情写到 %s\n", p);
}

/* 从 apksigner verify --print-certs 的输出里取 DN 和 SHA-256 */
static int parse_certs(const char *buf, wchar_t *dn, size_t dncch, wchar_t *fp, size_t fpcch)
{
    const char *d = strstr(buf, "certificate DN: ");
    const char *s = strstr(buf, "certificate SHA-256 digest: ");
    int ok = 0;

    dn[0] = fp[0] = 0;
    if (d) {
        const char *p = d + 16;
        const char *e = p;
        int i = 0;
        while (*e && *e != '\r' && *e != '\n') e++;
        while (p < e && i < (int)dncch - 1) {
            dn[i++] = (wchar_t)*p++;
        }
        dn[i] = 0;
        ok = 1;
    }
    if (s) {
        const char *p = s + 28;         /* "certificate SHA-256 digest: " 共 28 字符 */
        int j, k = 0;
        while (*p == ' ') p++;
        for (j = 0; j < 32; j++) {
            char a = p[j * 2], b = p[j * 2 + 1];
            if (!isxdigit((unsigned char)a) || !isxdigit((unsigned char)b)) break;
            if (j) fp[k++] = L':';
            fp[k++] = (wchar_t)toupper(a);
            fp[k++] = (wchar_t)toupper(b);
        }
        fp[k] = 0;
        ok = 1;
    }
    return ok;
}

static int cmd_apk(int argc, wchar_t **argv)
{
    wchar_t in[MAX_PATH * 2], out[MAX_PATH * 2], ks[MAX_PATH * 2], alias[64], tmp1[MAX_PATH * 2];
    wchar_t zal[MAX_PATH * 2], sig[MAX_PATH * 2], cmd[MAX_PATH * 8], pw[128], hex[80];
    char buf[96 * 1024];
    char vbuf[16 * 1024];
    wchar_t dn[512], fp[128];
    int i, rc, only_verify = 0;
    DWORD t0;
    unsigned long long size = 0;

    in[0] = out[0] = ks[0] = alias[0] = 0;
    for (i = 2; i < argc; i++) {
        if (!_wcsicmp(argv[i], L"--out")) arg_next(argv, argc, &i, out, MAX_PATH * 2);
        else if (!_wcsicmp(argv[i], L"--ks")) arg_next(argv, argc, &i, ks, MAX_PATH * 2);
        else if (!_wcsicmp(argv[i], L"--alias")) arg_next(argv, argc, &i, alias, 64);
        else if (!_wcsicmp(argv[i], L"--verify")) only_verify = 1;
        else if (argv[i][0] != L'-' && !in[0]) {
            wcsncpy(in, argv[i], MAX_PATH * 2);
            in[MAX_PATH * 2 - 1] = 0;
        }
    }
    if (!in[0]) {
        outw(L"用法: quiddreQIT apk <文件.apk> [--out 文件名] [--ks 密钥库] [--alias 别名] [--verify]\n");
        return 2;
    }
    if (!exists_w(in)) {
        outw(L"%s找不到文件%s: %s\n", CL_ERR, CL_OFF, in);
        return 1;
    }
    if (!find_apk_tool(L"QIT_APKSIGNER", L"apksigner.bat", sig, MAX_PATH * 2)) {
        outw(L"%s未找到 apksigner%s\n装 Android SDK Build-Tools，或用 QIT_APKSIGNER 指定\n", CL_ERR, CL_OFF);
        return 1;
    }
    if (!ensure_java()) {
        outw(L"%s没有可用的 Java%s，apksigner 需要 JDK\n", CL_ERR, CL_OFF);
        return 1;
    }

    /* 只验签：打印现有签名，不改文件 */
    if (only_verify) {
        _snwprintf(cmd, MAX_PATH * 8, L"cmd /c \"\"%s\" verify --print-certs \"%s\"\"", sig, in);
        cmd[MAX_PATH * 8 - 1] = 0;
        rc = run_cap(cmd, vbuf, sizeof(vbuf));
        if (rc != 0) {
            outw(L"%s未签名或签名无效%s\n", CL_ERR, CL_OFF);
            return 1;
        }
        parse_certs(vbuf, dn, 512, fp, 128);
        outw(L"%s已签名%s  %s\n", CL_OK, CL_OFF, PathFindFileNameW(in));
        if (dn[0]) outw(L"    证书  %s\n", dn);
        if (fp[0]) outw(L"    指纹  %s\n", fp);
        return 0;
    }

    if (!find_apk_tool(L"QIT_ZIPALIGN", L"zipalign.exe", zal, MAX_PATH * 2)) {
        outw(L"%s未找到 zipalign%s\n", CL_ERR, CL_OFF);
        return 1;
    }
    if (!alias[0]) {
        if (!GetEnvironmentVariableW(L"QIT_KS_ALIAS", alias, 64)) wcscpy(alias, L"quiddre");
    }
    if (!ks[0]) {
        wchar_t up[MAX_PATH * 2];
        if (GetEnvironmentVariableW(L"QIT_KS", ks, MAX_PATH * 2) && exists_w(ks)) {
            /* 用环境变量里的 */
        } else if (GetEnvironmentVariableW(L"USERPROFILE", up, MAX_PATH * 2)) {
            _snwprintf(ks, MAX_PATH * 2, L"%s\\.quiddre\\quiddre.jks", up);
            ks[MAX_PATH * 2 - 1] = 0;
        }
    }
    if (!ks[0] || !exists_w(ks)) {
        outw(L"%s找不到密钥库%s，用 --ks 或 QIT_KS 指定\n", CL_ERR, CL_OFF);
        return 1;
    }

    if (!GetEnvironmentVariableW(L"QIT_KS_PASS", pw, 128)) {
        if (!read_pass(L"签名口令: ", pw, 128)) {
            outw(L"%s口令为空%s，也可以设 QIT_KS_PASS 环境变量\n", CL_ERR, CL_OFF);
            return 1;
        }
    }
    SetEnvironmentVariableW(L"QIT_KS_PASS", pw);

    if (!out[0]) {
        wchar_t *dot;
        wcsncpy(out, in, MAX_PATH * 2);
        out[MAX_PATH * 2 - 1] = 0;
        dot = wcsrchr(out, L'.');
        if (dot && wcslen(dot) == 4) *dot = 0;
        wcsncat(out, L"-signed.apk", MAX_PATH * 2 - wcslen(out) - 1);
    }

    t0 = GetTickCount();
    _snwprintf(tmp1, MAX_PATH * 2, L"%s.qitalign.tmp", in);
    tmp1[MAX_PATH * 2 - 1] = 0;
    _snwprintf(cmd, MAX_PATH * 8, L"\"%s\" -p -f 4 \"%s\" \"%s\"", zal, in, tmp1);
    cmd[MAX_PATH * 8 - 1] = 0;
    if (run_quiet(cmd) != 0) {
        DeleteFileW(tmp1);
        outw(L"%s对齐失败%s，可能不是合法 apk\n", CL_ERR, CL_OFF);
        return 1;
    }

    DeleteFileW(out);
    _snwprintf(cmd, MAX_PATH * 8,
               L"cmd /c \"\"%s\" sign --ks \"%s\" --ks-key-alias %s "
               L"--ks-pass env:QIT_KS_PASS --key-pass env:QIT_KS_PASS --out \"%s\" \"%s\"\"",
               sig, ks, alias, out, tmp1);
    cmd[MAX_PATH * 8 - 1] = 0;
    rc = run_cap(cmd, buf, sizeof(buf));
    DeleteFileW(tmp1);
    if (rc != 0) {
        outw(L"%s签名失败%s\n", CL_ERR, CL_OFF);
        if (buf[0]) save_err(buf);
        return 1;
    }

    {
        WIN32_FILE_ATTRIBUTE_DATA ad;
        if (GetFileAttributesExW(out, GetFileExInfoStandard, &ad))
            size = ((unsigned long long)ad.nFileSizeHigh << 32) | ad.nFileSizeLow;
    }
    hash_file(out, 0, hex, 80);

    vbuf[0] = 0;
    _snwprintf(cmd, MAX_PATH * 8, L"cmd /c \"\"%s\" verify --print-certs \"%s\"\"", sig, out);
    cmd[MAX_PATH * 8 - 1] = 0;
    if (run_cap(cmd, vbuf, sizeof(vbuf)) == 0) parse_certs(vbuf, dn, 512, fp, 128);

    outw(L"%sok%s  %s  ->  %s\n", CL_OK, CL_OFF, PathFindFileNameW(in), PathFindFileNameW(out));
    outw(L"    %.1f MB  %.1f 秒\n", (double)size / 1048576.0, (GetTickCount() - t0) / 1000.0);
    if (hex[0]) outw(L"    SHA256  %s\n", hex);
    if (dn[0]) outw(L"    证书    %s\n", dn);
    if (fp[0]) outw(L"    指纹    %s\n", fp);
    return 0;
}
