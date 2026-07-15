$ErrorActionPreference = "Stop"

$appDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$exe = Join-Path $appDir "website_shortcut_watcher.exe"
$startupLog = Join-Path $appDir "startup-error.log"

if (-not (Test-Path $exe)) {
    "website_shortcut_watcher.exe was not found. Run Build C++ watcher.bat first." | Set-Content -Path $startupLog -Encoding UTF8
    exit 1
}

Start-Process -FilePath $exe -WorkingDirectory $appDir -WindowStyle Hidden
