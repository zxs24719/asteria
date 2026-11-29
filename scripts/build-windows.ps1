param(
    [string]$BuildDir = "build",
    [string]$QtPrefix = $env:QT_PREFIX
)
$ErrorActionPreference = "Stop"
$argsList = @("-S", ".", "-B", $BuildDir, "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release")
if ($QtPrefix) { $argsList += "-DCMAKE_PREFIX_PATH=$QtPrefix" }
& cmake @argsList
if ($LASTEXITCODE -ne 0) { throw "CMake configuration failed" }
& cmake --build $BuildDir --parallel
if ($LASTEXITCODE -ne 0) { throw "Build failed" }
