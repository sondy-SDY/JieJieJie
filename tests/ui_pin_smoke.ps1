param(
    [string]$ScreenshotDir = "",
    [string]$OutputPath = (Join-Path $env:TEMP "jjj-pin-smoke.png"),
    [string]$ExePath = ""
)

$ErrorActionPreference = "Stop"

if (-not [string]::IsNullOrWhiteSpace($ScreenshotDir)) {
    New-Item -ItemType Directory -Force $ScreenshotDir | Out-Null
    if (-not $PSBoundParameters.ContainsKey("OutputPath")) {
        $OutputPath = Join-Path $ScreenshotDir "pin-smoke.png"
    }
}

Add-Type -AssemblyName System.Drawing
Add-Type -AssemblyName System.Windows.Forms
if (-not ("JjjPinSmoke" -as [type])) {
    Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
using System.Text;
public static class JjjPinSmoke {
    [StructLayout(LayoutKind.Sequential)]
    public struct Rect { public int left; public int top; public int right; public int bottom; }
    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    public static extern IntPtr FindWindow(string className, string windowName);
    public static IntPtr FindByClass(string className) { return FindWindow(className, null); }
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
}

[void][JjjPinSmoke]::SetProcessDpiAwarenessContext([IntPtr](-4))

function Wait-ForClass([string]$ClassName, [int]$TimeoutMs = 3000) {
    $sw = [Diagnostics.Stopwatch]::StartNew()
    while ($sw.ElapsedMilliseconds -lt $TimeoutMs) {
        $hwnd = [JjjPinSmoke]::FindByClass($ClassName)
        if ($hwnd -ne [IntPtr]::Zero) { return $hwnd }
        Start-Sleep -Milliseconds 30
    }
    return [IntPtr]::Zero
}

$launchedProc = $null
$left = 200
$top = 180
$sourceWidth = 400
$sourceHeight = 240
$pattern = $null
$fixture = $null
$pin = [IntPtr]::Zero

try {
    if (-not (Get-Process -Name "JJJ" -ErrorAction SilentlyContinue)) {
        if (-not [string]::IsNullOrWhiteSpace($ExePath) -and (Test-Path $ExePath)) {
            $launchedProc = Start-Process -FilePath $ExePath -ArgumentList "--background" -PassThru
            if ((Wait-ForClass "FeatherShot.MessageWindow" 5000) -eq [IntPtr]::Zero) {
                throw "Launched JJJ.exe did not create FeatherShot.MessageWindow."
            }
            Start-Sleep -Milliseconds 300
        } else {
            throw "JJJ.exe must be running before this interactive smoke test (or pass -ExePath)."
        }
    }

    $main = Wait-ForClass "FeatherShot.MessageWindow" 2000
    if ($main -eq [IntPtr]::Zero) { throw "Main message window was not found." }

    # Close earlier pins so FindThreadWindow resolves the pin created by this test.
    while (($oldPin = [JjjPinSmoke]::FindThreadWindow($main, "FeatherShot.PinWindow")) -ne [IntPtr]::Zero) {
        [void][JjjPinSmoke]::PostMessage($oldPin, 0x0010, 0, [IntPtr]::Zero)
        Start-Sleep -Milliseconds 80
    }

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
    [void][JjjPinSmoke]::PostMessage($main, 0x8002, 3, [IntPtr]::Zero)
    $overlay = Wait-ForClass "FeatherShot.CaptureOverlay" 3000
    if ($overlay -eq [IntPtr]::Zero) { throw "Pin capture overlay was not shown." }
    Start-Sleep -Milliseconds 150

    # Pin is mode 5 ('5' = 0x35) in the 8-mode floating bar.
    [void][JjjPinSmoke]::PostMessage($overlay, 0x0100, 0x35, [IntPtr]::Zero)
    Start-Sleep -Milliseconds 80

    $virtual = [System.Windows.Forms.SystemInformation]::VirtualScreen
    $startX = $left - $virtual.Left
    $startY = $top - $virtual.Top
    $endX = $left + $sourceWidth - $virtual.Left
    $endY = $top + $sourceHeight - $virtual.Top
    $startParam = [IntPtr](($startY -shl 16) -bor ($startX -band 0xffff))
    $endParam = [IntPtr](($endY -shl 16) -bor ($endX -band 0xffff))
    [void][JjjPinSmoke]::PostMessage($overlay, 0x0201, 1, $startParam)
    [void][JjjPinSmoke]::PostMessage($overlay, 0x0200, 1, $endParam)
    Start-Sleep -Milliseconds 100
    [void][JjjPinSmoke]::PostMessage($overlay, 0x0202, 0, $endParam)

    $sw = [Diagnostics.Stopwatch]::StartNew()
    while ($sw.ElapsedMilliseconds -lt 2500 -and $pin -eq [IntPtr]::Zero) {
        Start-Sleep -Milliseconds 50
        $pin = [JjjPinSmoke]::FindThreadWindow($main, "FeatherShot.PinWindow")
    }
    if ($pin -eq [IntPtr]::Zero) {
        $overlayAfter = [JjjPinSmoke]::FindByClass("FeatherShot.CaptureOverlay")
        $previewAfter = [JjjPinSmoke]::FindByClass("FeatherShot.CapturePreview")
        throw "Pin window was not created. overlay=$overlayAfter preview=$previewAfter"
    }

    $pinRect = [JjjPinSmoke+Rect]::new()
    [void][JjjPinSmoke]::GetWindowRect($pin, [ref]$pinRect)
    # PinWindow v2 expands by +2px (1px outer rim on each side) for pixel-exact 1:1 image display.
    if ([Math]::Abs($pinRect.left - $left) -gt 2 -or [Math]::Abs($pinRect.top - $top) -gt 2) {
        throw "Pin did not open at the selected origin. Expected ~$left,$top; got $($pinRect.left),$($pinRect.top)."
    }

    # One wheel-up enlarges the pin; verify the red/blue boundary tracks the resized center.
    [void][JjjPinSmoke]::PostMessage($pin, 0x020A, 0x00780000, [IntPtr]::Zero)
    Start-Sleep -Milliseconds 300
    [void][JjjPinSmoke]::GetWindowRect($pin, [ref]$pinRect)
    $pinWidth = $pinRect.right - $pinRect.left
    $pinHeight = $pinRect.bottom - $pinRect.top

    $outDir = Split-Path -Parent $OutputPath
    if (-not [string]::IsNullOrWhiteSpace($outDir)) {
        New-Item -ItemType Directory -Force $outDir | Out-Null
    }
    $capture = [System.Drawing.Bitmap]::new($pinWidth, $pinHeight)
    $captureGraphics = [System.Drawing.Graphics]::FromImage($capture)
    try {
        $captureGraphics.CopyFromScreen($pinRect.left, $pinRect.top, 0, 0,
            [System.Drawing.Size]::new($pinWidth, $pinHeight))
        $capture.Save($OutputPath, [System.Drawing.Imaging.ImageFormat]::Png)

        $scanY = [Math]::Max(4, [int]($pinHeight / 4))
        $boundary = -1
        foreach ($x in 4..($pinWidth - 5)) {
            $pixel = $capture.GetPixel($x, $scanY)
            if ($pixel.B -gt $pixel.R) { $boundary = $x; break }
        }
        $expectedBoundary = [int]($pinWidth / 2)
        if ($boundary -lt 0 -or [Math]::Abs($boundary - $expectedBoundary) -gt 6) {
            throw "Pin resize reused stale pixels. Expected boundary near $expectedBoundary; got $boundary."
        }
    } finally {
        $captureGraphics.Dispose()
        $capture.Dispose()
    }

    Write-Output "Pin smoke test passed. Rect: $($pinRect.left),$($pinRect.top),$($pinRect.right),$($pinRect.bottom). Capture: $OutputPath"
} finally {
    if ($pin -ne [IntPtr]::Zero) {
        [void][JjjPinSmoke]::PostMessage($pin, 0x0010, 0, [IntPtr]::Zero)
    }
    $ov = [JjjPinSmoke]::FindByClass("FeatherShot.CaptureOverlay")
    if ($ov -ne [IntPtr]::Zero) {
        [void][JjjPinSmoke]::PostMessage($ov, 0x0100, 0x1B, [IntPtr]::Zero)
    }
    if ($null -ne $fixture) {
        $fixture.Close()
        $fixture.Dispose()
    }
    if ($null -ne $pattern) {
        $pattern.Dispose()
    }
    if ($null -ne $launchedProc -and -not $launchedProc.HasExited) {
        $mainWin = [JjjPinSmoke]::FindByClass("FeatherShot.MessageWindow")
        if ($mainWin -ne [IntPtr]::Zero) {
            [void][JjjPinSmoke]::PostMessage($mainWin, 0x0010, 0, [IntPtr]::Zero)
            $launchedProc.WaitForExit(3000) | Out-Null
        }
        if (-not $launchedProc.HasExited) {
            $launchedProc | Stop-Process -Force -ErrorAction SilentlyContinue
        }
    }
}
