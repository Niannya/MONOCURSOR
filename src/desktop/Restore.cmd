@echo off
setlocal
if not exist "%~dp0MONOCURSOR.exe" exit /b 1
"%~dp0MONOCURSOR.exe" --restore
exit /b %ERRORLEVEL%
