#!/usr/bin/env bash
# Quiddre QIT —— Linux 下交叉编译 Windows exe（mingw-w64）
# 用法：./build_linux.sh        需要 x86_64-w64-mingw32-gcc 与 windres
# 内嵌 7za.exe 放在 vendor/7za.exe；缺失则打出的 exe 依赖系统已装 7-Zip
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"
CC=x86_64-w64-mingw32-gcc
RC=x86_64-w64-mingw32-windres
mkdir -p "$HERE/build" "$HERE/dist"

RES=""
if [ -f "$HERE/vendor/7za.exe" ]; then
  echo "[1/2] 内嵌 vendor/7za.exe"
  $RC -i "$HERE/src/rsrc.rc" -O coff -o "$HERE/build/rsrc.o"
  RES="$HERE/build/rsrc.o"
else
  echo "[1/2] 未找到 vendor/7za.exe，打出的 exe 将依赖系统 7-Zip"
fi

echo "[2/2] 编译"
$CC -O2 -s -municode -o "$HERE/dist/quiddreQIT.exe" "$HERE/src/main.c" $RES \
  -static -lshell32 -lshlwapi -lole32 -luuid -ladvapi32
ls -la "$HERE/dist/quiddreQIT.exe"
file "$HERE/dist/quiddreQIT.exe"