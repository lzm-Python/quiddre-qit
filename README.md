# quiddreQIT

Quiddre 的命令行工具集。纯终端，无界面，单文件 exe，不依赖运行时。

## 命令

```
quiddreQIT unzip <压缩包>      解压到当前目录
quiddreQIT clean               清理 C 盘垃圾，按类别输出释放量
quiddreQIT clean --dry         只统计不删除
quiddreQIT clean --deep        额外清组件存储（DISM，耗时几分钟）
quiddreQIT info                读取已连接手机的硬件信息
quiddreQIT apk <文件.apk>      对齐并签名，打印 SHA256 与证书指纹
quiddreQIT apk <文件.apk> --verify   只验签，看现有证书
quiddreQIT shot [--n 张数]     手机截屏，PNG 落到当前目录
quiddreQIT pull [远端] [本地]  从手机往外拷文件
quiddreQIT dev <目标>          切 bootloader / edl / download / recovery
quiddreQIT big [目录]          扫大文件，默认 C 盘 100 MB 以上
quiddreQIT hash <文件...>      SHA256，--md5 换 MD5
quiddreQIT about               版权与开源说明
quiddreQIT help <命令>          单个命令的详细说明
```

中文别名：`解压` `清理` `信息` `签名` `截屏` `拉取` `模式` `大文件` `校验` `关于` `帮助`。`截图` 也算 `shot`，`sign` 也算 `apk`。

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

## apk

发版前一条命令：先 4K 对齐，再 apksigner 签名，最后自己算一遍 SHA256 和证书指纹。

```
quiddreQIT apk QuiddreShop-1.0.0.apk
quiddreQIT apk 未签名.apk --out 成品.apk
quiddreQIT apk 某个包.apk --verify
```

- 默认密钥库 `%USERPROFILE%\.quiddre\quiddre.jks`，默认别名 `quiddre`，可用 `--ks` / `--alias` 或 `QIT_KS` / `QIT_KS_ALIAS` 改。
- 口令优先读 `QIT_KS_PASS`；没设就在终端里问，输入不回显。口令只通过环境变量传给子进程，不出现在命令行参数里，也不会写进源码。
- zipalign 与 apksigner 从 Android SDK Build-Tools 里自动挑版本号最高的目录；也可用 `QIT_ZIPALIGN` / `QIT_APKSIGNER` 指定。
- `apksigner.bat` 依赖 `JAVA_HOME`。这个变量指错了（常见于手动改过环境变量又删了 JDK）会用 PATH 里的 `java.exe` 反推一个有效 JDK 根目录再继续，不用手工修。
- `--verify` 只验证不签名，能看出一个包到底是 debug 签的还是正式签的、指纹是多少。收二手包、验是不是官方原签时用这个。
- 签名完不能再改包内文件，改了要重新签，否则装不上。

## shot

```
quiddreQIT shot
quiddreQIT shot --n 10
quiddreQIT shot --out D:\照片 --serial R58M12ABCDE
```

走 `adb exec-out screencap -p`，PNG 原样落盘，不经过文本缓冲，不压缩不缩放。文件名 `shot_年月日_时分秒.png`，连拍加 `_1` `_2`。每张会报分辨率和体积（分辨率从 PNG 头读，不靠猜），最后一行是张数与耗时。张与张之间停 0.3 秒，最多 50 张。

查屏、验外观、留证据用这个比拿手机拍屏幕快。

## pull

```
quiddreQIT pull                                   # 相机目录 -> 手机文件_日期时间
quiddreQIT pull /sdcard/Download D:\下载
quiddreQIT pull /sdcard/DCIM/Camera --serial xxx
```

整目录也行，adb 会递归拷。输出解析 `adb pull` 末尾的「N files pulled. X MB/s」，只报这两个数。

## dev

```
quiddreQIT dev bootloader
quiddreQIT dev edl
quiddreQIT dev download
quiddreQIT dev recovery
quiddreQIT dev sideload
quiddreQIT dev reboot
```

目标对照：

- `bootloader`（别名 fastboot、刷机）进 fastboot
- `edl`（别名 9008）进 EDL 深刷
- `download`（别名 odin）进三星 Odin
- `recovery`（别名 rec）进 recovery
- `sideload` 进 adb sideload
- `reboot`（别名 normal、重启）正常重启

不是所有机型都认 `edl` 和 `download`，拒绝就说明不支持。

## big

```
quiddreQIT big
quiddreQIT big D:\ --min 200 --n 30
```

递归扫，按体积降序。默认 C 盘、100 MB 阈值、前 20 条。跳过回收站和 `System Volume Information`，不跟符号链接避免绕圈。扫全盘要一会儿，终端里会滚动显示已扫文件数（重定向时不出进度，避免刷屏）。结尾给命中总数与合计体积。

clean 只清写死的那些目录，真正的空间黑洞往往在别处，这个跟 clean 配套用。

## hash

```
quiddreQIT hash 安装包.apk
quiddreQIT hash *.apk
quiddreQIT hash a.bin b.bin --md5
```

SHA256 默认，`--md5` 换 MD5。每个文件一行，hash 在前文件名在后，方便直接比对。通配符自己展开，cmd 里不用等 shell。目录不支持。

## 中文

源码全程用宽字符（`wmain`、`_vsnwprintf`、`GetCommandLineW` 一条链），所以中文路径、中文文件名、中文压缩包名都不会丢字。

输出分两条路：

- 在 CMD / PowerShell 窗口里，用 `WriteConsoleW` 直写 Unicode，不经过代码页转换，避免 GBK 与 UTF-8 互相猜错。控制台开了虚拟终端时用 ANSI 上色（ok 绿、错误红、次要信息灰），`QIT_NO_COLOR=1` 可关。
- 输出被重定向到文件时，自动切成 UTF-8 并在开头写 BOM，记事本、Excel、VS Code 都能直接认；管道输出不加 BOM，不污染下游字节流。

`shot` 落盘的 PNG 不受上面这套影响，走独立的二进制通道。

如果 CMD 里显示成方块，是控制台字体不带中文字形，右键标题栏 → 属性 → 字体改成「新宋体」即可，跟程序无关。

## 构建

```
build.bat C:\path\to\mingw64\bin
```

需要 mingw-w64 的 gcc 与 windres。产物 `dist\quiddreQIT.exe`，约 1.34 MB，其中 1.27 MB 是内嵌的 7za.exe。

## 源码结构

```
src/main.c         壳文件，只负责 include 下面六个片段
src/qit_core.inc   公共层：输出编码、格式化、权限、进程调用
src/qit_unzip.inc  解压
src/qit_clean.inc  清理
src/qit_info.inc   手机信息
src/qit_tools.inc  shot / pull / dev / big / hash / apk
src/qit_entry.inc  help / 命令分发 / wmain
src/rsrc.rc      资源声明，把 vendor/7za.exe 编成 RCDATA
vendor/7za.exe   7-Zip 26.06 独立控制台版（x64）。二进制不入库，构建前自行放入
tests/mock_adb.c 假 adb，验证 info / shot / pull / dev 的解析分支
build.bat        构建脚本，vendor 里没有 7za.exe 时会自动改成不内嵌版本
```

## 环境变量

```
QIT_7Z            指定 7z 可执行文件
QIT_ADB           指定 adb.exe
QIT_ZIPALIGN      指定 zipalign.exe
QIT_APKSIGNER     指定 apksigner.bat
QIT_KS            指定密钥库，默认 %USERPROFILE%\.quiddre\quiddre.jks
QIT_KS_ALIAS      指定别名，默认 quiddre
QIT_KS_PASS       签名口令（或终端里输入）
QIT_NO_ELEVATE    clean 不提权，按当前权限跑（测试用）
QIT_NO_COLOR      关掉颜色
```

## 返回码

`0` 成功，`1` 出错，`2` 用法错误，`3` 未检测到设备，`4` 多台设备需 `--serial`，`5` 提权被取消。
