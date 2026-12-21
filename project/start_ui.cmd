@echo off
start "Route Car" powershell.exe -NoProfile -WindowStyle Hidden -ExecutionPolicy Bypass -File "%~dp0start_ui.ps1" %*
