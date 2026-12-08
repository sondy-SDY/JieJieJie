param(
    [string]$ScreenshotDir = "",
    [string]$DarkOutputPath = (Join-Path $env:TEMP "jjj-settings-theme-dark.png"),
    [string]$LightOutputPath = (Join-Path $env:TEMP "jjj-settings-theme-light.png"),
    [string]$ExePath = ""
)

$ErrorActionPreference = "Stop"

if (-not [string]::IsNullOrWhiteSpace($ScreenshotDir)) {
    New-Item -ItemType Directory -Force $ScreenshotDir | Out-Null
    if (-not $PSBoundParameters.ContainsKey("DarkOutputPath")) {
        $DarkOutputPath = Join-Path $ScreenshotDir "settings-theme-dark.png"
    }
    if (-not $PSBoundParameters.ContainsKey("LightOutputPath")) {
        $LightOutputPath = Join-Path $ScreenshotDir "settings-theme-light.png"
    }
}

Add-Type -AssemblyName System.Drawing
if (-not ("JjjThemeSmoke" -as [type])) {
    Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
using System.Text;
public static class JjjThemeSmoke {
    [StructLayout(LayoutKind.Sequential)]
    public struct Rect { public int left; public int top; public int right; public int bottom; }
    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    public static extern IntPtr FindWindow(string className, string windowName);
    public static IntPtr FindByClass(string className) { return FindWindow(className, null); }
    [DllImport("user32.dll")]
    public static extern bool PostMessage(IntPtr window, uint message, IntPtr wParam, IntPtr lParam);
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
    public static extern uint GetWindowThreadProcessId(IntPtr window, out uint processId);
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
    public delegate bool EnumWindowProc(IntPtr window, IntPtr value);
    [DllImport("user32.dll")]
    public static extern bool EnumWindows(EnumWindowProc callback, IntPtr value);
    [DllImport("user32.dll")]
    public static extern bool EnumThreadWindows(uint threadId, EnumWindowProc callback, IntPtr value);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    public static extern int GetClassName(IntPtr window, StringBuilder name, int size);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    public static extern int GetWindowText(IntPtr window, StringBuilder text, int size);

    public static string ReadTitle(IntPtr window) {
        StringBuilder sb = new StringBuilder(512);
        GetWindowText(window, sb, sb.Capacity);
        return sb.ToString();
    }

    public static void ForceForeground(IntPtr window) {
        uint current = GetCurrentThreadId();
        uint unused;
        uint foreground = GetWindowThreadProcessId(GetForegroundWindow(), out unused);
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

    public static string DescribeJjjWindows() {
        StringBuilder result = new StringBuilder();
        EnumWindows(delegate(IntPtr window, IntPtr value) {
            StringBuilder name = new StringBuilder(256);
            StringBuilder title = new StringBuilder(256);
            GetClassName(window, name, name.Capacity);
            GetWindowText(window, title, title.Capacity);
            string cls = name.ToString();
            if (cls.Contains("FeatherShot") || cls.Contains("JJJ")) {
                result.Append(cls).Append(" title=").Append(title).Append("; ");
            }
            return true;
        }, IntPtr.Zero);
        return result.ToString();
    }
}
'@
}

[void][JjjThemeSmoke]::SetProcessDpiAwarenessContext([IntPtr](-4))

function Wait-ForWindow([string]$ClassName, [int]$TimeoutMs = 3000) {
    $timer = [Diagnostics.Stopwatch]::StartNew()
    while ($timer.ElapsedMilliseconds -lt $TimeoutMs) {
        $window = [JjjThemeSmoke]::FindByClass($ClassName)
        if ($window -ne [IntPtr]::Zero) { return $window }
        Start-Sleep -Milliseconds 30
    }
    return [IntPtr]::Zero
}

function Wait-ForWindowGone([string]$ClassName, [int]$TimeoutMs = 2000) {
    $timer = [Diagnostics.Stopwatch]::StartNew()
    while ($timer.ElapsedMilliseconds -lt $TimeoutMs) {
        if ([JjjThemeSmoke]::FindByClass($ClassName) -eq [IntPtr]::Zero) { return $true }
        Start-Sleep -Milliseconds 30
    }
    return $false
}

function Capture-Window([IntPtr]$Window, [string]$Path) {
    $dir = Split-Path -Parent $Path
    if (-not [string]::IsNullOrWhiteSpace($dir)) {
        New-Item -ItemType Directory -Force $dir | Out-Null
    }
    $rect = [JjjThemeSmoke+Rect]::new()
    if (-not [JjjThemeSmoke]::GetWindowRect($Window, [ref]$rect)) {
        throw "Could not read the settings window bounds."
    }
    $width = [Math]::Max(1, $rect.right - $rect.left)
    $height = [Math]::Max(1, $rect.bottom - $rect.top)
    $bitmap = [System.Drawing.Bitmap]::new($width, $height)
    $graphics = [System.Drawing.Graphics]::FromImage($bitmap)
    try {
        $graphics.CopyFromScreen($rect.left, $rect.top, 0, 0, [System.Drawing.Size]::new($width, $height))
        $bitmap.Save($Path, [System.Drawing.Imaging.ImageFormat]::Png)
    } finally {
        $graphics.Dispose()
        $bitmap.Dispose()
    }
}

function Measure-MeanLuminance([string]$PngPath) {
    $bmp = [System.Drawing.Bitmap]::new($PngPath)
    try {
        $stepX = [Math]::Max(1, [int]($bmp.Width / 40))
        $stepY = [Math]::Max(1, [int]($bmp.Height / 40))
        [double]$sum = 0
        [int]$count = 0
        for ($y = [int]($bmp.Height * 0.15); $y -lt [int]($bmp.Height * 0.90); $y += $stepY) {
            for ($x = [int]($bmp.Width * 0.05); $x -lt [int]($bmp.Width * 0.95); $x += $stepX) {
                $px = $bmp.GetPixel($x, $y)
                $sum += (0.2126 * $px.R + 0.7152 * $px.G + 0.0722 * $px.B)
                $count++
            }
        }
        if ($count -eq 0) { return 0.0 }
        return $sum / $count
    } finally {
        $bmp.Dispose()
    }
}

function Read-IniTheme([string]$IniPath) {
    if (-not (Test-Path $IniPath)) { return "aurora_purple" }
    $inGeneral = $false
    $theme = "aurora_purple"
    $followSystem = $false
    foreach ($line in (Get-Content -Path $IniPath -ErrorAction SilentlyContinue)) {
        $trimmed = $line.Trim()
        if ($trimmed -match '^\[(.+)\]$') {
            $inGeneral = ($Matches[1].Trim().ToLowerInvariant() -eq "general")
        } elseif ($inGeneral -and $trimmed -match '^theme_follow_system\s*=\s*(.+)$') {
            $followSystem = ($Matches[1].Trim() -eq "1")
        } elseif ($inGeneral -and $trimmed -match '^theme\s*=\s*(.+)$') {
            $theme = $Matches[1].Trim()
        }
    }
    if ($followSystem) { return "system_auto" }
    return $theme
}

function Invoke-JjjCli([string[]]$Arguments) {
    $p = Start-Process -FilePath $ExePath -ArgumentList $Arguments -PassThru
    if (-not $p.WaitForExit(5000)) {
        try { $p | Stop-Process -Force -ErrorAction SilentlyContinue } catch { }
        throw "CLI command timed out: $($Arguments -join ' ')"
    }
}

$launchedProc = $null
$iniPath = Join-Path ([Environment]::GetFolderPath("LocalApplicationData")) "JJJ\settings.ini"
$originalTheme = Read-IniTheme $iniPath

try {
    $proc = Get-Process -Name "JJJ" -ErrorAction SilentlyContinue | Select-Object -First 1
    if (-not $proc) {
        if (-not [string]::IsNullOrWhiteSpace($ExePath) -and (Test-Path $ExePath)) {
            $launchedProc = Start-Process -FilePath $ExePath -ArgumentList "--background" -PassThru
            if ((Wait-ForWindow "FeatherShot.MessageWindow" 5000) -eq [IntPtr]::Zero) {
                throw "Launched JJJ.exe did not create FeatherShot.MessageWindow."
            }
            Start-Sleep -Milliseconds 300
            $proc = $launchedProc
        } else {
            throw "JJJ.exe must be running before this interactive smoke test (or pass -ExePath)."
        }
    }

    if ([string]::IsNullOrWhiteSpace($ExePath)) {
        try { $ExePath = $proc.MainModule.FileName } catch { }
    }
    if ([string]::IsNullOrWhiteSpace($ExePath) -or -not (Test-Path $ExePath)) {
        $fallback = Join-Path (Split-Path -Parent $PSScriptRoot) "out/build/x64/Release/JJJ.exe"
        if (Test-Path $fallback) { $ExePath = $fallback }
    }
    if ([string]::IsNullOrWhiteSpace($ExePath) -or -not (Test-Path $ExePath)) {
        throw "Unable to locate JJJ.exe for CLI theme switching. Pass -ExePath."
    }

    $main = Wait-ForWindow "FeatherShot.MessageWindow" 2000
    if ($main -eq [IntPtr]::Zero) { throw "FeatherShot.MessageWindow was not found." }

    # Close any existing pins or settings windows before capturing screenshots.
    while (($pin = [JjjThemeSmoke]::FindThreadWindow($main, "FeatherShot.PinWindow")) -ne [IntPtr]::Zero) {
        [void][JjjThemeSmoke]::SendMessage($pin, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)
        Start-Sleep -Milliseconds 60
    }
    $existingSettings = [JjjThemeSmoke]::FindByClass("FeatherShot.Settings")
    if ($existingSettings -ne [IntPtr]::Zero) {
        [void][JjjThemeSmoke]::SendMessage($existingSettings, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)
        [void](Wait-ForWindowGone "FeatherShot.Settings" 1500)
    }

    # 1. Switch to Dark theme (aurora_purple) and capture Settings v2.
    Invoke-JjjCli @("--theme", "aurora_purple")
    Start-Sleep -Milliseconds 300
    [void][JjjThemeSmoke]::PostMessage($main, 0x8003, [IntPtr]::Zero, [IntPtr]::Zero)
    $settings = Wait-ForWindow "FeatherShot.Settings" 3000
    if ($settings -eq [IntPtr]::Zero) {
        throw "Settings window did not open. Windows: $([JjjThemeSmoke]::DescribeJjjWindows())"
    }
    Start-Sleep -Milliseconds 400
    if (-not [JjjThemeSmoke]::IsWindowVisible($settings)) {
        throw "Settings window was created but never became visible."
    }
    $title = [JjjThemeSmoke]::ReadTitle($settings)
    if ($title -notlike "*JJJ*") {
        throw "Unexpected Settings window title (expected JJJ bilingual title): '$title'"
    }
    $cloaked = 0
    [void][JjjThemeSmoke]::DwmGetWindowAttribute($settings, 14, [ref]$cloaked, 4)
    if ($cloaked -ne 0) { throw "Settings window is DWM-cloaked (value $cloaked)." }
    [JjjThemeSmoke]::ForceForeground($settings)
    Start-Sleep -Milliseconds 200
    Capture-Window $settings $DarkOutputPath
    $darkLuma = Measure-MeanLuminance $DarkOutputPath

    # Close Settings without saving; persisted theme must remain intact.
    $beforeCloseTheme = Read-IniTheme $iniPath
    [void][JjjThemeSmoke]::SendMessage($settings, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)
    [void](Wait-ForWindowGone "FeatherShot.Settings" 2000)
    $afterCloseTheme = Read-IniTheme $iniPath
    if ($afterCloseTheme -ne $beforeCloseTheme) {
        throw "Closing Settings without Save altered persisted theme ($beforeCloseTheme -> $afterCloseTheme)."
    }

    # 2. Switch to Light theme (pure_light) and capture Settings v2.
    Invoke-JjjCli @("--theme", "pure_light")
    Start-Sleep -Milliseconds 300
    [void][JjjThemeSmoke]::PostMessage($main, 0x8003, [IntPtr]::Zero, [IntPtr]::Zero)
    $settings = Wait-ForWindow "FeatherShot.Settings" 3000
    if ($settings -eq [IntPtr]::Zero) {
        throw "Settings window did not reopen for light theme."
    }
    Start-Sleep -Milliseconds 400
    [JjjThemeSmoke]::ForceForeground($settings)
    Start-Sleep -Milliseconds 200
    Capture-Window $settings $LightOutputPath
    $lightLuma = Measure-MeanLuminance $LightOutputPath
    [void][JjjThemeSmoke]::SendMessage($settings, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)
    [void](Wait-ForWindowGone "FeatherShot.Settings" 2000)

    if ($lightLuma -le ($darkLuma + 20.0)) {
        throw "Expected pure_light Settings luminance ($([Math]::Round($lightLuma, 1))) to exceed aurora_purple ($([Math]::Round($darkLuma, 1))) by >20."
    }

    Write-Output ("Theme smoke test passed (Title='{0}', DarkLuma={1:N1}, LightLuma={2:N1}). Dark: {3} Light: {4}" -f $title, $darkLuma, $lightLuma, $DarkOutputPath, $LightOutputPath)
} finally {
    $s = [JjjThemeSmoke]::FindByClass("FeatherShot.Settings")
    if ($s -ne [IntPtr]::Zero) {
        [void][JjjThemeSmoke]::SendMessage($s, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)
    }
    if (-not [string]::IsNullOrWhiteSpace($originalTheme) -and -not [string]::IsNullOrWhiteSpace($ExePath) -and (Test-Path $ExePath)) {
        try { Invoke-JjjCli @("--theme", $originalTheme) } catch { }
    }
    if ($null -ne $launchedProc -and -not $launchedProc.HasExited) {
        $mainWin = [JjjThemeSmoke]::FindByClass("FeatherShot.MessageWindow")
        if ($mainWin -ne [IntPtr]::Zero) {
            [void][JjjThemeSmoke]::PostMessage($mainWin, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)
            $launchedProc.WaitForExit(3000) | Out-Null
        }
        if (-not $launchedProc.HasExited) {
            $launchedProc | Stop-Process -Force -ErrorAction SilentlyContinue
        }
    }
}
