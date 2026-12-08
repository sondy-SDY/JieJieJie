# JJJ · 捷截桀 `v1.0`

**Snap · Annotate · Pin** &nbsp;|&nbsp; **随手截 · 精标注 · 随处贴**

> A native Windows 10/11 C++20 screenshot, annotation, recording, pinboard, and visual productivity suite — single binary (`JJJ.exe`), zero Electron/Node/Python runtime bloat, offline-first, and bilingual (`English` / `简体中文`).
>
> 一款面向 Windows 10/11 的原生 C++20 截图与视觉效率套件——单可执行文件（`JJJ.exe`），不依赖 Electron、WebView、Node 或 Python 运行时，默认完全离线，内置中英文双语界面与 11 套玻璃美学主题。

[English](#english) &nbsp;·&nbsp; [简体中文](#简体中文) &nbsp;·&nbsp; [Hotkeys / 快捷键](#hotkeys--shortcuts) &nbsp;·&nbsp; [CLI & Local API](#cli-url-schemes--local-http-api) &nbsp;·&nbsp; [Build & Install / 构建与安装](#build-test-install--package)

---

## English

### Why JJJ?

JJJ is built from the ground up on **Win32, C++20, GDI+, DirectComposition/DWM, C++/WinRT (`Windows.Media.Ocr`), and Windows Media Foundation** — compiled into one lean x64 tray binary with Per-Monitor DPI v2 support, Windows 11 Mica/Acrylic backdrops, native DWM rounded corners, and automatic OS language detection (`Auto` / `English` / `简体中文`).

### Core Capabilities

#### 1. Dual-Speed Capture Mastery
- **Instant 1-Gesture Capture (`Quick` default)** — Press `PrtSc`, drag to select, release mouse: copied & saved immediately with zero extra confirmation.
- **Opt-In Edit Stage (`Edit`)** — Press `E` inside the overlay, hold `Alt` while releasing the selection, pass `--edit`, or enable it as default in Settings to stay in-place with **8 resize handles**, pixel nudging (`Arrows` = 1 px, `Shift+Arrows` = 10 px, `Ctrl+Arrows` = 1 px resize), two-step `Esc`, and the floating Vector Annotation Dock.
- **8-Mode Floating Glass Bar (`1–8`)** — `1 Region` · `2 Window` · `3 Full` · `4 Scroll` · `5 Pin` · `6 Translate` · `7 OCR` · `8 Record`, plus a compact **`⋯` Tools Popover** (`Freehand Lasso`, `Ellipse`, `Delay 3s/5s/10s`, `Repeat Last`, `Pixel Ruler`, `16-Color Palette`).
- **Live Save / Copy-Only Toggle (`Shift`)** — Switch between *Save & Copy* and *Copy Only* mid-capture without leaving the overlay.
- **Smart Window & Control Snap (Zero-Lag Cached)** — Pre-snapshots visible windows via `DWMWA_EXTENDED_FRAME_BOUNDS` + fast child-pane hierarchy in memory; active automatically in **Window / Scroll** modes, or on-demand in **Region** mode while holding **`Alt`** (`Mouse Wheel` or `↑` / `↓` steps depth).
- **11×11 Precision Loupe & Color Picker** — Appears cleanly when holding **`Alt`** (or toggled via **`Z`** / Color Picker tool), keeping default quick box selection 100% uncluttered; press **`C`** to copy pixel color into the persistent 16-color palette, and **`Shift+C`** or **`Tab`** to cycle **`HEX` / `RGB` / `HSL` / `HSV` / `CSS`**.
- **4-Way Edge Pixel Ruler (`M`)** — Casts pixel-edge rays in all 4 directions around the cursor to measure UI gaps and element dimensions instantaneously.
- **Delay Countdown HUD & Repeat Last** — Circular `88×88` glass countdown ring (`WDA_EXCLUDEFROMCAPTURE`, hides before capture) and instant **`Repeat Last Region`** (`Ctrl+Alt+PrtSc`).
- **Optional Cursor Capture & Shutter Sound** — Independently configurable in Settings.

#### 2. Non-Destructive Vector Annotation & Beautifier Studio
- **Vector Annotation Engine** — Shared by both the Overlay Edit Stage and Pinboard v2:
  - **Tools**: Select/Move/Resize (`V`), Catmull-Rom Pen (`P`), Highlighter (`H`), Single & Double Arrow (`A`), Line (`L`), Rectangle / Rounded Rect / Ellipse outline or fill (`R`), Text & Callout with Halo/Pill/Bubble backdrops (`T`), Step Badges `1,2,3` / `A,B,C` / `a,b,c` (`N`), Privacy & Spotlight (`M` — Mosaic, fast 3-Pass Gaussian Blur, Solid Redact, Spotlight Focus), and Vector Eraser (`X`).
  - **Unlimited Undo/Redo** (`Ctrl+Z` / `Ctrl+Y`) and contextual Property Pill shown only while a drawing tool is active.
  - **1-Click Offline Auto-Redact PII** — Uses in-process WinRT OCR + local regex to automatically mask emails, phone numbers, IPv4 addresses, credit card numbers, and API keys/tokens before sharing.
- **Beautifier Studio (`960×640` Live Split-View)** — Turn raw screenshots into publication-ready visuals:
  - **12 Curated Backdrops** — `Aurora Mesh`, `Sunset Glow`, `Ocean Breeze`, `Midnight Velvet`, `Peach Sorbet`, `Emerald Mist`, `Cyber Neon`, `Nordic Frost`, `Obsidian`, `Studio White`, `Custom Solid`, and `Transparent`.
  - **Window Chrome & Framing** — `None`, `macOS`, `Win11`, and `Glass` frames with optional window title; Fluent sliders for **Padding (`0–160`)**, **Corner Radius (`0–32`)**, **Auto-Inset Border (`0–24`, auto-sampled from image edges)**, and **2-Layer Gaussian Shadow (`0–100%`)**.
  - **Aspect Ratios & Watermark** — `Auto`, `16:9`, `4:3`, `1:1`, `3:2`, `9:16`, optional corner watermark with opacity control, plus **Save as Default**, **Pin**, **Save As**, and **Copy Image**.

#### 3. Unified GIF + H.264 MP4 Region Recorder & Scroll Capture v2
- **Native Region Recorder (GIF + MP4)** — Powered by WIC **Animated GIF89a** (`10 / 15 / 20` FPS) and Windows Media Foundation **H.264 MP4** (`24 / 30` FPS, automatic even-dimension snapping for YUV420 compatibility). Features an animated outer frame and `WDA_EXCLUDEFROMCAPTURE` floating HUD (`Pause/Resume`, `Stop`, `Cancel`, live timer, optional cursor capture, configurable max duration `5–600s`, and red tray indicator).
- **Scroll Capture v2** — UI Automation target detection, automatic **sticky top-header & bottom-footer trim**, horizontal jitter tolerance, duplicate-frame auto-stop, step-down retry on mismatch, docked live-scrolling preview strip (`WDA_EXCLUDEFROMCAPTURE`), **Manual Scroll Assist** mode, `Esc` early stop, and configurable `2–500` frame cap (default `50`).
  - *Design reference*: The target-select → activate → step-scroll → duplicate-stop → dynamic-footer-ignore pipeline is conceptually inspired by [ShareX's `ScrollingCaptureManager`](https://github.com/ShareX/ShareX/blob/master/ShareX.ScreenCaptureLib/ScrollingCaptureManager.cs); implemented from scratch in independent C++ without copying any GPL code.

#### 4. Supercharged Pinboard v2
- **Pixel-Exact Floating Pins** — Expanded by `+2 px` for a crisp `1 px` outer rim so `100%` zoom renders 1:1 with zero cropping.
- **Auto-Hide Hover Toolbar & Unified Glass Context Menu** — Hover to reveal quick controls (`Annotate`, `Beautify`, `OCR`, `Ghost`, `Collapse`, `Copy`, `Close`), or right-click for the themed **JJJ Glass Context Menu** (shared with the Tray Menu).
- **Live Inline OCR & QR Banner** — Press **`O`** on any pin to highlight recognized lines, drag-select text directly on the image (`Ctrl+C`), copy as **TSV**, or jump to the OCR/AI Studio sheet. Detected QR codes surface a 1-click **Copy Payload / Open URL** bar.
- **Click-Through Ghost Mode (`F3`)** — Let mouse clicks pass straight through reference pins with a subtle dashed rim; restore all ghost pins via Tray Menu, Local API, or configurable global hotkey.
- **Collapse, Zoom & Opacity** — Double-click to collapse into a compact `64×64` floating tile; **`Wheel`** zooms around the cursor and **`Ctrl+Wheel`** adjusts opacity with a center fade-out HUD pill; press **`0`** to reset to `100%`.
- **Pin Clipboard Anything** — Pin clipboard **Images**, formatted **Text/Code Notes**, **`#HEX` Color Swatches**, or generated **QR Cards**.
- **Groups, Layout & Session Restore** — Create/rename/delete persistent custom pin groups, organize with **Tile / Cascade / Arrange**, and optionally enable **Restore pins on startup** in Settings → Pinboard.

#### 5. In-Process WinRT OCR & Pure-C++ Offline QR
- **~30–80 ms In-Process OCR** — Uses C++/WinRT `Windows.Media.Ocr` directly inside `JJJ.exe` (with automatic fallback to `scripts/windows-ocr.ps1`) and formats output as **Plain Text**, **Layout-Preserved**, **Table TSV**, or **Table Markdown**.
- **Pure-C++ Offline QR Encoder & Decoder (Versions 1–10)** — Zero external dependencies: captures and pins auto-check for QR codes (~5 ms), and Tray → **Tools → QR Generator** (or the OCR/AI/QR Glass Sheet) generates crisp QR cards ready to copy, save, or pin.

#### 6. Privacy-First AI Vision Studio & In-Place Visual Translation v2
- **8 Built-In Provider Presets** — `OpenAI` (Responses & Chat Completions), `DeepSeek`, `SiliconFlow`, `OpenRouter`, `Anthropic Claude` (native `/v1/messages` + `x-api-key`), **`Ollama` (`127.0.0.1:11434`, no API key required)**, **`LM Studio` (`127.0.0.1:1234`, no API key required)**, and `Custom` (auto-completes `/v1` base URLs). Includes an async **`Test Connection`** button in Settings. API keys are encrypted per-user with **Windows DPAPI** (`secret.bin`) and never stored in plaintext.
- **In-Place Visual Translation v2** — Local Windows OCR extracts line coordinates → sends only text arrays to your chosen AI endpoint → groups paragraphs, estimates background/foreground colors, performs feathered inpainting, and pins the translated image right in place (toggle original/translated anytime).
  - *Design reference*: The coordinate-preserving background/foreground estimation and in-place repaint flow is conceptually inspired by [light_ocr_translate v0.4.0](https://github.com/Xnmk029/light_ocr_translate/tree/v0.4.0/app); implemented independently in native C++/WinRT/GDI+.
- **AI Vision Studio** — Inside the resizable `460×380` **OCR / AI Vision / QR Glass Sheet**, run 7 built-in presets (**Explain**, **Summarize**, **Extract Code**, **Markdown Table**, **Extract LaTeX**, **Translate**, **Describe UI / Bug Report**) or custom prompts, then copy results or pin them as floating notes.

#### 7. Capture History Gallery, Multi-Format Export & 11 Themes
- **Capture History Gallery (`980×660`)** — Local atomic JSON index + thumbnails, instant search (OCR text, app name, filename, tags), filter chips (`All`, `Favorites`, `Annotated`, `Translated`, `Recordings`), collapsible inspector drawer, **Incognito Mode**, retention limits (count & days), and full keyboard navigation.
- **Multi-Format Export & Filename Templates** — Save in **`PNG`**, **`JPEG`** (quality `1–100`), **`BMP`**, or **`TIFF`** (plus **`GIF` / `MP4`** for recordings). Customize filenames with `{yyyy}`, `{MM}`, `{dd}`, `{HH}`, `{mm}`, `{ss}`, `{ms}`, `{mode}`, `{app}`, `{title}`, `{w}`, `{h}`, `{WxH}`, `{ext}` (default: `JJJ_{yyyy}-{MM}-{dd}_{HH}-{mm}-{ss}`).
- **Smart Clipboard & Preview Toast v2** — Copies 3 image formats (`CF_DIB`, `CF_DIBV5`, `PNG`) without polluting the clipboard with path text (preventing chat apps and browsers from pasting file paths instead of images). Use the **Copy As ▾** menu in the preview toast or History Gallery to copy **File Path**, **WSL Path** (`/mnt/c/...`), **Markdown**, or **Base64 Data URI** on demand.
- **11 Classic Themes × 4 Animated Rendering Engines + `system_auto`** — Every surface (Overlay, Preview Toast, Glass Menus, Pinboard, Beautifier, History Gallery, Settings v2) shares WCAG AA semantic tokens and live theme switching:

| Rendering Engine | Theme IDs (EN / 中文) | Signature Look & Release Effect |
|---|---|---|
| **RippleGlass** | `aurora_purple` *(default, 极光紫)*, `nordic_frost` *(极光冰霜)*, `sunset_amber` *(落日流光)*, `sakura_dream` *(樱花幻梦)*, `celadon_ink` *(青瓷墨影)*, `deep_moss` *(深林苔痕)* | Rounded liquid glass (`14 px` radius) · 3-ring ripple diffusion |
| **StudioMono** | `graphite_mono` *(石墨灰阶)*, `sepia_archive` *(陈纸褐墨)* | Viewfinder precision (`6 px` radius) · L-calipers, rule-of-thirds & shutter flash |
| **CyberHud** | `cyber_obsidian` *(深空黑曜)*, `darkroom_red` *(暗室红光)* | `45°` chamfered octagon HUD · crosshair guides & scanline shockwave |
| **FrostedPaper** | `pure_light` *(晨光素纸)* | Airy light frosted glass (`14 px` radius) · mist veil & ink bloom |

Enable **Follow Windows Light/Dark (`system_auto`)** in Settings → Themes to automatically switch between `pure_light` and `aurora_purple`, or toggle **Reduced Motion** (also honors Windows system animation settings).

---

### Hotkeys & Shortcuts

#### Global Hotkeys (Configurable in Settings → Hotkeys)

| Action | Default Hotkey | Notes |
|---|---|---|
| Region Capture / Mode Bar | `PrtSc` | Opens overlay in Region mode |
| Copy-Only Capture (No Save) | `Shift + PrtSc` | Copies image to clipboard without saving to disk |
| Scroll Capture | `Ctrl + PrtSc` | Click or drag target scrollable region |
| Window Capture | `Alt + PrtSc` | Captures active/hovered window |
| Capture & Pin | `Ctrl + Shift + PrtSc` | Captures region and pins in place |
| Repeat Last Region | `Ctrl + Alt + PrtSc` | Instantly re-captures the previous selection rect |
| OCR / Record / Pin Clipboard / Toggle Ghost Pins / History Gallery / Color Picker | *(Unassigned by default)* | 6 opt-in global slots configurable in Settings |

#### Capture Overlay & Edit Stage Shortcuts

| Context | Key | Action |
|---|---|---|
| **Aiming** | `1` – `8` | Switch mode (`Region`, `Window`, `Full`, `Scroll`, `Pin`, `Translate`, `OCR`, `Record`) |
| **Aiming** | `Shift` | Live-toggle **Save & Copy** ↔ **Copy Only** |
| **Aiming** | Hold `Alt` | Activate **Precision Mode**: 11×11 Loupe + instant Window/Pane Snap + enter Edit Stage on release |
| **Aiming** | `E` | Toggle **Quick** (instant release) ↔ **Edit Stage** |
| **Aiming** | `Wheel` or `↑` / `↓` | Step parent/child snap depth (while `Alt` held or in Window/Scroll mode) |
| **Aiming** | `C` / `Shift+C` or `Tab` | Copy color under loupe / cycle `HEX · RGB · HSL · HSV · CSS` |
| **Aiming** | `M` / `Z` | Toggle 4-way **Pixel Ruler** / toggle **11×11 Loupe** |
| **Edit Stage** | `V` `P` `H` `A` `L` `R` `T` `N` `M` `X` | Select, Pen, Highlighter, Arrow, Line, Shape, Text, Step, Privacy/Spotlight, Eraser |
| **Edit Stage** | `Arrows` / `Shift+Arrows` / `Ctrl+Arrows` | Nudge selection `1 px` / `10 px` / resize `1 px` |
| **Edit Stage** | `B` / `O` / `F` | Send to **Beautifier** / **OCR** / **Pin** |
| **Edit Stage** | `Ctrl+Z` / `Ctrl+Y` / `Del` | Undo / Redo / Delete selected annotation |
| **Edit Stage** | `Enter` or `Ctrl+C` / `Ctrl+S` | Finish & Copy (or Commit) / Save As |
| **Any** | `Esc` (or Right-Click while aiming) | Two-step cancel in Edit Stage (return to Select → cancel); closes active overlay/scroll/recording |

#### Pinboard & History Gallery Shortcuts

| Surface | Key | Action |
|---|---|---|
| **Pin Window** | `Wheel` / `Ctrl+Wheel` / `0` | Cursor-anchored zoom / Opacity (`20%–100%`) / Reset `100%` |
| **Pin Window** | `Double-Click` / `F3` | Collapse ↔ Expand (`64×64` tile) / Toggle **Ghost Click-Through** |
| **Pin Window** | `O` / `B` | Toggle **Live Inline OCR** / Open **Beautifier Studio** |
| **Pin Window** | `Ctrl+C` / `Ctrl+S` / `Ctrl+Z` / `Ctrl+Y` / `Esc` | Copy image (or selected OCR text) / Save As / Undo / Redo / Close pin |
| **History Gallery** | `Arrows` / `Home` / `End` / `PgUp` / `PgDn` | Navigate capture cards |
| **History Gallery** | `Enter` or `Ctrl+C` / `Space` / `Ctrl+F` | Copy image / Toggle Inspector Drawer / Focus search |
| **History Gallery** | `P` / `E` / `B` / `O` / `F` / `Del` | Re-Pin / Re-Annotate / Beautify / OCR / Favorite / Delete |

---

### CLI, URL Schemes & Local HTTP API

#### Command-Line Switches
Running `JJJ.exe` while an instance is already active forwards commands seamlessly to the running tray process via single-instance IPC (`WM_COPYDATA`):

```powershell
JJJ.exe --background
JJJ.exe --capture region                     # region|window|fullscreen|scroll|pin|translate|ocr|record
JJJ.exe --capture region --edit              # open directly in Edit Stage
JJJ.exe --capture region --temporary         # copy-only (--copy-only alias supported)
JJJ.exe --capture region --delay 3           # 3-second countdown HUD
JJJ.exe --repeat                             # repeat last capture region
JJJ.exe --ocr                                # launch OCR capture
JJJ.exe --pin-clipboard                      # pin clipboard image/text/#HEX color
JJJ.exe --history                            # open Capture History Gallery
JJJ.exe --settings                           # open Settings Studio v2
JJJ.exe --lang en                            # auto | en | zh-CN
JJJ.exe --theme pure_light                   # switch active theme live
```

#### URL Schemes (`jjj://` & Legacy `feathershot://`)
Both `jjj://` (primary) and `feathershot://` (backward-compatible) are registered under `HKCU\Software\Classes`:

```text
jjj://capture?mode=region
jjj://capture?mode=region&edit=1&temporary=1&delay=3
jjj://capture?mode=scroll
jjj://capture?mode=ocr
jjj://capture?mode=record
jjj://repeat
jjj://ocr
jjj://pin-clipboard
jjj://history
jjj://settings
jjj://lang?value=zh-CN
jjj://theme?id=aurora_purple
```

#### Local HTTP API (`127.0.0.1:37219` Default)
Binds strictly to `127.0.0.1` (`SO_EXCLUSIVEADDRUSE`). Public status routes never expose secrets; all action/data routes require `Authorization: Bearer <token>` (stored in `settings.ini` under `[api] token` and manageable in Settings → Automation, API & About).

| Method & Route | Auth | Description |
|---|---|---|
| `GET /v1/status` | None | App name (`JJJ`), version (`1.0.0`), supported API versions `[1,2]` |
| `GET /v2/status` | None | Extended status, endpoint list, runtime metadata (zero token leak) |
| `POST /v1/capture` · `POST /v2/capture` | Bearer | Trigger capture (`mode`, `temporary`, `delay`, `edit` via query or JSON body) |
| `POST /v2/capture/repeat` | Bearer | Repeat the last captured region |
| `GET /v2/history?q=&mode=&limit=50` | Bearer | Query Capture History Gallery items as UTF-8 JSON |
| `POST /v2/pin/clipboard` | Bearer | Pin current clipboard image, text note, or `#HEX` swatch |
| `POST /v2/pins/toggle` \| `arrange` \| `unghost` \| `close` | Bearer | Manage active desktop pins |
| `POST /v2/ocr?source=clipboard\|region\|last` | Bearer | Run in-process OCR on clipboard/latest history (JSON) or start region OCR |

```powershell
# Check status (no auth)
curl.exe http://127.0.0.1:37219/v2/status

# Trigger Edit-Stage region capture (copy-only)
curl.exe -X POST `
  -H "Authorization: Bearer YOUR_TOKEN" `
  "http://127.0.0.1:37219/v2/capture?mode=region&edit=1&temporary=1"

# Query latest 10 history entries
curl.exe -H "Authorization: Bearer YOUR_TOKEN" `
  "http://127.0.0.1:37219/v2/history?limit=10"
```

---

### Build, Test, Install & Package

**Prerequisites**: Windows 10/11 (x64), Visual Studio 2022 (*Desktop development with C++*), CMake 3.24+, and Windows 10/11 SDK.

```powershell
# Configure, build Release, and run the full CTest suite
./scripts/build.ps1

# Build, test, install into %LOCALAPPDATA%\JJJ, and launch JJJ.exe
./scripts/build.ps1 -Configuration Release -Install

# Produce clean release archive out/package/JJJ-v1.0.0-x64.zip
./scripts/package.ps1

# Run comprehensive live E2E smoke test & visual capture suite (isolated config)
./tests/ui_v1_e2e_smoke.ps1 -ScreenshotDir out/e2e-shots
```

> **Automatic Migration**: On first run, JJJ non-destructively copies existing `settings.ini` and DPAPI `secret.bin` from `%LOCALAPPDATA%\捷截桀` (v0.5) or `%LOCALAPPDATA%\FeatherShot` (v0.3/0.4) into `%LOCALAPPDATA%\JJJ`.

---

### Privacy, Storage & Known Boundaries

- **Data Locations**:
  - Config: `%LOCALAPPDATA%\JJJ\settings.ini`
  - DPAPI-encrypted AI API key: `%LOCALAPPDATA%\JJJ\secret.bin`
  - History index & thumbnails: `%LOCALAPPDATA%\JJJ\history\`
  - Temporary copy-only WSL/path bridge PNGs: `%LOCALAPPDATA%\JJJ\ClipboardBridge\` (auto-pruned after 24 h or > 24 files)
  - Default captures folder: `%USERPROFILE%\Pictures\JJJ`
- **Privacy Guarantees**: Zero telemetry, zero accounts, zero cloud upload. Captures, annotations, beautifier renders, GIF/MP4 recordings, OCR, QR decode/encode, PII redaction, and History stay 100% local. Network calls occur only when you explicitly invoke AI Translation, AI Vision, or `Test Connection` against your configured provider (or stay on `127.0.0.1` with Ollama / LM Studio).
- **Known Boundaries**:
  - DRM/hardware-protected video, UAC secure desktops, and some exclusive-fullscreen games cannot be captured via standard desktop GDI.
  - Export supports `PNG`, `JPEG`, `BMP`, `TIFF`, `GIF`, and `MP4` (no WebP export, as stock Windows WIC lacks a WebP encoder).
  - Region recording is video-only (no system audio, microphone, or webcam overlay) and scroll stitching is vertical-only.
  - If another screenshot tool intercepts `PrtSc`, JJJ uses a low-level keyboard hook and falls back to `RegisterHotKey` if restricted by security policy.
  - Internal Win32 window classes (`FeatherShot.*`) and single-instance mutex (`Local\FeatherShot.SingleInstance.v1`) are preserved for compatibility with existing automation scripts.

---

## 简体中文

### 为什么选择 JJJ · 捷截桀？

**JJJ（捷截桀）** 是面向 Windows 10/11 的原生 C++20 截图与视觉效率套件——核心完全基于 **Win32、GDI+、DWM、C++/WinRT（`Windows.Media.Ocr`）与 Windows Media Foundation** 构建，仅包含单一轻量可执行文件（`JJJ.exe`），零 Electron / WebView / Node / Python 运行时依赖，完整支持多屏 Per-Monitor DPI v2、Windows 11 Mica/Acrylic 玻璃质感、DWM 原生圆角，以及中英文双语自适应切换（自动识别系统语言，支持随时热切换）。

### 核心功能一览

#### 1. 双速截图体验（极速一拖即成 + 可选编辑台）
- **极速模式（默认）**：按下 `PrtSc` 立即冻结并暗化桌面，拖选后**松手即完成截图并复制**，无需额外确认。
- **编辑台模式（按需开启）**：在截图界面按 `E`、拖选松手时按住 `Alt`、传入 `--edit` 或在设置中设为默认，即可停留在选区上进行 **8 方向手柄微调**、方向键精细移动（`方向键` 1 px、`Shift+方向键` 10 px、`Ctrl+方向键` 1 px 缩放）、两段式 `Esc` 取消以及无损矢量标注。
- **8 模式顶部悬浮模式栏（`1`～`8`）**：`1 区域` · `2 窗口` · `3 全屏` · `4 滚动` · `5 贴屏` · `6 翻译` · `7 取字` · `8 录屏`，右侧配备 **`⋯` 实用工具弹层**（`自由套索`、`椭圆截图`、`3/5/10 秒延时截图`、`重复上次区域`、`像素标尺`、`16 色取色板`）。
- **实时切换保存策略（`Shift`）**：截图中按 `Shift` 可在「自动保存并复制」与「仅复制 · 不保存」之间即时切换。
- **零卡顿窗口与控件智能吸附**：启动时一次性缓存 `DWMWA_EXTENDED_FRAME_BOUNDS` 窗口边界与子控件层级，纯内存微秒级响应；在**窗口 / 滚动**模式下自动开启，在默认**区域**模式下**按住 `Alt`** 即时唤出（滚动 **`鼠标滚轮`** 或按 **`↑` / `↓`** 逐级切换吸附范围）。
- **11×11 精准放大镜与取色器**：默认快速框选不遮挡视野，**按住 `Alt`**（或按 **`Z`** / 启动屏幕取色器）即时浮现像素级放大镜；按 **`C`** 一键复制颜色并写入 16 色历史色板，按 **`Shift+C`** 或 **`Tab`** 循环切换 **`HEX` / `RGB` / `HSL` / `HSV` / `CSS`**。
- **四向像素标尺（`M`）**：从光标向四方向发射边缘探测射线，即时测量界面间距与元素尺寸。
- **延时倒计时与重复上次区域**：`88×88` 圆形玻璃倒计时 HUD（`WDA_EXCLUDEFROMCAPTURE`，截图前自动隐藏，绝不入画），支持 **`Ctrl+Alt+PrtSc`** 一键重截上次区域；可选采集鼠标指针与快门提示音。

#### 2. 无损矢量标注与画框美化工作室（Beautifier Studio）
- **无损矢量标注引擎**（截图编辑台与贴屏 v2 共用）：
  - 支持 **选择/移动/缩放 (`V`)**、**平滑画笔 (`P`)**、**荧光笔 (`H`)**、**单/双箭头 (`A`)**、**直线 (`L`)**、**矩形/圆角矩形/椭圆 (`R`)**、**文字与气泡标注 (`T`)**、**序号徽章 `1,2,3` / `A,B,C` / `a,b,c` (`N`)**、**隐私与聚光灯 (`M` — 马赛克、3-Pass 快速高斯模糊、实色遮挡、聚光灯)** 以及 **矢量橡皮擦 (`X`)**。
  - 支持 **无限撤销/重做 (`Ctrl+Z` / `Ctrl+Y`)** 与上下文属性胶囊栏。
  - **一键本地隐私脱敏（Auto-Redact PII）**：调用进程内 WinRT OCR 与本地正则规则，一键自动打码邮箱、手机号、IPv4、银行卡号及 API 密钥/Token。
- **画框美化工作室（`960×640` 实时分栏预览）**：
  - **12 套精选背景**：`极光网格`、`落日余晖`、`碧海微风`、`午夜丝绒`、`蜜桃冰沙`、`翡翠薄雾`、`赛博霓虹`、`北欧霜雪`、`黑曜纯色`、`纯净画布`、`自定义纯色` 与 `透明背景`。
  - **窗口外框与精调滑块**：支持 `无外框`、`macOS`、`Win11`、`玻璃边框`（可选标题栏文字），以及 **外边距 (`0–160`)**、**圆角 (`0–32`)**、**自动吸色内边距 (`0–24`)** 和 **双层高斯柔和阴影 (`0–100%`)**。
  - **画幅比例与水印**：支持 `自动`、`16:9`、`4:3`、`1:1`、`3:2`、`9:16`，可选四角水印与透明度，并支持「设为默认」、贴屏、另存为和直接复制图片。

#### 3. 统一区域录屏（GIF + H.264 MP4）与滚动长截图 v2
- **原生区域录屏（GIF + MP4）**：内置 WIC **GIF89a 动图编码**（`10 / 15 / 20` FPS）与 Windows Media Foundation **H.264 MP4 编码**（`24 / 30` FPS，自动偶数像素对齐以兼容 YUV420）。提供外置红色录屏边框与 `WDA_EXCLUDEFROMCAPTURE` 防入画悬浮控制条（暂停/继续、停止、取消、计时器、可选录鼠标、最长 5–600 秒及托盘红点状态指示）。
- **滚动长截图 v2**：基于 UI Automation 定位可滚动子区域，支持**粘性顶栏与固定底栏自动识别裁切**、水平微抖容忍、重复帧自动终止、失配回滚缩小步长重试、侧边实时预览条（防入画）、**手动滚动辅助模式**及 `Esc` 提前结束保存；默认最多捕获 `50` 帧（可在设置中调整为 `2–500` 帧）。
  - *设计参考*：滚动流程参考了 [ShareX 的 `ScrollingCaptureManager`](https://github.com/ShareX/ShareX/blob/master/ShareX.ScreenCaptureLib/ScrollingCaptureManager.cs) 的思路，代码为完全独立的 C++ 实现，未复制任何 GPL 源码。

#### 4. 桌面贴屏工作台 v2（Pinboard v2）
- **1:1 无裁切贴屏**：窗口自动外扩 `+2 px` 绘制 `1 px` 精细边框，100% 缩放下像素完整呈现。
- **自动隐藏悬浮工具条与玻璃右键菜单**：悬停即现快捷操作（标注、美化、取字、幽灵穿透、收起、复制、关闭）；右键呼出与托盘统一的 **JJJ 玻璃上下文菜单**。
- **贴图内实时 OCR 划词与二维码识别**：按 **`O`** 直接在贴图上高亮识别文字行，支持鼠标划选复制（`Ctrl+C`）、导出 **TSV 表格** 或打开 OCR/AI 工作室；检测到二维码时自动展示一键复制或打开链接提示条。
- **幽灵点击穿透模式（`F3`）**：将参考贴图切换为鼠标穿透状态（附带细腻虚线提示框），可通过托盘菜单、本机 API 或自定义全局快捷键一键恢复。
- **收起、缩放与透明度**：双击贴图收起为 `64×64` 迷你图标；**`滚轮`** 以光标为中心缩放、**`Ctrl+滚轮`** 调节透明度并弹出居中胶囊 HUD；按 **`0`** 复位 100%。
- **万物皆可贴屏**：支持一键将剪贴板中的 **图片**、**文本/代码便签**、**`#HEX` 色卡** 或 **二维码卡片** 贴到桌面。
- **自定义分组、排列与会话恢复**：支持新建/重命名/删除持久化贴图分组，一键平铺/层叠/整理排列，并可在设置 → 贴屏管理中按需开启「启动时恢复上次贴图」。

#### 5. 进程内原生 WinRT OCR 与纯 C++ 离线二维码
- **约 30–80 ms 进程内原生取字**：通过 C++/WinRT 直接在 `JJJ.exe` 进程内调用 `Windows.Media.Ocr`（不可用时自动回退至 `scripts/windows-ocr.ps1`），支持 **纯文本（Plain）**、**保留版式（Layout）**、**表格 TSV** 与 **Markdown 表格** 四种输出格式。
- **纯 C++ 离线二维码编解码（Version 1–10）**：零第三方库依赖；截图与贴图自动离线检测二维码（~5 ms），预览卡片与贴图工具栏一键复制内容或打开链接；亦可通过托盘「实用工具 → 二维码生成」或 OCR/AI/QR 工作室将文本或链接生成高清晰度二维码卡片。

#### 6. 隐私优先 AI 识图工作室与原地视觉翻译 v2
- **8 大内置 AI 服务预设**：支持 `OpenAI`（Responses 与 Chat Completions）、`DeepSeek`、`硅基流动 (SiliconFlow)`、`OpenRouter`、`Anthropic Claude`（原生 `/v1/messages`）、**`Ollama`（本机 `127.0.0.1:11434`，免 API Key）**、**`LM Studio`（本机 `127.0.0.1:1234`，免 API Key）** 与 `自定义兼容接口`（自动补全 `/v1` 基础地址），内置异步 **`测试连接`** 按钮。API Key 经 **Windows DPAPI** 绑定当前用户加密存储于 `secret.bin`，明文绝不落盘。
- **原地视觉翻译 v2**：本地 Windows OCR 提取每行文字与坐标 → 仅将文本数组提交给 AI → 段落聚合、智能估算背景/前景色与羽化修复擦除原文 → 原地贴出译文贴片（支持随时切换原图/译文对照）。
  - *设计参考*：坐标保留与背景/前景色估算重绘流程参考了 [light_ocr_translate v0.4.0](https://github.com/Xnmk029/light_ocr_translate/tree/v0.4.0/app) 的设计思路，使用独立原生 C++/WinRT/GDI+ 实现。
- **AI 识图工作室**：在可缩放的 `460×380` **OCR / AI 识图 / 二维码玻璃面板** 中内置 7 套快捷提示词（**解释说明**、**总结要点**、**提取代码**、**Markdown 表格**、**提取 LaTeX 公式**、**精准翻译**、**界面/缺陷分析**）与自定义提问，结果可一键复制或贴为桌面便签。

#### 7. 截图历史库、多格式导出与 11 套美学主题
- **截图历史库（`980×660`）**：本地原子 JSON 索引与缩略图缓存，支持实时搜索（OCR 文本、来源应用、文件名、标签）、分类筛选芯片（全部、收藏、已标注、已翻译、录屏）、可折叠右侧检视抽屉、**无痕模式**、条数/天数自动清理及完整键盘导航（方向键、`Enter` 复制、`Space` 抽屉、`P` 贴屏、`E` 标注、`B` 美化、`O` 取字、`F` 收藏、`Del` 删除、`Ctrl+F` 搜索）。
- **多格式导出与自定义文件名模板**：支持导出 **`PNG`**、**`JPEG`**（1–100 质量滑块）、**`BMP`**、**`TIFF`**（录屏支持 **`GIF` / `MP4`**）；模板变量支持 `{yyyy}`、`{MM}`、`{dd}`、`{HH}`、`{mm}`、`{ss}`、`{ms}`、`{mode}`、`{app}`、`{title}`、`{w}`、`{h}`、`{WxH}`、`{ext}`（默认 `JJJ_{yyyy}-{MM}-{dd}_{HH}-{mm}-{ss}`）。
- **智能剪贴板与预览卡片 v2**：默认仅写入 `CF_DIB`、`CF_DIBV5`、`PNG` 三种图片格式，避免聊天软件和浏览器编辑器误粘贴路径文本；可通过预览卡片或历史库的 **「复制为 ▾」** 按需复制 **文件路径**、**WSL 路径**、**Markdown 图片语法** 或 **Base64 Data URI**。
- **11 套主题 × 4 大动画引擎 + 跟随系统浅/深色（`system_auto`）**：
  - **RippleGlass 液态涟漪**：`极光紫 (aurora_purple，默认)`、`极光冰霜 (nordic_frost)`、`落日流光 (sunset_amber)`、`樱花幻梦 (sakura_dream)`、`青瓷墨影 (celadon_ink)`、`深林苔痕 (deep_moss)`
  - **StudioMono 精密取景**：`石墨灰阶 (graphite_mono)`、`陈纸褐墨 (sepia_archive)`
  - **CyberHud 赛博斜切**：`深空黑曜 (cyber_obsidian)`、`暗室红光 (darkroom_red)`
  - **FrostedPaper 晨光素纸**：`晨光素纸 (pure_light)`
  - 支持开启「跟随系统浅色/深色（`system_auto`）」以及「减少动态效果（Reduced Motion）」。

---

### 快捷方式、命令行与本机 API 概览

- **默认全局快捷键**：`PrtSc`（区域/模式栏）、`Shift+PrtSc`（仅复制）、`Ctrl+PrtSc`（滚动长图）、`Alt+PrtSc`（窗口）、`Ctrl+Shift+PrtSc`（贴屏）、`Ctrl+Alt+PrtSc`（重复上次区域）；另有 6 组可选全局快捷键（取字、录屏、贴出剪贴板、恢复/切换幽灵贴图、历史库、取色器）可在「设置 → 快捷键」中自由绑定。
- **命令行与 URL 协议**：完整支持 `--capture`、`--temporary`/`--copy-only`、`--edit`、`--repeat`、`--delay`、`--ocr`、`--pin-clipboard`、`--history`、`--settings`、`--lang`、`--theme`、`--background` 参数，以及 `jjj://` 与旧版兼容 `feathershot://` URL 协议（详见上方 [CLI, URL Schemes & Local HTTP API](#cli-url-schemes--local-http-api)）。
- **本机 HTTP API**：默认仅监听回环地址 `127.0.0.1:37219`，提供 `/v1/status`、`/v2/status`（公开状态，绝不泄露 Token）以及需 `Authorization: Bearer <token>` 认证的 `/v1/capture`、`/v2/capture`、`/v2/capture/repeat`、`/v2/history`、`/v2/pin/clipboard`、`/v2/pins/*`、`/v2/ocr` 接口。

### 构建、安装与数据目录

要求 Windows 10/11 (x64)、Visual Studio 2022（使用 C++ 的桌面开发）、CMake 3.24+ 及 Windows 10/11 SDK：

```powershell
# 编译 Release 并运行完整 CTest 单元测试
./scripts/build.ps1

# 编译、测试并安装到 %LOCALAPPDATA%\JJJ 后自动启动 JJJ.exe
./scripts/build.ps1 -Configuration Release -Install

# 打包纯净发布包 out/package/JJJ-v1.0.0-x64.zip
./scripts/package.ps1
```

- **安装路径**：`%LOCALAPPDATA%\JJJ\JJJ.exe`（首次启动自动无损迁移 `%LOCALAPPDATA%\捷截桀` 或 `%LOCALAPPDATA%\FeatherShot` 中的旧版 `settings.ini` 与 `secret.bin`）。
- **配置与数据**：配置文件 `%LOCALAPPDATA%\JJJ\settings.ini`、DPAPI 加密密钥 `%LOCALAPPDATA%\JJJ\secret.bin`、历史库 `%LOCALAPPDATA%\JJJ\history\`、跨系统临时图片 `%LOCALAPPDATA%\JJJ\ClipboardBridge\`（超过 24 小时或 24 张自动清理）、默认截图目录 `%USERPROFILE%\Pictures\JJJ`。
- **隐私与已知边界**：无遥测、无云端账号同步；除主动触发 AI 翻译/识图外全部功能本地离线运行。受 Windows 机制限制，DRM 硬件保护视频、UAC 安全桌面与部分独占全屏游戏无法通过常规 GDI 捕获；不支持 WebP 导出（系统自带 WIC 缺少编码器）、录屏不含音频/摄像头、长截图仅支持纵向拼接；为兼容既有自动化脚本，内部 Win32 窗口类名（`FeatherShot.*`）与单实例互斥量保留原有标识。

---

## License

[MIT License](LICENSE)
