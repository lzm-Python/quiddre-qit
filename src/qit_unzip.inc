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
