param(
    [string]$OutputPath = (Join-Path $env:TEMP "feathershot-overlay-smoke.png"),
    [string]$PreviewOutputPath = (Join-Path $env:TEMP "jiejiejie-preview-smoke.png"),
    [string]$TrayOutputPath = (Join-Path $env:TEMP "jiejiejie-tray-smoke.png")
)

$ErrorActionPreference = "Stop"
$ProductName = "$([char]0x6377)$([char]0x622A)$([char]0x6840)"
Add-Type -AssemblyName System.Drawing
Add-Type -AssemblyName System.Windows.Forms
Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class FeatherOverlaySmoke {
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

[void][FeatherOverlaySmoke]::SetProcessDpiAwarenessContext([IntPtr](-4))

if (-not (Get-Process $ProductName -ErrorAction SilentlyContinue)) {
    throw "捷截桀 must be running before this interactive smoke test."
}

[FeatherOverlaySmoke]::keybd_event(0x2C, 0, 0, [UIntPtr]::Zero)
[FeatherOverlaySmoke]::keybd_event(0x2C, 0, 2, [UIntPtr]::Zero)
Start-Sleep -Milliseconds 2200
$overlay = [FeatherOverlaySmoke]::FindWindow("FeatherShot.CaptureOverlay", $ProductName)
if ($overlay -eq [IntPtr]::Zero) { throw "PrtSc did not create the capture overlay." }

# Shift is a live toggle inside the overlay. This capture should therefore use
# copy-only mode, which is also visible in the top status pill.
[void][FeatherOverlaySmoke]::PostMessage($overlay, 0x0100, 0x10, [IntPtr]::Zero)
Start-Sleep -Milliseconds 100

$cursorInfo = [FeatherOverlaySmoke+CursorInfo]::new()
$cursorInfo.size = [Runtime.InteropServices.Marshal]::SizeOf($cursorInfo)
[void][FeatherOverlaySmoke]::GetCursorInfo([ref]$cursorInfo)
$crossCursor = [FeatherOverlaySmoke]::LoadCursor([IntPtr]::Zero, [IntPtr]32515)
if ($cursorInfo.cursor -ne $crossCursor) { throw "Capture overlay cursor is not IDC_CROSS." }

[void][FeatherOverlaySmoke]::SetCursorPos(180, 180)
[FeatherOverlaySmoke]::mouse_event(0x0002, 0, 0, 0, [UIntPtr]::Zero)
foreach ($step in 1..20) {
    [void][FeatherOverlaySmoke]::SetCursorPos(180 + $step * 28, 180 + $step * 16)
    Start-Sleep -Milliseconds 16
}
Start-Sleep -Milliseconds 120

$bounds = [System.Windows.Forms.SystemInformation]::VirtualScreen
$bitmap = [System.Drawing.Bitmap]::new($bounds.Width, $bounds.Height)
$graphics = [System.Drawing.Graphics]::FromImage($bitmap)
$graphics.CopyFromScreen($bounds.Left, $bounds.Top, 0, 0, $bounds.Size)
$graphics.Dispose()
$bitmap.Save($OutputPath, [System.Drawing.Imaging.ImageFormat]::Png)
$bitmap.Dispose()

[FeatherOverlaySmoke]::mouse_event(0x0004, 0, 0, 0, [UIntPtr]::Zero)
Start-Sleep -Milliseconds 500
$overlayAfterDrag = [FeatherOverlaySmoke]::FindWindow("FeatherShot.CaptureOverlay", $ProductName)
if ($overlayAfterDrag -ne [IntPtr]::Zero) { throw "Region capture did not finish on mouse release." }
$preview = [FeatherOverlaySmoke]::FindWindow("FeatherShot.CapturePreview", $ProductName)
if ($preview -eq [IntPtr]::Zero) { throw "Capture preview was not shown after capture." }
if (-not [FeatherOverlaySmoke]::IsClipboardFormatAvailable(8)) {
    throw "Clipboard lost the Windows CF_DIB image format."
}
if ([FeatherOverlaySmoke]::IsClipboardFormatAvailable(13)) {
    throw "Default image copy exposed path text and can hijack paste in image-capable apps."
}
# Path copy is an explicit user action. It must replace, rather than accompany,
# the default image formats; Copy Image then restores image-only contents.
[void][FeatherOverlaySmoke]::PostMessage($preview, 0x0111, 204, [IntPtr]::Zero)
Start-Sleep -Milliseconds 400
$terminalClipboard = $null
if ([FeatherOverlaySmoke]::OpenClipboard([IntPtr]::Zero)) {
    $clipboardMemory = [FeatherOverlaySmoke]::GetClipboardData(13)
    $clipboardPointer = [FeatherOverlaySmoke]::GlobalLock($clipboardMemory)
    if ($clipboardPointer -ne [IntPtr]::Zero) {
        $terminalClipboard = [Runtime.InteropServices.Marshal]::PtrToStringUni($clipboardPointer)
        [void][FeatherOverlaySmoke]::GlobalUnlock($clipboardMemory)
    }
    [void][FeatherOverlaySmoke]::CloseClipboard()
}
if ($terminalClipboard -notmatch "^'/mnt/[a-z]/.+\.png'$") {
    throw "Clipboard did not expose a WSL-compatible PNG path: $terminalClipboard"
}
$linuxClipboardPath = $terminalClipboard.Trim("'")
& wsl.exe -e test -f $linuxClipboardPath
if ($LASTEXITCODE -ne 0) { throw "Clipboard bridge file is not accessible from WSL: $linuxClipboardPath" }
[void][FeatherOverlaySmoke]::PostMessage($preview, 0x0111, 201, [IntPtr]::Zero)
Start-Sleep -Milliseconds 200
if (-not [FeatherOverlaySmoke]::IsClipboardFormatAvailable(8) -or
    [FeatherOverlaySmoke]::IsClipboardFormatAvailable(13)) {
    throw "Copy Image did not restore an image-only clipboard after explicit path copy."
}
$previewRect = [FeatherOverlaySmoke+Rect]::new()
[void][FeatherOverlaySmoke]::GetWindowRect($preview, [ref]$previewRect)
if ($previewRect.right -le $bounds.Left -or $previewRect.left -ge $bounds.Right -or
    $previewRect.bottom -le $bounds.Top -or $previewRect.top -ge $bounds.Bottom) {
    throw "Capture preview was positioned outside the virtual desktop."
}
$previewBitmap = [System.Drawing.Bitmap]::new($bounds.Width, $bounds.Height)
$previewGraphics = [System.Drawing.Graphics]::FromImage($previewBitmap)
$previewGraphics.CopyFromScreen($bounds.Left, $bounds.Top, 0, 0, $bounds.Size)
$previewGraphics.Dispose()
$previewBitmap.Save($PreviewOutputPath, [System.Drawing.Imaging.ImageFormat]::Png)
$previewBitmap.Dispose()
if (-not (Get-Process $ProductName -ErrorAction SilentlyContinue)) {
    throw "捷截桀 exited during overlay interaction."
}

$main = [FeatherOverlaySmoke]::FindWindow("FeatherShot.MessageWindow", $ProductName)
if ($main -eq [IntPtr]::Zero) { throw "Main message window was not found." }
[void][FeatherOverlaySmoke]::PostMessage($main, 0x8001, 1, [IntPtr]0x007B)
Start-Sleep -Milliseconds 250
$trayMenu = [FeatherOverlaySmoke]::FindWindow("FeatherShot.GlassTrayMenu", $ProductName)
if ($trayMenu -eq [IntPtr]::Zero) { throw "Glass tray menu was not shown." }
$trayBitmap = [System.Drawing.Bitmap]::new($bounds.Width, $bounds.Height)
$trayGraphics = [System.Drawing.Graphics]::FromImage($trayBitmap)
$trayGraphics.CopyFromScreen($bounds.Left, $bounds.Top, 0, 0, $bounds.Size)
$trayGraphics.Dispose()
$trayBitmap.Save($TrayOutputPath, [System.Drawing.Imaging.ImageFormat]::Png)
$trayBitmap.Dispose()
[void][FeatherOverlaySmoke]::PostMessage($trayMenu, 0x0100, 0x1B, [IntPtr]::Zero)

Write-Output "Overlay smoke test passed. Preview rect: $($previewRect.left),$($previewRect.top),$($previewRect.right),$($previewRect.bottom). Overlay: $OutputPath Preview: $PreviewOutputPath Tray: $TrayOutputPath"
