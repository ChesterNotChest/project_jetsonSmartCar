param(
    [switch]$Mock,
    [string]$Port = "",
    [string]$Route = "",
    [string]$Calibration = "",
    [string]$StateDir = "",
    [switch]$ListPorts,
    [switch]$NoAutoPoll,
    [string]$Python = ""
)

# Windows GUI launcher for tools/route_editor/route_editor.py.
# This script never opens a COM port and never reads credentials.
$ErrorActionPreference = "Stop"
$ProjectRoot = Split-Path -Parent $MyInvocation.MyCommand.Path
$Entry = Join-Path $ProjectRoot "tools\route_editor\route_editor.py"

function Find-Python {
    if ($Python) { return $Python }
    if ($env:ROUTE_EDITOR_PYTHON) { return $env:ROUTE_EDITOR_PYTHON }
    $candidates = @(
        (Join-Path $ProjectRoot ".venv\Scripts\python.exe"),
        (Join-Path $env:LOCALAPPDATA "miniconda3\envs\jetson\python.exe"),
        "E:\Miniconda3\envs\jetson\python.exe",
        "C:\Miniconda3\envs\jetson\python.exe",
        (Join-Path $env:USERPROFILE "miniconda3\envs\jetson\python.exe"),
        (Join-Path $env:USERPROFILE "anaconda3\envs\jetson\python.exe")
    )
    foreach ($candidate in $candidates) {
        if ($candidate -and (Test-Path -LiteralPath $candidate)) {
            $probe = & $candidate -c "import tkinter; print('ok')" 2>$null
            if ($LASTEXITCODE -eq 0) { return $candidate }
        }
    }
    $cmd = Get-Command python -ErrorAction SilentlyContinue
    if ($cmd) { return $cmd.Source }
    $py = Get-Command py -ErrorAction SilentlyContinue
    if ($py) { return $py.Source }
    throw "Python 3 not found. Install Python 3 or pass -Python <path>."
}

if (-not (Test-Path -LiteralPath $Entry)) {
    throw "route_editor.py not found at $Entry"
}

$pythonExe = Find-Python
& $pythonExe -c "import tkinter" 2>$null
if ($LASTEXITCODE -ne 0) {
    throw "Tkinter is required. Select a Windows Python with Tcl/Tk using -Python <path>."
}
$scriptArgs = @($Entry)
if ($Mock) { $scriptArgs += "--mock" }
if ($Port) { $scriptArgs += @("--port", $Port) }
if ($Route) { $scriptArgs += @("--route", $Route) }
if ($Calibration) { $scriptArgs += @("--calibration", $Calibration) }
if ($StateDir) { $scriptArgs += @("--state-dir", $StateDir) }
if ($ListPorts) { $scriptArgs += "--list-ports" }
if ($NoAutoPoll) { $scriptArgs += "--no-auto-poll" }

if ($ListPorts) {
    & $pythonExe @scriptArgs
    exit $LASTEXITCODE
}

if (-not $Mock) {
    # Check pyserial import only; never open a COM port here.
    & $pythonExe -c "import serial" 2>$null
    if ($LASTEXITCODE -ne 0) {
        throw "pyserial is required. Run project/setup_ui.ps1 to prepare the UI environment."
    }
}

Push-Location -LiteralPath $ProjectRoot
try {
    & $pythonExe @scriptArgs
    exit $LASTEXITCODE
} finally {
    Pop-Location
}
