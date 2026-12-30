@echo off
title JIANG-2CAN-S3-2CAN-V1.0
setlocal
cd /d "%~dp0"
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0tools\flash_auto.ps1" %*
echo.
pause
