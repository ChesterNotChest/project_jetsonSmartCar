$ErrorActionPreference = "Stop"

$root = Join-Path (Split-Path -Parent $PSScriptRoot) "tem_hum"
$tests = $PSScriptRoot
$stubs = Join-Path $tests "stubs"
$outDir = Join-Path $tests "build"
New-Item -ItemType Directory -Force -Path $outDir | Out-Null

$gcc = (Get-Command gcc -ErrorAction SilentlyContinue)
if (-not $gcc) {
    $gcc = (Get-Command cc -ErrorAction SilentlyContinue)
}
if (-not $gcc) {
    throw "gcc/cc not found in PATH"
}

$common = @(
    "-std=c11", "-Wall", "-Wextra",
    "-Werror=implicit-function-declaration",
    "-Werror=incompatible-pointer-types",
    "-Werror=return-type",
    "-I", $stubs
)

& $gcc.Source @common -I $root `
    (Join-Path $tests "test_tem_hum.c") `
    (Join-Path $root "tem_hum.c") `
    -o (Join-Path $outDir "test_tem_hum.exe")
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& (Join-Path $outDir "test_tem_hum.exe")
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

$gpsDir = Join-Path $root "task7/uart7_gps"
& $gcc.Source @common -I $gpsDir `
    (Join-Path $tests "test_gps.c") `
    (Join-Path $gpsDir "uart7_gps.c") `
    -o (Join-Path $outDir "test_gps.exe")
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& (Join-Path $outDir "test_gps.exe")
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

# Syntax/compile check for the two entry files (not linked into host tests).
& $gcc.Source @common -I $root -c (Join-Path $root "main.c") -o (Join-Path $outDir "tem_hum_main.o")
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& $gcc.Source @common -I $gpsDir -c (Join-Path $gpsDir "main.c") -o (Join-Path $outDir "gps_main.o")
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

& $gcc.Source @common (Join-Path $tests "test_i2c_polling.c") -o (Join-Path $outDir "test_i2c_polling.exe")
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& (Join-Path $outDir "test_i2c_polling.exe")
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
python (Join-Path $tests "test_console.py")
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
Write-Host "HOST TESTS PASSED"
