@echo off
rem ---------------------------------------------------------------------------
rem  Clear Memory - build script
rem
rem  Usage:  build.cmd [all|x64|x86] [release|debug] [msvc|mingw]
rem
rem  Defaults: all release, compiler picked automatically
rem            (Visual Studio / Build Tools first, then llvm-mingw / MinGW-w64).
rem  Output:   dist\<arch>\ClearMemory.exe     (the app)
rem            dist\<arch>\ClearMemoryCLI.exe  (command-line version)
rem ---------------------------------------------------------------------------
setlocal EnableExtensions EnableDelayedExpansion
cd /d "%~dp0"
rem Remember this script's path now: "shift" below also shifts %0.
set "SELF=%~f0"

rem Internal re-entry: build one architecture in a clean environment.
if /i "%~1"==":msvc"  goto :msvc_one
if /i "%~1"==":mingw" goto :mingw_one

set "ARCHES=x64 x86"
set "CONFIG=release"
set "TOOL="
:parse
if "%~1"=="" goto :parsed
if /i "%~1"=="all"     set "ARCHES=x64 x86"
if /i "%~1"=="x64"     set "ARCHES=x64"
if /i "%~1"=="x86"     set "ARCHES=x86"
if /i "%~1"=="release" set "CONFIG=release"
if /i "%~1"=="debug"   set "CONFIG=debug"
if /i "%~1"=="msvc"    set "TOOL=msvc"
if /i "%~1"=="mingw"   set "TOOL=mingw"
if /i "%~1"=="help"    goto :usage
if /i "%~1"=="/?"      goto :usage
shift
goto :parse
:parsed

rem ---- find a compiler -------------------------------------------------------
set "VSDIR="
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if exist "%VSWHERE%" (
    for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSDIR=%%i"
)
if "%TOOL%"=="" (
    if defined VSDIR (set "TOOL=msvc") else (set "TOOL=mingw")
)
if /i "%TOOL%"=="msvc" if not defined VSDIR (
    echo [error] Visual Studio or Build Tools with the C++ workload was not found.
    echo         Install it with:
    echo           winget install Microsoft.VisualStudio.2022.BuildTools --override "--quiet --add Microsoft.VisualStudio.Workload.VCTools --includeRecommended"
    echo         or run:  build.cmd mingw
    exit /b 1
)

echo Building Clear Memory [%CONFIG%] with %TOOL% for: %ARCHES%
set "FAILED=0"
for %%a in (%ARCHES%) do (
    cmd /c ""!SELF!" :%TOOL% %%a %CONFIG% "!VSDIR!""
    if errorlevel 1 set "FAILED=1"
)
echo.
if "%FAILED%"=="1" (
    echo Build FAILED.
    exit /b 1
)
echo Build succeeded:
for %%a in (%ARCHES%) do (
    if exist "dist\%%a\ClearMemory.exe" echo   dist\%%a\ClearMemory.exe
    if exist "dist\%%a\ClearMemoryCLI.exe" echo   dist\%%a\ClearMemoryCLI.exe
)
exit /b 0

rem ---------------------------------------------------------------------------
:msvc_one
rem %2 = arch, %3 = config, %4 = VS install dir
set "ARCH=%~2"
set "CONFIG=%~3"
set "VSDIR=%~4"
set "VCARCH=x64"
if /i "%ARCH%"=="x86" set "VCARCH=x86"
call "%VSDIR%\VC\Auxiliary\Build\vcvarsall.bat" %VCARCH% >nul
if errorlevel 1 (echo [error] vcvarsall.bat failed for %ARCH%& exit /b 1)
set "OBJ=build\msvc-%ARCH%-%CONFIG%"
if not exist "%OBJ%" mkdir "%OBJ%"
if not exist "dist\%ARCH%" mkdir "dist\%ARCH%"
set "CFLAGS=/nologo /std:c++17 /utf-8 /W3 /MT /EHs-c- /GR- /DUNICODE /D_UNICODE /D_CRT_SECURE_NO_WARNINGS /D_HAS_EXCEPTIONS=0"
if /i "%CONFIG%"=="debug" (set "CFLAGS=%CFLAGS% /Od /Zi /DDEBUG") else (set "CFLAGS=%CFLAGS% /O1 /Gy /GL /DNDEBUG")
set "LFLAGS=/nologo /SUBSYSTEM:WINDOWS,6.01 /MANIFEST:NO /OPT:REF /OPT:ICF"
if /i "%CONFIG%"=="debug" (set "LFLAGS=%LFLAGS% /DEBUG") else (set "LFLAGS=%LFLAGS% /LTCG")
set "LIBS=d2d1.lib dwrite.lib dwmapi.lib comctl32.lib comdlg32.lib shell32.lib ole32.lib uuid.lib user32.lib gdi32.lib advapi32.lib"
echo.
echo === MSVC %ARCH% %CONFIG% ===
rc /nologo /I res /I src /fo "%OBJ%\app.res" res\app.rc || exit /b 1
cl %CFLAGS% /Fo"%OBJ%\\" /Fd"%OBJ%\\" src\*.cpp src\ui\*.cpp /link %LFLAGS% /OUT:"dist\%ARCH%\ClearMemory.exe" "%OBJ%\app.res" %LIBS% || exit /b 1
echo --- ClearMemoryCLI
if not exist "%OBJ%\cli" mkdir "%OBJ%\cli"
set "CLFLAGS=%LFLAGS:/SUBSYSTEM:WINDOWS=/SUBSYSTEM:CONSOLE%"
rc /nologo /I res /I src /fo "%OBJ%\cli\cli.res" res\cli.rc || exit /b 1
cl %CFLAGS% /Fo"%OBJ%\cli\\" /Fd"%OBJ%\cli\\" src\cli\*.cpp src\memory.cpp src\util.cpp src\settings.cpp src\system.cpp /link %CLFLAGS% /OUT:"dist\%ARCH%\ClearMemoryCLI.exe" "%OBJ%\cli\cli.res" shell32.lib ole32.lib user32.lib advapi32.lib || exit /b 1
exit /b 0

rem ---------------------------------------------------------------------------
:mingw_one
rem %2 = arch, %3 = config
set "ARCH=%~2"
set "CONFIG=%~3"
set "PFX=x86_64-w64-mingw32-"
if /i "%ARCH%"=="x86" set "PFX=i686-w64-mingw32-"
if exist "%~dp0tools\llvm-mingw\bin" set "PATH=%~dp0tools\llvm-mingw\bin;%PATH%"
set "CXX=%PFX%g++"
where %CXX% >nul 2>nul || set "CXX=%PFX%clang++"
where %CXX% >nul 2>nul || (
    echo [error] No MinGW compiler for %ARCH% was found ^(%PFX%g++ or %PFX%clang++^).
    echo         Install llvm-mingw ^(msvcrt build, for Windows 7 support^) from
    echo           https://github.com/mstorsjo/llvm-mingw/releases
    echo         and either add its bin folder to PATH or extract it to tools\llvm-mingw
    exit /b 1
)
set "RC=%PFX%windres"
set "OBJ=build\mingw-%ARCH%-%CONFIG%"
if not exist "%OBJ%" mkdir "%OBJ%"
if not exist "dist\%ARCH%" mkdir "dist\%ARCH%"
set "FLAGS=-std=c++17 -municode -mwindows -static -fno-exceptions -fno-rtti -ffunction-sections -fdata-sections -Wall -Wno-unused-parameter -Wno-missing-field-initializers"
if /i "%CONFIG%"=="debug" (set "FLAGS=%FLAGS% -O0 -g") else (set "FLAGS=%FLAGS% -Os -s -DNDEBUG")
echo.
echo === MinGW %ARCH% %CONFIG% (%CXX%) ===
%RC% -I res -I src res\app.rc -O coff -o "%OBJ%\app.res.o" || exit /b 1
%CXX% %FLAGS% src\*.cpp src\ui\*.cpp "%OBJ%\app.res.o" -o "dist\%ARCH%\ClearMemory.exe" -Wl,--gc-sections -ld2d1 -ldwrite -ldwmapi -lcomctl32 -lcomdlg32 -lshell32 -lole32 -luuid -luser32 -lgdi32 -ladvapi32 || exit /b 1
echo --- ClearMemoryCLI
%RC% -I res -I src res\cli.rc -O coff -o "%OBJ%\cli.res.o" || exit /b 1
%CXX% %FLAGS:-mwindows=% src\cli\*.cpp src\memory.cpp src\util.cpp src\settings.cpp src\system.cpp "%OBJ%\cli.res.o" -o "dist\%ARCH%\ClearMemoryCLI.exe" -Wl,--gc-sections -lshell32 -lole32 -luser32 -ladvapi32 || exit /b 1
exit /b 0

rem ---------------------------------------------------------------------------
:usage
echo Usage: build.cmd [all^|x64^|x86] [release^|debug] [msvc^|mingw]
echo   all      build x64 and x86 (default)
echo   release  optimised, small exe (default)
echo   debug    no optimisation, with symbols
echo   msvc     force Visual Studio / Build Tools
echo   mingw    force llvm-mingw / MinGW-w64
exit /b 0
