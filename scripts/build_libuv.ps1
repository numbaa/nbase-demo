param(
    [string]$Configuration = "Release",
    [string]$ThirdPartyDir = "$PSScriptRoot\..\thirdparty"
)

$ErrorActionPreference = "Stop"

$libuvVersion = "v1.48.0"
$libuvRepo = "https://github.com/libuv/libuv.git"
$libuvDir = "$ThirdPartyDir\libuv"
$libuvSrcDir = "$libuvDir\src"
$libuvBuildDir = "$libuvDir\build\$Configuration"
$libuvIncludeDir = "$libuvDir\include"
$libuvLibDir = "$libuvDir\lib\$Configuration"

Write-Host "=== Building libuv $libuvVersion ($Configuration) ===" -ForegroundColor Cyan

# Clone source
if (-not (Test-Path "$libuvSrcDir")) {
    Write-Host "Cloning libuv..."
    & git clone --depth 1 --branch $libuvVersion $libuvRepo $libuvSrcDir
    if ($LASTEXITCODE -ne 0) { throw "Git clone failed" }
}

# Configure with CMake
$runtimeLibrary = if ($Configuration -eq 'Debug') { 'MultiThreadedDebug' } else { 'MultiThreaded' }
$cmakeArgs = @(
    "-S", $libuvSrcDir,
    "-B", $libuvBuildDir,
    "-G", "Visual Studio 17 2022",
    "-A", "x64",
    "-Dlibuv_buildtests=OFF",
    "-DBUILD_SHARED_LIBS=OFF",
    "-DCMAKE_MSVC_RUNTIME_LIBRARY=$runtimeLibrary",
    "-DCMAKE_POLICY_VERSION_MINIMUM=3.5"
)

Write-Host "Configuring libuv with CMake..."
& cmake @cmakeArgs
if ($LASTEXITCODE -ne 0) { throw "CMake configure failed" }

# Build
Write-Host "Building libuv..."
& cmake --build $libuvBuildDir --config $Configuration --parallel
if ($LASTEXITCODE -ne 0) { throw "CMake build failed" }

# Copy headers and libs
Write-Host "Installing libuv to $libuvDir..."
New-Item -ItemType Directory -Force -Path $libuvIncludeDir | Out-Null
New-Item -ItemType Directory -Force -Path $libuvLibDir | Out-Null

# Copy headers
Copy-Item -Path "$libuvSrcDir\include\*" -Destination "$libuvIncludeDir" -Recurse -Force
# Also copy uv.h from root if it exists
if (Test-Path "$libuvSrcDir\include\uv.h") {
    Copy-Item -Path "$libuvSrcDir\include\uv.h" -Destination "$libuvIncludeDir\" -Force
}

# Copy library (libuv static lib may be named libuv.lib or uv_a.lib)
$libNames = @("libuv.lib", "uv_a.lib", "uv.lib")
$found = $false
foreach ($name in $libNames) {
    $searchPaths = @(
        "$libuvBuildDir\$Configuration\$name",
        "$libuvBuildDir\$Configuration\Release\$name",
        "$libuvBuildDir\Release\$name"
    )
    foreach ($path in $searchPaths) {
        if (Test-Path $path) {
            Copy-Item -Path $path -Destination $libuvLibDir -Force
            Write-Host "  Copied $name"
            $found = $true
            break
        }
    }
    if ($found) { break }
}

if (-not $found) {
    Write-Warning "  Could not find libuv static lib. Searching..."
    Get-ChildItem -Path $libuvBuildDir -Recurse -Filter "*.lib" | ForEach-Object { Write-Host "  Found: $($_.FullName)" }
}

Write-Host "libuv build complete!" -ForegroundColor Green
