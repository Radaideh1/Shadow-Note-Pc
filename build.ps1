# Build Shadow Note on Windows:  .\build.ps1            (add -Deploy to make a folder that runs anywhere)
param([string]$Qt = "C:\Qt\6.8.3\msvc2022_64", [switch]$Deploy, [switch]$CoreOnly)
$ErrorActionPreference = "Stop"
Set-Location $PSScriptRoot
$vs = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -property installationPath
$cmake = "$vs\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
if (-not (Test-Path $cmake)) { $cmake = "cmake" }
$app = if ($CoreOnly) { "OFF" } else { "ON" }
& $cmake -S . -B build -G "Visual Studio 17 2022" -A x64 "-DCMAKE_PREFIX_PATH=$Qt" "-DSN_APP=$app"
if ($LASTEXITCODE) { exit $LASTEXITCODE }
& $cmake --build build --config Release --parallel -- /nodeReuse:false /v:minimal
if ($LASTEXITCODE) { exit $LASTEXITCODE }
if ($Deploy -and -not $CoreOnly) {
    New-Item -ItemType Directory -Force dist | Out-Null
    Copy-Item build\Release\ShadowNote.exe dist -Force
    # windeployqt writes harmless warnings to stderr, which "Stop" would turn into a failure
    $ErrorActionPreference = "Continue"
    & "$Qt\bin\windeployqt.exe" --release --force --compiler-runtime dist\ShadowNote.exe
    exit $LASTEXITCODE
}
