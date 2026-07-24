param([ValidateSet("x64")][string]$Architecture = "x64")

$ErrorActionPreference = "Stop"
$ProductName = "$([char]0x6377)$([char]0x622A)$([char]0x6840)"
$Root = Split-Path -Parent $PSScriptRoot
$Build = Join-Path $Root "out/build/$Architecture"
$Stage = Join-Path $Root "out/package/$ProductName-$Architecture"
$Zip = "$Stage.zip"

cmake -S $Root -B $Build -A $Architecture -DBUILD_TESTING=ON
if ($LASTEXITCODE -ne 0) { throw "CMake configure failed ($LASTEXITCODE)." }
cmake --build $Build --config Release --parallel
if ($LASTEXITCODE -ne 0) { throw "Build failed ($LASTEXITCODE)." }
ctest --test-dir $Build -C Release --output-on-failure
if ($LASTEXITCODE -ne 0) { throw "Tests failed ($LASTEXITCODE)." }

if (Test-Path $Stage) { Remove-Item $Stage -Recurse -Force }
New-Item -ItemType Directory -Force (Join-Path $Stage "scripts") | Out-Null
Copy-Item (Join-Path $Build "Release/$ProductName.exe") $Stage
Copy-Item (Join-Path $Root "scripts/windows-ocr.ps1") (Join-Path $Stage "scripts")
Copy-Item (Join-Path $Root "README.md") $Stage
if (Test-Path $Zip) { Remove-Item $Zip -Force }
Compress-Archive -Path "$Stage/*" -DestinationPath $Zip -CompressionLevel Optimal
Write-Host "Created $Zip"
