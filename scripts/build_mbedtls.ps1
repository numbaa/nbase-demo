param(
    [string]$Configuration = "Release",
    [string]$ThirdPartyDir = "$PSScriptRoot\..\thirdparty"
)

$ErrorActionPreference = "Stop"

$mbedtlsVersion = "v2.28.8"
$mbedtlsRepo = "https://github.com/Mbed-TLS/mbedtls.git"
$mbedtlsDir = "$ThirdPartyDir\mbedtls"
$mbedtlsSrcDir = "$mbedtlsDir\src"
$mbedtlsBuildDir = "$mbedtlsDir\build\$Configuration"
$mbedtlsIncludeDir = "$mbedtlsDir\include"
$mbedtlsLibDir = "$mbedtlsDir\lib\$Configuration"

Write-Host "=== Building mbedTLS $mbedtlsVersion LTS ($Configuration) ===" -ForegroundColor Cyan

# Clone source (v2.28 LTS does not need the framework submodule)
if (-not (Test-Path "$mbedtlsSrcDir")) {
    Write-Host "Cloning mbedTLS..."
    & git clone --depth 1 --branch $mbedtlsVersion $mbedtlsRepo $mbedtlsSrcDir
    if ($LASTEXITCODE -ne 0) { throw "Git clone failed" }
}

# Configure with CMake (v2.28 needs explicit /MT flags since it predates CMAKE_MSVC_RUNTIME_LIBRARY)
$runtimeLibrary = if ($Configuration -eq 'Debug') { 'MultiThreadedDebug' } else { 'MultiThreaded' }
$cmakeArgs = @(
    "-S", $mbedtlsSrcDir,
    "-B", $mbedtlsBuildDir,
    "-G", "Visual Studio 17 2022",
    "-A", "x64",
    "-DUSE_SHARED_MBEDTLS_LIBRARY=OFF",
    "-DENABLE_TESTING=OFF",
    "-DENABLE_PROGRAMS=OFF",
    "-DCMAKE_MSVC_RUNTIME_LIBRARY=$runtimeLibrary",
    "-DCMAKE_POLICY_VERSION_MINIMUM=3.5"
)

# mbedTLS v2.28 doesn't fully honor CMAKE_MSVC_RUNTIME_LIBRARY,
# so we override the per-config C flags directly
if ($Configuration -eq 'Debug') {
    $cmakeArgs += "-DCMAKE_C_FLAGS_DEBUG=/MTd /Zi /Ob0 /Od /RTC1"
} else {
    $cmakeArgs += "-DCMAKE_C_FLAGS_RELEASE=/MT /O2 /Ob2 /DNDEBUG"
}

Write-Host "Configuring mbedTLS with CMake..."
& cmake @cmakeArgs
if ($LASTEXITCODE -ne 0) { throw "CMake configure failed" }

# Build
Write-Host "Building mbedTLS..."
& cmake --build $mbedtlsBuildDir --config $Configuration --parallel
if ($LASTEXITCODE -ne 0) { throw "CMake build failed" }

# Copy headers and libs
Write-Host "Installing mbedTLS to $mbedtlsDir..."
New-Item -ItemType Directory -Force -Path $mbedtlsIncludeDir | Out-Null
New-Item -ItemType Directory -Force -Path $mbedtlsLibDir | Out-Null

# Copy all headers
$srcIncludeDir = "$mbedtlsSrcDir\include"
Copy-Item -Path "$srcIncludeDir\*" -Destination "$mbedtlsIncludeDir" -Recurse -Force

# Copy library files
$libFiles = @(
    "$mbedtlsBuildDir\library\$Configuration\mbedtls.lib",
    "$mbedtlsBuildDir\library\$Configuration\mbedx509.lib",
    "$mbedtlsBuildDir\library\$Configuration\mbedcrypto.lib"
)
foreach ($lib in $libFiles) {
    if (Test-Path $lib) {
        Copy-Item -Path $lib -Destination $mbedtlsLibDir -Force
        Write-Host "  Copied $(Split-Path $lib -Leaf)"
    } else {
        Write-Warning "  Missing: $lib"
    }
}

Write-Host "mbedTLS build complete!" -ForegroundColor Green
