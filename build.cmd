@echo off
setlocal EnableExtensions
set "MC_TARGET=%~1"
if not defined MC_TARGET set "MC_TARGET=desktop"
if /i not "%MC_TARGET%"=="desktop" if /i not "%MC_TARGET%"=="lab" if /i not "%MC_TARGET%"=="all" (
    echo Usage: build.cmd [desktop^|lab^|all]
    exit /b 2
)
pushd "%~dp0" || exit /b 1
if not exist "local\cursors\Moon-Cyan-Tip.cur" (
    echo Missing local\cursors\Moon-Cyan-Tip.cur. See Docs\Development.md.
    goto :failed
)
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" goto :notfound
set "VSDIR="
for /f "usebackq tokens=*" %%V in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSDIR=%%V"
if not defined VSDIR goto :notfound
call "%VSDIR%\Common7\Tools\VsDevCmd.bat" -no_logo -arch=x64 -host_arch=x64
if errorlevel 1 goto :failed
if not exist "out\obj" mkdir "out\obj"
if not exist "out\obj" goto :failed
if /i not "%MC_TARGET%"=="lab" (
    call :compile desktop desktop MONOCURSOR "shell32.lib wtsapi32.lib dwmapi.lib" || goto :failed
    copy /y "src\desktop\Restore.cmd" "out\Restore.cmd" >nul || goto :failed
)
if /i not "%MC_TARGET%"=="desktop" (
    call :compile lab main CursorLab "comdlg32.lib psapi.lib" || goto :failed
)
popd
exit /b 0

:compile
rc.exe /nologo /fo "out\obj\%1.res" "src\%1\app.rc"
if errorlevel 1 exit /b 1
cl.exe /nologo /std:c++17 /utf-8 /permissive- /EHsc /O2 /MT /W4 /DUNICODE /D_UNICODE /Fo"out\obj\%1.obj" "src\%1\%2.cpp" "out\obj\%1.res" /Fe"out\%3.exe" /link /INCREMENTAL:NO /SUBSYSTEM:WINDOWS /MANIFEST:NO /DYNAMICBASE /NXCOMPAT user32.lib gdi32.lib dcomp.lib d3d11.lib ole32.lib %~4
if errorlevel 1 exit /b 1
echo Built "%CD%\out\%3.exe"
exit /b 0

:notfound
echo Visual Studio x64 C++ tools and the Windows SDK are required.
:failed
popd
exit /b 1
