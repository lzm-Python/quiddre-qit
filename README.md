# quiddreQIT

Quiddre 的命令行工具集。纯终端，无界面，单文件 exe，不依赖运行时。

## 命令

```
quiddreQIT unzip <压缩包>      解压到当前目录
quiddreQIT clean               清理 C 盘垃圾，按类别输出释放量
quiddreQIT clean --dry         只统计不删除
quiddreQIT clean --deep        额外清组件存储（DISM，耗时几分钟）
quiddreQIT info                读取已连接手机的硬件信息
quiddreQIT about               版权与开源说明
quiddreQIT help <命令>          单个命令的详细说明
```

中文别名：`解压` `清理` `信息` `关于` `帮助`。

## unzip

底层调用 7-Zip，zip / 7z / rar / tar / gz / xz / iso 都能开。程序按顺序找 7z：`QIT_7Z` 环境变量 → exe 同目录的 `7za.exe`/`7z.exe` → PATH → 注册表 → 默认安装路径 → 内嵌副本（7-Zip 26.06 x64 的独立 `7za.exe`，首次使用时释放到 `%LOCALAPPDATA%\Quiddre\QIT\7za.exe`）。

所以机器上没装 7-Zip 也能用；装了则优先用系统那份。解压走 `x -y`，覆盖同名文件，全程静默，只回结果。

文件名乱码的处理：老式 zip（Windows 自带压缩、部分 WinRAR、Linux 上打包的中文包）文件名常是 GBK 且不带 UTF-8 标志位。程序直接读 zip 中央目录，判断「有非 ASCII 名字且没有 UTF-8 标志」，命中就按 GBK 解码，输出里会标一行「文件名按 GBK 解码」。带 UTF-8 标志的包不受影响。

## clean

需要管理员权限，非管理员启动时会自己弹 UAC 提权。按类别统计，每类一行，最后一行是总数：

- 系统与临时：`C:\Windows\Temp`、用户 Temp、Prefetch、Windows 更新下载缓存、CrashDumps、DirectX 着色器缓存、IE/Edge 缓存
- 缩略图缓存：`thumbcache_*.db`、`iconcache_*.db`
- 错误报告：WER、`MEMORY.DMP`、其它 `.dmp`
- 浏览器缓存：Chrome、Edge、Firefox 各 profile 的 Cache / Code Cache / GPUCache / CacheStorage
- 微信缓存：`WeChat Files\*\FileStorage\Cache`、`xwechat_files\*\cache`
- 回收站：直接删各盘 `$Recycle.Bin`，不走 Shell 接口，避免卡住
- 旧系统备份：`C:\Windows.old`
- 休眠文件：`powercfg /h off`，会同时关闭快速启动
- `--deep`：`dism /online /cleanup-image /startcomponentcleanup`，清组件存储，不单独计量

释放量优先取 C 盘可用空间的差值，所以回收站、休眠文件、Windows.old 这些大块也算得进去；取不到时退回已删文件体积之和。`--dry` 只统计不删，非管理员也能跑，但系统目录统计不全。

## info

依赖 adb。查找顺序：`QIT_ADB` 环境变量 → exe 同目录 → PATH → `%LOCALAPPDATA%\Android\Sdk\platform-tools` → 常见路径。

输出字段：型号、市场名、品牌、Android 版本与 SDK、固件版本、串号（`get-serialno` → `ro.serialno` → `ro.boot.serialno`）、CPU 架构、IMEI（双卡分列 IMEI / IMEI2）、WiFi MAC、蓝牙 MAC、电池电量与电压温度、容量健康、存储占用、屏幕分辨率与密度、root 状态。

IMEI 有三条路：`dumpsys iphonesubinfo` 的 Device ID、`service call iphonesubinfo N`（槽位 1~3）的 Parcel 解码、`persist.radio.imei`。Parcel 解码只取冒号之后的四位十六进制组，行首的 `0x00000030` 地址不会被当成字符 `0`。Android 10 以后没有 root 基本读不到，这时会明确写“未获取（Android 10+ 需 root）”，不会编一个假数字。

电池健康度用 `/sys/class/power_supply/battery/charge_full` 与 `charge_full_design` 算实际容量比；节点不可读时退到 `dumpsys battery` 的 health 状态（良好 / 过热 / 损坏等）。

串号里带冒号的视作无线 adb 连接，会标注出来。adb 没有设备时，若同目录或 PATH 里有 `fastboot.exe`，会顺手看一眼是不是停在 fastboot 模式。

## 中文

源码全程用宽字符（`wmain`、`_vsnwprintf`、`GetCommandLineW` 一条链），所以中文路径、中文文件名、中文压缩包名都不会丢字。

输出分两条路：

- 在 CMD / PowerShell 窗口里，用 `WriteConsoleW` 直写 Unicode，不经过代码页转换，避免 GBK 与 UTF-8 互相猜错。控制台开了虚拟终端时用 ANSI 上色（ok 绿、错误红、次要信息灰），`QIT_NO_COLOR=1` 可关。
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

## 环境变量

```
QIT_7Z          指定 7z 可执行文件
QIT_ADB         指定 adb.exe
QIT_NO_ELEVATE  clean 不提权，按当前权限跑（测试用）
QIT_NO_COLOR    关掉颜色
```

## 返回码

`0` 成功，`1` 出错，`2` 用法错误，`3` 未检测到设备，`5` 提权被取消。
