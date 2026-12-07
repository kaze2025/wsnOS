# 按下、保持按键拖动、在拖动途中截一张图，然后松开。
# 这就是检查“跟手”行为的方式：截图必须显示页面 / 面板正处于中途。
#
#   powershell -ExecutionPolicy Bypass -File tools\scripts\sys_dragshot.ps1 `
#       -X0 340 -Y0 233 -X1 130 -Y1 233 -Screenshot mid.png [-Release]
#
# 坐标是 466x466 圆形面板的应用程序像素；DPI 处理见 sys_input.ps1。
param(
    [int]$X0 = 340,
    [int]$Y0 = 233,
    [int]$X1 = 130,
    [int]$Y1 = 233,
    [int]$Steps = 10,
    [int]$StepMs = 30,
    [int]$SettleMs = 250,
    [switch]$Release,
    [string]$Screenshot = ""
)

Add-Type -AssemblyName System.Drawing

$sig = @"
using System;
using System.Runtime.InteropServices;
public class WatchDrag {
    [StructLayout(LayoutKind.Sequential)]
    public struct RECT { public int Left, Top, Right, Bottom; }
    [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr hWnd, uint msg, IntPtr wParam, IntPtr lParam);
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr hWnd, out RECT r);
    [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr hWnd, IntPtr hdc, uint flags);
    [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr hWnd, int cmd);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr hWnd);
    [DllImport("user32.dll")] public static extern uint GetDpiForWindow(IntPtr hWnd);
    [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
}
"@
Add-Type -TypeDefinition $sig

$proc = Get-Process wsnOS -ErrorAction SilentlyContinue |
        Where-Object { $_.MainWindowTitle -like "*wsnOS*" } |
        Select-Object -First 1
if (-not $proc) { Write-Output "WINDOW_NOT_FOUND"; exit 1 }

$hwnd = $proc.MainWindowHandle
[void][WatchDrag]::ShowWindow($hwnd, 9)
[void][WatchDrag]::SetForegroundWindow($hwnd)
Start-Sleep -Milliseconds 300

$dpi = [WatchDrag]::GetDpiForWindow($hwnd)
if ($dpi -le 0) { $dpi = 96 }

# 本进程未声明 DPI 感知时，Windows 会按 96/dpi 缩放鼠标消息坐标，
# 所以手表逻辑坐标 X 要按 X * 96 / dpi 投递。
# 拖动中途截图需要 DPI 感知；从那时起同一个值改为按原样投递（见 $aware）。
$script:aware = $false
function ToClient([int]$v) {
    if ($script:aware) { return $v }
    return [int][Math]::Round($v * 96.0 / $dpi)
}
function MakeLP([int]$px, [int]$py) {
    return [IntPtr](($py -shl 16) -bor ($px -band 0xFFFF))
}

$px0 = ToClient $X0
$py0 = ToClient $Y0
$px1 = ToClient $X1
$py1 = ToClient $Y1

Write-Output ("drag " + $X0 + "," + $Y0 + " -> " + $X1 + "," + $Y1 + " dpi=" + $dpi)
[void][WatchDrag]::PostMessage($hwnd, 0x0200, [IntPtr]::Zero, (MakeLP $px0 $py0))
Start-Sleep -Milliseconds 80
[void][WatchDrag]::PostMessage($hwnd, 0x0201, [IntPtr]1, (MakeLP $px0 $py0))
Start-Sleep -Milliseconds 80
for ($i = 1; $i -le $Steps; $i++) {
    $px = $px0 + [int](($px1 - $px0) * $i / $Steps)
    $py = $py0 + [int](($py1 - $py0) * $i / $Steps)
    [void][WatchDrag]::PostMessage($hwnd, 0x0200, [IntPtr]1, (MakeLP $px $py))
    Start-Sleep -Milliseconds $StepMs
}
Start-Sleep -Milliseconds $SettleMs

if ($Screenshot -ne "") {
    [void][WatchDrag]::SetProcessDPIAware()
    $script:aware = $true
    $r = New-Object WatchDrag+RECT
    [void][WatchDrag]::GetWindowRect($hwnd, [ref]$r)
    $w = $r.Right - $r.Left
    $h = $r.Bottom - $r.Top
    $bmp = New-Object System.Drawing.Bitmap($w, $h)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $hdc = $g.GetHdc()
    [void][WatchDrag]::PrintWindow($hwnd, $hdc, 2)
    $g.ReleaseHdc($hdc)
    $g.Dispose()
    $bmp.Save($Screenshot, [System.Drawing.Imaging.ImageFormat]::Png)
    $bmp.Dispose()
    Write-Output ("SAVED " + $Screenshot)
}

if ($Release) {
    # 截图可能已改变 DPI 感知状态：重新换算一次。
    $rx = ToClient $X1
    $ry = ToClient $Y1
    [void][WatchDrag]::PostMessage($hwnd, 0x0202, [IntPtr]::Zero, (MakeLP $rx $ry))
    Start-Sleep -Milliseconds 700
}
