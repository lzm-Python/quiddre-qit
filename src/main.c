/*
 * quiddreQIT - Quiddre QIT command line toolkit
 * modules: unzip / clean / info / apk / shot / pull / dev / big / hash
 * build:   see build.bat (mingw-w64 gcc, static, single exe)
 *
 * 源码按模块切成几个 .inc 片段，全部由本文件 #include 进来。
 * 编译时仍然是同一个翻译单元，片段之间的 static 函数可以直接互相调用，
 * 不需要头文件声明，也不会拆出多个 .o，产物依然是一个 exe。
 * 好处是分工清楚：改哪个模块就只动那个文件。
 */

#include "qit_core.inc"      /* 头文件、宏、控制台、进程、杂项、7-Zip */
#include "qit_unzip.inc"     /* unzip：7-Zip 调用与 GBK 文件名嗅探 */
#include "qit_clean.inc"     /* clean：分类清理与报量 */
#include "qit_info.inc"      /* info：adb 读取手机硬件信息 */
#include "qit_tools.inc"     /* apk / shot / pull / dev / big / hash */
#include "qit_entry.inc"     /* help、命令分发、wmain */
