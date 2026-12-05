param(
    [ValidateSet("Debug", "Release")][string]$Configuration = "Release",
    [switch]$Install
)

$ErrorActionPreference = "Stop"
$ProductName = "$([char]0x6377)$([char]0x622A)$([char]0x6840)"
$Root = Split-Path -Parent $PSScriptRoot
$Build = Join-Path $Root "out/build/x64"

cmake -S $Root -B $Build -A x64 -DBUILD_TESTING=ON
if ($LASTEXITCODE -ne 0) { throw "CMake configure failed ($LASTEXITCODE)." }
cmake --build $Build --config $Configuration --parallel
if ($LASTEXITCODE -ne 0) { throw "Build failed ($LASTEXITCODE)." }
ctest --test-dir $Build -C $Configuration --output-on-failure
if ($LASTEXITCODE -ne 0) { throw "Tests failed ($LASTEXITCODE)." }

if ($Install) {
    $running = Get-Process $ProductName, "FeatherShot" -ErrorAction SilentlyContinue
    if ($running) {
        $running | Stop-Process -Force
        $running | Wait-Process -Timeout 5 -ErrorAction SilentlyContinue
        Start-Sleep -Milliseconds 150
    }
    $Destination = Join-Path $env:LOCALAPPDATA $ProductName
    New-Item -ItemType Directory -Force $Destination | Out-Null
    New-Item -ItemType Directory -Force (Join-Path $Destination "scripts") | Out-Null
    Copy-Item (Join-Path $Build "$Configuration/$ProductName.exe") $Destination -Force
    Copy-Item (Join-Path $Root "scripts/windows-ocr.ps1") (Join-Path $Destination "scripts") -Force
    Start-Process (Join-Path $Destination "$ProductName.exe")
    Write-Host "Installed to $Destination"
}
