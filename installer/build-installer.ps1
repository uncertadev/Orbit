# Orbit Setup derleyici
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$iscc = Join-Path $env:LOCALAPPDATA "Programs\Inno Setup 6\ISCC.exe"
if (-not (Test-Path $iscc)) {
    $iscc = "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe"
}
if (-not (Test-Path $iscc)) {
    throw "ISCC.exe bulunamadı. Inno Setup 6 kurun."
}

Write-Host "Orbit süreçleri kapatılıyor..."
Get-Process Orbit -ErrorAction SilentlyContinue | Stop-Process -Force

$exe = Join-Path $root "build\Orbit.exe"
if (-not (Test-Path $exe)) {
    throw "build\Orbit.exe yok — önce Release derle."
}

New-Item -ItemType Directory -Force -Path (Join-Path $root "dist") | Out-Null

Write-Host "Inno Setup derleniyor..."
& $iscc (Join-Path $PSScriptRoot "Orbit.iss")
if ($LASTEXITCODE -ne 0) { throw "ISCC başarısız: $LASTEXITCODE" }

$setup = Get-ChildItem (Join-Path $root "dist\OrbitSetup-*.exe") | Sort-Object LastWriteTime -Descending | Select-Object -First 1
Write-Host "Hazır: $($setup.FullName)"
$setup.FullName
