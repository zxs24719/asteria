[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [string]$BuildDir,
    [Parameter(Mandatory = $true)]
    [string]$QtPrefix,
    [Parameter(Mandatory = $true)]
    [string[]]$DependencyPrefixes,
    [ValidateSet("Debug", "Release", "RelWithDebInfo", "MinSizeRel")]
    [string]$BuildType = "Release"
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

$RepoRoot = [System.IO.Path]::GetFullPath((Join-Path $PSScriptRoot ".."))
$BuildDir = [System.IO.Path]::GetFullPath($BuildDir)
$QtPrefix = [System.IO.Path]::GetFullPath($QtPrefix)
$DependencyPrefixes = @(
    $DependencyPrefixes |
        ForEach-Object { [System.IO.Path]::GetFullPath($_) } |
        Select-Object -Unique
)

function Copy-FileWithoutConflicts {
    param(
        [Parameter(Mandatory = $true)][string]$Source,
        [Parameter(Mandatory = $true)][string]$Destination
    )
    if (Test-Path -LiteralPath $Destination -PathType Leaf) {
        $sourceHash = (Get-FileHash -LiteralPath $Source -Algorithm SHA256).Hash
        $destinationHash = (Get-FileHash -LiteralPath $Destination -Algorithm SHA256).Hash
        if ($sourceHash -ne $destinationHash) {
            throw "Conflicting runtime files have the same name but different contents: '$Source' and '$Destination'. Refusing to choose one silently."
        }
        return
    }
    Copy-Item -LiteralPath $Source -Destination $Destination
}

$executableCandidates = @(
    (Join-Path $BuildDir "$BuildType\AsteriaXMPP.exe"),
    (Join-Path $BuildDir "AsteriaXMPP.exe")
)
$sourceExecutable = $executableCandidates |
    Where-Object { Test-Path -LiteralPath $_ -PathType Leaf } |
    Select-Object -First 1
if ($null -eq $sourceExecutable) {
    throw "AsteriaXMPP.exe was not found in '$BuildDir' or '$BuildDir\$BuildType'. Build the application first."
}

$windeployqt = Join-Path $QtPrefix "bin\windeployqt.exe"
if (-not (Test-Path -LiteralPath $windeployqt -PathType Leaf)) {
    throw "windeployqt.exe was not found at '$windeployqt'."
}
$cmakeCommand = Get-Command "cmake" -ErrorAction Stop
$cmake = $cmakeCommand.Source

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

$runtimeDir = Join-Path $BuildDir "runtime"
if (Test-Path -LiteralPath $runtimeDir) {
    Remove-Item -LiteralPath $runtimeDir -Recurse -Force
}
New-Item -ItemType Directory -Path $runtimeDir | Out-Null

$runtimeExecutable = Join-Path $runtimeDir "AsteriaXMPP.exe"
Copy-Item -LiteralPath $sourceExecutable -Destination $runtimeExecutable

$deploymentArguments = @(
    "--qmldir", (Join-Path $RepoRoot "qml"),
    "--dir", $runtimeDir,
    "--no-compiler-runtime"
)
if ($BuildType -eq "Debug") {
    $deploymentArguments += "--debug"
} else {
    $deploymentArguments += "--release"
}
$deploymentArguments += $runtimeExecutable

& $windeployqt @deploymentArguments
if ($LASTEXITCODE -ne 0) {
    throw "windeployqt failed with exit code $LASTEXITCODE."
}

# QSQLITE is selected by driver name at runtime, so it may not appear in the
# executable's ordinary DLL import table. Deploy it explicitly and include it
# in the runtime dependency scan.
$sqlitePlugins = Get-ChildItem -LiteralPath $QtPrefix -Filter "qsqlite*.dll" -File -Recurse -ErrorAction SilentlyContinue |
    Where-Object { $_.FullName -match "[\\/]plugins[\\/]sqldrivers[\\/]" }
$sqlitePlugin = $sqlitePlugins |
    Where-Object {
        $isDebugPlugin = $_.BaseName -eq "qsqlited" -or $_.FullName -match "[\\/]debug[\\/]"
        if ($BuildType -eq "Debug") { $isDebugPlugin } else { -not $isDebugPlugin -and $_.BaseName -eq "qsqlite" }
    } |
    Select-Object -First 1
if ($null -eq $sqlitePlugin) {
    throw "The Qt QSQLITE driver plugin (qsqlite.dll) was not found beneath '$QtPrefix'. Install the SQL driver for the selected Qt kit."
}
$sqlDriverDir = Join-Path $runtimeDir "sqldrivers"
New-Item -ItemType Directory -Force -Path $sqlDriverDir | Out-Null
$sqlitePluginDestination = Join-Path $sqlDriverDir $sqlitePlugin.Name
Copy-FileWithoutConflicts -Source $sqlitePlugin.FullName -Destination $sqlitePluginDestination

# QCA crypto providers are runtime-loaded plugins, so the executable's static
# import table may not reveal them. Bundle and scan those modules explicitly.
$cryptoPluginDir = Join-Path $runtimeDir "plugins\crypto"
New-Item -ItemType Directory -Force -Path $cryptoPluginDir | Out-Null
$qcaPluginCount = 0
foreach ($prefix in @($QtPrefix) + $DependencyPrefixes) {
    $pluginFiles = Get-ChildItem -LiteralPath $prefix -Filter "qca-*.dll" -File -Recurse -ErrorAction SilentlyContinue |
        Where-Object {
            $isDebugPlugin = $_.BaseName.EndsWith("d", [System.StringComparison]::OrdinalIgnoreCase) -or
                $_.FullName -match "[\\/]debug[\\/]"
            if ($BuildType -eq "Debug") { $isDebugPlugin } else { -not $isDebugPlugin }
        }
    foreach ($pluginFile in $pluginFiles) {
        $destination = Join-Path $cryptoPluginDir $pluginFile.Name
        Copy-FileWithoutConflicts -Source $pluginFile.FullName -Destination $destination
        $qcaPluginCount++
    }
}
if ($qcaPluginCount -eq 0) {
    throw "No QCA crypto provider plugins (qca-*.dll) for the selected build type were found under the Qt or dependency prefixes."
}

# Scan every deployed Qt and application plugin, including plugins that are
# loaded by a factory at runtime and never appear in the executable's imports.
$pluginModules = [System.Collections.Generic.List[string]]::new()
# Qt deploys plugin categories (platforms, sqldrivers, imageformats, QML
# imports, and so on) as subdirectories of the application directory. QCA
# providers are placed in plugins\\crypto and exposed through QCA_PLUGIN_PATH.
$runtimePlugins = Get-ChildItem -LiteralPath $runtimeDir -Filter "*.dll" -File -Recurse -ErrorAction SilentlyContinue |
    Where-Object {
        -not [System.String]::Equals($_.DirectoryName, $runtimeDir, [System.StringComparison]::OrdinalIgnoreCase)
    }
foreach ($runtimePlugin in $runtimePlugins) {
    $pluginModules.Add($runtimePlugin.FullName)
}
if ($pluginModules.Count -eq 0) {
    throw "No runtime plugin DLLs were deployed beneath '$runtimeDir'."
}

$env:ASTERIA_DEPLOY_RUNTIME_DIRS = $runtimeSearchDirs -join ";"
$env:ASTERIA_DEPLOY_RUNTIME_MODULES = $pluginModules -join ";"
& $cmake "-DAPP_EXECUTABLE=$runtimeExecutable" "-DDEPLOY_DIR=$runtimeDir" -P (Join-Path $PSScriptRoot "deploy-windows-runtime.cmake")
if ($LASTEXITCODE -ne 0) {
    throw "CMake runtime dependency collection failed."
}

$launcherPath = Join-Path $BuildDir "run-asteria.cmd"
$launcherContents = @'
@echo off
setlocal
set "ASTERIA_RUNTIME_DIR=%~dp0runtime"
set "PATH=%ASTERIA_RUNTIME_DIR%;%PATH%"
if exist "%ASTERIA_RUNTIME_DIR%\plugins\crypto" (
    if defined QCA_PLUGIN_PATH (
        set "QCA_PLUGIN_PATH=%ASTERIA_RUNTIME_DIR%\plugins\crypto;%QCA_PLUGIN_PATH%"
    ) else (
        set "QCA_PLUGIN_PATH=%ASTERIA_RUNTIME_DIR%\plugins\crypto"
    )
)
"%ASTERIA_RUNTIME_DIR%\AsteriaXMPP.exe" %*
exit /b %ERRORLEVEL%
'@
[System.IO.File]::WriteAllText($launcherPath, $launcherContents, [System.Text.Encoding]::ASCII)

Write-Host "Windows runtime deployed to: $runtimeDir"
Write-Host "Launcher created: $launcherPath"
