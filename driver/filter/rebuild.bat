@echo off

echo Backup environment variables
echo.
set RestoreEnv=%TEMP%\%RANDOM%
if exist "%RestoreEnv%" del "%RestoreEnv%"
for /f "delims==" %%a in ('set') do set %%a>>"%RestoreEnv%"

:: Do something useful here 1
:: For example, call setenv.bat and build.exe

echo.
echo Clean/Restore environment variables
echo.
for /f "delims==" %%a in ('set') do if /i not %%a==RestoreEnv set %%a=
for /f "delims=" %%a in (%RestoreEnv%) do set %%a
del %RestoreEnv%

:: Do something useful here 2
:: For example, call setenv.bat and build.exe again

echo on