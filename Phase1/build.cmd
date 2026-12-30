@echo off
setlocal EnableExtensions
pushd "%~dp0" || exit /b 1
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" goto :notfound
set "VSDIR="
for /f "usebackq tokens=*" %%V in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSDIR=%%V"
if not defined VSDIR goto :notfound
call "%VSDIR%\Common7\Tools\VsDevCmd.bat" -no_logo -arch=x64 -host_arch=x64
if errorlevel 1 goto :failed
if not exist "obj" mkdir "obj"
rc.exe /nologo /fo "obj\app.res" "app.rc"
if errorlevel 1 goto :failed
cl.exe /nologo /std:c++17 /utf-8 /permissive- /EHsc /O2 /MT /W4 /DUNICODE /D_UNICODE /Fo"obj\main.obj" main.cpp "obj\app.res" /Fe"CursorLab.exe" /link /INCREMENTAL:NO /SUBSYSTEM:WINDOWS /MANIFEST:NO /DYNAMICBASE /NXCOMPAT user32.lib gdi32.lib dcomp.lib d3d11.lib ole32.lib comdlg32.lib psapi.lib
if errorlevel 1 goto :failed
echo Built %CD%\CursorLab.exe
popd
exit /b 0
:notfound
echo Visual Studio with the x64 C++ tools and a Windows SDK is required.
:failed
popd
exit /b 1
