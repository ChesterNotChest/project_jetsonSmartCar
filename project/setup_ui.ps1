$ErrorActionPreference = 'Stop'
$projectRoot = $PSScriptRoot
$pythonExe = Join-Path $projectRoot '.venv/Scripts/python.exe'
if (-not (Test-Path -LiteralPath $pythonExe)) {
    $bootstrap = (Get-Command python -ErrorAction Stop).Source
    & $bootstrap -m venv (Join-Path $projectRoot '.venv')
    if ($LASTEXITCODE -ne 0) { throw 'Python virtual environment creation failed' }
}
& $pythonExe -m pip install -r (Join-Path $projectRoot 'tools/requirements.txt')
if ($LASTEXITCODE -ne 0) { throw 'UI dependency installation failed' }
& $pythonExe -c "import tkinter, serial; print('UI ready: Tk', tkinter.TkVersion, 'pyserial', serial.VERSION)"
if ($LASTEXITCODE -ne 0) { throw 'Python requires Tkinter and pyserial; use a Windows Python installation with Tcl/Tk' }
