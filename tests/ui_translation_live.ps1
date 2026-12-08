param(
    [int]$TimeoutSeconds = 75,
    [string]$ScreenshotDir = "",
    [string]$ExePath = ""
)

$ErrorActionPreference = "Stop"

if (-not [string]::IsNullOrWhiteSpace($ScreenshotDir)) {
    New-Item -ItemType Directory -Force $ScreenshotDir | Out-Null
}

Add-Type -AssemblyName System.Drawing
Add-Type -AssemblyName System.Windows.Forms
if (-not ("JjjTranslationSmoke" -as [type])) {
    Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
using System.Text;
public static class JjjTranslationSmoke {
    [StructLayout(LayoutKind.Sequential)]
    public struct Rect { public int left; public int top; public int right; public int bottom; }
    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    public static extern IntPtr FindWindow(string className, string windowName);
    public static IntPtr FindByClass(string className) { return FindWindow(className, null); }
    [DllImport("user32.dll")]
    public static extern bool PostMessage(IntPtr window, uint message, uint wParam, IntPtr lParam);
    [DllImport("user32.dll")]
    public static extern bool GetWindowRect(IntPtr window, out Rect rect);
    [DllImport("user32.dll")]
    public static extern bool SetProcessDpiAwarenessContext(IntPtr value);
    public delegate bool EnumWindowProc(IntPtr window, IntPtr value);
    [DllImport("user32.dll")]
    public static extern uint GetWindowThreadProcessId(IntPtr window, out uint processId);
    [DllImport("user32.dll")]
    public static extern bool EnumThreadWindows(uint threadId, EnumWindowProc callback, IntPtr value);
    [DllImport("user32.dll")]
    public static extern bool EnumChildWindows(IntPtr parent, EnumWindowProc callback, IntPtr value);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    public static extern int GetClassName(IntPtr window, StringBuilder name, int size);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    public static extern int GetWindowText(IntPtr window, StringBuilder text, int size);

    public static IntPtr FindThreadWindow(IntPtr sibling, string className) {
        uint pid;
        uint tid = GetWindowThreadProcessId(sibling, out pid);
        IntPtr found = IntPtr.Zero;
        EnumThreadWindows(tid, delegate(IntPtr window, IntPtr value) {
            StringBuilder name = new StringBuilder(256);
            GetClassName(window, name, name.Capacity);
            if (name.ToString() == className) { found = window; return false; }
            return true;
        }, IntPtr.Zero);
        return found;
    }

    public static string ReadDialogText(IntPtr dialog) {
        StringBuilder result = new StringBuilder();
        EnumChildWindows(dialog, delegate(IntPtr child, IntPtr value) {
            StringBuilder text = new StringBuilder(2048);
            GetWindowText(child, text, text.Capacity);
            if (text.Length > 0) result.Append(text).Append(" ");
            return true;
        }, IntPtr.Zero);
        return result.ToString().Trim();
    }
}
'@
}

[void][JjjTranslationSmoke]::SetProcessDpiAwarenessContext([IntPtr](-4))

function Pump-Ui([int]$Milliseconds) {
    $timer = [Diagnostics.Stopwatch]::StartNew()
    while ($timer.ElapsedMilliseconds -lt $Milliseconds) {
        [System.Windows.Forms.Application]::DoEvents()
        Start-Sleep -Milliseconds 15
    }
}

function Wait-ForClass([string]$ClassName, [int]$TimeoutMs = 3000) {
    $sw = [Diagnostics.Stopwatch]::StartNew()
    while ($sw.ElapsedMilliseconds -lt $TimeoutMs) {
        [System.Windows.Forms.Application]::DoEvents()
        $hwnd = [JjjTranslationSmoke]::FindByClass($ClassName)
        if ($hwnd -ne [IntPtr]::Zero) { return $hwnd }
        Start-Sleep -Milliseconds 30
    }
    return [IntPtr]::Zero
}

function Mouse-Param([int]$X, [int]$Y) {
    return [IntPtr](($Y -shl 16) -bor ($X -band 0xffff))
}

$launchedProc = $null
$fixture = $null

try {
    if (-not (Get-Process -Name "JJJ" -ErrorAction SilentlyContinue)) {
        if (-not [string]::IsNullOrWhiteSpace($ExePath) -and (Test-Path $ExePath)) {
            $launchedProc = Start-Process -FilePath $ExePath -ArgumentList "--background" -PassThru
            if ((Wait-ForClass "FeatherShot.MessageWindow" 5000) -eq [IntPtr]::Zero) {
                throw "Launched JJJ.exe did not create FeatherShot.MessageWindow."
            }
            Start-Sleep -Milliseconds 300
        } else {
            throw "JJJ.exe must be running before this live translation test (or pass -ExePath)."
        }
    }

    $main = Wait-ForClass "FeatherShot.MessageWindow" 2000
    if ($main -eq [IntPtr]::Zero) { throw "FeatherShot.MessageWindow was not found." }

    while (($oldPin = [JjjTranslationSmoke]::FindThreadWindow($main, "FeatherShot.PinWindow")) -ne [IntPtr]::Zero) {
        [void][JjjTranslationSmoke]::PostMessage($oldPin, 0x0010, 0, [IntPtr]::Zero)
        Pump-Ui 50
    }

    $fixture = [System.Windows.Forms.Form]::new()
    $fixture.Text = "JJJ live translation fixture"
    $fixture.StartPosition = [System.Windows.Forms.FormStartPosition]::Manual
    $fixture.Location = [System.Drawing.Point]::new(260, 240)
    $fixture.ClientSize = [System.Drawing.Size]::new(520, 180)
    $fixture.BackColor = [System.Drawing.Color]::White
    $label = [System.Windows.Forms.Label]::new()
    $label.Text = "Hello world`r`nThis is a translation test."
    $label.Font = [System.Drawing.Font]::new("Segoe UI", 26, [System.Drawing.FontStyle]::Bold)
    $label.ForeColor = [System.Drawing.Color]::Black
    $label.BackColor = [System.Drawing.Color]::White
    $label.Dock = [System.Windows.Forms.DockStyle]::Fill
    $label.TextAlign = [System.Drawing.ContentAlignment]::MiddleCenter
    $fixture.Controls.Add($label)

    $fixture.Show()
    $fixture.Activate()
    Pump-Ui 300
    $fixtureRect = [JjjTranslationSmoke+Rect]::new()
    [void][JjjTranslationSmoke]::GetWindowRect($fixture.Handle, [ref]$fixtureRect)

    # kApiCaptureMessage = WM_APP + 4; CaptureMode::Translate = 2; temporary = 0x100.
    [void][JjjTranslationSmoke]::PostMessage($main, 0x8004, 0x102, [IntPtr]::Zero)
    $overlay = Wait-ForClass "FeatherShot.CaptureOverlay" 3000
    if ($overlay -eq [IntPtr]::Zero) { throw "Translation capture overlay did not open." }
    Pump-Ui 200

    $overlayRect = [JjjTranslationSmoke+Rect]::new()
    [void][JjjTranslationSmoke]::GetWindowRect($overlay, [ref]$overlayRect)
    $start = Mouse-Param ($fixtureRect.left - $overlayRect.left + 8) ($fixtureRect.top - $overlayRect.top + 34)
    $end = Mouse-Param ($fixtureRect.right - $overlayRect.left - 8) ($fixtureRect.bottom - $overlayRect.top - 8)
    [void][JjjTranslationSmoke]::PostMessage($overlay, 0x0201, 1, $start)
    [void][JjjTranslationSmoke]::PostMessage($overlay, 0x0200, 1, $end)
    [void][JjjTranslationSmoke]::PostMessage($overlay, 0x0202, 0, $end)

    $timer = [Diagnostics.Stopwatch]::StartNew()
    while ($timer.Elapsed.TotalSeconds -lt $TimeoutSeconds) {
        Pump-Ui 80
        $pin = [JjjTranslationSmoke]::FindThreadWindow($main, "FeatherShot.PinWindow")
        if ($pin -ne [IntPtr]::Zero) {
            if (-not [string]::IsNullOrWhiteSpace($ScreenshotDir)) {
                $pr = [JjjTranslationSmoke+Rect]::new()
                if ([JjjTranslationSmoke]::GetWindowRect($pin, [ref]$pr)) {
                    $pw = [Math]::Max(1, $pr.right - $pr.left)
                    $ph = [Math]::Max(1, $pr.bottom - $pr.top)
                    $bmp = [System.Drawing.Bitmap]::new($pw, $ph)
                    $gfx = [System.Drawing.Graphics]::FromImage($bmp)
                    try {
                        $gfx.CopyFromScreen($pr.left, $pr.top, 0, 0, [System.Drawing.Size]::new($pw, $ph))
                        $bmp.Save((Join-Path $ScreenshotDir "translation-pin.png"), [System.Drawing.Imaging.ImageFormat]::Png)
                    } finally {
                        $gfx.Dispose()
                        $bmp.Dispose()
                    }
                }
            }
            [void][JjjTranslationSmoke]::PostMessage($pin, 0x0010, 0, [IntPtr]::Zero)
            Write-Output "Live translation passed: OCR, configured AI request, response parsing, rendering, and pin creation succeeded."
            return
        }
        $failure = [JjjTranslationSmoke]::FindThreadWindow($main, "#32770")
        if ($failure -ne [IntPtr]::Zero) {
            $message = [JjjTranslationSmoke]::ReadDialogText($failure)
            [void][JjjTranslationSmoke]::PostMessage($failure, 0x0010, 0, [IntPtr]::Zero)
            throw "Live translation failed: $message"
        }
    }
    throw "Live translation timed out after $TimeoutSeconds seconds."
} finally {
    $overlay = [JjjTranslationSmoke]::FindByClass("FeatherShot.CaptureOverlay")
    if ($overlay -ne [IntPtr]::Zero) {
        [void][JjjTranslationSmoke]::PostMessage($overlay, 0x0100, 0x1B, [IntPtr]::Zero)
    }
    if ($null -ne $fixture) {
        $fixture.Close()
        $fixture.Dispose()
    }
    if ($null -ne $launchedProc -and -not $launchedProc.HasExited) {
        $mainWin = [JjjTranslationSmoke]::FindByClass("FeatherShot.MessageWindow")
        if ($mainWin -ne [IntPtr]::Zero) {
            [void][JjjTranslationSmoke]::PostMessage($mainWin, 0x0010, 0, [IntPtr]::Zero)
            $launchedProc.WaitForExit(3000) | Out-Null
        }
        if (-not $launchedProc.HasExited) {
            $launchedProc | Stop-Process -Force -ErrorAction SilentlyContinue
        }
    }
}
