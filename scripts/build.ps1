param(
    [ValidateSet("Debug", "Release")][string]$Configuration = "Release",
    [switch]$Install,
    [switch]$SkipTests,
    [switch]$NoLaunch
)

$ErrorActionPreference = "Stop"

$ProductName = "JJJ"
$LegacyProductName = "$([char]0x6377)$([char]0x622A)$([char]0x6840)"
$Root = Split-Path -Parent $PSScriptRoot
$Build = Join-Path $Root "out/build/x64"

cmake -S $Root -B $Build -A x64 -DBUILD_TESTING=ON -DJJJ_WORKSTREAM=ALL
if ($LASTEXITCODE -ne 0) { throw "CMake configure failed ($LASTEXITCODE)." }

cmake --build $Build --config $Configuration --parallel
if ($LASTEXITCODE -ne 0) { throw "Build failed ($LASTEXITCODE)." }

if (-not $SkipTests) {
    ctest --test-dir $Build -C $Configuration --output-on-failure
    if ($LASTEXITCODE -ne 0) { throw "Tests failed ($LASTEXITCODE)." }
}

$ExePath = Join-Path $Build "$Configuration/$ProductName.exe"
if (-not (Test-Path $ExePath)) {
    throw "Expected binary not found: $ExePath"
}

if ($Install) {
    $running = Get-Process -Name $ProductName, $LegacyProductName, "FeatherShot" -ErrorAction SilentlyContinue
    if ($running) {
        $running | Stop-Process -Force
        $running | Wait-Process -Timeout 5 -ErrorAction SilentlyContinue
        Start-Sleep -Milliseconds 200
    }

    $Destination = Join-Path $env:LOCALAPPDATA $ProductName
    $ScriptsDir = Join-Path $Destination "scripts"
    New-Item -ItemType Directory -Force $Destination | Out-Null
    New-Item -ItemType Directory -Force $ScriptsDir | Out-Null

    Copy-Item $ExePath (Join-Path $Destination "$ProductName.exe") -Force
    Copy-Item (Join-Path $Root "scripts/windows-ocr.ps1") (Join-Path $ScriptsDir "windows-ocr.ps1") -Force

    # Ensure dev/packaging scripts are never left behind in the user install directory.
    foreach ($devScript in @("build.ps1", "package.ps1")) {
        $stray = Join-Path $ScriptsDir $devScript
        if (Test-Path $stray) {
            Remove-Item $stray -Force -ErrorAction SilentlyContinue
        }
    }

    $InstalledExe = Join-Path $Destination "$ProductName.exe"
    if (-not $NoLaunch) {
        Start-Process $InstalledExe
    }
    Write-Host "Installed $ProductName ($Configuration) to $Destination"
} else {
    Write-Host "Built $ExePath ($Configuration)"
}
