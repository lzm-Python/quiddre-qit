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
            {
                wchar_t vs[32], ts[32];
                int vmv = volt[0] ? _wtoi(volt) : 0;
                int t10 = temp[0] ? _wtoi(temp) : 0;
                if (vmv >= 1000 && vmv <= 5000) _snwprintf(vs, 32, L"%.2fV", vmv / 1000.0);
                else wcscpy(vs, L"-");          /* 设备没填电压时不显示 0.00V */
                if (t10 > 0) _snwprintf(ts, 32, L"%.1f℃", t10 / 10.0);
                else wcscpy(ts, L"-");
                outw(L"电池: %s%%  %s  %s  %s\n",
                     level[0] ? level : L"?", hs, vs, ts);
            }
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
