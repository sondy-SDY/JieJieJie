param(
    [Parameter(Mandatory = $true)][string]$ImagePath,
    [string]$Language = ""
)

$ErrorActionPreference = "Stop"
[Console]::OutputEncoding = [System.Text.UTF8Encoding]::new($false)
Add-Type -AssemblyName System.Runtime.WindowsRuntime

[Windows.Storage.StorageFile, Windows.Storage, ContentType = WindowsRuntime] | Out-Null
[Windows.Storage.FileAccessMode, Windows.Storage, ContentType = WindowsRuntime] | Out-Null
[Windows.Graphics.Imaging.BitmapDecoder, Windows.Graphics.Imaging, ContentType = WindowsRuntime] | Out-Null
[Windows.Media.Ocr.OcrEngine, Windows.Foundation, ContentType = WindowsRuntime] | Out-Null
[Windows.Globalization.Language, Windows.Globalization, ContentType = WindowsRuntime] | Out-Null

$asTask = [System.WindowsRuntimeSystemExtensions].GetMethods() |
    Where-Object { $_.Name -eq "AsTask" -and $_.IsGenericMethod -and $_.GetParameters().Count -eq 1 } |
    Select-Object -First 1

function Await-WinRt($Operation, [Type]$ResultType) {
    $method = $asTask.MakeGenericMethod($ResultType)
    $task = $method.Invoke($null, @($Operation))
    $task.Wait()
    return $task.Result
}

function Resolve-RequestedLanguageTag([string]$Raw) {
    if ([string]::IsNullOrWhiteSpace($Raw)) { return "" }
    $trimmed = $Raw.Trim()
    $lower = $trimmed.ToLowerInvariant().Replace("_", "-")
    switch ($lower) {
        "auto" { return "" }
        "自动" { return "" }
        "默认" { return "" }
        "default" { return "" }
        "zh" { return "zh-Hans" }
        "zh-cn" { return "zh-Hans" }
        "zh-hans" { return "zh-Hans" }
        "中文" { return "zh-Hans" }
        "简体中文" { return "zh-Hans" }
        "zh-tw" { return "zh-Hant" }
        "zh-hk" { return "zh-Hant" }
        "zh-hant" { return "zh-Hant" }
        "繁体中文" { return "zh-Hant" }
        "en" { return "en-US" }
        "en-us" { return "en-US" }
        "英文" { return "en-US" }
        "英语" { return "en-US" }
        "ja" { return "ja" }
        "ja-jp" { return "ja" }
        "日文" { return "ja" }
        "日语" { return "ja" }
        "ko" { return "ko" }
        "ko-kr" { return "ko" }
        "韩文" { return "ko" }
        "韩语" { return "ko" }
    }
    $normalized = $trimmed.Replace("_", "-")
    if ([Windows.Globalization.Language]::IsWellFormed($normalized)) {
        return $normalized
    }
    return ""
}

function Create-OcrEngine([string]$Requested) {
    $tag = Resolve-RequestedLanguageTag $Requested
    if (-not [string]::IsNullOrWhiteSpace($tag)) {
        try {
            $lang = [Windows.Globalization.Language]::new($tag)
            if ([Windows.Media.Ocr.OcrEngine]::IsLanguageSupported($lang)) {
                $engine = [Windows.Media.Ocr.OcrEngine]::TryCreateFromLanguage($lang)
                if ($null -ne $engine) { return $engine }
            }
        } catch {
            # Fall back to user profile or installed OCR languages below.
        }
    }

    $engine = [Windows.Media.Ocr.OcrEngine]::TryCreateFromUserProfileLanguages()
    if ($null -ne $engine) { return $engine }

    $available = [Windows.Media.Ocr.OcrEngine]::AvailableRecognizerLanguages
    foreach ($lang in $available) {
        $engine = [Windows.Media.Ocr.OcrEngine]::TryCreateFromLanguage($lang)
        if ($null -ne $engine) { return $engine }
    }
    return $null
}

$file = Await-WinRt ([Windows.Storage.StorageFile]::GetFileFromPathAsync((Resolve-Path $ImagePath).Path)) ([Windows.Storage.StorageFile])
$stream = Await-WinRt ($file.OpenAsync([Windows.Storage.FileAccessMode]::Read)) ([Windows.Storage.Streams.IRandomAccessStream])
$decoder = Await-WinRt ([Windows.Graphics.Imaging.BitmapDecoder]::CreateAsync($stream)) ([Windows.Graphics.Imaging.BitmapDecoder])
$bitmap = Await-WinRt ($decoder.GetSoftwareBitmapAsync()) ([Windows.Graphics.Imaging.SoftwareBitmap])

$engine = Create-OcrEngine $Language
if ($null -eq $engine) { throw "当前系统未安装可用的 Windows OCR 语言包。" }
$result = Await-WinRt ($engine.RecognizeAsync($bitmap)) ([Windows.Media.Ocr.OcrResult])
foreach ($line in $result.Lines) {
    if ($line.Words.Count -eq 0 -or [string]::IsNullOrWhiteSpace($line.Text)) { continue }
    $left = [double]::PositiveInfinity
    $top = [double]::PositiveInfinity
    $right = [double]::NegativeInfinity
    $bottom = [double]::NegativeInfinity
    foreach ($word in $line.Words) {
        $rect = $word.BoundingRect
        $left = [Math]::Min($left, $rect.X)
        $top = [Math]::Min($top, $rect.Y)
        $right = [Math]::Max($right, $rect.X + $rect.Width)
        $bottom = [Math]::Max($bottom, $rect.Y + $rect.Height)
    }
    $x = [int][Math]::Floor($left)
    $y = [int][Math]::Floor($top)
    $width = [Math]::Max(1, [int][Math]::Ceiling($right) - $x)
    $height = [Math]::Max(1, [int][Math]::Ceiling($bottom) - $y)
    $encoded = [Convert]::ToBase64String([Text.Encoding]::UTF8.GetBytes($line.Text.Trim()))
    [Console]::Out.WriteLine("$x`t$y`t$width`t$height`t$encoded")
}
