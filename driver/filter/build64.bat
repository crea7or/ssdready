@echo off
setlocal
if not defined WDKROOT set "WDKROOT=C:\Development\WinDDK"
call "%WDKROOT%\bin\setenv.bat" "%WDKROOT%" fre x64 WIN7 no_oacr || exit /b 1
cd /d "%~dp0" || exit /b 1
build.exe %*
