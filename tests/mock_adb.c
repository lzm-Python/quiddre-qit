/* mock adb for QIT info parsing test */
#include <stdio.h>
#include <string.h>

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

int main(int argc, char **argv)
{
    const char *a = argc > 1 ? argv[1] : "";
    if (argc > 1 && !strcmp(a, "devices")) {
        puts("List of devices attached");
        puts("R58M12ABCDE\tdevice product:dream2lte model:SM_G955F");
        puts("");
        return 0;
    }
    if (argc > 4 && !strcmp(argv[4], "getprop")) { prop(argc > 5 ? argv[5] : ""); return 0; }
    if (argc > 1 && !strcmp(a, "get-serialno")) { puts("R58M12ABCDE"); return 0; }
    if (argc > 4 && !strcmp(argv[4], "cat")) {
        if (strstr(argv[5], "charge_full_design")) puts("3500000");
        else if (strstr(argv[5], "charge_full")) puts("3210000");
        else puts("");
        return 0;
    }
    if (argc > 4 && !strcmp(argv[4], "dumpsys")) {
        if (argc > 5 && !strcmp(argv[5], "battery")) {
            puts("Current Battery Service state:");
            puts("  AC powered: false");
            puts("  level: 87");
            puts("  voltage: 4185");
            puts("  temperature: 312");
            puts("  health: 2");
            puts("  status: 2");
            return 0;
        }
        if (argc > 5 && !strcmp(argv[5], "iphonesubinfo")) {
            puts("Permission Denial: can't dump phone info");
            return 0;
        }
    }
    if (argc > 4 && !strcmp(argv[4], "wm")) { puts("Physical size: 1440x2960"); return 0; }
    if (argc > 4 && !strcmp(argv[4], "service")) {
        puts("Result: Parcel(");
        puts("  0x00000000: 00330035 00340035 00370038 00390036 '5.4.5.8.7.6.9.'");
        puts("  0x00000010: 00310030 00330032 00350034 00370036 '0.1.2.3.4.5.6.7.'");
        puts("  0x00000020: 00300000                            '..'");
        return 0;
    }
    return 0;
}
