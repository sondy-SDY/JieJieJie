param([int]$TimeoutSeconds = 75)

$ErrorActionPreference = "Stop"
$ProductName = "$([char]0x6377)$([char]0x622A)$([char]0x6840)"
$PinTitle = "$ProductName $([char]0x8D34)$([char]0x5C4F)"
$FailureTitle = "$ProductName $([char]0x7FFB)$([char]0x8BD1)$([char]0x5931)$([char]0x8D25)"
Add-Type -AssemblyName System.Drawing
Add-Type -AssemblyName System.Windows.Forms
Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
using System.Text;
public static class JieJieJieTranslationSmoke {
    [StructLayout(LayoutKind.Sequential)]
    public struct Rect { public int left; public int top; public int right; public int bottom; }
    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    public static extern IntPtr FindWindow(string className, string windowName);
    [DllImport("user32.dll")]
    public static extern bool PostMessage(IntPtr window, uint message, uint wParam, IntPtr lParam);
    [DllImport("user32.dll")]
    public static extern bool GetWindowRect(IntPtr window, out Rect rect);
    [DllImport("user32.dll")]
    public static extern bool SetProcessDpiAwarenessContext(IntPtr value);
    public delegate bool EnumWindowProc(IntPtr window, IntPtr value);
    [DllImport("user32.dll")]
    public static extern bool EnumChildWindows(IntPtr parent, EnumWindowProc callback, IntPtr value);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    public static extern int GetWindowText(IntPtr window, StringBuilder text, int size);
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

[void][JieJieJieTranslationSmoke]::SetProcessDpiAwarenessContext([IntPtr](-4))

function Pump-Ui([int]$Milliseconds) {
    $timer = [Diagnostics.Stopwatch]::StartNew()
    while ($timer.ElapsedMilliseconds -lt $Milliseconds) {
        [System.Windows.Forms.Application]::DoEvents()
        Start-Sleep -Milliseconds 15
    }
}

function Mouse-Param([int]$X, [int]$Y) {
    return [IntPtr](($Y -shl 16) -bor ($X -band 0xffff))
}

$main = [JieJieJieTranslationSmoke]::FindWindow("FeatherShot.MessageWindow", $ProductName)
if ($main -eq [IntPtr]::Zero) { throw "捷截桀 must be running before this live translation test." }
while (($oldPin = [JieJieJieTranslationSmoke]::FindWindow("FeatherShot.PinWindow", $PinTitle)) -ne [IntPtr]::Zero) {
    [void][JieJieJieTranslationSmoke]::PostMessage($oldPin, 0x0010, 0, [IntPtr]::Zero)
    Pump-Ui 50
}

$fixture = [System.Windows.Forms.Form]::new()
$fixture.Text = "JieJieJie live translation fixture"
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

try {
    $fixture.Show()
    $fixture.Activate()
    Pump-Ui 300
    $fixtureRect = [JieJieJieTranslationSmoke+Rect]::new()
    [void][JieJieJieTranslationSmoke]::GetWindowRect($fixture.Handle, [ref]$fixtureRect)

    # kApiCaptureMessage = WM_APP + 4; CaptureMode::Translate = 2; temporary = 0x100.
    [void][JieJieJieTranslationSmoke]::PostMessage($main, 0x8004, 0x102, [IntPtr]::Zero)
    Pump-Ui 1500
    $overlay = [JieJieJieTranslationSmoke]::FindWindow("FeatherShot.CaptureOverlay", $ProductName)
    if ($overlay -eq [IntPtr]::Zero) { throw "Translation capture overlay did not open." }
    $overlayRect = [JieJieJieTranslationSmoke+Rect]::new()
    [void][JieJieJieTranslationSmoke]::GetWindowRect($overlay, [ref]$overlayRect)
    $start = Mouse-Param ($fixtureRect.left - $overlayRect.left + 8) ($fixtureRect.top - $overlayRect.top + 34)
    $end = Mouse-Param ($fixtureRect.right - $overlayRect.left - 8) ($fixtureRect.bottom - $overlayRect.top - 8)
    [void][JieJieJieTranslationSmoke]::PostMessage($overlay, 0x0201, 1, $start)
    [void][JieJieJieTranslationSmoke]::PostMessage($overlay, 0x0200, 1, $end)
    [void][JieJieJieTranslationSmoke]::PostMessage($overlay, 0x0202, 0, $end)

    $timer = [Diagnostics.Stopwatch]::StartNew()
    while ($timer.Elapsed.TotalSeconds -lt $TimeoutSeconds) {
        Pump-Ui 80
        $pin = [JieJieJieTranslationSmoke]::FindWindow("FeatherShot.PinWindow", $PinTitle)
        if ($pin -ne [IntPtr]::Zero) {
            [void][JieJieJieTranslationSmoke]::PostMessage($pin, 0x0010, 0, [IntPtr]::Zero)
            Write-Output "Live translation passed: OCR, configured AI request, response parsing, rendering, and pin creation succeeded."
            return
        }
        $failure = [JieJieJieTranslationSmoke]::FindWindow("#32770", $FailureTitle)
        if ($failure -ne [IntPtr]::Zero) {
            $message = [JieJieJieTranslationSmoke]::ReadDialogText($failure)
            [void][JieJieJieTranslationSmoke]::PostMessage($failure, 0x0010, 0, [IntPtr]::Zero)
            throw "Live translation failed: $message"
        }
    }
    throw "Live translation timed out after $TimeoutSeconds seconds."
} finally {
    $overlay = [JieJieJieTranslationSmoke]::FindWindow("FeatherShot.CaptureOverlay", $ProductName)
    if ($overlay -ne [IntPtr]::Zero) {
        [void][JieJieJieTranslationSmoke]::PostMessage($overlay, 0x0100, 0x1B, [IntPtr]::Zero)
    }
    $fixture.Close()
    $fixture.Dispose()
}
