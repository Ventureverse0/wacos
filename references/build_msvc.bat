@echo off
rem ============================================================
rem  Aurora Shell - build with MSVC (x64 Native Tools prompt)
rem  Produces an optimized ~100 KB single exe.
rem ============================================================
if not exist AuroraShell.cpp (echo Run this from the AuroraShell folder. & exit /b 1)

cl /nologo /std:c++17 /O1 /Os /GL /Zc:inline /Zc:wchar_t /utf-8 /DUNICODE /D_UNICODE ^
   AuroraShell.cpp ^
   /link /LTCG /OPT:REF /OPT:ICF /SUBSYSTEM:WINDOWS

if %errorlevel%==0 (
  echo.
  echo Built AuroraShell.exe
)
