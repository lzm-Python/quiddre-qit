@echo off
rem quiddreQIT build script (mingw-w64 gcc)
rem usage: build.bat [path\to\mingw64\bin]
rem note: vendor\7za.exe is embedded as RCDATA. If it is missing, the exe is
rem       built without the embedded 7-Zip and relies on a system 7-Zip.
setlocal
set ROOT=%~dp0
if not "%~1"=="" set PATH=%~1;%PATH%

if not exist "%ROOT%dist" mkdir "%ROOT%dist"
if not exist "%ROOT%build" mkdir "%ROOT%build"

set RES=
if exist "%ROOT%vendor\7za.exe" (
    echo [1/2] embedding vendor\7za.exe
    windres -i "%ROOT%src\rsrc.rc" -O coff -o "%ROOT%build\rsrc.o" || goto :err
    set RES="%ROOT%build\rsrc.o"
) else (
    echo [1/2] vendor\7za.exe not found, building without embedded 7-Zip
)

echo [2/2] compiling
gcc -O2 -s -municode ^
    -o "%ROOT%dist\quiddreQIT.exe" ^
    "%ROOT%src\main.c" %RES% ^
    -static -lshell32 -lshlwapi -lole32 -luuid -ladvapi32 || goto :err

echo built: %ROOT%dist\quiddreQIT.exe
for %%A in ("%ROOT%dist\quiddreQIT.exe") do echo size: %%~zA bytes
exit /b 0

:err
echo build failed
exit /b 1