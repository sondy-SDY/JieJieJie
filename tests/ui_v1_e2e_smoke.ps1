param(
    [string]$ExePath = "",
    [string]$ScreenshotDir = (Join-Path $env:TEMP "jjj-v1-e2e-screenshots"),
    [int]$ApiPort = 0
)

$ErrorActionPreference = "Stop"

$RepoRoot = Split-Path -Parent $PSScriptRoot
if ([string]::IsNullOrWhiteSpace($ExePath)) {
    $candidates = @(
        (Join-Path $RepoRoot "out/build/x64/Release/JJJ.exe"),
        (Join-Path $RepoRoot "out/build/x64/Debug/JJJ.exe"),
        (Join-Path $env:LOCALAPPDATA "JJJ/JJJ.exe")
    )
    foreach ($candidate in $candidates) {
        if (Test-Path $candidate) { $ExePath = $candidate; break }
    }
}
if ([string]::IsNullOrWhiteSpace($ExePath) -or -not (Test-Path $ExePath)) {
    throw "Could not locate JJJ.exe. Build first or pass -ExePath."
}
$ExePath = (Resolve-Path $ExePath).Path
New-Item -ItemType Directory -Force $ScreenshotDir | Out-Null
$ScreenshotDir = (Resolve-Path $ScreenshotDir).Path

Add-Type -AssemblyName System.Drawing
Add-Type -AssemblyName System.Windows.Forms
if (-not ("JjjE2eSmoke" -as [type])) {
    Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
using System.Text;

public static class JjjE2eSmoke {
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
    [DllImport("user32.dll")]
    public static extern bool SetCursorPos(int x, int y);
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
}
'@
}

[void][JjjE2eSmoke]::SetProcessDpiAwarenessContext([IntPtr](-4))

function Get-FreeLoopbackPort {
    $listener = [System.Net.Sockets.TcpListener]::new([System.Net.IPAddress]::Loopback, 0)
    $listener.Start()
    $port = ([System.Net.IPEndPoint]$listener.LocalEndpoint).Port
    $listener.Stop()
    return $port
}

function Invoke-LocalApi {
    param(
        [string]$Method,
        [string]$Uri,
        [string]$BearerToken = "",
        [int]$TimeoutMs = 4000
    )
    $req = [System.Net.HttpWebRequest]::Create($Uri)
    $req.Method = $Method
    $req.Timeout = $TimeoutMs
    $req.ReadWriteTimeout = $TimeoutMs
    $req.KeepAlive = $false
    if (-not [string]::IsNullOrEmpty($BearerToken)) {
        $req.Headers.Add("Authorization", "Bearer $BearerToken")
    }
    if ($Method -eq "POST") {
        $req.ContentLength = 0
    }
    $statusCode = 0
    $body = ""
    try {
        $resp = [System.Net.HttpWebResponse]$req.GetResponse()
        try {
            $statusCode = [int]$resp.StatusCode
            $reader = [System.IO.StreamReader]::new($resp.GetResponseStream(), [System.Text.Encoding]::UTF8)
            try { $body = $reader.ReadToEnd() } finally { $reader.Dispose() }
        } finally {
            $resp.Close()
        }
    } catch [System.Net.WebException] {
        if ($null -ne $_.Exception.Response) {
            $errResp = [System.Net.HttpWebResponse]$_.Exception.Response
            try {
                $statusCode = [int]$errResp.StatusCode
                $reader = [System.IO.StreamReader]::new($errResp.GetResponseStream(), [System.Text.Encoding]::UTF8)
                try { $body = $reader.ReadToEnd() } finally { $reader.Dispose() }
            } finally {
                $errResp.Close()
            }
        } else {
            throw
        }
    }
    return [PSCustomObject]@{
        StatusCode = $statusCode
        Body       = $body
    }
}

function Invoke-JjjCli([string[]]$Arguments) {
    $proc = Start-Process -FilePath $ExePath -ArgumentList $Arguments -PassThru
    if (-not $proc.WaitForExit(5000)) {
        try { $proc | Stop-Process -Force -ErrorAction SilentlyContinue } catch { }
        throw "CLI command timed out: $($Arguments -join ' ')"
    }
}

function Run-OnStaThread([scriptblock]$Action) {
    if ([System.Threading.Thread]::CurrentThread.ApartmentState -eq [System.Threading.ApartmentState]::STA) {
        & $Action
        return
    }
    $err = $null
    $thread = [System.Threading.Thread]::new([System.Threading.ThreadStart]{
        try { & $Action } catch { $err = $_ }
    })
    $thread.SetApartmentState([System.Threading.ApartmentState]::STA)
    $thread.Start()
    $thread.Join()
    if ($null -ne $err) { throw $err }
}

function Wait-ForWindow([string]$ClassName, [int]$TimeoutMs = 4000) {
    $sw = [Diagnostics.Stopwatch]::StartNew()
    while ($sw.ElapsedMilliseconds -lt $TimeoutMs) {
        $hwnd = [JjjE2eSmoke]::FindByClass($ClassName)
        if ($hwnd -ne [IntPtr]::Zero) { return $hwnd }
        Start-Sleep -Milliseconds 35
    }
    return [IntPtr]::Zero
}

function Wait-ForWindowGone([string]$ClassName, [int]$TimeoutMs = 3000) {
    $sw = [Diagnostics.Stopwatch]::StartNew()
    while ($sw.ElapsedMilliseconds -lt $TimeoutMs) {
        if ([JjjE2eSmoke]::FindByClass($ClassName) -eq [IntPtr]::Zero) { return $true }
        Start-Sleep -Milliseconds 35
    }
    return $false
}

function Wait-ForThreadWindow([IntPtr]$MainHwnd, [string]$ClassName, [int]$TimeoutMs = 3000) {
    $sw = [Diagnostics.Stopwatch]::StartNew()
    while ($sw.ElapsedMilliseconds -lt $TimeoutMs) {
        $hwnd = [JjjE2eSmoke]::FindThreadWindow($MainHwnd, $ClassName)
        if ($hwnd -ne [IntPtr]::Zero) { return $hwnd }
        Start-Sleep -Milliseconds 35
    }
    return [IntPtr]::Zero
}

function Wait-ForThreadWindowGone([IntPtr]$MainHwnd, [string]$ClassName, [int]$TimeoutMs = 2500) {
    $sw = [Diagnostics.Stopwatch]::StartNew()
    while ($sw.ElapsedMilliseconds -lt $TimeoutMs) {
        if ([JjjE2eSmoke]::FindThreadWindow($MainHwnd, $ClassName) -eq [IntPtr]::Zero) { return $true }
        Start-Sleep -Milliseconds 35
    }
    return $false
}

function Capture-WindowRect([IntPtr]$Window, [string]$Path, [int]$Margin = 0) {
    $rect = [JjjE2eSmoke+Rect]::new()
    if (-not [JjjE2eSmoke]::GetWindowRect($Window, [ref]$rect)) {
        throw "Could not read window bounds for screenshot: $Path"
    }
    $bounds = [System.Windows.Forms.SystemInformation]::VirtualScreen
    $left = [Math]::Max($bounds.Left, $rect.left - $Margin)
    $top = [Math]::Max($bounds.Top, $rect.top - $Margin)
    $right = [Math]::Min($bounds.Right, $rect.right + $Margin)
    $bottom = [Math]::Min($bounds.Bottom, $rect.bottom + $Margin)
    $w = [Math]::Max(1, $right - $left)
    $h = [Math]::Max(1, $bottom - $top)
    $bmp = [System.Drawing.Bitmap]::new($w, $h)
    $gfx = [System.Drawing.Graphics]::FromImage($bmp)
    try {
        $gfx.CopyFromScreen($left, $top, 0, 0, [System.Drawing.Size]::new($w, $h))
        $bmp.Save($Path, [System.Drawing.Imaging.ImageFormat]::Png)
    } finally {
        $gfx.Dispose()
        $bmp.Dispose()
    }
}

function Capture-VirtualScreen([string]$Path) {
    $bounds = [System.Windows.Forms.SystemInformation]::VirtualScreen
    $bmp = [System.Drawing.Bitmap]::new($bounds.Width, $bounds.Height)
    $gfx = [System.Drawing.Graphics]::FromImage($bmp)
    try {
        $gfx.CopyFromScreen($bounds.Left, $bounds.Top, 0, 0, $bounds.Size)
        $bmp.Save($Path, [System.Drawing.Imaging.ImageFormat]::Png)
    } finally {
        $gfx.Dispose()
        $bmp.Dispose()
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

function Mouse-Param([int]$X, [int]$Y) {
    return [IntPtr](($Y -shl 16) -bor ($X -band 0xffff))
}

function Assert-VisibleNonCloaked([IntPtr]$Window, [string]$Label) {
    if (-not [JjjE2eSmoke]::IsWindowVisible($Window)) {
        throw "$Label window exists but is not visible."
    }
    $cloaked = 0
    [void][JjjE2eSmoke]::DwmGetWindowAttribute($Window, 14, [ref]$cloaked, 4)
    if ($cloaked -ne 0) {
        throw "$Label window is DWM-cloaked (value $cloaked)."
    }
}

# --- Isolated Environment & Backup Setup ---
$RunId = [Guid]::NewGuid().ToString("N").Substring(0, 8)
$TempRoot = Join-Path $env:TEMP "jjj-e2e-$RunId"
$TempLocalAppData = Join-Path $TempRoot "LocalAppData"
$TempCaptures = Join-Path $TempRoot "Captures"
New-Item -ItemType Directory -Force $TempLocalAppData | Out-Null
New-Item -ItemType Directory -Force $TempCaptures | Out-Null

$OriginalLocalAppDataEnv = $env:LOCALAPPDATA
$RealLocalAppData = [Environment]::GetFolderPath("LocalApplicationData")
$RealDataDir = Join-Path $RealLocalAppData "JJJ"
$DataBackupDir = Join-Path $RealLocalAppData "JJJ.e2e-backup-$RunId"
$MovedExistingData = $false
$HadExistingData = Test-Path $RealDataDir

# Preserve HKCU Run entry for JJJ so test launch_at_login=0 never disturbs user preference.
$RunRegPath = "HKCU:\Software\Microsoft\Windows\CurrentVersion\Run"
$HadRunValue = $false
$SavedRunValue = $null
if (Test-Path $RunRegPath) {
    $runProps = Get-ItemProperty -Path $RunRegPath -ErrorAction SilentlyContinue
    if ($null -ne $runProps -and $runProps.PSObject.Properties.Name -contains "JJJ") {
        $HadRunValue = $true
        $SavedRunValue = $runProps.JJJ
    }
}

# Record any pre-existing JJJ / legacy instance (they share Local\FeatherShot.SingleInstance.v1)
# so we can stop it cleanly for isolation and restore afterwards.
$LegacyProductName = "$([char]0x6377)$([char]0x622A)$([char]0x6840)"
$PreviousJjjExe = $null
$existingProcs = @(Get-Process -Name "JJJ", $LegacyProductName, "FeatherShot" -ErrorAction SilentlyContinue)
if ($existingProcs.Count -gt 0) {
    try { $PreviousJjjExe = $existingProcs[0].MainModule.FileName } catch { }
    $existingProcs | Stop-Process -Force
    $existingProcs | Wait-Process -Timeout 5 -ErrorAction SilentlyContinue
    Start-Sleep -Milliseconds 250
}

if ($ApiPort -le 0) { $ApiPort = Get-FreeLoopbackPort }
$ApiToken = "e2etoken" + [Guid]::NewGuid().ToString("N").Substring(0, 24)
$BaseUrl = "http://127.0.0.1:$ApiPort"

$testProc = $null
$savedShots = [System.Collections.Generic.List[string]]::new()

try {
    # Isolate Config::DataDirectory() (SHGetKnownFolderPath FOLDERID_LocalAppData) + %LOCALAPPDATA%.
    if ($HadExistingData) {
        Move-Item -Path $RealDataDir -Destination $DataBackupDir -Force
        $MovedExistingData = $true
    }
    $env:LOCALAPPDATA = $TempLocalAppData

    $iniContent = @"
[general]
language=en
theme=aurora_purple
theme_follow_system=0
launch_at_login=0
reduced_motion=0

[capture]
save_by_default=1
play_sound=0
show_cursor=0
default_edit_stage=0
directory=$TempCaptures
export_format=png
jpeg_quality=92
filename_template=JJJ_{yyyy}-{MM}-{dd}_{HH}-{mm}-{ss}
delay_seconds=3

[api]
enabled=1
port=$ApiPort
token=$ApiToken

[history]
enabled=1
incognito=0
max_items=50
retention_days=7

[pins]
restore_session=0
show_hover_bar=1
default_shadow=1
"@

    foreach ($dir in @($RealDataDir, (Join-Path $TempLocalAppData "JJJ"))) {
        New-Item -ItemType Directory -Force $dir | Out-Null
        [System.IO.File]::WriteAllText((Join-Path $dir "settings.ini"), $iniContent, [System.Text.Encoding]::Unicode)
    }

    # 1. Launch isolated JJJ.exe --background.
    Write-Host "[1/6] Launching isolated JJJ.exe on API port $ApiPort..."
    $testProc = Start-Process -FilePath $ExePath -ArgumentList "--background" -PassThru
    $main = Wait-ForWindow "FeatherShot.MessageWindow" 6000
    if ($main -eq [IntPtr]::Zero) {
        throw "JJJ.exe failed to create FeatherShot.MessageWindow within 6s."
    }

    # Wait for Local HTTP API readiness.
    $apiReady = $false
    $swReady = [Diagnostics.Stopwatch]::StartNew()
    while ($swReady.ElapsedMilliseconds -lt 6000) {
        try {
            $probe = Invoke-LocalApi -Method "GET" -Uri "$BaseUrl/v1/status" -TimeoutMs 1000
            if ($probe.StatusCode -eq 200) { $apiReady = $true; break }
        } catch { }
        Start-Sleep -Milliseconds 100
    }
    if (-not $apiReady) {
        throw "Local HTTP API did not become ready at $BaseUrl/v1/status."
    }

    # 2. Local HTTP API v1 & v2 verification.
    Write-Host "[2/6] Verifying Local HTTP API (/v1/status, /v2/status, 401 auth, /v2/history, /v2/pin/clipboard)..."
    $v1 = Invoke-LocalApi -Method "GET" -Uri "$BaseUrl/v1/status"
    if ($v1.StatusCode -ne 200) { throw "GET /v1/status expected 200, got $($v1.StatusCode)" }
    if ($v1.Body.Contains($ApiToken)) { throw "SECURITY: GET /v1/status leaked API token!" }
    $v1Json = $v1.Body | ConvertFrom-Json
    if (-not $v1Json.ok -or $v1Json.app -ne "JJJ" -or $v1Json.version -ne "1.0.0") {
        throw "GET /v1/status payload mismatch: $($v1.Body)"
    }

    $v2 = Invoke-LocalApi -Method "GET" -Uri "$BaseUrl/v2/status"
    if ($v2.StatusCode -ne 200) { throw "GET /v2/status expected 200, got $($v2.StatusCode)" }
    if ($v2.Body.Contains($ApiToken)) { throw "SECURITY: GET /v2/status leaked API token!" }
    $v2Json = $v2.Body | ConvertFrom-Json
    if (-not $v2Json.ok -or $v2Json.app -ne "JJJ" -or $v2Json.version -ne "1.0.0" -or $v2Json.api_version -ne 2) {
        throw "GET /v2/status payload mismatch: $($v2.Body)"
    }

    # Unauthorized POST must return 401.
    $unauth1 = Invoke-LocalApi -Method "POST" -Uri "$BaseUrl/v2/capture?mode=region"
    if ($unauth1.StatusCode -ne 401) {
        throw "Unauthorized POST /v2/capture expected 401, got $($unauth1.StatusCode)"
    }
    $unauth2 = Invoke-LocalApi -Method "POST" -Uri "$BaseUrl/v2/pin/clipboard" -BearerToken "wrong-token-value"
    if ($unauth2.StatusCode -ne 401) {
        throw "Wrong-token POST /v2/pin/clipboard expected 401, got $($unauth2.StatusCode)"
    }

    # Trigger one fullscreen capture via API so History Gallery & Preview Toast v2 have real data.
    $capResp = Invoke-LocalApi -Method "POST" -Uri "$BaseUrl/v2/capture?mode=fullscreen" -BearerToken $ApiToken
    if ($capResp.StatusCode -ne 200) {
        throw "Authenticated POST /v2/capture?mode=fullscreen expected 200, got $($capResp.StatusCode): $($capResp.Body)"
    }
    $preview = Wait-ForWindow "FeatherShot.CapturePreview" 3500
    if ($preview -ne [IntPtr]::Zero) {
        Start-Sleep -Milliseconds 250
        $previewShot = Join-Path $ScreenshotDir "e2e-preview-toast.png"
        Capture-WindowRect $preview $previewShot 20
        $savedShots.Add($previewShot)
        [void][JjjE2eSmoke]::PostMessage($preview, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)
        [void](Wait-ForWindowGone "FeatherShot.CapturePreview" 1500)
    }

    # Authenticated GET /v2/history.
    $histResp = Invoke-LocalApi -Method "GET" -Uri "$BaseUrl/v2/history?limit=10" -BearerToken $ApiToken
    if ($histResp.StatusCode -ne 200) {
        throw "Authenticated GET /v2/history expected 200, got $($histResp.StatusCode): $($histResp.Body)"
    }
    $histJson = $histResp.Body | ConvertFrom-Json
    if ($null -eq $histJson.items) {
        throw "GET /v2/history response missing 'items' array: $($histResp.Body)"
    }

    # Authenticated POST /v2/pin/clipboard: color swatch card (#6366F1).
    Run-OnStaThread { [System.Windows.Forms.Clipboard]::SetText("#6366F1") }
    Start-Sleep -Milliseconds 120
    $pinColorResp = Invoke-LocalApi -Method "POST" -Uri "$BaseUrl/v2/pin/clipboard" -BearerToken $ApiToken
    if ($pinColorResp.StatusCode -ne 200) {
        throw "POST /v2/pin/clipboard (color) expected 200, got $($pinColorResp.StatusCode): $($pinColorResp.Body)"
    }
    $pinColorWin = Wait-ForThreadWindow $main "FeatherShot.PinWindow" 3000
    if ($pinColorWin -eq [IntPtr]::Zero) { throw "Color swatch PinWindow did not appear." }
    Start-Sleep -Milliseconds 200
    $pinColorShot = Join-Path $ScreenshotDir "e2e-pin-color.png"
    Capture-WindowRect $pinColorWin $pinColorShot 16
    $savedShots.Add($pinColorShot)
    $closePins1 = Invoke-LocalApi -Method "POST" -Uri "$BaseUrl/v2/pins/close" -BearerToken $ApiToken
    if ($closePins1.StatusCode -ne 200) { throw "POST /v2/pins/close expected 200, got $($closePins1.StatusCode)" }
    if (-not (Wait-ForThreadWindowGone $main "FeatherShot.PinWindow" 2000)) {
        throw "PinWindow did not close after POST /v2/pins/close."
    }

    # Authenticated POST /v2/pin/clipboard: synthetic test image.
    Run-OnStaThread {
        $img = [System.Drawing.Bitmap]::new(320, 180)
        $g = [System.Drawing.Graphics]::FromImage($img)
        try {
            $g.Clear([System.Drawing.Color]::FromArgb(24, 28, 48))
            $accentBrush = [System.Drawing.SolidBrush]::new([System.Drawing.Color]::FromArgb(116, 220, 255))
            $font = [System.Drawing.Font]::new("Segoe UI", 22, [System.Drawing.FontStyle]::Bold)
            try {
                $g.DrawString("JJJ v1.0 Pin", $font, $accentBrush, 42, 68)
            } finally {
                $font.Dispose()
                $accentBrush.Dispose()
            }
            [System.Windows.Forms.Clipboard]::SetImage($img)
        } finally {
            $g.Dispose()
            $img.Dispose()
        }
    }
    Start-Sleep -Milliseconds 120
    $pinImgResp = Invoke-LocalApi -Method "POST" -Uri "$BaseUrl/v2/pin/clipboard" -BearerToken $ApiToken
    if ($pinImgResp.StatusCode -ne 200) {
        throw "POST /v2/pin/clipboard (image) expected 200, got $($pinImgResp.StatusCode): $($pinImgResp.Body)"
    }
    $pinImgWin = Wait-ForThreadWindow $main "FeatherShot.PinWindow" 3000
    if ($pinImgWin -eq [IntPtr]::Zero) { throw "Image PinWindow did not appear." }
    Start-Sleep -Milliseconds 200
    $pinImgShot = Join-Path $ScreenshotDir "e2e-pin-image.png"
    Capture-WindowRect $pinImgWin $pinImgShot 16
    $savedShots.Add($pinImgShot)
    $closePins2 = Invoke-LocalApi -Method "POST" -Uri "$BaseUrl/v2/pins/close" -BearerToken $ApiToken
    if ($closePins2.StatusCode -ne 200) { throw "POST /v2/pins/close (2) expected 200, got $($closePins2.StatusCode)" }
    [void](Wait-ForThreadWindowGone $main "FeatherShot.PinWindow" 2000)

    # 3. Settings v2 screenshots across Dark/Light & EN/ZH via CLI switches.
    Write-Host "[3/6] Capturing Settings v2 screenshots (Dark/Light x EN/ZH)..."
    $settingsMatrix = @(
        @{ Lang = "en";    Theme = "aurora_purple"; File = "e2e-settings-dark-en.png" },
        @{ Lang = "en";    Theme = "pure_light";    File = "e2e-settings-light-en.png" },
        @{ Lang = "zh-CN"; Theme = "aurora_purple"; File = "e2e-settings-dark-zh.png" },
        @{ Lang = "zh-CN"; Theme = "pure_light";    File = "e2e-settings-light-zh.png" }
    )
    $lumaByFile = @{}
    foreach ($entry in $settingsMatrix) {
        Invoke-JjjCli @("--lang", $entry.Lang)
        Start-Sleep -Milliseconds 180
        Invoke-JjjCli @("--theme", $entry.Theme)
        Start-Sleep -Milliseconds 180
        Invoke-JjjCli @("--settings")
        $settingsWin = Wait-ForWindow "FeatherShot.Settings" 3500
        if ($settingsWin -eq [IntPtr]::Zero) {
            throw "CLI --settings failed to open FeatherShot.Settings ($($entry.Lang)/$($entry.Theme))."
        }
        Start-Sleep -Milliseconds 350
        Assert-VisibleNonCloaked $settingsWin "Settings ($($entry.Lang)/$($entry.Theme))"
        $settingsTitle = [JjjE2eSmoke]::ReadTitle($settingsWin)
        if ($settingsTitle -notlike "*JJJ*") {
            throw "Unexpected Settings title '$settingsTitle' for $($entry.Lang)."
        }
        [JjjE2eSmoke]::ForceForeground($settingsWin)
        Start-Sleep -Milliseconds 180
        $shotPath = Join-Path $ScreenshotDir $entry.File
        Capture-WindowRect $settingsWin $shotPath 0
        $savedShots.Add($shotPath)
        $lumaByFile[$entry.File] = Measure-MeanLuminance $shotPath
        [void][JjjE2eSmoke]::SendMessage($settingsWin, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)
        if (-not (Wait-ForWindowGone "FeatherShot.Settings" 2500)) {
            throw "Settings window did not close cleanly."
        }
    }
    if ($lumaByFile["e2e-settings-light-en.png"] -le ($lumaByFile["e2e-settings-dark-en.png"] + 20.0)) {
        throw ("Light Settings luminance ({0:N1}) was not significantly brighter than Dark ({1:N1})." -f $lumaByFile["e2e-settings-light-en.png"], $lumaByFile["e2e-settings-dark-en.png"])
    }

    # Reset to EN + Aurora Purple for History & Overlay screenshots.
    Invoke-JjjCli @("--lang", "en")
    Start-Sleep -Milliseconds 150
    Invoke-JjjCli @("--theme", "aurora_purple")
    Start-Sleep -Milliseconds 150

    # 4. History Gallery via CLI --history.
    Write-Host "[4/6] Capturing Capture History Gallery (--history)..."
    Invoke-JjjCli @("--history")
    $historyWin = Wait-ForWindow "JJJ.HistoryGallery" 3500
    if ($historyWin -eq [IntPtr]::Zero) {
        throw "CLI --history failed to open JJJ.HistoryGallery."
    }
    Start-Sleep -Milliseconds 400
    Assert-VisibleNonCloaked $historyWin "History Gallery"
    $histTitle = [JjjE2eSmoke]::ReadTitle($historyWin)
    if ($histTitle -notlike "*JJJ*") {
        throw "Unexpected History Gallery title: '$histTitle'"
    }
    [JjjE2eSmoke]::ForceForeground($historyWin)
    Start-Sleep -Milliseconds 180
    $histShot = Join-Path $ScreenshotDir "e2e-history-gallery.png"
    Capture-WindowRect $historyWin $histShot 0
    $savedShots.Add($histShot)
    [void][JjjE2eSmoke]::SendMessage($historyWin, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)
    if (-not (Wait-ForWindowGone "JJJ.HistoryGallery" 2500)) {
        throw "History Gallery did not close cleanly."
    }

    # 5. Capture Overlay Mode Bar + Loupe + Edit Stage via CLI --capture region --edit.
    Write-Host "[5/6] Capturing Overlay Mode Bar, 11x11 Loupe & Edit Stage (--capture region --edit)..."
    Invoke-JjjCli @("--capture", "region", "--edit")
    $overlay = Wait-ForWindow "FeatherShot.CaptureOverlay" 3500
    if ($overlay -eq [IntPtr]::Zero) {
        throw "CLI --capture region --edit failed to open FeatherShot.CaptureOverlay."
    }
    Start-Sleep -Milliseconds 300

    $ovRect = [JjjE2eSmoke+Rect]::new()
    [void][JjjE2eSmoke]::GetWindowRect($overlay, [ref]$ovRect)
    $ovW = $ovRect.right - $ovRect.left
    $ovH = $ovRect.bottom - $ovRect.top
    $aimX = $ovRect.left + [int]($ovW * 0.42)
    $aimY = $ovRect.top + [int]($ovH * 0.42)
    [void][JjjE2eSmoke]::SetCursorPos($aimX, $aimY)
    Start-Sleep -Milliseconds 220

    $overlayModeShot = Join-Path $ScreenshotDir "e2e-overlay-modebar-loupe.png"
    Capture-VirtualScreen $overlayModeShot
    $savedShots.Add($overlayModeShot)

    # Drag a clean selection to activate Edit Stage (handles + primary dock).
    $dragStartX = [int]($ovW * 0.25)
    $dragStartY = [int]($ovH * 0.22)
    $dragEndX = [int]($ovW * 0.65)
    $dragEndY = [int]($ovH * 0.62)
    $pStart = Mouse-Param $dragStartX $dragStartY
    $pMid = Mouse-Param ([int](($dragStartX + $dragEndX) / 2)) ([int](($dragStartY + $dragEndY) / 2))
    $pEnd = Mouse-Param $dragEndX $dragEndY
    [void][JjjE2eSmoke]::PostMessage($overlay, 0x0201, [IntPtr]1, $pStart) # WM_LBUTTONDOWN
    Start-Sleep -Milliseconds 40
    [void][JjjE2eSmoke]::PostMessage($overlay, 0x0200, [IntPtr]1, $pMid)   # WM_MOUSEMOVE
    Start-Sleep -Milliseconds 40
    [void][JjjE2eSmoke]::PostMessage($overlay, 0x0200, [IntPtr]1, $pEnd)   # WM_MOUSEMOVE
    Start-Sleep -Milliseconds 60
    [void][JjjE2eSmoke]::PostMessage($overlay, 0x0202, [IntPtr]0, $pEnd)   # WM_LBUTTONUP
    Start-Sleep -Milliseconds 260

    # Verify overlay remained open in Edit Stage, activate Arrow tool ('A') to show Contextual Property Pill.
    if ([JjjE2eSmoke]::FindByClass("FeatherShot.CaptureOverlay") -eq [IntPtr]::Zero) {
        throw "Overlay closed immediately instead of entering Edit Stage (--edit)."
    }
    [void][JjjE2eSmoke]::PostMessage($overlay, 0x0100, [IntPtr]0x41, [IntPtr]::Zero) # 'A' -> Arrow tool
    Start-Sleep -Milliseconds 220

    $overlayEditShot = Join-Path $ScreenshotDir "e2e-overlay-edit-stage.png"
    Capture-VirtualScreen $overlayEditShot
    $savedShots.Add($overlayEditShot)

    # Two-step Esc in Edit Stage: first Esc returns to Select tool, second Esc cancels overlay.
    [void][JjjE2eSmoke]::PostMessage($overlay, 0x0100, [IntPtr]0x1B, [IntPtr]::Zero)
    Start-Sleep -Milliseconds 140
    [void][JjjE2eSmoke]::PostMessage($overlay, 0x0100, [IntPtr]0x1B, [IntPtr]::Zero)
    if (-not (Wait-ForWindowGone "FeatherShot.CaptureOverlay" 2500)) {
        throw "Capture overlay did not cancel cleanly after two-step Esc."
    }

    # 6. Clean shutdown verification.
    Write-Host "[6/6] Shutting down isolated JJJ.exe cleanly..."
    [void][JjjE2eSmoke]::PostMessage($main, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)
    if (-not $testProc.WaitForExit(5000)) {
        throw "JJJ.exe did not exit cleanly within 5s after WM_CLOSE."
    }

    Write-Output "PASS: JJJ v1.0 E2E smoke suite succeeded (API v1/v2, auth 401, pins, Settings v2 Dark/Light EN/ZH, History Gallery, Overlay Mode Bar + Loupe + Edit Stage, clean shutdown)."
    Write-Output "Screenshots saved to ${ScreenshotDir}:"
    foreach ($shot in $savedShots) {
        Write-Output "  - $shot"
    }
} finally {
    # Close any open overlay/settings/history windows and ensure test JJJ.exe is terminated.
    foreach ($cls in @("FeatherShot.CaptureOverlay", "FeatherShot.Settings", "JJJ.HistoryGallery", "FeatherShot.CapturePreview", "FeatherShot.GlassTrayMenu")) {
        $w = [JjjE2eSmoke]::FindByClass($cls)
        if ($w -ne [IntPtr]::Zero) {
            [void][JjjE2eSmoke]::PostMessage($w, 0x0100, [IntPtr]0x1B, [IntPtr]::Zero)
            [void][JjjE2eSmoke]::PostMessage($w, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)
        }
    }
    if ($null -ne $testProc -and -not $testProc.HasExited) {
        $m = [JjjE2eSmoke]::FindByClass("FeatherShot.MessageWindow")
        if ($m -ne [IntPtr]::Zero) {
            [void][JjjE2eSmoke]::PostMessage($m, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)
            $testProc.WaitForExit(3000) | Out-Null
        }
        if (-not $testProc.HasExited) {
            $testProc | Stop-Process -Force -ErrorAction SilentlyContinue
            $testProc.WaitForExit(3000) | Out-Null
        }
    }
    Start-Sleep -Milliseconds 150

    # Restore original %LOCALAPPDATA% environment and user data directory cleanly.
    $env:LOCALAPPDATA = $OriginalLocalAppDataEnv
    if (Test-Path $RealDataDir) {
        Remove-Item -Path $RealDataDir -Recurse -Force -ErrorAction SilentlyContinue
    }
    if ($MovedExistingData -and (Test-Path $DataBackupDir)) {
        Move-Item -Path $DataBackupDir -Destination $RealDataDir -Force
    }

    # Restore HKCU Run key state.
    if (Test-Path $RunRegPath) {
        if ($HadRunValue) {
            Set-ItemProperty -Path $RunRegPath -Name "JJJ" -Value $SavedRunValue -ErrorAction SilentlyContinue
        } else {
            Remove-ItemProperty -Path $RunRegPath -Name "JJJ" -ErrorAction SilentlyContinue
        }
    }

    # Clean up temporary working root (preserving $ScreenshotDir).
    if (Test-Path $TempRoot) {
        Remove-Item -Path $TempRoot -Recurse -Force -ErrorAction SilentlyContinue
    }

    # Restart any pre-existing JJJ.exe instance if one was running before the test.
    if (-not [string]::IsNullOrWhiteSpace($PreviousJjjExe) -and (Test-Path $PreviousJjjExe)) {
        Start-Process -FilePath $PreviousJjjExe -ArgumentList "--background"
    }
}
