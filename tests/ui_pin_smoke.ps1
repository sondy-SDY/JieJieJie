param(
    [string]$OutputPath = (Join-Path $env:TEMP "jiejiejie-pin-smoke.png")
)

$ErrorActionPreference = "Stop"
$ProductName = "$([char]0x6377)$([char]0x622A)$([char]0x6840)"
Add-Type -AssemblyName System.Drawing
Add-Type -AssemblyName System.Windows.Forms
Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
using System.Text;
public static class JieJieJiePinSmoke {
    [StructLayout(LayoutKind.Sequential)]
    public struct Rect { public int left; public int top; public int right; public int bottom; }
    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    public static extern IntPtr FindWindow(string className, string windowName);
    [DllImport("user32.dll")]
    public static extern bool PostMessage(IntPtr window, uint message, uint wParam, IntPtr lParam);
    [DllImport("user32.dll")]
    public static extern bool GetWindowRect(IntPtr window, out Rect rect);
    public delegate bool EnumWindowProc(IntPtr window, IntPtr value);
    [DllImport("user32.dll")]
    public static extern uint GetWindowThreadProcessId(IntPtr window, out uint processId);
    [DllImport("user32.dll")]
    public static extern bool EnumThreadWindows(uint threadId, EnumWindowProc callback, IntPtr value);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    public static extern int GetClassName(IntPtr window, StringBuilder name, int size);
    [DllImport("user32.dll")]
    public static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")]
    public static extern void mouse_event(uint flags, uint dx, uint dy, uint data, UIntPtr extraInfo);
    [DllImport("user32.dll")]
    public static extern bool SetProcessDpiAwarenessContext(IntPtr value);
    public static IntPtr FindThreadWindow(IntPtr sibling, string className) {
        uint processId;
        uint threadId = GetWindowThreadProcessId(sibling, out processId);
        IntPtr found = IntPtr.Zero;
        EnumThreadWindows(threadId, delegate(IntPtr window, IntPtr value) {
            StringBuilder name = new StringBuilder(256);
            GetClassName(window, name, name.Capacity);
            if (name.ToString() == className) { found = window; return false; }
            return true;
        }, IntPtr.Zero);
        return found;
    }
}
'@

[void][JieJieJiePinSmoke]::SetProcessDpiAwarenessContext([IntPtr](-4))
if (-not (Get-Process $ProductName -ErrorAction SilentlyContinue)) {
    throw "捷截桀 must be running before this interactive smoke test."
}
$main = [JieJieJiePinSmoke]::FindWindow("FeatherShot.MessageWindow", $ProductName)
if ($main -eq [IntPtr]::Zero) { throw "Main message window was not found." }

# Close an earlier pin so FindWindow resolves the pin created by this test.
while (($oldPin = [JieJieJiePinSmoke]::FindThreadWindow($main, "FeatherShot.PinWindow")) -ne [IntPtr]::Zero) {
    [void][JieJieJiePinSmoke]::PostMessage($oldPin, 0x0010, 0, [IntPtr]::Zero)
    Start-Sleep -Milliseconds 80
}

$left = 200
$top = 180
$sourceWidth = 400
$sourceHeight = 240
$pattern = [System.Drawing.Bitmap]::new($sourceWidth, $sourceHeight)
$patternGraphics = [System.Drawing.Graphics]::FromImage($pattern)
$patternGraphics.Clear([System.Drawing.Color]::FromArgb(228, 52, 63))
$patternGraphics.FillRectangle([System.Drawing.Brushes]::RoyalBlue,
    [int]($sourceWidth / 2), 0, [int]($sourceWidth / 2), $sourceHeight)
$patternGraphics.Dispose()
$fixture = [System.Windows.Forms.Form]::new()
$fixture.FormBorderStyle = [System.Windows.Forms.FormBorderStyle]::None
$fixture.StartPosition = [System.Windows.Forms.FormStartPosition]::Manual
$fixture.Location = [System.Drawing.Point]::new($left, $top)
$fixture.ClientSize = [System.Drawing.Size]::new($sourceWidth, $sourceHeight)
$fixture.BackgroundImage = $pattern
$fixture.ShowInTaskbar = $false
$fixture.TopMost = $false
$fixture.Show()
[System.Windows.Forms.Application]::DoEvents()
Start-Sleep -Milliseconds 200

# WM_APP + 2, CaptureMode::Pin = 3.
[void][JieJieJiePinSmoke]::PostMessage($main, 0x8002, 3, [IntPtr]::Zero)
Start-Sleep -Milliseconds 1800
$overlay = [JieJieJiePinSmoke]::FindWindow("FeatherShot.CaptureOverlay", $ProductName)
if ($overlay -eq [IntPtr]::Zero) { throw "Pin capture overlay was not shown." }
# Pin is the fifth visible mode. Set it explicitly so this test remains valid
# even when invoked against an older installed build whose enum order differs.
[void][JieJieJiePinSmoke]::PostMessage($overlay, 0x0100, 0x35, [IntPtr]::Zero)
Start-Sleep -Milliseconds 80

$virtual = [System.Windows.Forms.SystemInformation]::VirtualScreen
$startX = $left - $virtual.Left
$startY = $top - $virtual.Top
$endX = $left + $sourceWidth - $virtual.Left
$endY = $top + $sourceHeight - $virtual.Top
$startParam = [IntPtr](($startY -shl 16) -bor ($startX -band 0xffff))
$endParam = [IntPtr](($endY -shl 16) -bor ($endX -band 0xffff))
[void][JieJieJiePinSmoke]::PostMessage($overlay, 0x0201, 1, $startParam)
[void][JieJieJiePinSmoke]::PostMessage($overlay, 0x0200, 1, $endParam)
Start-Sleep -Milliseconds 100
[void][JieJieJiePinSmoke]::PostMessage($overlay, 0x0202, 0, $endParam)
Start-Sleep -Milliseconds 450

$pin = [JieJieJiePinSmoke]::FindThreadWindow($main, "FeatherShot.PinWindow")
if ($pin -eq [IntPtr]::Zero) {
    $overlayAfter = [JieJieJiePinSmoke]::FindWindow("FeatherShot.CaptureOverlay", $ProductName)
    $previewAfter = [JieJieJiePinSmoke]::FindWindow("FeatherShot.CapturePreview", $ProductName)
    throw "Pin window was not created. overlay=$overlayAfter preview=$previewAfter"
}
$pinRect = [JieJieJiePinSmoke+Rect]::new()
[void][JieJieJiePinSmoke]::GetWindowRect($pin, [ref]$pinRect)
if ([Math]::Abs($pinRect.left - $left) -gt 1 -or [Math]::Abs($pinRect.top - $top) -gt 1) {
    throw "Pin did not open at the selected origin. Expected $left,$top; got $($pinRect.left),$($pinRect.top)."
}

# One wheel-up enlarges the pin. The red/blue boundary must also move to the
# new centre; stale copied client pixels leave it at the old 200 px boundary.
[void][JieJieJiePinSmoke]::PostMessage($pin, 0x020A, 0x00780000, [IntPtr]::Zero)
Start-Sleep -Milliseconds 300
[void][JieJieJiePinSmoke]::GetWindowRect($pin, [ref]$pinRect)
$pinWidth = $pinRect.right - $pinRect.left
$pinHeight = $pinRect.bottom - $pinRect.top
$capture = [System.Drawing.Bitmap]::new($pinWidth, $pinHeight)
$captureGraphics = [System.Drawing.Graphics]::FromImage($capture)
$captureGraphics.CopyFromScreen($pinRect.left, $pinRect.top, 0, 0,
    [System.Drawing.Size]::new($pinWidth, $pinHeight))
$captureGraphics.Dispose()
$capture.Save($OutputPath, [System.Drawing.Imaging.ImageFormat]::Png)

$scanY = [Math]::Max(3, [int]($pinHeight / 4))
$boundary = -1
foreach ($x in 4..($pinWidth - 5)) {
    $pixel = $capture.GetPixel($x, $scanY)
    if ($pixel.B -gt $pixel.R) { $boundary = $x; break }
}
$capture.Dispose()
$expectedBoundary = [int]($pinWidth / 2)
if ($boundary -lt 0 -or [Math]::Abs($boundary - $expectedBoundary) -gt 5) {
    throw "Pin resize reused stale pixels. Expected boundary near $expectedBoundary; got $boundary."
}

[void][JieJieJiePinSmoke]::PostMessage($pin, 0x0010, 0, [IntPtr]::Zero)
$fixture.Close()
$fixture.Dispose()
$pattern.Dispose()
Write-Output "Pin smoke test passed. Rect: $($pinRect.left),$($pinRect.top),$($pinRect.right),$($pinRect.bottom). Capture: $OutputPath"
