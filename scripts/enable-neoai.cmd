@echo off
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0set-enabled.ps1" -State On
pause
