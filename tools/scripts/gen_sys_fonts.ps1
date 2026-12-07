<#
.SYNOPSIS
    重新生成 sys_framework 使用的中日韩（CJK）子集字体。

.DESCRIPTION
    LVGL 只自带拉丁字库，所以系统框架携带两个生成的子集字体
    （lv_font_sys_16 / lv_font_sys_22），用 lv_font_conv 从
    Noto Sans SC（SIL OFL 1.1）构建。

    字形集合从以下文件中的所有非 ASCII 字符收集：

        sys_framework/*.c, sys_framework/*.h
        app/watch/*.c, app/watch/*.h   （内置 C 主界面在手表产品里）
        fs_win32/watch/apps/**.js      （每个小程序一个文件夹）
        fs_win32/watch/faces/**.js     （每个 JS 主界面一个文件夹）

    因此新增中文字符串后只需重跑本脚本
    （npx 会按需获取 lv_font_conv；生成的 .c 文件属于源码树，
    所以构建项目不需要 node）。

.EXAMPLE
    powershell -NoProfile -ExecutionPolicy Bypass -File tools\scripts\gen_sys_fonts.ps1
#>
[CmdletBinding()]
param(
    [string]$ProjectRoot = '',
    [string]$SourceFont  = 'C:\Windows\Fonts\Noto Sans SC (TrueType).otf'
)

$ErrorActionPreference = 'Stop'

if ([string]::IsNullOrEmpty($ProjectRoot)) {
    $ProjectRoot = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
}

$sysDir   = Join-Path $ProjectRoot 'sys_framework'
$watchDir = Join-Path $ProjectRoot 'app\watch'
$appsDir  = Join-Path $ProjectRoot 'fs_win32\watch\apps'
$facesDir = Join-Path $ProjectRoot 'fs_win32\watch\faces'
$outDir   = Join-Path $sysDir 'fonts'

if (-not (Test-Path $SourceFont)) {
    throw "Source font not found: $SourceFont"
}

$files = @()
$files += Get-ChildItem -Path $sysDir -Recurse -Include *.c, *.h -File
if (Test-Path $watchDir) {
    $files += Get-ChildItem -Path $watchDir -Recurse -Include *.c, *.h -File
}
if (Test-Path $appsDir) {
    $files += Get-ChildItem -Path $appsDir -Filter *.js -File -Recurse
}
if (Test-Path $facesDir) {
    $files += Get-ChildItem -Path $facesDir -Filter *.js -File -Recurse
}

$text = New-Object System.Text.StringBuilder
foreach ($f in $files) {
    [void]$text.Append([System.IO.File]::ReadAllText($f.FullName,
                       [System.Text.Encoding]::UTF8))
}

# 大于 Latin-1 的字符都是 CJK / 符号；0x80..0x9F 是控制码。
$chars = $text.ToString().ToCharArray() |
            Where-Object { [int]$_ -ge 0xA0 } |
            Sort-Object -Unique
$symbols = -join $chars

if ($symbols.Length -eq 0) {
    throw "No non-ASCII characters found under $sysDir - nothing to generate"
}

if (-not (Test-Path $outDir)) {
    New-Item -ItemType Directory -Path $outDir | Out-Null
}

foreach ($size in @(16, 22)) {
    $name = "lv_font_sys_$size"
    $out  = Join-Path $outDir "$name.c"

    Write-Host "Generating $name ($($symbols.Length) glyphs) ..."
    & npx --yes lv_font_conv `
        --font $SourceFont `
        --size $size `
        --bpp 4 `
        --format lvgl `
        --no-compress `
        -r 0x20-0x7F `
        --symbols $symbols `
        --lv-font-name $name `
        -o $out

    if ($LASTEXITCODE -ne 0) {
        throw "lv_font_conv failed for $name"
    }
}

Write-Host "Done: $outDir"
