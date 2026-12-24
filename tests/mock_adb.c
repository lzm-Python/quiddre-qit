/* mock adb for QIT info parsing test
 * 用法：set QIT_ADB=<这个 exe>，然后 quiddreQIT info
 * 假装插了一台三星 SM-G955F，用来验证字段解析，不碰真机
 */
#include <stdio.h>
#include <string.h>
#include <fcntl.h>
#include <io.h>

static void prop(const char *k)
{
    if (!strcmp(k, "ro.product.brand")) puts("samsung");
    else if (!strcmp(k, "ro.product.model")) puts("SM-G955F");
    else if (!strcmp(k, "ro.product.marketname")) puts("Galaxy S8+");
    else if (!strcmp(k, "ro.build.version.release")) puts("9");
    else if (!strcmp(k, "ro.build.version.sdk")) puts("28");
    else if (!strcmp(k, "ro.build.display.id")) puts("PPR1.180610.011.G955FXXUCDVG4");
    else if (!strcmp(k, "ro.product.cpu.abi")) puts("arm64-v8a");
    else if (!strcmp(k, "ro.serialno")) puts("R58M12ABCDE");
    else if (!strcmp(k, "persist.radio.imei")) puts("354879061234567");
    else puts("");
}

static void parcel(const char *imei)
{
    int i, n = (int)strlen(imei);
    puts("Result: Parcel(");
    for (i = 0; i < n; i += 4) {
        int k;
        printf("  0x%08x: ", i * 4);
        for (k = 0; k < 4; k++) {
            int idx = i + k;
            if (idx < n) printf("00%02x ", (unsigned char)imei[idx]);
            else printf("0000 ");
        }
        printf("\n");
    }
    puts("   )");
}

int main(int argc, char **argv)
{
    const char *a = argc > 1 ? argv[1] : "";
    const char *sh = argc > 4 ? argv[4] : "";

    /* 截屏要吐二进制，必须先关掉 stdout 的 CRLF 转换 */
    _setmode(_fileno(stdout), _O_BINARY);

    if (argc > 1 && !strcmp(a, "devices")) {
        puts("List of devices attached");
        puts("R58M12ABCDE\tdevice product:dream2lte model:SM_G955F");
        puts("");
        return 0;
    }
    if (!strcmp(a, "get-serialno") || (argc > 3 && !strcmp(argv[3], "get-serialno"))) {
        puts("R58M12ABCDE");
        return 0;
    }
    if (!strcmp(sh, "getprop")) { prop(argc > 5 ? argv[5] : ""); return 0; }

    /* exec-out screencap -p：吐一张 1080x1920 的假 PNG 头 */
    if (!strcmp(sh, "screencap")) {
        static const unsigned char png[] = {
            0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A,
            0x00, 0x00, 0x00, 0x0D, 0x49, 0x48, 0x44, 0x52,
            0x00, 0x00, 0x04, 0x38, 0x00, 0x00, 0x07, 0x80,
            0x08, 0x06, 0x00, 0x00, 0x00,
            0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4E, 0x44,
            0xAE, 0x42, 0x60, 0x82
        };
        fwrite(png, 1, sizeof(png), stdout);
        return 0;
    }
    /* pull：只回一句统计，QIT 靠这句话取文件数与速度 */
    if (!strcmp(a, "pull") || (argc > 3 && !strcmp(argv[3], "pull"))) {
        puts("1 file pulled. 3.4 MB/s (1234567 bytes in 0.345s)");
        return 0;
    }
    /* reboot 系目标 */
    if (argc > 3 && (!strcmp(argv[3], "reboot") || !strcmp(argv[3], "reboot_normal"))) {
        return 0;
    }

    if (!strcmp(sh, "cat") && argc > 5) {
        const char *p = argv[5];
        if (strstr(p, "charge_full_design")) puts("3500000");
        else if (strstr(p, "charge_full")) puts("3210000");
        else if (strstr(p, "wlan0/address")) puts("ac:5f:3e:11:22:33");
        else if (strstr(p, "hci0/address")) puts("ac:5f:3e:44:55:66");
        else puts("");
        return 0;
    }
    if (!strcmp(sh, "settings") && argc > 5 && !strcmp(argv[5], "get")) {
        puts("null");
        return 0;
    }
    if (!strcmp(sh, "dumpsys") && argc > 5) {
        if (!strcmp(argv[5], "battery")) {
            puts("Current Battery Service state:");
            puts("  AC powered: false");
            puts("  level: 87");
            puts("  voltage: 4185");
            puts("  temperature: 312");
            puts("  health: 2");
            puts("  status: 2");
            return 0;
        }
        if (!strcmp(argv[5], "iphonesubinfo")) {
            puts("Permission Denial: can't dump phone info");
            return 0;
        }
    }
    if (!strcmp(sh, "service") && argc > 7 && !strcmp(argv[6], "iphonesubinfo")) {
        if (!strcmp(argv[7], "1")) parcel("354879061234567");
        else if (!strcmp(argv[7], "2")) parcel("354879061234575");
        else puts("Result: Parcel(00000000    '....')");
        return 0;
    }
    if (!strcmp(sh, "wm") && argc > 5) {
        if (!strcmp(argv[5], "density")) puts("Physical density: 560");
        else puts("Physical size: 1440x2960");
        return 0;
    }
    if (!strcmp(sh, "df")) {
        puts("Filesystem       1K-blocks     Used Available Use% Mounted on");
        puts("/dev/block/dm-4  120000000 47000000  73000000  40% /data");
        return 0;
    }
    if (!strcmp(sh, "id")) { puts("uid=2000(shell) gid=2000(shell) groups=2000(shell)"); return 0; }
    if (!strcmp(sh, "which")) { puts(""); return 0; }
    return 0;
}
