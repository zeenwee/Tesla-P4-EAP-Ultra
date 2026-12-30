@echo off
title P4-3CAN-ETH-WIFI-V2.0
setlocal
cd /d "%~dp0"
set "PS=powershell"
where pwsh >nul 2>nul && set "PS=pwsh"
%PS% -NoProfile -ExecutionPolicy Bypass -File "%~dp0tools\flash_auto.ps1" %*
set "RC=%ERRORLEVEL%"
echo.
if not "%RC%"=="0" echo [FAILED] flash script exit code %RC% - see messages above.
pause