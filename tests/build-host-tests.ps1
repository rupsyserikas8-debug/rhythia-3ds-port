$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$sources = @(
    "$root/src/core/json.cpp",
    "$root/src/core/inflate.cpp",
    "$root/src/core/zip.cpp",
    "$root/src/core/parse_maps.cpp",
    "$root/src/core/judgment.cpp",
    "$root/src/core/store_api.cpp",
    "$root/tests/host_tests.cpp"
)
$out = "$PSScriptRoot/host_tests.exe"
& g++ -std=c++17 -O2 -Wall -Wextra -I "$root/src/core" @sources -o $out
if ($LASTEXITCODE -ne 0) { throw "g++ failed with exit code $LASTEXITCODE" }
Write-Output "Built $out"
