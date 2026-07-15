@echo off
cd /d "%~dp0"
powershell -NoProfile -ExecutionPolicy Bypass -Command "$files = @('watcher-cpp.pid','watcher.pid'); foreach ($file in $files) { if (Test-Path $file) { $watcherPid = [int](Get-Content $file); try { Stop-Process -Id $watcherPid -ErrorAction Stop; Remove-Item $file -Force; Write-Host 'Stopped watcher PID' $watcherPid } catch { Write-Host 'Could not stop PID' $watcherPid } } }; Get-Process website_shortcut_watcher -ErrorAction SilentlyContinue | Stop-Process -Force"
pause
