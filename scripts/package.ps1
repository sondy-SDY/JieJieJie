param(
    [ValidateSet("x64")][string]$Architecture = "x64",
    [switch]$SkipTests
)

$ErrorActionPreference = "Stop"

$ProductName = "JJJ"
$Root = Split-Path -Parent $PSScriptRoot
$Build = Join-Path $Root "out/build/$Architecture"

$ProjectText = Get-Content (Join-Path $Root "CMakeLists.txt") -Raw
$VersionMatch = [regex]::Match($ProjectText, 'project\((?:JJJ|JieJieJie)\s+VERSION\s+([0-9]+\.[0-9]+\.[0-9]+)')
if (-not $VersionMatch.Success) {
    throw "Unable to read the project version from CMakeLists.txt."
}
$Version = $VersionMatch.Groups[1].Value
$Stage = Join-Path $Root "out/package/$ProductName-v$Version-$Architecture"
$Zip = "$Stage.zip"

cmake -S $Root -B $Build -A $Architecture -DBUILD_TESTING=ON -DJJJ_WORKSTREAM=ALL
if ($LASTEXITCODE -ne 0) { throw "CMake configure failed ($LASTEXITCODE)." }

cmake --build $Build --config Release --parallel
if ($LASTEXITCODE -ne 0) { throw "Build failed ($LASTEXITCODE)." }

if (-not $SkipTests) {
    ctest --test-dir $Build -C Release --output-on-failure
    if ($LASTEXITCODE -ne 0) { throw "Tests failed ($LASTEXITCODE)." }
}

$ExeSource = Join-Path $Build "Release/$ProductName.exe"
if (-not (Test-Path $ExeSource)) {
    throw "Release binary not found: $ExeSource"
}

if (Test-Path $Stage) { Remove-Item $Stage -Recurse -Force }
$StageScripts = Join-Path $Stage "scripts"
New-Item -ItemType Directory -Force $StageScripts | Out-Null

Copy-Item $ExeSource (Join-Path $Stage "$ProductName.exe") -Force
Copy-Item (Join-Path $Root "scripts/windows-ocr.ps1") (Join-Path $StageScripts "windows-ocr.ps1") -Force
Copy-Item (Join-Path $Root "README.md") (Join-Path $Stage "README.md") -Force
Copy-Item (Join-Path $Root "LICENSE") (Join-Path $Stage "LICENSE") -Force

# Verify clean release payload (no dev scripts leaked into scripts/).
$stagedScripts = @(Get-ChildItem -Path $StageScripts -File | Select-Object -ExpandProperty Name)
if ($stagedScripts.Count -ne 1 -or $stagedScripts[0] -ne "windows-ocr.ps1") {
    throw "Release scripts/ directory must contain only windows-ocr.ps1; found: $($stagedScripts -join ', ')"
}

if (Test-Path $Zip) { Remove-Item $Zip -Force }
Compress-Archive -Path "$Stage/*" -DestinationPath $Zip -CompressionLevel Optimal

if (-not (Test-Path $Zip)) {
    throw "Failed to create release archive: $Zip"
}
$zipInfo = Get-Item $Zip
Write-Host "Created $Zip ($([Math]::Round($zipInfo.Length / 1KB, 1)) KB)"
