[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [string]$QtPrefix,
    [Parameter(Mandatory = $true)]
    [string[]]$DependencyPrefixes,
    [string]$BuildDir,
    [ValidateSet("Debug", "Release", "RelWithDebInfo", "MinSizeRel")]
    [string]$BuildType = "Release",
    [string]$Generator = "Ninja",
    [switch]$SkipTests
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

$RepoRoot = [System.IO.Path]::GetFullPath((Join-Path $PSScriptRoot ".."))
if ([string]::IsNullOrWhiteSpace($BuildDir)) {
    $BuildDir = Join-Path $RepoRoot "build-windows"
}
$BuildDir = [System.IO.Path]::GetFullPath($BuildDir)
$QtPrefix = [System.IO.Path]::GetFullPath($QtPrefix)
$DependencyPrefixes = @(
    $DependencyPrefixes |
        ForEach-Object { [System.IO.Path]::GetFullPath($_) } |
        Select-Object -Unique
)

function Get-ExternalCommandPath {
    param([Parameter(Mandatory = $true)][string]$Name)
    $command = Get-Command $Name -ErrorAction SilentlyContinue
    if ($null -eq $command -or [string]::IsNullOrWhiteSpace($command.Source)) {
        throw "Required command '$Name' was not found on PATH."
    }
    return $command.Source
}

function Invoke-NativeCommand {
    param(
        [Parameter(Mandatory = $true)][string]$FilePath,
        [Parameter(Mandatory = $true)][string[]]$Arguments,
        [Parameter(Mandatory = $true)][string]$Description
    )
    & $FilePath @Arguments
    if ($LASTEXITCODE -ne 0) {
        throw "$Description failed with exit code $LASTEXITCODE."
    }
}

if (-not (Test-Path -LiteralPath (Join-Path $QtPrefix "bin\windeployqt.exe"))) {
    throw "windeployqt.exe was not found under '$QtPrefix\bin'. Pass the prefix of the exact Qt desktop kit used to build Asteria."
}
foreach ($prefix in $DependencyPrefixes) {
    if (-not (Test-Path -LiteralPath $prefix -PathType Container)) {
        throw "Dependency prefix does not exist: $prefix"
    }
}
if ($DependencyPrefixes.Count -eq 0) {
    throw "At least one dependency prefix is required. Include the prefix containing QXmpp and the prefixes containing its runtime dependencies."
}

$cmake = Get-ExternalCommandPath "cmake"
if ($Generator -match "^Ninja") {
    $null = Get-ExternalCommandPath "ninja"
}
$pkgConfig = Get-ExternalCommandPath "pkg-config"

# Discover pkg-config metadata beneath every supplied dependency prefix.
$pkgConfigDirs = [System.Collections.Generic.List[string]]::new()
foreach ($prefix in $DependencyPrefixes) {
    $pcFiles = Get-ChildItem -LiteralPath $prefix -Filter "*.pc" -File -Recurse -ErrorAction SilentlyContinue
    foreach ($pcFile in $pcFiles) {
        $pkgConfigDirs.Add($pcFile.Directory.FullName)
    }
}
if ($pkgConfigDirs.Count -eq 0) {
    throw "No pkg-config .pc files were found beneath the dependency prefixes. Install QXmpp and libsodium development metadata first."
}

$pkgPathParts = @($pkgConfigDirs | Select-Object -Unique)
if (-not [string]::IsNullOrWhiteSpace($env:PKG_CONFIG_PATH)) {
    $pkgPathParts += ($env:PKG_CONFIG_PATH -split ";")
}
$env:PKG_CONFIG_PATH = ($pkgPathParts | Where-Object { -not [string]::IsNullOrWhiteSpace($_) } | Select-Object -Unique) -join ";"

function Test-PkgConfigModule {
    param([Parameter(Mandatory = $true)][string]$Module)
    & $pkgConfig --exists $Module 2>$null
    return ($LASTEXITCODE -eq 0)
}

if (-not (Test-PkgConfigModule "libsodium")) {
    throw "pkg-config cannot find the required libsodium module. Check the dependency prefixes and PKG_CONFIG_PATH."
}

$qxmppModule = $null
foreach ($candidate in @("QXmppQt6", "qxmpp-qt6", "qxmpp")) {
    if (Test-PkgConfigModule $candidate) {
        $qxmppModule = $candidate
        break
    }
}
if ($null -eq $qxmppModule) {
    throw "pkg-config cannot find QXmppQt6, qxmpp-qt6 or qxmpp. Build and install QXmpp 1.17.2 for this exact Qt/compiler kit."
}
Invoke-NativeCommand -FilePath $pkgConfig -Arguments @("--atleast-version=1.17.2", $qxmppModule) -Description "QXmpp version check"

$omemoConfigFound = $false
foreach ($prefix in $DependencyPrefixes) {
    $omemoConfig = Get-ChildItem -LiteralPath $prefix -Filter "QXmppOmemoQt6Config.cmake" -File -Recurse -ErrorAction SilentlyContinue |
        Select-Object -First 1
    if ($null -ne $omemoConfig) {
        $omemoConfigFound = $true
        break
    }
}
if (-not $omemoConfigFound) {
    throw "QXmppOmemoQt6Config.cmake was not found. Build QXmpp with BUILD_OMEMO=ON and install the OMEMO dependencies before building Asteria."
}

$cmakePrefixes = @($QtPrefix) + $DependencyPrefixes
if (-not [string]::IsNullOrWhiteSpace($env:CMAKE_PREFIX_PATH)) {
    $cmakePrefixes += ($env:CMAKE_PREFIX_PATH -split ";")
}
$cmakePrefixValue = ($cmakePrefixes | Where-Object { $_ } | Select-Object -Unique) -join ";"

$runtimeSearchDirs = [System.Collections.Generic.List[string]]::new()
foreach ($prefix in @($QtPrefix) + $DependencyPrefixes) {
    foreach ($relative in @("bin", "lib", "lib64", "debug\bin", "debug\lib")) {
        $candidate = Join-Path $prefix $relative
        if (Test-Path -LiteralPath $candidate -PathType Container) {
            $runtimeSearchDirs.Add([System.IO.Path]::GetFullPath($candidate))
        }
    }
}
$runtimeSearchDirs = @($runtimeSearchDirs | Select-Object -Unique)
$env:PATH = ($runtimeSearchDirs -join ";") + ";" + $env:PATH
$env:QTDIR = $QtPrefix

$configureArguments = @(
    "-S", $RepoRoot,
    "-B", $BuildDir,
    "-G", $Generator,
    "-DCMAKE_BUILD_TYPE=$BuildType",
    "-DCMAKE_PREFIX_PATH=$cmakePrefixValue",
    "-DPKG_CONFIG_EXECUTABLE=$pkgConfig",
    "-DASTERIA_REQUIRE_QXMPP_OMEMO=ON"
)
Invoke-NativeCommand -FilePath $cmake -Arguments $configureArguments -Description "Asteria CMake configuration"
Invoke-NativeCommand -FilePath $cmake -Arguments @("--build", $BuildDir, "--config", $BuildType, "--parallel") -Description "Asteria build"
Invoke-NativeCommand -FilePath $cmake -Arguments @("--build", $BuildDir, "--config", $BuildType, "--target", "AsteriaXMPP_qmllint", "--parallel") -Description "QML lint"

# Deploy before testing so the launcher remains available if a test later fails.
$deployScript = Join-Path $PSScriptRoot "deploy-windows.ps1"
& $deployScript -BuildDir $BuildDir -QtPrefix $QtPrefix -DependencyPrefixes $DependencyPrefixes -BuildType $BuildType

if (-not $SkipTests) {
    $ctest = Get-ExternalCommandPath "ctest"
    Invoke-NativeCommand -FilePath $ctest -Arguments @("--test-dir", $BuildDir, "-C", $BuildType, "--output-on-failure") -Description "CTest"
}

Write-Host "Asteria build and Windows runtime deployment completed."
Write-Host "Start Asteria with: $BuildDir\run-asteria.cmd"
