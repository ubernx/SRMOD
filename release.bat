@echo off
rem Makes a signed release: tools\release\release.ps1. Double click it.
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0tools\release\release.ps1" %*
echo.
pause
