param(
    [string]$RuntimeDirectory = "$env:LOCALAPPDATA\AT32SerialShare",
    [string]$Python = (Get-Command python -ErrorAction Stop).Source
)

$ErrorActionPreference = 'Stop'
$configurationPath = Join-Path $RuntimeDirectory 'server.json'
$dependencyDirectory = Join-Path $RuntimeDirectory 'venv\Lib\site-packages'
if (-not (Test-Path -LiteralPath $configurationPath)) {
    throw "Missing local configuration: $configurationPath"
}
if (-not (Test-Path -LiteralPath $Python)) {
    throw "Missing Python: $Python"
}
$configuration = Get-Content -Raw -LiteralPath $configurationPath | ConvertFrom-Json
$hotspotAddress = Get-NetIPAddress -AddressFamily IPv4 -IPAddress $configuration.host -ErrorAction SilentlyContinue
if (-not $hotspotAddress) {
    throw "Hotspot address $($configuration.host) is not assigned. Enable the Windows mobile hotspot first."
}
if (Get-NetTCPConnection -State Listen -LocalAddress $configuration.host -LocalPort $configuration.port -ErrorAction SilentlyContinue) {
    throw "The configured endpoint is already listening. Stop the existing process instead of starting a second one."
}
$scriptPath = Join-Path $PSScriptRoot 'serial_share.py'
$previousPythonPath = $env:PYTHONPATH
try {
    if (Test-Path -LiteralPath $dependencyDirectory) {
        $env:PYTHONPATH = $dependencyDirectory
    }
    & $Python -c 'import serial; from serial.tools import list_ports; import sys; matches=[p for p in list_ports.comports() if p.device == sys.argv[1] and p.vid == 0x1a86 and p.pid == 0x7523]; sys.exit(0 if len(matches) == 1 else 1)' $configuration.serial_port
    if ($LASTEXITCODE -ne 0) {
        throw "Expected CH340 at $($configuration.serial_port) is absent. Re-enumerate USB before changing server.json."
    }
    Write-Host "Serial share: $($configuration.host):$($configuration.port) -> $($configuration.serial_port)"
    Write-Host 'TLS + token; hotspot subnet only; one client at a time. Stop with Ctrl+C.'
    Write-Host 'Remote RFC2217 clients can change baud/parity/RTS/DTR/BREAK. This can reset attached hardware.'
    & $Python -u $scriptPath serve --config $configurationPath
    if ($LASTEXITCODE -ne 0) {
        throw "Serial share exited with code $LASTEXITCODE"
    }
}
finally {
    $env:PYTHONPATH = $previousPythonPath
}
