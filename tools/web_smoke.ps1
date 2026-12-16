# Web smoke-тест (шаг 5c-8, не ctest): поднимает статический сервер на
# build-web (отдельный дочерний powershell-процесс с синхронным циклом
# GetContext — BeginGetContext в этой среде не работает: соединения
# отклоняются и процесс умирает), открывает index.html?autostart=1 в
# headless Edge (headless не умеет кликать оверлей "Клик — играть",
# autostart его пропускает), снимает скриншот и проверяет:
#   1) в консоли страницы нет ошибок;
#   2) canvas не весь чёрный — первый кадр (меню скрипта) отрисован.
#
# Запуск (pwsh/powershell, workspace-write FullLanguage — нужен
# [System.Net.HttpListener] и Start-Process):
#   pwsh tools/web_smoke.ps1 [-BuildDir build-web] [-Port 8787]
param(
    [string]$BuildDir = "build-web",
    [int]$Port = 8787
)

$ErrorActionPreference = "Stop"

# --- 0. Артефакты -----------------------------------------------------------
$root = Resolve-Path $BuildDir
foreach ($f in @("index.html", "index.js", "index.wasm")) {
    if (-not (Test-Path (Join-Path $root $f))) {
        Write-Host "FAIL: нет артефакта $f в $root"
        exit 1
    }
}
$rootFull = (Resolve-Path $root).Path

# --- 1. Статический сервер в дочернем процессе ------------------------------
# Скрипт сервера — только ASCII (без BOM-проблем), синхронный GetContext.
$srvScript = Join-Path $rootFull "_smoke_server.ps1"
# Content-Type обязателен: без него браузер отдаёт index.html как
# text/plain и скрипты не исполняются.
$code = @"
`$mime = @{ ".html"="text/html; charset=utf-8"; ".js"="application/javascript"; ".wasm"="application/wasm"; ".data"="application/octet-stream" }
`$listener = [System.Net.HttpListener]::new()
`$listener.Prefixes.Add("http://127.0.0.1:$Port/")
`$listener.Start()
while (`$listener.IsListening) {
    `$ctx = `$listener.GetContext()
    try {
        `$rel = `$ctx.Request.Url.AbsolutePath.TrimStart('/')
        if (`$rel -eq "") { `$rel = "index.html" }
        `$file = Join-Path "$rootFull" (`$rel -replace '/', '\')
        if (Test-Path `$file -PathType Leaf) {
            `$bytes = [System.IO.File]::ReadAllBytes(`$file)
            `$ext = [System.IO.Path]::GetExtension(`$file)
            if (`$mime.ContainsKey(`$ext)) { `$ctx.Response.ContentType = `$mime[`$ext] }
            `$ctx.Response.OutputStream.Write(`$bytes, 0, `$bytes.Length)
        } else {
            `$ctx.Response.StatusCode = 404
        }
    } finally {
        `$ctx.Response.Close()
    }
}
"@
[System.IO.File]::WriteAllText($srvScript, $code, [System.Text.Encoding]::ASCII)

$proc = Start-Process powershell -ArgumentList @("-NoProfile", "-File", $srvScript) -PassThru

# Ждём, пока порт отвечает (реальный HTTP-запрос).
$up = $false
for ($i = 0; $i -lt 50; $i++) {
    Start-Sleep -Milliseconds 200
    try {
        $r = Invoke-WebRequest "http://127.0.0.1:$Port/index.html" -UseBasicParsing -TimeoutSec 5
        if ($r.StatusCode -eq 200) { $up = $true; break }
    } catch {}
}
if (-not $up) {
    Write-Host "FAIL: сервер не поднялся (порт $Port занят?)"
    Stop-Process -Id $proc.Id -Force -ErrorAction SilentlyContinue
    exit 1
}

# --- 2. Headless Edge --------------------------------------------------------
$edge = $null
foreach ($p in @(
    "C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe",
    "C:\Program Files\Microsoft\Edge\Application\msedge.exe"
)) {
    if (Test-Path $p) { $edge = $p; break }
}
if (-not $edge) {
    Write-Host "FAIL: msedge.exe не найден"
    Stop-Process -Id $proc.Id -Force -ErrorAction SilentlyContinue
    exit 1
}

# Артефакты в build-директории (у harness'а pwsh свой $env:TEMP на вызов).
$shot = Join-Path $rootFull "tasysole_web_smoke.png"
$logFile = Join-Path $rootFull "tasysole_web_smoke_console.log"
if (Test-Path $shot) { Remove-Item $shot }
if (Test-Path $logFile) { Remove-Item $logFile }

# SwiftShader — программный рендер в headless; virtual-time-budget
# докручивает rAF-цикл и preload. ?autostart=1 — без оверлея.
# stderr ловим через pipe (прямой `2> $file` в этой среде не работает);
# при 2>&1 строки stderr приходят как ErrorRecord, поэтому временно
# ErrorActionPreference=Continue.
$ErrorActionPreference = "Continue"
& $edge `
    --headless=new `
    --disable-background-networking `
    --enable-unsafe-swiftshader `
    --window-size=800,600 `
    --virtual-time-budget=30000 `
    --enable-logging=stderr `
    --v=0 `
    --screenshot=$shot `
    "http://127.0.0.1:$Port/index.html?autostart=1" 2>&1 | Out-File $logFile -Encoding utf8
$ErrorActionPreference = "Stop"

# --- 3. Проверки -------------------------------------------------------------
$fail = $false

# 3a. Консоль: нет ошибок.
$console = @()
if (Test-Path $logFile) {
    $console = Get-Content $logFile -Encoding utf8
}
$badLines = $console | Where-Object {
    $_ -match "Uncaught|CONSOLE\] ERROR|WebGL context|FAILED|abort\(|RuntimeError"
}
if ($badLines) {
    Write-Host "FAIL: ошибки в консоли:"
    $badLines | ForEach-Object { Write-Host "  $_" }
    $fail = $true
}

# 3b. Скриншот: canvas не весь чёрный (меню видно).
# Canvas в окне 800x600: CSS-масштаб до 768px шириной, прямоугольник
# x=16..784, y=60..540.
if (-not (Test-Path $shot)) {
    Write-Host "FAIL: скриншот не создан"
    $fail = $true
} else {
    Add-Type -AssemblyName System.Drawing
    $bmp = [System.Drawing.Bitmap]::FromFile($shot)
    $nonBlack = 0; $total = 0
    for ($y = 60; $y -lt 540; $y += 4) {
        for ($x = 16; $x -lt 784; $x += 4) {
            $px = $bmp.GetPixel($x, $y)
            $total++
            if ($px.R -gt 8 -or $px.G -gt 8 -or $px.B -gt 8) { $nonBlack++ }
        }
    }
    $bmp.Dispose()
    $pct = [math]::Round(100.0 * $nonBlack / $total, 2)
    Write-Host "Canvas-регион: $nonBlack/$total не-чёрных пикселей ($pct%)"
    if ($pct -lt 1.0) {
        Write-Host "FAIL: canvas выглядит чёрным (меню не отрисовано?)"
        $fail = $true
    }
}

# --- 4. Очистка ---------------------------------------------------------------
Stop-Process -Id $proc.Id -Force -ErrorAction SilentlyContinue
Remove-Item $srvScript -ErrorAction SilentlyContinue

if ($fail) {
    Write-Host "WEB SMOKE: FAIL"
    exit 1
}
Write-Host "WEB SMOKE: PASS"
exit 0
