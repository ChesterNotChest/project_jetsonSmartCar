param([switch]$SkipBuild, [switch]$SkipDiagnostic)
$ErrorActionPreference = 'Stop'
$projectRoot = $PSScriptRoot
$linuxRoot = (& wsl.exe -d Ubuntu --exec wslpath -a $projectRoot | Select-Object -Last 1).Trim()
if ($LASTEXITCODE -ne 0 -or -not $linuxRoot.StartsWith('/')) { throw 'WSL Ubuntu path resolution failed' }
$pythonExe = Join-Path $projectRoot '.venv/Scripts/python.exe'
if (-not (Test-Path -LiteralPath $pythonExe)) {
    $pythonExe = (Get-Command python -ErrorAction Stop).Source
}
Push-Location -LiteralPath $projectRoot
try {
    & $pythonExe tests/check_course_integrity.py record
    if ($LASTEXITCODE -ne 0) { throw 'Coursework snapshot failed' }
    & wsl.exe -d Ubuntu --exec python3 "$linuxRoot/tests/run_all.py"
    if ($LASTEXITCODE -ne 0) { throw 'WSL software gates failed; see evidence/host/integrated/' }
    & $pythonExe tests/editor/run_host_tests.py --evidence-dir evidence/host/editor
    if ($LASTEXITCODE -ne 0) { throw 'Windows editor tests failed; see evidence/host/editor/' }
    if (-not $SkipBuild) {
        & wsl.exe -d Ubuntu --exec bash "$linuxRoot/firmware/scripts/prepare_workspace.sh"
        if ($LASTEXITCODE -ne 0) { throw 'Firmware workspace preparation failed' }
        & wsl.exe -d Ubuntu --exec bash "$linuxRoot/tests/build/test_ram_overflow.sh"
        if ($LASTEXITCODE -ne 0) { throw 'ARM RAM overflow/control link tests failed' }
        & wsl.exe -d Ubuntu --exec python3 "$linuxRoot/firmware/scripts/check_stack_usage.py" --root /home/chest/ohos-route-car --project-root $linuxRoot
        if ($LASTEXITCODE -ne 0) { throw 'ARM stack usage gate failed; see evidence/build/stack_usage.json' }
        if (-not $SkipDiagnostic) {
            & wsl.exe -d Ubuntu --exec bash "$linuxRoot/firmware/scripts/build_diagnostic.sh"
            if ($LASTEXITCODE -ne 0) { throw 'Diagnostic firmware build failed' }
        }
        & wsl.exe -d Ubuntu --exec bash "$linuxRoot/firmware/scripts/build_route_car.sh"
        if ($LASTEXITCODE -ne 0) { throw 'Release firmware build/verification failed' }
        & wsl.exe -d Ubuntu --exec python3 "$linuxRoot/tests/check_reproducible_build.py"
        if ($LASTEXITCODE -ne 0) { throw 'Clean firmware reproduction failed' }
        if (-not $SkipDiagnostic) {
            & $pythonExe tests/check_course_integrity.py verify
            if ($LASTEXITCODE -ne 0) { throw 'Coursework integrity check failed' }
            & $pythonExe tests/write_delivery_evidence.py
            if ($LASTEXITCODE -ne 0) { throw 'Delivery evidence verification failed' }
        }
    }
    Write-Host 'PASS: integrated software, Windows UI and selected firmware builds'
} finally {
    Pop-Location
}
