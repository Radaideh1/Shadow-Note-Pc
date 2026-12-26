# Build Shadow Note on Windows:  .\build.ps1            (add -Deploy to make a folder that runs anywhere)
param([string]$Qt = "C:\Qt\6.8.3\msvc2022_64", [string]$Qpdf = "C:\qpdf\qpdf-12.4.4-msvc64", [switch]$Deploy, [switch]$CoreOnly)
$ErrorActionPreference = "Stop"
Set-Location $PSScriptRoot
$vs = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -version "[17.0,18.0)" -latest -products * -property installationPath
$cmake = "$vs\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
if (-not (Test-Path $cmake)) { $cmake = "cmake" }
$app = if ($CoreOnly) { "OFF" } else { "ON" }
& $cmake -S . -B build -G "Visual Studio 17 2022" -A x64 "-DCMAKE_PREFIX_PATH=$Qt;$Qpdf" "-DSN_APP=$app"
if ($LASTEXITCODE) { exit $LASTEXITCODE }
& $cmake --build build --config Release --parallel -- /nodeReuse:false /v:minimal
if ($LASTEXITCODE) { exit $LASTEXITCODE }
if ((Test-Path "$Qpdf\bin") -and -not $CoreOnly) { Copy-Item "$Qpdf\bin\*.dll" build\Release -Force }
if ($Deploy -and -not $CoreOnly) {
    New-Item -ItemType Directory -Force dist | Out-Null
    Copy-Item build\Release\ShadowNote.exe dist -Force
    New-Item -ItemType Directory -Force dist\licenses | Out-Null
    Copy-Item resources\fonts\OFL-*.txt dist\licenses -Force
    if (Test-Path "$Qpdf\share\doc\qpdf") { Copy-Item "$Qpdf\share\doc\qpdf\*.txt", "$Qpdf\share\doc\qpdf\*.md" dist\licenses -Force }
    if (Test-Path "$Qpdf\bin") { Copy-Item "$Qpdf\bin\*.dll" dist -Force }
    # windeployqt writes harmless warnings to stderr, which "Stop" would turn into a failure
    $ErrorActionPreference = "Continue"
    & "$Qt\bin\windeployqt.exe" --release --force --compiler-runtime dist\ShadowNote.exe
    $code = $LASTEXITCODE
    # sync is plain WebSocket: without this Qt does not go looking for OpenSSL on the machine when a device connects
    Remove-Item dist\tls\qopensslbackend.dll -ErrorAction SilentlyContinue
    exit $code
}
