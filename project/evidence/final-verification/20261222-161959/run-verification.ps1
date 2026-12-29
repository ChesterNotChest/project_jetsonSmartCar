param(
    [string]$ProjectRoot = (Resolve-Path (Join-Path $PSScriptRoot '../../..')).Path,
    [string]$LogDir = $PSScriptRoot
)
$ErrorActionPreference = 'Continue'
Set-Location -LiteralPath $ProjectRoot
$pythonExe = Join-Path $ProjectRoot '.venv/Scripts/python.exe'
if (-not (Test-Path -LiteralPath $pythonExe)) {
    $pythonExe = (Get-Command python -ErrorAction Stop).Source
}
$linuxRoot = (& wsl.exe -d Ubuntu --exec wslpath -a $ProjectRoot | Select-Object -Last 1).Trim()
if ($LASTEXITCODE -ne 0 -or -not $linuxRoot.StartsWith('/')) {
    throw 'WSL Ubuntu path resolution failed'
}
$results = New-Object System.Collections.Generic.List[object]
$script:failed = $false

function Invoke-Logged {
    param(
        [string]$Name,
        [string]$CommandDisplay,
        [scriptblock]$Action
    )
    $logPath = Join-Path $LogDir $Name
    $started = (Get-Date).ToString('o')
    "COMMAND: $CommandDisplay" | Set-Content -LiteralPath $logPath -Encoding utf8
    "STARTED: $started" | Add-Content -LiteralPath $logPath -Encoding utf8
    Write-Host "RUN $Name"
    $output = & $Action 2>&1
    $code = $LASTEXITCODE
    if ($null -ne $output) {
        $output | Out-File -LiteralPath $logPath -Append -Encoding utf8
    }
    $finished = (Get-Date).ToString('o')
    "FINISHED: $finished" | Add-Content -LiteralPath $logPath -Encoding utf8
    "EXIT_CODE: $code" | Add-Content -LiteralPath $logPath -Encoding utf8
    Write-Host "$(if ($code -eq 0) { 'PASS' } else { 'FAIL' }) $Name EXIT_CODE=$code"
    $entry = [pscustomobject]@{
        name = $Name
        command = $CommandDisplay
        exit_code = $code
        log = $Name
        started = $started
        finished = $finished
    }
    $results.Add($entry)
    if ($code -ne 0) { $script:failed = $true }
    return $code
}

Invoke-Logged -Name '00-openspec-validate-strict.log' `
    -CommandDisplay 'openspec validate --all --strict' `
    -Action { & openspec validate --all --strict }

Invoke-Logged -Name '02-course-integrity-record.log' `
    -CommandDisplay "$pythonExe tests/check_course_integrity.py record" `
    -Action { & $pythonExe tests/check_course_integrity.py record }

Invoke-Logged -Name '03-wsl-host-all.log' `
    -CommandDisplay "wsl.exe -d Ubuntu --exec python3 $linuxRoot/tests/run_all.py" `
    -Action { & wsl.exe -d Ubuntu --exec python3 "$linuxRoot/tests/run_all.py" }

Invoke-Logged -Name '04-windows-editor-tests.log' `
    -CommandDisplay "$pythonExe tests/editor/run_host_tests.py --evidence-dir evidence/host/editor" `
    -Action { & $pythonExe tests/editor/run_host_tests.py --evidence-dir evidence/host/editor }

Invoke-Logged -Name '05-wsl-prepare-workspace.log' `
    -CommandDisplay "wsl.exe -d Ubuntu --exec bash $linuxRoot/firmware/scripts/prepare_workspace.sh" `
    -Action { & wsl.exe -d Ubuntu --exec bash "$linuxRoot/firmware/scripts/prepare_workspace.sh" }

Invoke-Logged -Name '06-wsl-ram-overflow.log' `
    -CommandDisplay "wsl.exe -d Ubuntu --exec bash $linuxRoot/tests/build/test_ram_overflow.sh" `
    -Action { & wsl.exe -d Ubuntu --exec bash "$linuxRoot/tests/build/test_ram_overflow.sh" }

Invoke-Logged -Name '07-wsl-stack-usage.log' `
    -CommandDisplay "wsl.exe -d Ubuntu --exec python3 $linuxRoot/firmware/scripts/check_stack_usage.py --root /home/chest/ohos-route-car --project-root $linuxRoot" `
    -Action { & wsl.exe -d Ubuntu --exec python3 "$linuxRoot/firmware/scripts/check_stack_usage.py" --root /home/chest/ohos-route-car --project-root "$linuxRoot" }

Invoke-Logged -Name '08-wsl-diagnostic-build.log' `
    -CommandDisplay "wsl.exe -d Ubuntu --exec bash $linuxRoot/firmware/scripts/build_diagnostic.sh" `
    -Action { & wsl.exe -d Ubuntu --exec bash "$linuxRoot/firmware/scripts/build_diagnostic.sh" }

Invoke-Logged -Name '09-wsl-release-build.log' `
    -CommandDisplay "wsl.exe -d Ubuntu --exec bash $linuxRoot/firmware/scripts/build_route_car.sh" `
    -Action { & wsl.exe -d Ubuntu --exec bash "$linuxRoot/firmware/scripts/build_route_car.sh" }

Invoke-Logged -Name '10-wsl-reproducibility.log' `
    -CommandDisplay "wsl.exe -d Ubuntu --exec python3 $linuxRoot/tests/check_reproducible_build.py" `
    -Action { & wsl.exe -d Ubuntu --exec python3 "$linuxRoot/tests/check_reproducible_build.py" }

Invoke-Logged -Name '11-course-integrity-verify.log' `
    -CommandDisplay "$pythonExe tests/check_course_integrity.py verify" `
    -Action { & $pythonExe tests/check_course_integrity.py verify }

Invoke-Logged -Name '12-write-delivery-evidence.log' `
    -CommandDisplay "$pythonExe tests/write_delivery_evidence.py" `
    -Action { & $pythonExe tests/write_delivery_evidence.py }

$summary = [pscustomobject]@{
    project_root = $ProjectRoot
    linux_root = $linuxRoot
    completed_at = (Get-Date).ToString('o')
    passed = (-not $script:failed)
    steps = $results
}
$summary | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath (Join-Path $LogDir 'summary.json') -Encoding utf8
if ($script:failed) { exit 1 } else { exit 0 }
