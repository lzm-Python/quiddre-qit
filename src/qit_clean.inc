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
