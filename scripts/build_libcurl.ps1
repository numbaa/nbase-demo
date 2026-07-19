param(
    [string]$Configuration = "Release",
    [string]$ThirdPartyDir = "$PSScriptRoot\..\thirdparty"
)

$ErrorActionPreference = "Stop"

$libcurlVersion = "curl-8_10_1"
$libcurlRepo = "https://github.com/curl/curl.git"
$libcurlDir = "$ThirdPartyDir\libcurl"
$libcurlSrcDir = "$libcurlDir\src"
$libcurlBuildDir = "$libcurlDir\build\$Configuration"
$libcurlIncludeDir = "$libcurlDir\include"
$libcurlLibDir = "$libcurlDir\lib\$Configuration"

$mbedtlsDir = "$ThirdPartyDir\mbedtls"
$mbedtlsIncludeDir = "$mbedtlsDir\include"
$mbedtlsLibDir = "$mbedtlsDir\lib\$Configuration"

Write-Host "=== Building libcurl $libcurlVersion ($Configuration) ===" -ForegroundColor Cyan

# Verify mbedTLS is built first
if (-not (Test-Path "$mbedtlsIncludeDir\mbedtls\ssl.h")) {
    throw "mbedTLS headers not found at $mbedtlsIncludeDir. Please run build_mbedtls.ps1 first."
}

# Clone source
if (-not (Test-Path "$libcurlSrcDir")) {
    Write-Host "Cloning libcurl..."
    & git clone --depth 1 --branch $libcurlVersion $libcurlRepo $libcurlSrcDir
    if ($LASTEXITCODE -ne 0) { throw "Git clone failed" }
}

# Configure with CMake using mbedTLS as TLS backend
$runtimeLibrary = if ($Configuration -eq 'Debug') { 'MultiThreadedDebug' } else { 'MultiThreaded' }
$cmakeArgs = @(
    "-S", $libcurlSrcDir,
    "-B", $libcurlBuildDir,
    "-G", "Visual Studio 17 2022",
    "-A", "x64",
    "-DCURL_USE_MBEDTLS=ON",
    "-DBUILD_SHARED_LIBS=OFF",
    "-DBUILD_CURL_EXE=OFF",
    "-DBUILD_TESTING=OFF",
    "-DCURL_DISABLE_TESTS=ON",
    "-DCURL_DISABLE_LDAP=ON",
    "-DCURL_DISABLE_LDAPS=ON",
    "-DHTTP_ONLY=OFF",
    "-DCURL_ENABLE_WEBSOCKETS=ON",
    "-DUSE_NGHTTP2=OFF",
    "-DCMAKE_MSVC_RUNTIME_LIBRARY=$runtimeLibrary",
    "-DCMAKE_POLICY_VERSION_MINIMUM=3.5",
    "-DMBEDTLS_INCLUDE_DIRS=$mbedtlsIncludeDir",
    "-DMBEDTLS_LIBRARY=$mbedtlsLibDir\mbedtls.lib",
    "-DMBEDX509_LIBRARY=$mbedtlsLibDir\mbedx509.lib",
    "-DMBEDCRYPTO_LIBRARY=$mbedtlsLibDir\mbedcrypto.lib"
)

Write-Host "Configuring libcurl with CMake..."
& cmake @cmakeArgs
if ($LASTEXITCODE -ne 0) { throw "CMake configure failed" }

# For Debug configuration, we may need to set additional flags for mbedTLS
if ($Configuration -eq "Debug") {
    Write-Host "Note: libcurl will use mbedTLS Debug libraries."
}

# Build
Write-Host "Building libcurl..."
& cmake --build $libcurlBuildDir --config $Configuration --parallel
if ($LASTEXITCODE -ne 0) { throw "CMake build failed" }

# Copy headers and libs
Write-Host "Installing libcurl to $libcurlDir..."

# Resolve paths to avoid issues with relative paths containing ..
$resolvedLibcurlIncludeDir = (Resolve-Path $libcurlIncludeDir -ErrorAction SilentlyContinue).Path
if (-not $resolvedLibcurlIncludeDir) {
    $resolvedLibcurlIncludeDir = $libcurlIncludeDir
}
$resolvedLibcurlLibDir = (Resolve-Path $libcurlLibDir -ErrorAction SilentlyContinue).Path
if (-not $resolvedLibcurlLibDir) {
    $resolvedLibcurlLibDir = $libcurlLibDir
}
New-Item -ItemType Directory -Force -Path $resolvedLibcurlIncludeDir | Out-Null
New-Item -ItemType Directory -Force -Path $resolvedLibcurlLibDir | Out-Null

# Copy headers from include/curl (resolve src path)
$srcCurlInclude = "$libcurlSrcDir\include\curl"
$dstCurlInclude = Join-Path $resolvedLibcurlIncludeDir "curl"
New-Item -ItemType Directory -Force -Path $dstCurlInclude | Out-Null
Get-ChildItem -Path $srcCurlInclude -File | ForEach-Object {
    Copy-Item -Path $_.FullName -Destination $dstCurlInclude -Force
}
Write-Host "  Copied curl headers"

# Copy library - search multiple locations
$libNames = @("libcurl.lib", "libcurl_a.lib", "libcurl-d.lib")
$found = $false
$searchPaths = @(
    "$libcurlBuildDir\lib\$Configuration",
    "$libcurlBuildDir\lib\$Configuration\$Configuration",
    "$libcurlBuildDir\lib",
    "$libcurlBuildDir\$Configuration"
)
foreach ($name in $libNames) {
    foreach ($dir in $searchPaths) {
        $libPath = Join-Path $dir $name
        if (Test-Path $libPath) {
            Copy-Item -Path $libPath -Destination $resolvedLibcurlLibDir -Force
            Write-Host "  Copied $name"
            $found = $true
            break
        }
    }
    if ($found) { break }
}

if (-not $found) {
    Write-Warning "  Could not find libcurl static lib. Searching..."
    Get-ChildItem -Path $libcurlBuildDir -Recurse -Filter "*.lib" | ForEach-Object { Write-Host "  Found: $($_.FullName)" }
}

Write-Host "libcurl build complete!" -ForegroundColor Green
