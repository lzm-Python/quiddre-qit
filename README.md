# quiddreQIT

Quiddre 的命令行工具集。纯终端，无界面，单文件 exe，不依赖运行时。

## 命令

```
quiddreQIT unzip <文件.zip>    解压到当前目录
quiddreQIT clean               清理 C 盘垃圾，输出释放量
quiddreQIT clean --dry         只统计不删除
quiddreQIT info                读取已连接手机的硬件信息
```

## unzip

底层调用 7-Zip。程序按顺序找 7z：`QIT_7Z` 环境变量 → exe 同目录的 `7za.exe`/`7z.exe` → PATH → 注册表 → 默认安装路径 → 内嵌副本（7-Zip 26.06 x64 的独立 `7za.exe`，首次使用时释放到 `%LOCALAPPDATA%\Quiddre\QIT\7za.exe`）。

所以机器上没装 7-Zip 也能用；装了则优先用系统那份。解压走 `x -y`，覆盖同名文件，全程静默，只回一行结果。

## clean

需要管理员权限，非管理员启动时会自己弹 UAC 提权。清理项：

- 用户 Temp、系统 Temp、Prefetch
- Windows Update 下载缓存（SoftwareDistribution\Download）
- 各盘回收站（直接删 `$Recycle.Bin`，不走 Shell 接口，避免卡住）
- 缩略图 / 图标缓存、IE 与 Edge 缓存、DirectX 着色器缓存、CrashDumps
- 内存转储、内核报告、Windows 错误报告 WER
- 休眠文件（`powercfg /h off`，会同时关闭快速启动）

数字取 C 盘可用空间的差值，所以回收站和休眠文件这两块大容量也算得进去。`--dry` 只统计不删，非管理员也能跑，但系统目录统计不全。

## info

依赖 adb。查找顺序：`QIT_ADB` 环境变量 → exe 同目录 → PATH → `%LOCALAPPDATA%\Android\Sdk\platform-tools` → 常见路径。

输出字段：型号、市场名、品牌、Android 版本与 SDK、固件版本、串号（`get-serialno` → `ro.serialno` → `ro.boot.serialno`）、CPU 架构、IMEI、电池、容量健康、屏幕分辨率。

IMEI 有三条路：`dumpsys iphonesubinfo` 的 Device ID、`service call iphonesubinfo 1` 的 Parcel 解码、`persist.radio.imei`。Android 10 以后没有 root 基本都读不到，这时会明确写“未获取（Android 10+ 需 root）”，不会编一个假数字。

电池健康度用 `/sys/class/power_supply/battery/charge_full` 与 `charge_full_design` 算实际容量比；节点不可读时退到 `dumpsys battery` 的 health 状态（良好 / 过热 / 损坏等）。

## 中文

源码全程用宽字符（`wmain`、`_vsnwprintf`、`GetCommandLineW` 一条链），所以中文路径、中文文件名、中文压缩包名都不会丢字。

输出分两条路：

- 在 CMD / PowerShell 窗口里，用 `WriteConsoleW` 直写 Unicode，不经过代码页转换，避免 GBK 与 UTF-8 互相猜错。
- 输出被重定向到文件时，自动切成 UTF-8 并在开头写 BOM，记事本、Excel、VS Code 都能直接认；管道输出不加 BOM，不污染下游字节流。

如果 CMD 里显示成方块，是控制台字体不带中文字形，右键标题栏 → 属性 → 字体改成「新宋体」即可，跟程序无关。

## 构建

```
build.bat C:\path\to\mingw64\bin
```

需要 mingw-w64 的 gcc 与 windres。产物 `dist\quiddreQIT.exe`，约 1.3 MB，其中 1.27 MB 是内嵌的 7za.exe。

## 源码结构

```
src/main.c      全部逻辑
src/rsrc.rc     资源声明，把 vendor/7za.exe 编成 RCDATA
vendor/7za.exe  7-Zip 26.06 独立控制台版（x64）。二进制不入库，构建前自行放入
tests/mock_adb.c 假 adb，用来验证 info 的解析分支
build.bat       构建脚本，vendor 里没有 7za.exe 时会自动改成不内嵌版本
```

## 返回码

`0` 成功，`1` 出错，`2` 用法错误，`3` 未检测到设备，`5` 提权被取消。