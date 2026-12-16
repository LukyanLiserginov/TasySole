# Build desktop Windows dist for TasySole.
# Copies exe + cartridge/ + SDL2.dll next to each other into dist\tasysole-win and packs a zip.
param(
    [string]$BuildDir = "build-static",
    [string]$Config   = "Release",
    [string]$OutDir   = "dist\tasysole-win"
)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$bin  = Join-Path $root "$BuildDir\$Config"
if (-not (Test-Path (Join-Path $bin 'tasysole.exe'))) { throw "tasysole.exe not found in $bin - build first." }

if (Test-Path $OutDir) { Remove-Item $OutDir -Recurse -Force }
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null

Copy-Item (Join-Path $bin 'tasysole.exe')            $OutDir
# Единый картридж из cartridge/ (main.tsrc + atlases/ + levels/ + logic/).
Copy-Item (Join-Path $root 'cartridge\main.tsrc')     $OutDir
Copy-Item (Join-Path $root 'cartridge\atlases')       (Join-Path $OutDir 'atlases') -Recurse
Copy-Item (Join-Path $root 'cartridge\levels')        (Join-Path $OutDir 'levels')  -Recurse
Copy-Item (Join-Path $root 'cartridge\logic')         (Join-Path $OutDir 'logic')   -Recurse
Copy-Item (Join-Path $bin 'SDL2.dll')  $OutDir -ErrorAction Stop

# No runtime DLLs needed: exe links CRT statically; SDL2.dll imports only system Windows DLLs.

$zip = Join-Path $root 'dist\tasysole-win.zip'
if (Test-Path $zip) { Remove-Item $zip -Force }
Compress-Archive -Path (Join-Path $OutDir '*') -DestinationPath $zip -Force
Write-Host "Dist: $zip"
Get-ChildItem $OutDir | Select-Object Name, Length | Format-Table -AutoSize