@echo off
cd /d "%~dp0"
powershell -NoProfile -ExecutionPolicy Bypass -Command "$startup = [Environment]::GetFolderPath('Startup'); $target = Join-Path (Get-Location) 'Run watcher hidden.bat'; $shortcut = Join-Path $startup 'Website Shortcut Watcher.lnk'; $shell = New-Object -ComObject WScript.Shell; $lnk = $shell.CreateShortcut($shortcut); $lnk.TargetPath = $target; $lnk.WorkingDirectory = (Get-Location).Path; $lnk.Save(); Write-Host 'Installed startup shortcut:' $shortcut"
pause
