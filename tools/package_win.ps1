# Build desktop Windows dist for TasySole.
# Copies exe + selected cartridge subfolder + SDL2.dll next to each other into
# dist\tasysole-win and packs a zip.
param(
    [string]$BuildDir = "build-static",
    [string]$Config   = "Release",
    [string]$OutDir   = "dist\tasysole-win",
    [string]$CartridgeDir = "cartridges\Minimal"
)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$bin  = Join-Path $root "$BuildDir\$Config"
if (-not (Test-Path (Join-Path $bin 'tasysole.exe'))) { throw "tasysole.exe not found in $bin - build first." }

$cart = Join-Path $root $CartridgeDir
if (-not (Test-Path (Join-Path $cart 'main.tsrc'))) { throw "main.tsrc not found in $cart - check -CartridgeDir." }

if (Test-Path $OutDir) { Remove-Item $OutDir -Recurse -Force }
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null

Copy-Item (Join-Path $bin 'tasysole.exe')            $OutDir
# Картридж: main.tsrc + PNG в корне каталога + atlases/levels/logic, если есть.
Copy-Item (Join-Path $cart 'main.tsrc')              $OutDir
Get-ChildItem $cart -Filter *.png -File | ForEach-Object { Copy-Item $_.FullName $OutDir }
foreach ($sub in @('atlases', 'levels', 'logic')) {
    $dir = Join-Path $cart $sub
    if (Test-Path $dir) { Copy-Item $dir (Join-Path $OutDir $sub) -Recurse }
}
Copy-Item (Join-Path $bin 'SDL2.dll')  $OutDir -ErrorAction Stop

# No runtime DLLs needed: exe links CRT statically; SDL2.dll imports only system Windows DLLs.

$zip = Join-Path $root 'dist\tasysole-win.zip'
if (Test-Path $zip) { Remove-Item $zip -Force }
Compress-Archive -Path (Join-Path $OutDir '*') -DestinationPath $zip -Force
Write-Host "Dist: $zip"
Get-ChildItem $OutDir | Select-Object Name, Length | Format-Table -AutoSize
