@echo off
cd /d "%~dp0"
g++ -std=c++17 -municode -mwindows -O2 -Wno-deprecated-declarations website_shortcut_watcher.cpp -o website_shortcut_watcher.exe -lole32 -loleaut32 -luuid -lpsapi
if errorlevel 1 (
  echo Build failed.
  pause
  exit /b 1
)
echo Built website_shortcut_watcher.exe
pause
