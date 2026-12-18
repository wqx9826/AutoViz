[CmdletBinding()]
param(
    [ValidateRange(1, 1024)]
    [int]$Parallel = [Environment]::ProcessorCount,
    [switch]$VerifyCatalog,
    [switch]$Run
)

$ErrorActionPreference = 'Stop'

$ScriptDir = $PSScriptRoot
$ClientDir = Split-Path -Parent $ScriptDir
$BuildDir = Join-Path $ClientDir 'build'
$PackageDir = Join-Path $ClientDir 'package\AutoViz-MinGW'
$CacheFile = Join-Path $BuildDir 'CMakeCache.txt'

if (-not (Test-Path -LiteralPath $CacheFile -PathType Leaf)) {
    throw "Configure the Client build directory first (see README): $BuildDir"
}

if ($VerifyCatalog) {
    cmake -S $ClientDir -B $BuildDir -DAUTOVIZ_CATALOG_TESTS=ON
    if ($LASTEXITCODE -ne 0) { throw "Failed to configure catalog tests" }
}

cmake --build $BuildDir --config Release --parallel $Parallel
if ($LASTEXITCODE -ne 0) {
    throw "Client Release build failed: $LASTEXITCODE"
}

cmake -E remove_directory $PackageDir
if ($LASTEXITCODE -ne 0) {
    throw "Failed to clean the previous package: $PackageDir"
}

cmake --install $BuildDir --config Release --prefix $PackageDir
if ($LASTEXITCODE -ne 0) {
    throw "Client installation failed: $LASTEXITCODE"
}

if ($VerifyCatalog) {
    $Bin = Join-Path $PackageDir 'bin'
    $Probe = Join-Path $BuildDir 'AutoVizCatalogScan.exe'
    if (-not (Test-Path -LiteralPath $Probe -PathType Leaf)) {
        $Probe = Join-Path $BuildDir 'Release\AutoVizCatalogScan.exe'
    }
    $InstalledProbe = Join-Path $Bin 'AutoVizCatalogScan.exe'
    Copy-Item -LiteralPath $Probe -Destination $InstalledProbe
    $OldPath = $env:Path
    $OldPlugins = $env:QT_PLUGIN_PATH
    Push-Location $Bin
    try {
        $env:Path = "$Bin;$env:SystemRoot\System32;$env:SystemRoot"
        $env:QT_PLUGIN_PATH = $null
        & $InstalledProbe --self-test
        if ($LASTEXITCODE -ne 0) { throw "Packaged catalog self-test failed" }
    } finally {
        $env:Path = $OldPath
        $env:QT_PLUGIN_PATH = $OldPlugins
        Pop-Location
        Remove-Item -LiteralPath $InstalledProbe
    }
}

Write-Host "Package ready: $PackageDir"
if ($Run) {
    & (Join-Path $PackageDir 'bin\AutoViz.exe')
}
