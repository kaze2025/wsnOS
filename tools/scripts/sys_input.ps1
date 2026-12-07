# 不用鼠标驱动系统框架模拟器：直接向它的窗口投递点击和滑动，
# 并可选择保存截图。
#
#   powershell -ExecutionPolicy Bypass -File tools\scripts\sys_input.ps1 -Crown
#   powershell -ExecutionPolicy Bypass -File tools\scripts\sys_input.ps1 -Action swipe -X0 340 -Y0 233 -X1 130 -Y1 233
#   powershell -ExecutionPolicy Bypass -File tools\scripts\sys_input.ps1 -Action hold -X 233 -Y 233   # 主界面选择器
#   powershell -ExecutionPolicy Bypass -File tools\scripts\sys_input.ps1 -Screenshot shot.png
#
# 坐标是 466x466 圆形手表面板的应用程序像素（0..465，0..465；面板中心为
# 233,233）。消息是投递（post）而不是注入（inject）的，所以窗口不必在最上层。
# 本框架未声明 DPI 感知；系统会缩放投递的坐标，因此这里预先乘以
# 96 / 窗口 DPI。
param(
    [string]$TitleMatch = "wsnOS",
    [ValidateSet("click", "swipe", "hold")][string]$Action = "click",
    [int]$X = 233,
    [int]$Y = 233,
    [int]$X0 = 340,
    [int]$Y0 = 233,
    [int]$X1 = 130,
    [int]$Y1 = 233,
    [int]$Steps = 10,
    [int]$HoldMs = 900,
    [switch]$Crown,
    [string]$Screenshot = ""
)

Add-Type -AssemblyName System.Drawing

$sig = @"
using System;
using System.Runtime.InteropServices;
public class WatchInput {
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
        Where-Object { $_.MainWindowTitle -like "*$TitleMatch*" } |
        Select-Object -First 1
if (-not $proc) { Write-Output "WINDOW_NOT_FOUND"; exit 1 }

$hwnd = $proc.MainWindowHandle
[void][WatchInput]::ShowWindow($hwnd, 9)          # SW_RESTORE
[void][WatchInput]::SetForegroundWindow($hwnd)
Start-Sleep -Milliseconds 300

$dpi = [WatchInput]::GetDpiForWindow($hwnd)
if ($dpi -le 0) { $dpi = 96 }

function ToClient([int]$v) { return [int][Math]::Round($v * 96.0 / $dpi) }
function MakeLP([int]$px, [int]$py) {
    return [IntPtr](($py -shl 16) -bor ($px -band 0xFFFF))
}

if ($Crown) { $Action = "click"; $X = 233; $Y = 350 }   # 主界面上的“应用”按钮

if ($Action -eq "click") {
    $px = ToClient $X
    $py = ToClient $Y
    Write-Output ("click " + $X + "," + $Y + " dpi=" + $dpi)
    [void][WatchInput]::PostMessage($hwnd, 0x0200, [IntPtr]::Zero, (MakeLP $px $py))
    Start-Sleep -Milliseconds 80
    [void][WatchInput]::PostMessage($hwnd, 0x0201, [IntPtr]1, (MakeLP $px $py))
    Start-Sleep -Milliseconds 120
    [void][WatchInput]::PostMessage($hwnd, 0x0202, [IntPtr]::Zero, (MakeLP $px $py))
}
elseif ($Action -eq "hold") {
    $px = ToClient $X
    $py = ToClient $Y
    Write-Output ("hold " + $X + "," + $Y + " for " + $HoldMs + " ms dpi=" + $dpi)
    [void][WatchInput]::PostMessage($hwnd, 0x0200, [IntPtr]::Zero, (MakeLP $px $py))
    Start-Sleep -Milliseconds 80
    [void][WatchInput]::PostMessage($hwnd, 0x0201, [IntPtr]1, (MakeLP $px $py))
    Start-Sleep -Milliseconds $HoldMs
    [void][WatchInput]::PostMessage($hwnd, 0x0202, [IntPtr]::Zero, (MakeLP $px $py))
}
else {
    $px0 = ToClient $X0
    $py0 = ToClient $Y0
    $px1 = ToClient $X1
    $py1 = ToClient $Y1
    Write-Output ("swipe " + $X0 + "," + $Y0 + " -> " + $X1 + "," + $Y1 + " dpi=" + $dpi)
    [void][WatchInput]::PostMessage($hwnd, 0x0200, [IntPtr]::Zero, (MakeLP $px0 $py0))
    Start-Sleep -Milliseconds 80
    [void][WatchInput]::PostMessage($hwnd, 0x0201, [IntPtr]1, (MakeLP $px0 $py0))
    Start-Sleep -Milliseconds 80
    for ($i = 1; $i -le $Steps; $i++) {
        $px = $px0 + [int](($px1 - $px0) * $i / $Steps)
        $py = $py0 + [int](($py1 - $py0) * $i / $Steps)
        [void][WatchInput]::PostMessage($hwnd, 0x0200, [IntPtr]1, (MakeLP $px $py))
        Start-Sleep -Milliseconds 30
    }
    Start-Sleep -Milliseconds 60
    [void][WatchInput]::PostMessage($hwnd, 0x0202, [IntPtr]::Zero, (MakeLP $px1 $py1))
}

Start-Sleep -Milliseconds 700

if ($Screenshot -ne "") {
    [void][WatchInput]::SetProcessDPIAware()
    $r = New-Object WatchInput+RECT
    [void][WatchInput]::GetWindowRect($hwnd, [ref]$r)
    $w = $r.Right - $r.Left
    $h = $r.Bottom - $r.Top
    $bmp = New-Object System.Drawing.Bitmap($w, $h)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $hdc = $g.GetHdc()
    [void][WatchInput]::PrintWindow($hwnd, $hdc, 2)
    $g.ReleaseHdc($hdc)
    $g.Dispose()
    $bmp.Save($Screenshot, [System.Drawing.Imaging.ImageFormat]::Png)
    $bmp.Dispose()
    Write-Output ("SAVED " + $Screenshot)
}
