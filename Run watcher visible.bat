@echo off
cd /d "%~dp0"
if not exist "%~dp0website_shortcut_watcher.exe" call "%~dp0Build C++ watcher.bat"
"%~dp0website_shortcut_watcher.exe"
pause
