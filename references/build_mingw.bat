@echo off
rem ============================================================
rem  Aurora Shell - build with MinGW-w64 g++ (any recent build)
rem  Produces an optimized ~82 KB single exe.
rem  Get a toolchain from https://winlibs.com if needed.
rem ============================================================
if not exist AuroraShell.cpp (echo Run this from the AuroraShell folder. & exit /b 1)

g++ -std=c++17 -Os -fno-exceptions -fno-rtti -municode -mwindows ^
    AuroraShell.cpp -o AuroraShell.exe ^
    -ld2d1 -ldwrite -lwindowscodecs -lole32 -lshell32 -luser32 -lgdi32 ^
    -static-libgcc -static-libstdc++ -s

if %errorlevel%==0 (
  echo.
  echo Built AuroraShell.exe
)
