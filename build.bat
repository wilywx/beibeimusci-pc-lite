@echo off
rem Beibei Music Lite (Kuwo single-source) build script.
rem Toolchain: w64devkit (MinGW-w64 g++), static link, single exe with icon.
rem Usage: build.bat [output.exe]   (default: build\beibei-lite.exe)
setlocal
set "TOOLBIN=I:\Dev\w64devkit\w64devkit\bin"
if not exist "%TOOLBIN%\g++.exe" (
  echo [ERROR] w64devkit not found at %TOOLBIN%
  exit /b 1
)
set "PATH=%TOOLBIN%;%PATH%"
if not exist build mkdir build
set "OUT=build\beibei-lite.exe"
if not "%~1"=="" set "OUT=%~1"
if not exist build\cJSON.o (
  gcc -Os -ffunction-sections -fdata-sections -c third_party\cJSON.c -o build\cJSON.o || goto fail
)
echo [1/2] compile
windres -i res\app.rc -o build\app.res.o || goto fail
g++ -Os -fno-exceptions -fno-rtti -fno-unwind-tables -fno-asynchronous-unwind-tables -std=c++17 ^
  -D_WIN32_WINNT=0x0601 -DUNICODE -D_UNICODE -Isrc -mwindows ^
  -ffunction-sections -fdata-sections ^
  -o "%OUT%" ^
  src\main.cpp src\ui.cpp src\audio.cpp src\download.cpp src\kw.cpp src\des.cpp src\util.cpp src\inflate.cpp ^
  build\cJSON.o build\app.res.o ^
  -static -static-libgcc -static-libstdc++ -s -Wl,--gc-sections ^
  -lwinhttp -lwinmm -lgdi32 -luser32 -lshell32 -lole32 || goto fail
echo [2/2] done
for %%F in ("%OUT%") do echo %%~nxF  %%~zF bytes
exit /b 0
:fail
echo BUILD FAILED
exit /b 1
