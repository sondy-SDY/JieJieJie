param()

$ErrorActionPreference = "Stop"
$ProductName = "$([char]0x6377)$([char]0x622A)$([char]0x6840)"
Add-Type -AssemblyName System.Drawing
Add-Type -AssemblyName System.Windows.Forms
Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;

public static class JieJieJieFocusSmoke {
    [DllImport("user32.dll")]
    public static extern void keybd_event(byte virtualKey, byte scanCode, uint flags, UIntPtr extraInfo);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    public static extern IntPtr FindWindow(string className, string windowName);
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

function Send-Key([byte]$VirtualKey) {
    [JieJieJieFocusSmoke]::keybd_event($VirtualKey, 0, 0, [UIntPtr]::Zero)
    [JieJieJieFocusSmoke]::keybd_event($VirtualKey, 0, 2, [UIntPtr]::Zero)
}

function Pump-Ui([int]$Milliseconds) {
    $timer = [Diagnostics.Stopwatch]::StartNew()
    while ($timer.ElapsedMilliseconds -lt $Milliseconds) {
        [System.Windows.Forms.Application]::DoEvents()
        Start-Sleep -Milliseconds 15
    }
}

if (-not (Get-Process $ProductName -ErrorAction SilentlyContinue)) {
    throw "捷截桀 must be running before this interactive smoke test."
}

$escapeReachedFixture = $false
$fixture = [System.Windows.Forms.Form]::new()
$fixture.Text = "JieJieJie foreground fixture"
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
    $fixture.Show()
    Pump-Ui 200
    [void][JieJieJieFocusSmoke]::ForceForeground($fixture.Handle)
    Pump-Ui 150
    if ([JieJieJieFocusSmoke]::GetForegroundWindow() -ne $fixture.Handle) {
        throw "The test fixture could not become the foreground window."
    }

    Send-Key 0x2C # VK_SNAPSHOT
    Pump-Ui 1400
    $overlay = [JieJieJieFocusSmoke]::FindWindow("FeatherShot.CaptureOverlay", $ProductName)
    if ($overlay -eq [IntPtr]::Zero) {
        throw "PrtSc did not create the capture overlay."
    }
    if ([JieJieJieFocusSmoke]::GetForegroundWindow() -ne $overlay) {
        throw "Capture overlay was shown but did not become the foreground window."
    }

    Send-Key 0x1B # VK_ESCAPE
    Pump-Ui 350
    if ([JieJieJieFocusSmoke]::FindWindow("FeatherShot.CaptureOverlay", $ProductName) -ne [IntPtr]::Zero) {
        throw "A real Esc key press did not close the capture overlay."
    }
    if ($escapeReachedFixture) {
        throw "Esc leaked through to the page behind the capture overlay."
    }
} finally {
    $overlay = [JieJieJieFocusSmoke]::FindWindow("FeatherShot.CaptureOverlay", $ProductName)
    if ($overlay -ne [IntPtr]::Zero) {
        # Use a posted Esc only for cleanup so a failed assertion does not leave the desktop blocked.
        Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class JieJieJieFocusCleanup {
    [DllImport("user32.dll")]
    public static extern bool PostMessage(IntPtr window, uint message, uint wParam, IntPtr lParam);
}
'@ -ErrorAction SilentlyContinue
        [void][JieJieJieFocusCleanup]::PostMessage($overlay, 0x0100, 0x1B, [IntPtr]::Zero)
    }
    $fixture.Close()
    $fixture.Dispose()
}

Write-Output "Focus smoke test passed: PrtSc activated the overlay and Esc cancelled it."
