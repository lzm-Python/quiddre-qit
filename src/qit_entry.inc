/* ---------------- help ---------------- */

static void usage(void)
{
    outw(L"quiddreQIT %s\n\n", QIT_VER);
    outw(L"  unzip <压缩包>     解压到当前目录\n");
    outw(L"  clean [--dry]      清理 C 盘垃圾（--deep 加清组件存储）\n");
    outw(L"  info               读取已连接手机信息\n");
    outw(L"  apk <文件.apk>     对齐并签名（--verify 只验签）\n");
    outw(L"  shot [--n 张数]    用手机截屏，落到当前目录\n");
    outw(L"  pull [远端] [本地] 拉手机文件，默认相机目录\n");
    outw(L"  dev <目标>         切 bootloader / edl / download / recovery\n");
    outw(L"  big [目录]         扫大文件，默认 C 盘 100 MB 以上\n");
    outw(L"  hash <文件...>     SHA256（--md5 换 MD5）\n");
    outw(L"  about              版权与开源说明\n\n");
    outw(L"%s中文别名：解压 / 清理 / 信息 / 签名 / 截屏 / 拉取 / 模式 / 大文件 / 校验 / 关于%s\n",
         CL_DIM, CL_OFF);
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

static void help_apk(void)
{
    outw(L"quiddreQIT apk <文件.apk> [--out 文件名] [--ks 密钥库] [--alias 别名] [--verify]\n\n");
    outw(L"  先把 apk 做 4K 对齐，再用 apksigner 签名，最后自己算一遍\n");
    outw(L"  SHA256 和证书指纹。发版前一条命令就够。\n\n");
    outw(L"  默认密钥库 %s\\.quiddre\\quiddre.jks，默认别名 quiddre，\n", L"%USERPROFILE%");
    outw(L"  都可用 QIT_KS / QIT_KS_ALIAS 或参数改。\n\n");
    outw(L"  口令优先读 QIT_KS_PASS 环境变量；没设就在终端里问，输入不回显。\n");
    outw(L"  口令不会出现在命令行参数里。\n\n");
    outw(L"  --out     输出文件名，默认在原文件名后加 -signed\n");
    outw(L"  --verify  只验签，打印现有证书与指纹，不改文件\n\n");
    outw(L"  zipalign 和 apksigner 从 Android SDK Build-Tools 里自动挑最高版本；\n");
    outw(L"  JAVA_HOME 坏了会用 PATH 里的 java 自己修一遍。\n\n");
    outw(L"  签名完不能再改包内文件，改了要重新签。\n");
}

static void help_shot(void)
{
    outw(L"quiddreQIT shot [--n 张数] [--out 目录] [--serial 设备]\n\n");
    outw(L"  用 adb exec-out 直接抓屏，PNG 原样落盘，不压缩不缩放。\n");
    outw(L"  文件名 shot_年月日_时分秒.png，连拍会加序号。\n\n");
    outw(L"  --n      拍几张，默认 1，最多 50，张与张之间停 0.3 秒\n");
    outw(L"  --out    存到哪个目录，默认当前目录\n");
    outw(L"  --serial 连着多台时指定一台\n\n");
    outw(L"  输出每张的分辨率和体积，最后一行是总数与耗时。\n");
}

static void help_pull(void)
{
    outw(L"quiddreQIT pull [远端路径] [本地目录] [--serial 设备]\n\n");
    outw(L"  从手机往外拷文件，整目录也行。\n\n");
    outw(L"  默认拉 /sdcard/DCIM/Camera 到当前目录下 手机文件_日期时间。\n");
    outw(L"  远端路径写 / 开头的绕对路径，比如 /sdcard/Download。\n");
}

static void help_dev(void)
{
    outw(L"quiddreQIT dev <目标> [--serial 设备]\n\n");
    outw(L"  让手机重启到指定模式，省得记 adb 参数。\n\n");
    outw(L"  bootloader / fastboot   进 fastboot 刷机\n");
    outw(L"  edl / 9008              进 EDL 深刷模式\n");
    outw(L"  download / odin         三星 Odin 模式\n");
    outw(L"  recovery                进 recovery\n");
    outw(L"  sideload                进 adb sideload\n");
    outw(L"  reboot / normal         正常重启\n\n");
    outw(L"  不是所有机型都认 edl 和 download，拒绝就说明不支持。\n");
}

static void help_big(void)
{
    outw(L"quiddreQIT big [目录] [--n 条数] [--min 兆数]\n\n");
    outw(L"  递归扫目录，按体积从大到小列出来。默认 C 盘、100 MB、前 20 条。\n\n");
    outw(L"  跳过回收站和 System Volume Information，不跟符号链接，避免\n");
    outw(L"  绕圈。扫全盘要一会儿，终端里会滚动显示已扫文件数。\n\n");
    outw(L"  结尾给出命中总数和合计体积，用来判断空间到底被谁吃了。\n");
}

static void help_hash(void)
{
    outw(L"quiddreQIT hash <文件...> [--md5]\n\n");
    outw(L"  算 SHA256，加 --md5 换成 MD5。每个文件一行，hash 在前文件名在后。\n\n");
    outw(L"  通配符自己展开，cmd 里写 *.apk 就能一次算完。目录不支持，\n");
    outw(L"  先用 big 或资源管理器定位。\n");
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
    if (!_wcsicmp(s, L"apk") || !_wcsicmp(s, L"sign") || !_wcsicmp(s, L"签名")) return L"apk";
    if (!_wcsicmp(s, L"shot") || !_wcsicmp(s, L"screen") || !_wcsicmp(s, L"截屏") ||
        !_wcsicmp(s, L"截图")) return L"shot";
    if (!_wcsicmp(s, L"pull") || !_wcsicmp(s, L"拉取")) return L"pull";
    if (!_wcsicmp(s, L"dev") || !_wcsicmp(s, L"mode") || !_wcsicmp(s, L"模式")) return L"dev";
    if (!_wcsicmp(s, L"big") || !_wcsicmp(s, L"大文件")) return L"big";
    if (!_wcsicmp(s, L"hash") || !_wcsicmp(s, L"校验")) return L"hash";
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
        if (!wcscmp(c, L"apk")) return cmd_apk(argc, argv);
        if (!wcscmp(c, L"shot")) return cmd_shot(argc, argv);
        if (!wcscmp(c, L"pull")) return cmd_pull(argc, argv);
        if (!wcscmp(c, L"dev")) return cmd_dev(argc, argv);
        if (!wcscmp(c, L"big")) return cmd_big(argc, argv);
        if (!wcscmp(c, L"hash")) return cmd_hash(argc, argv);
        if (!wcscmp(c, L"about")) { about(); return 0; }
        if (!wcscmp(c, L"version")) { outw(L"%s\n", QIT_VER); return 0; }
        /* help */
        if (argc >= 3) {
            const wchar_t *t = canon(argv[2]);
            if (t && !wcscmp(t, L"unzip")) { help_unzip(); return 0; }
            if (t && !wcscmp(t, L"clean")) { help_clean(); return 0; }
            if (t && !wcscmp(t, L"info")) { help_info(); return 0; }
            if (t && !wcscmp(t, L"apk")) { help_apk(); return 0; }
            if (t && !wcscmp(t, L"shot")) { help_shot(); return 0; }
            if (t && !wcscmp(t, L"pull")) { help_pull(); return 0; }
            if (t && !wcscmp(t, L"dev")) { help_dev(); return 0; }
            if (t && !wcscmp(t, L"big")) { help_big(); return 0; }
            if (t && !wcscmp(t, L"hash")) { help_hash(); return 0; }
        }
        usage();
        return 0;
    }
}
