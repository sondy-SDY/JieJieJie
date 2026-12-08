param(
    [string]$ScreenshotDir = "",
    [string]$ExePath = ""
)

$ErrorActionPreference = "Stop"

if (-not [string]::IsNullOrWhiteSpace($ScreenshotDir)) {
    New-Item -ItemType Directory -Force $ScreenshotDir | Out-Null
}

Add-Type -AssemblyName System.Drawing
Add-Type -AssemblyName System.Windows.Forms
if (-not ("JjjFocusSmoke" -as [type])) {
    Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;

public static class JjjFocusSmoke {
    [DllImport("user32.dll")]
    public static extern void keybd_event(byte virtualKey, byte scanCode, uint flags, UIntPtr extraInfo);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    public static extern IntPtr FindWindow(string className, string windowName);
    public static IntPtr FindByClass(string className) { return FindWindow(className, null); }
    [DllImport("user32.dll")]
    public static extern bool PostMessage(IntPtr window, uint message, uint wParam, IntPtr lParam);
    [DllImport("user32.dll")]
    public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")]
    public static extern bool SetForegroundWindow(IntPtr window);
    [DllImport("user32.dll")]
    public static extern uint GetWindowThreadProcessId(IntPtr window, IntPtr processId);
    [DllImport("user32.dll")]
    public static extern bool AttachThreadInput(uint first, uint second, bool attach);
    [DllImport("user32.dll")]
    public static extern IntPtr SetFocus(IntPtr window);
    [DllImport("user32.dll")]
    public static extern IntPtr SetActiveWindow(IntPtr window);
    [DllImport("user32.dll")]
    public static extern bool BringWindowToTop(IntPtr window);
    [DllImport("kernel32.dll")]
    public static extern uint GetCurrentThreadId();
    [DllImport("user32.dll")]
    public static extern bool SetProcessDpiAwarenessContext(IntPtr value);

    public static bool ForceForeground(IntPtr window) {
        IntPtr foreground = GetForegroundWindow();
        uint foregroundThread = GetWindowThreadProcessId(foreground, IntPtr.Zero);
        uint currentThread = GetCurrentThreadId();
        bool attached = foregroundThread != 0 && foregroundThread != currentThread &&
                        AttachThreadInput(currentThread, foregroundThread, true);
        try {
            BringWindowToTop(window);
            SetActiveWindow(window);
            SetFocus(window);
            SetForegroundWindow(window);
            return GetForegroundWindow() == window;
        } finally {
            if (attached) AttachThreadInput(currentThread, foregroundThread, false);
        }
    }
}
'@
}

[void][JjjFocusSmoke]::SetProcessDpiAwarenessContext([IntPtr](-4))

function Send-Key([byte]$VirtualKey) {
    [JjjFocusSmoke]::keybd_event($VirtualKey, 0, 0, [UIntPtr]::Zero)
    [JjjFocusSmoke]::keybd_event($VirtualKey, 0, 2, [UIntPtr]::Zero)
}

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
        $hwnd = [JjjFocusSmoke]::FindByClass($ClassName)
        if ($hwnd -ne [IntPtr]::Zero) { return $hwnd }
        Start-Sleep -Milliseconds 25
    }
    return [IntPtr]::Zero
}

$launchedProc = $null
$escapeReachedFixture = $false
$fixture = [System.Windows.Forms.Form]::new()
$fixture.Text = "JJJ foreground focus fixture"
$fixture.StartPosition = [System.Windows.Forms.FormStartPosition]::Manual
$fixture.Location = [System.Drawing.Point]::new(240, 220)
$fixture.ClientSize = [System.Drawing.Size]::new(520, 260)
$fixture.KeyPreview = $true
$fixture.Add_KeyDown({
    if ($_.KeyCode -eq [System.Windows.Forms.Keys]::Escape) {
        $script:escapeReachedFixture = $true
    }
})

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

    $fixture.Show()
    Pump-Ui 200
    [void][JjjFocusSmoke]::ForceForeground($fixture.Handle)
    Pump-Ui 150
    if ([JjjFocusSmoke]::GetForegroundWindow() -ne $fixture.Handle) {
        throw "The test fixture could not become the foreground window."
    }

    Send-Key 0x2C # VK_SNAPSHOT
    $overlay = Wait-ForClass "FeatherShot.CaptureOverlay" 2500
    if ($overlay -eq [IntPtr]::Zero) {
        throw "PrtSc did not create the capture overlay."
    }
    Pump-Ui 200
    if ([JjjFocusSmoke]::GetForegroundWindow() -ne $overlay) {
        throw "Capture overlay was shown but did not become the foreground window."
    }

    if (-not [string]::IsNullOrWhiteSpace($ScreenshotDir)) {
        $bounds = [System.Windows.Forms.SystemInformation]::VirtualScreen
        $bmp = [System.Drawing.Bitmap]::new($bounds.Width, $bounds.Height)
        $gfx = [System.Drawing.Graphics]::FromImage($bmp)
        try {
            $gfx.CopyFromScreen($bounds.Left, $bounds.Top, 0, 0, $bounds.Size)
            $bmp.Save((Join-Path $ScreenshotDir "focus-overlay.png"), [System.Drawing.Imaging.ImageFormat]::Png)
        } finally {
            $gfx.Dispose()
            $bmp.Dispose()
        }
    }

    Send-Key 0x1B # VK_ESCAPE
    Pump-Ui 350
    if ([JjjFocusSmoke]::FindByClass("FeatherShot.CaptureOverlay") -ne [IntPtr]::Zero) {
        throw "A real Esc key press did not close the capture overlay."
    }
    if ($escapeReachedFixture) {
        throw "Esc leaked through to the window behind the capture overlay."
    }
} finally {
    $overlay = [JjjFocusSmoke]::FindByClass("FeatherShot.CaptureOverlay")
    if ($overlay -ne [IntPtr]::Zero) {
        [void][JjjFocusSmoke]::PostMessage($overlay, 0x0100, 0x1B, [IntPtr]::Zero)
    }
    $fixture.Close()
    $fixture.Dispose()
    if ($null -ne $launchedProc -and -not $launchedProc.HasExited) {
        $mainWin = [JjjFocusSmoke]::FindByClass("FeatherShot.MessageWindow")
        if ($mainWin -ne [IntPtr]::Zero) {
            [void][JjjFocusSmoke]::PostMessage($mainWin, 0x0010, 0, [IntPtr]::Zero)
            $launchedProc.WaitForExit(3000) | Out-Null
        }
        if (-not $launchedProc.HasExited) {
            $launchedProc | Stop-Process -Force -ErrorAction SilentlyContinue
        }
    }
}

Write-Output "Focus smoke test passed: PrtSc activated the JJJ overlay and Esc cancelled it without leaking."
