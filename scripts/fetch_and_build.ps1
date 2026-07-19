param(
    [string]$Configuration = "Release",
    [switch]$Clean
)

$ErrorActionPreference = "Stop"
$ScriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$ThirdPartyDir = "$ScriptDir\..\thirdparty"

Write-Host "============================================" -ForegroundColor Cyan
Write-Host " nbase-demo Dependency Builder" -ForegroundColor Cyan
Write-Host " Configuration: $Configuration" -ForegroundColor Cyan
Write-Host "============================================" -ForegroundColor Cyan

# Verify prerequisites
Write-Host "`nChecking prerequisites..." -ForegroundColor Yellow

# Check for CMake
try {
    $cmakeVersion = & cmake --version | Select-Object -First 1
    Write-Host "  CMake: $cmakeVersion" -ForegroundColor Green
} catch {
    throw "CMake not found. Please install CMake and ensure it's in PATH."
}

# Check for Visual Studio 2022
$vsWhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
if (Test-Path $vsWhere) {
    $vsPath = & $vsWhere -latest -products * -property installationPath
    if ($vsPath) {
        Write-Host "  Visual Studio 2022: $vsPath" -ForegroundColor Green
    } else {
        Write-Warning "  Visual Studio 2022 not detected via vswhere"
    }
} else {
    Write-Warning "  vswhere not found; assuming VS2022 is installed"
}

# Step 1: nlohmann/json (header-only, no build needed)
Write-Host "`n--- Step 1: nlohmann/json ---" -ForegroundColor Yellow
$nlohmannDir = "$ThirdPartyDir\nlohmann"
$nlohmannIncludeDir = "$nlohmannDir\include"
$nlohmannVersion = "v3.11.3"

if (-not (Test-Path "$nlohmannIncludeDir\nlohmann\json.hpp")) {
    Write-Host "Downloading nlohmann/json $nlohmannVersion..."
    $jsonHppUrl = "https://github.com/nlohmann/json/releases/download/$nlohmannVersion/json.hpp"
    New-Item -ItemType Directory -Force -Path "$nlohmannIncludeDir\nlohmann" | Out-Null
    Invoke-WebRequest -Uri $jsonHppUrl -OutFile "$nlohmannIncludeDir\nlohmann\json.hpp"
    Write-Host "  nlohmann/json installed (header-only)" -ForegroundColor Green
} else {
    Write-Host "  nlohmann/json already installed" -ForegroundColor Green
}

# Step 2: mbedTLS
Write-Host "`n--- Step 2: mbedTLS ---" -ForegroundColor Yellow
& "$ScriptDir\build_mbedtls.ps1" -Configuration $Configuration -ThirdPartyDir $ThirdPartyDir

# Step 3: libuv
Write-Host "`n--- Step 3: libuv ---" -ForegroundColor Yellow
& "$ScriptDir\build_libuv.ps1" -Configuration $Configuration -ThirdPartyDir $ThirdPartyDir

# Step 4: libcurl (depends on mbedTLS)
Write-Host "`n--- Step 4: libcurl ---" -ForegroundColor Yellow
& "$ScriptDir\build_libcurl.ps1" -Configuration $Configuration -ThirdPartyDir $ThirdPartyDir

Write-Host "`n============================================" -ForegroundColor Cyan
Write-Host " All dependencies built successfully!" -ForegroundColor Green
Write-Host " Configuration: $Configuration" -ForegroundColor Green
Write-Host " Output: $ThirdPartyDir" -ForegroundColor Green
Write-Host "============================================" -ForegroundColor Cyan

# Print summary
Write-Host "`nThird-party directory structure:"
Get-ChildItem -Path $ThirdPartyDir -Directory | ForEach-Object {
    $lib = $_.Name
    $includeOk = Test-Path "$ThirdPartyDir\$lib\include"
    $libOk = Test-Path "$ThirdPartyDir\$lib\lib\$Configuration"
    $status = if ($includeOk -and $libOk) { "[OK]" } else { "[MISSING]" }
    Write-Host "  $status $lib"
}
