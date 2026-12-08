param(
    [string]$ScreenshotDir = "",
    [string]$OutputPath = (Join-Path $env:TEMP "jjj-overlay-smoke.png"),
    [string]$PreviewOutputPath = (Join-Path $env:TEMP "jjj-preview-smoke.png"),
    [string]$TrayOutputPath = (Join-Path $env:TEMP "jjj-tray-smoke.png"),
    [string]$ExePath = ""
)

$ErrorActionPreference = "Stop"

if (-not [string]::IsNullOrWhiteSpace($ScreenshotDir)) {
    New-Item -ItemType Directory -Force $ScreenshotDir | Out-Null
    if (-not $PSBoundParameters.ContainsKey("OutputPath")) {
        $OutputPath = Join-Path $ScreenshotDir "overlay-capture.png"
    }
    if (-not $PSBoundParameters.ContainsKey("PreviewOutputPath")) {
        $PreviewOutputPath = Join-Path $ScreenshotDir "preview-toast.png"
    }
    if (-not $PSBoundParameters.ContainsKey("TrayOutputPath")) {
        $TrayOutputPath = Join-Path $ScreenshotDir "tray-menu.png"
    }
}

Add-Type -AssemblyName System.Drawing
Add-Type -AssemblyName System.Windows.Forms
if (-not ("JjjOverlaySmoke" -as [type])) {
    Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class JjjOverlaySmoke {
    [StructLayout(LayoutKind.Sequential)]
    public struct Point { public int x; public int y; }
    [StructLayout(LayoutKind.Sequential)]
    public struct Rect { public int left; public int top; public int right; public int bottom; }
    [StructLayout(LayoutKind.Sequential)]
    public struct CursorInfo {
        public int size;
        public int flags;
        public IntPtr cursor;
        public Point screenPosition;
    }
    [DllImport("user32.dll")]
    public static extern void keybd_event(byte virtualKey, byte scanCode, uint flags, UIntPtr extraInfo);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    public static extern IntPtr FindWindow(string className, string windowName);
    public static IntPtr FindByClass(string className) { return FindWindow(className, null); }
    [DllImport("user32.dll")]
    public static extern bool PostMessage(IntPtr window, uint message, uint wParam, IntPtr lParam);
    [DllImport("user32.dll")]
    public static extern bool GetCursorInfo(ref CursorInfo info);
    [DllImport("user32.dll")]
    public static extern bool GetWindowRect(IntPtr window, out Rect rect);
    [DllImport("user32.dll")]
    public static extern IntPtr LoadCursor(IntPtr instance, IntPtr cursorName);
    [DllImport("user32.dll")]
    public static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")]
    public static extern void mouse_event(uint flags, uint dx, uint dy, uint data, UIntPtr extraInfo);
    [DllImport("user32.dll")]
    public static extern bool SetProcessDpiAwarenessContext(IntPtr value);
    [DllImport("user32.dll")]
    public static extern bool IsClipboardFormatAvailable(uint format);
    [DllImport("user32.dll")]
    public static extern bool OpenClipboard(IntPtr owner);
    [DllImport("user32.dll")]
    public static extern IntPtr GetClipboardData(uint format);
    [DllImport("user32.dll")]
    public static extern bool CloseClipboard();
    [DllImport("kernel32.dll")]
    public static extern IntPtr GlobalLock(IntPtr memory);
    [DllImport("kernel32.dll")]
    public static extern bool GlobalUnlock(IntPtr memory);
}
'@
}

[void][JjjOverlaySmoke]::SetProcessDpiAwarenessContext([IntPtr](-4))

function Wait-ForClass([string]$ClassName, [int]$TimeoutMs = 3000) {
    $sw = [Diagnostics.Stopwatch]::StartNew()
    while ($sw.ElapsedMilliseconds -lt $TimeoutMs) {
        $hwnd = [JjjOverlaySmoke]::FindByClass($ClassName)
        if ($hwnd -ne [IntPtr]::Zero) { return $hwnd }
        Start-Sleep -Milliseconds 30
    }
    return [IntPtr]::Zero
}

function Wait-ForClassGone([string]$ClassName, [int]$TimeoutMs = 2000) {
    $sw = [Diagnostics.Stopwatch]::StartNew()
    while ($sw.ElapsedMilliseconds -lt $TimeoutMs) {
        if ([JjjOverlaySmoke]::FindByClass($ClassName) -eq [IntPtr]::Zero) { return $true }
        Start-Sleep -Milliseconds 30
    }
    return $false
}

function Save-RegionScreenshot([int]$Left, [int]$Top, [int]$Width, [int]$Height, [string]$Path) {
    $dir = Split-Path -Parent $Path
    if (-not [string]::IsNullOrWhiteSpace($dir)) {
        New-Item -ItemType Directory -Force $dir | Out-Null
    }
    $bitmap = [System.Drawing.Bitmap]::new([Math]::Max(1, $Width), [Math]::Max(1, $Height))
    $graphics = [System.Drawing.Graphics]::FromImage($bitmap)
    try {
        $graphics.CopyFromScreen($Left, $Top, 0, 0, [System.Drawing.Size]::new($bitmap.Width, $bitmap.Height))
        $bitmap.Save($Path, [System.Drawing.Imaging.ImageFormat]::Png)
    } finally {
        $graphics.Dispose()
        $bitmap.Dispose()
    }
}

function Read-ClipboardText {
    $text = $null
    if ([JjjOverlaySmoke]::OpenClipboard([IntPtr]::Zero)) {
        try {
            $mem = [JjjOverlaySmoke]::GetClipboardData(13)
            if ($mem -ne [IntPtr]::Zero) {
                $ptr = [JjjOverlaySmoke]::GlobalLock($mem)
                if ($ptr -ne [IntPtr]::Zero) {
                    try {
                        $text = [Runtime.InteropServices.Marshal]::PtrToStringUni($ptr)
                    } finally {
                        [void][JjjOverlaySmoke]::GlobalUnlock($mem)
                    }
                }
            }
        } finally {
            [void][JjjOverlaySmoke]::CloseClipboard()
        }
    }
    return $text
}

$launchedProc = $null
$bounds = [System.Windows.Forms.SystemInformation]::VirtualScreen

try {
    if (-not (Get-Process -Name "JJJ" -ErrorAction SilentlyContinue)) {
        if (-not [string]::IsNullOrWhiteSpace($ExePath) -and (Test-Path $ExePath)) {
            $launchedProc = Start-Process -FilePath $ExePath -ArgumentList "--background" -PassThru
            if ((Wait-ForClass "FeatherShot.MessageWindow" 5000) -eq [IntPtr]::Zero) {
                throw "Launched JJJ.exe did not create FeatherShot.MessageWindow in time."
            }
            Start-Sleep -Milliseconds 300
        } else {
            throw "JJJ.exe must be running before this interactive smoke test (or pass -ExePath)."
        }
    }

    [JjjOverlaySmoke]::keybd_event(0x2C, 0, 0, [UIntPtr]::Zero)
    [JjjOverlaySmoke]::keybd_event(0x2C, 0, 2, [UIntPtr]::Zero)
    $overlay = Wait-ForClass "FeatherShot.CaptureOverlay" 3000
    if ($overlay -eq [IntPtr]::Zero) { throw "PrtSc did not create the capture overlay." }
    Start-Sleep -Milliseconds 250

    # Shift is a live toggle inside the overlay for Copy-Only mode.
    [void][JjjOverlaySmoke]::PostMessage($overlay, 0x0100, 0x10, [IntPtr]::Zero)
    Start-Sleep -Milliseconds 120

    $cursorInfo = [JjjOverlaySmoke+CursorInfo]::new()
    $cursorInfo.size = [Runtime.InteropServices.Marshal]::SizeOf($cursorInfo)
    [void][JjjOverlaySmoke]::GetCursorInfo([ref]$cursorInfo)
    $crossCursor = [JjjOverlaySmoke]::LoadCursor([IntPtr]::Zero, [IntPtr]32515)
    if ($cursorInfo.cursor -ne $crossCursor) { throw "Capture overlay cursor is not IDC_CROSS." }

    [void][JjjOverlaySmoke]::SetCursorPos(180, 180)
    [JjjOverlaySmoke]::mouse_event(0x0002, 0, 0, 0, [UIntPtr]::Zero)
    foreach ($step in 1..20) {
        [void][JjjOverlaySmoke]::SetCursorPos(180 + $step * 28, 180 + $step * 16)
        Start-Sleep -Milliseconds 16
    }
    Start-Sleep -Milliseconds 150
    Save-RegionScreenshot $bounds.Left $bounds.Top $bounds.Width $bounds.Height $OutputPath

    [JjjOverlaySmoke]::mouse_event(0x0004, 0, 0, 0, [UIntPtr]::Zero)
    if (-not (Wait-ForClassGone "FeatherShot.CaptureOverlay" 2000)) {
        throw "Region capture did not finish on mouse release."
    }

    $preview = Wait-ForClass "FeatherShot.CapturePreview" 2500
    if ($preview -eq [IntPtr]::Zero) { throw "Capture preview was not shown after capture." }
    Start-Sleep -Milliseconds 200

    if (-not [JjjOverlaySmoke]::IsClipboardFormatAvailable(8)) {
        throw "Clipboard lost the Windows CF_DIB image format."
    }
    if ([JjjOverlaySmoke]::IsClipboardFormatAvailable(13)) {
        throw "Default image copy exposed path text and can hijack paste in image-capable apps."
    }

    $previewRect = [JjjOverlaySmoke+Rect]::new()
    [void][JjjOverlaySmoke]::GetWindowRect($preview, [ref]$previewRect)
    if ($previewRect.right -le $bounds.Left -or $previewRect.left -ge $bounds.Right -or
        $previewRect.bottom -le $bounds.Top -or $previewRect.top -ge $bounds.Bottom) {
        throw "Capture preview was positioned outside the virtual desktop."
    }
    $pad = 24
    $capLeft = [Math]::Max($bounds.Left, $previewRect.left - $pad)
    $capTop = [Math]::Max($bounds.Top, $previewRect.top - $pad)
    $capRight = [Math]::Min($bounds.Right, $previewRect.right + $pad)
    $capBottom = [Math]::Min($bounds.Bottom, $previewRect.bottom + $pad)
    Save-RegionScreenshot $capLeft $capTop ($capRight - $capLeft) ($capBottom - $capTop) $PreviewOutputPath

    # Preview Toast v2: PreviewCopyAs = 207 opens the Copy As glass menu
    # (items: 0=Copy Path, 1=Copy WSL Path, 2=Copy Markdown, 3=Copy Base64).
    [void][JjjOverlaySmoke]::PostMessage($preview, 0x0111, 207, [IntPtr]::Zero)
    $copyAsMenu = Wait-ForClass "FeatherShot.GlassTrayMenu" 1500
    if ($copyAsMenu -eq [IntPtr]::Zero) {
        throw "Preview Copy As glass menu did not open."
    }
    Start-Sleep -Milliseconds 100
    [void][JjjOverlaySmoke]::PostMessage($copyAsMenu, 0x0100, 0x28, [IntPtr]::Zero) # VK_DOWN -> Copy Path
    Start-Sleep -Milliseconds 60
    [void][JjjOverlaySmoke]::PostMessage($copyAsMenu, 0x0100, 0x28, [IntPtr]::Zero) # VK_DOWN -> Copy WSL Path
    Start-Sleep -Milliseconds 60
    [void][JjjOverlaySmoke]::PostMessage($copyAsMenu, 0x0100, 0x0D, [IntPtr]::Zero) # VK_RETURN
    Start-Sleep -Milliseconds 350

    $terminalClipboard = Read-ClipboardText
    if ($terminalClipboard -notmatch "^'/mnt/[a-z]/.+\.png'$") {
        throw "Clipboard did not expose a WSL-compatible PNG path: $terminalClipboard"
    }
    $linuxClipboardPath = $terminalClipboard.Trim("'")
    $winBridgePath = ($linuxClipboardPath -replace '^/mnt/([a-z])/', '$1:\') -replace '/', '\'
    if (-not (Test-Path $winBridgePath)) {
        throw "Clipboard bridge file does not exist on Windows: $winBridgePath"
    }
    if (Get-Command wsl.exe -ErrorAction SilentlyContinue) {
        & wsl.exe -e test -f $linuxClipboardPath 2>$null
        if ($LASTEXITCODE -ne 0) {
            Write-Warning "wsl.exe check returned $LASTEXITCODE for $linuxClipboardPath (Windows file verified at $winBridgePath)."
        }
    }

    # PreviewCopyImage = 205 restores image-only clipboard contents.
    [void][JjjOverlaySmoke]::PostMessage($preview, 0x0111, 205, [IntPtr]::Zero)
    Start-Sleep -Milliseconds 250
    if (-not [JjjOverlaySmoke]::IsClipboardFormatAvailable(8) -or
        [JjjOverlaySmoke]::IsClipboardFormatAvailable(13)) {
        throw "Copy Image did not restore an image-only clipboard after explicit path copy."
    }

    if (-not (Get-Process -Name "JJJ" -ErrorAction SilentlyContinue)) {
        throw "JJJ.exe exited during overlay interaction."
    }

    # Open Tray Menu v2 via kTrayCallback (WM_APP + 1 = 0x8001, WM_CONTEXTMENU = 0x007B).
    $main = [JjjOverlaySmoke]::FindByClass("FeatherShot.MessageWindow")
    if ($main -eq [IntPtr]::Zero) { throw "Main message window was not found." }
    [void][JjjOverlaySmoke]::PostMessage($main, 0x8001, 1, [IntPtr]0x007B)
    $trayMenu = Wait-ForClass "FeatherShot.GlassTrayMenu" 1500
    if ($trayMenu -eq [IntPtr]::Zero) { throw "Glass tray menu was not shown." }
    Start-Sleep -Milliseconds 150
    $trayRect = [JjjOverlaySmoke+Rect]::new()
    [void][JjjOverlaySmoke]::GetWindowRect($trayMenu, [ref]$trayRect)
    $tLeft = [Math]::Max($bounds.Left, $trayRect.left - $pad)
    $tTop = [Math]::Max($bounds.Top, $trayRect.top - $pad)
    $tRight = [Math]::Min($bounds.Right, $trayRect.right + $pad)
    $tBottom = [Math]::Min($bounds.Bottom, $trayRect.bottom + $pad)
    Save-RegionScreenshot $tLeft $tTop ($tRight - $tLeft) ($tBottom - $tTop) $TrayOutputPath
    [void][JjjOverlaySmoke]::PostMessage($trayMenu, 0x0100, 0x1B, [IntPtr]::Zero)

    Write-Output "Overlay smoke test passed. Preview rect: $($previewRect.left),$($previewRect.top),$($previewRect.right),$($previewRect.bottom). Overlay: $OutputPath Preview: $PreviewOutputPath Tray: $TrayOutputPath"
} finally {
    $ov = [JjjOverlaySmoke]::FindByClass("FeatherShot.CaptureOverlay")
    if ($ov -ne [IntPtr]::Zero) {
        [void][JjjOverlaySmoke]::PostMessage($ov, 0x0100, 0x1B, [IntPtr]::Zero)
    }
    $tm = [JjjOverlaySmoke]::FindByClass("FeatherShot.GlassTrayMenu")
    if ($tm -ne [IntPtr]::Zero) {
        [void][JjjOverlaySmoke]::PostMessage($tm, 0x0100, 0x1B, [IntPtr]::Zero)
    }
    if ($null -ne $launchedProc -and -not $launchedProc.HasExited) {
        $mainWin = [JjjOverlaySmoke]::FindByClass("FeatherShot.MessageWindow")
        if ($mainWin -ne [IntPtr]::Zero) {
            [void][JjjOverlaySmoke]::PostMessage($mainWin, 0x0010, 0, [IntPtr]::Zero)
            $launchedProc.WaitForExit(3000) | Out-Null
        }
        if (-not $launchedProc.HasExited) {
            $launchedProc | Stop-Process -Force -ErrorAction SilentlyContinue
        }
    }
}
