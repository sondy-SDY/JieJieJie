param(
    [string]$DarkOutputPath = (Join-Path $env:TEMP "jiejiejie-settings-theme-dark.png"),
    [string]$LightOutputPath = (Join-Path $env:TEMP "jiejiejie-settings-theme-light.png")
)

$ErrorActionPreference = "Stop"
$ProductName = "$([char]0x6377)$([char]0x622A)$([char]0x6840)"
$SettingsTitle = "$ProductName · $([char]0x8BBE)$([char]0x7F6E)"
$PinTitle = "$ProductName $([char]0x8D34)$([char]0x5C4F)"
Add-Type -AssemblyName System.Drawing
Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
using System.Text;
public static class JieJieJieThemeSmoke {
    [StructLayout(LayoutKind.Sequential)]
    public struct Rect { public int left; public int top; public int right; public int bottom; }
    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    public static extern IntPtr FindWindow(string className, string windowName);
    [DllImport("user32.dll")]
    public static extern bool PostMessage(IntPtr window, uint message, IntPtr wParam, IntPtr lParam);
    [DllImport("user32.dll")]
    public static extern IntPtr GetDlgItem(IntPtr window, int id);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    public static extern IntPtr FindWindowEx(IntPtr parent, IntPtr after, string className, string title);
    [DllImport("user32.dll")]
    public static extern IntPtr SendMessage(IntPtr window, uint message, IntPtr wParam, IntPtr lParam);
    [DllImport("user32.dll")]
    public static extern bool GetWindowRect(IntPtr window, out Rect rect);
    [DllImport("user32.dll")]
    public static extern bool IsWindowVisible(IntPtr window);
    [DllImport("dwmapi.dll")]
    public static extern int DwmGetWindowAttribute(IntPtr window, int attribute, out int value, int size);
    [DllImport("user32.dll")]
    public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")]
    public static extern uint GetWindowThreadProcessId(IntPtr window, IntPtr processId);
    [DllImport("user32.dll")]
    public static extern bool AttachThreadInput(uint first, uint second, bool attach);
    [DllImport("user32.dll")]
    public static extern bool BringWindowToTop(IntPtr window);
    [DllImport("user32.dll")]
    public static extern IntPtr SetActiveWindow(IntPtr window);
    [DllImport("user32.dll")]
    public static extern IntPtr SetFocus(IntPtr window);
    [DllImport("user32.dll")]
    public static extern bool SetForegroundWindow(IntPtr window);
    [DllImport("kernel32.dll")]
    public static extern uint GetCurrentThreadId();
    [DllImport("user32.dll")]
    public static extern bool SetProcessDpiAwarenessContext(IntPtr value);
    public static void ForceForeground(IntPtr window) {
        uint current = GetCurrentThreadId();
        uint foreground = GetWindowThreadProcessId(GetForegroundWindow(), IntPtr.Zero);
        bool attached = foreground != 0 && foreground != current && AttachThreadInput(current, foreground, true);
        try {
            BringWindowToTop(window);
            SetActiveWindow(window);
            SetFocus(window);
            SetForegroundWindow(window);
        } finally {
            if (attached) AttachThreadInput(current, foreground, false);
        }
    }
    public delegate bool EnumWindowProc(IntPtr window, IntPtr value);
    [DllImport("user32.dll")]
    public static extern bool EnumWindows(EnumWindowProc callback, IntPtr value);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    public static extern int GetClassName(IntPtr window, StringBuilder name, int size);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    public static extern int GetWindowText(IntPtr window, StringBuilder text, int size);
    public static string DescribeFeatherWindows() {
        StringBuilder result = new StringBuilder();
        EnumWindows(delegate(IntPtr window, IntPtr value) {
            StringBuilder name = new StringBuilder(256);
            StringBuilder title = new StringBuilder(256);
            GetClassName(window, name, name.Capacity);
            GetWindowText(window, title, title.Capacity);
            if (name.ToString().Contains("FeatherShot")) {
                result.Append(name).Append(" title=").Append(title).Append("; ");
            }
            return true;
        }, IntPtr.Zero);
        return result.ToString();
    }
}
'@

[void][JieJieJieThemeSmoke]::SetProcessDpiAwarenessContext([IntPtr](-4))

function Wait-ForWindow([string]$ClassName, [string]$WindowName, [int]$TimeoutMs = 2000) {
    $timer = [Diagnostics.Stopwatch]::StartNew()
    while ($timer.ElapsedMilliseconds -lt $TimeoutMs) {
        $window = [JieJieJieThemeSmoke]::FindWindow($ClassName, $WindowName)
        if ($window -ne [IntPtr]::Zero) { return $window }
        Start-Sleep -Milliseconds 30
    }
    return [IntPtr]::Zero
}

function Capture-Window([IntPtr]$Window, [string]$Path) {
    $rect = [JieJieJieThemeSmoke+Rect]::new()
    if (-not [JieJieJieThemeSmoke]::GetWindowRect($Window, [ref]$rect)) {
        throw "Could not read the settings window bounds."
    }
    $width = $rect.right - $rect.left
    $height = $rect.bottom - $rect.top
    $bitmap = [System.Drawing.Bitmap]::new($width, $height)
    $graphics = [System.Drawing.Graphics]::FromImage($bitmap)
    $graphics.CopyFromScreen($rect.left, $rect.top, 0, 0, [System.Drawing.Size]::new($width, $height))
    $graphics.Dispose()
    $bitmap.Save($Path, [System.Drawing.Imaging.ImageFormat]::Png)
    $bitmap.Dispose()
}

$main = [JieJieJieThemeSmoke]::FindWindow("FeatherShot.MessageWindow", $ProductName)
if ($main -eq [IntPtr]::Zero) { throw "捷截桀 must be running before this interactive smoke test." }
while (($pin = [JieJieJieThemeSmoke]::FindWindow("FeatherShot.PinWindow", $PinTitle)) -ne [IntPtr]::Zero) {
    [void][JieJieJieThemeSmoke]::SendMessage($pin, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)
}

# kShowSettingsMessage = WM_APP + 3.
if (-not [JieJieJieThemeSmoke]::PostMessage($main, 0x8003, [IntPtr]::Zero, [IntPtr]::Zero)) {
    throw "Could not post the show-settings message."
}
$settings = Wait-ForWindow "FeatherShot.Settings" $SettingsTitle
if ($settings -eq [IntPtr]::Zero) {
    throw "Settings window did not open. Windows: $([JieJieJieThemeSmoke]::DescribeFeatherWindows())"
}
Start-Sleep -Milliseconds 400
if (-not [JieJieJieThemeSmoke]::IsWindowVisible($settings)) {
    throw "Settings window was created but never became visible. Windows: $([JieJieJieThemeSmoke]::DescribeFeatherWindows())"
}
$cloaked = 0
[void][JieJieJieThemeSmoke]::DwmGetWindowAttribute($settings, 14, [ref]$cloaked, 4)
if ($cloaked -ne 0) { throw "Settings window is DWM-cloaked (value $cloaked)." }
[JieJieJieThemeSmoke]::ForceForeground($settings)
Start-Sleep -Milliseconds 150
$content = [JieJieJieThemeSmoke]::FindWindowEx($settings, [IntPtr]::Zero, "FeatherShot.SettingsContent", $null)
$themeBox = [JieJieJieThemeSmoke]::GetDlgItem($content, 110)
if ($themeBox -eq [IntPtr]::Zero) { throw "Theme selector was not found." }
$themeCount = [JieJieJieThemeSmoke]::SendMessage($themeBox, 0x0146, [IntPtr]::Zero, [IntPtr]::Zero).ToInt32()
if ($themeCount -ne 4) { throw "Expected 4 curated themes, got $themeCount." }
$originalSelection = [JieJieJieThemeSmoke]::SendMessage($themeBox, 0x0147, [IntPtr]::Zero, [IntPtr]::Zero).ToInt32()
Capture-Window $settings $DarkOutputPath

# Select frosted_paper (index 3), then deliver CBN_SELCHANGE.
[void][JieJieJieThemeSmoke]::SendMessage($themeBox, 0x014E, [IntPtr]3, [IntPtr]::Zero)
$command = [IntPtr]((1 -shl 16) -bor 110)
[void][JieJieJieThemeSmoke]::SendMessage($settings, 0x0111, $command, $themeBox)
Start-Sleep -Milliseconds 350
Capture-Window $settings $LightOutputPath

# Closing without Save must restore the persisted selection.
[void][JieJieJieThemeSmoke]::SendMessage($settings, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)
[void][JieJieJieThemeSmoke]::PostMessage($main, 0x8003, [IntPtr]::Zero, [IntPtr]::Zero)
$settings = Wait-ForWindow "FeatherShot.Settings" $SettingsTitle
$content = [JieJieJieThemeSmoke]::FindWindowEx($settings, [IntPtr]::Zero, "FeatherShot.SettingsContent", $null)
$themeBox = [JieJieJieThemeSmoke]::GetDlgItem($content, 110)
$restoredSelection = [JieJieJieThemeSmoke]::SendMessage($themeBox, 0x0147, [IntPtr]::Zero, [IntPtr]::Zero).ToInt32()
[void][JieJieJieThemeSmoke]::SendMessage($settings, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)
if ($restoredSelection -ne $originalSelection) {
    throw "Closing Settings without Save changed the persisted theme selection."
}

Write-Output "Theme smoke test passed with $themeCount themes. Dark: $DarkOutputPath Light: $LightOutputPath"
