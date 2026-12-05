# 捷截桀

一个面向 Windows 10/11 的原生截图工具。核心使用 Win32/C++，常驻托盘，不依赖 Electron、WebView、Node 或常驻 AI 进程。

## 交互

- 按 `PrtSc` 后立即冻结并暗化桌面，屏幕正上方显示简洁的截图模式栏和操作提示，支持 DPI 缩放。
- 模式栏提供区域、窗口、全屏、滚动、贴屏和翻译六种模式，也可按数字键 `1`～`6` 切换。
- 区域框选在松开鼠标时立即完成截图，不需要再按 `Enter`，也没有标注或二次确认阶段。
- 截图过程中按一次 `Shift`，可在“保存并复制”和“仅复制 · 不保存”之间切换；当前状态会直接显示在模式栏右侧。
- 截图完成后，右下角显示包含真实缩略图、像素尺寸和保存状态的预览卡片，提供“复制图片”“另存为”“复制文件路径”和“复制 WSL 路径”。
- 默认剪贴板只写入图片数据，避免聊天应用、浏览器编辑器优先粘贴路径文本。文件路径与 WSL 路径通过预览卡片按需单独复制；随后点击“复制图片”可切回图片粘贴。
- 仅复制模式不会预先写入临时图片；只有主动复制路径时，才创建跨系统临时 PNG。
- 托盘图标、托盘菜单、截图模式栏、预览卡片和设置窗口使用统一的深色玻璃视觉。
- 内置 11 套可持久化主题；可在托盘菜单中快速轮换，也可在设置窗口精确选择。
- 设置窗口采用侧栏导航和分区卡片，可直接录入五组全局快捷键、选择截图保存目录，并调整滚动截图页数、等待时间和滚轮步长，支持键盘导航。

| 操作 | 方式 |
|---|---|
| 打开截图模式栏 | 默认 `PrtSc` |
| 仅复制截图 | 默认 `Shift + PrtSc`，或截图中按 `Shift` 切换 |
| 当前窗口并立即完成 | 默认 `Alt + PrtSc` |
| 滚动长截图 | 默认 `Ctrl + PrtSc`，鼠标放在目标区域后点击或框选确认 |
| 截图并贴屏 | 默认 `Ctrl + Shift + PrtSc` |
| 完成区域截图 | 松开鼠标 |
| 取消 | `Esc` 或鼠标右键 |

## 滚动截图

滚动截图会先通过 UI Automation 寻找鼠标下可滚动的子区域，激活目标窗口，再执行逐步滚动和逐帧捕获。拼接器会：

- 检测完全重复帧并自动停止；
- 容忍页面内容在相邻帧间出现少量水平抖动；
- 自动识别并忽略两侧边缘、动态内容和固定底栏；
- 从已拼接图底部寻找新帧中的稳定连续行；
- 替换粘性页脚，只追加真正的新内容；
- 在严格行匹配失败时回退到容差重叠匹配；
- 匹配失败时会回滚并缩小滚动步长后重试；
- 后台执行并显示进度，支持 `Esc` 提前结束并保存已经拼好的部分，同时限制最终图片高度和内存占用。

默认最多捕获 50 帧，并在真正滚到底时自动停止；可在设置窗口调整为 2–500 帧。旧版默认的 12 帧配置会自动迁移到 50 帧。

该流程参考了 [ShareX 的滚动截图管理器](https://github.com/ShareX/ShareX/blob/master/ShareX.ScreenCaptureLib/ScrollingCaptureManager.cs) 所采用的“选择目标 → 激活窗口 → 分步滚动 → 重复帧终止 → 忽略动态底边后拼接”思路；实现为独立的 C++ 代码，没有复制其 GPL 源码。

网页、资源管理器、Office 和标准列表是优先场景。视频、持续动画或每次滚动都完全重绘且没有稳定内容的界面，仍可能无法可靠拼接；可在设置窗口中减小滚轮步长或增加帧间等待时间。

## 其他能力

- 截图贴屏：在框选位置原地生成无边框置顶贴片，可拖动、以鼠标位置为锚点滚轮缩放，右键复制、保存、调透明度或关闭。
- 贴图编辑：右键进入画笔、矩形、箭头或马赛克编辑，支持撤销、顺时针旋转和快捷键操作。
- 自定义贴图分组：初始没有预设分组，新贴图保持“未分组”；可在贴图右键菜单中新建、重命名和删除任意分组，也可按组隐藏、整理或关闭贴图。分组名称会持久保存。
- 翻译贴片：Windows OCR 提供每行文字和坐标，只把文字数组交给 AI；完成后按周边主色擦除原文、匹配前景色和字号绘制译文，并在原框选位置贴屏。
- 支持 OpenAI Responses API 和 OpenAI-compatible Chat Completions 服务。
- 保留 `feathershot://` URL 协议兼容入口、本机 HTTP API、单实例转发、DPAPI 加密 API Key、开机自启动和 3 秒延时截图。

## AI 翻译配置

托盘右键 →“设置”→“AI 翻译”，可选择运营商预设并配置 Endpoint、Model、API Key、目标语言和 Windows OCR 语言。内置 DeepSeek 预设；切换预设后仍可修改地址和模型。API Key 使用 Windows DPAPI 绑定当前用户加密，明文不会写入 `settings.ini`。

Endpoint 既可填写完整请求地址，也可填写以 `/v1` 结尾的 OpenAI-compatible 基础地址；基础地址会自动补全为 `/v1/chat/completions`。例如硅基流动可以直接填写：

```text
Endpoint: https://api.siliconflow.cn/v1
Model:    tencent/Hunyuan-MT-7B
```

```text
选区 → Windows OCR 行坐标 → 逐行文本数组交给 AI → 擦除原字并绘制译文 → 原地贴屏
```

该排版流程参考了 [light_ocr_translate v0.4.0 的图像处理与渲染设计](https://github.com/Xnmk029/light_ocr_translate/tree/v0.4.0/app)：保留 OCR 坐标、估算文字区域背景/前景色、擦除原文后把等序译文画回原位置。捷截桀使用 Windows OCR、GDI+ 和独立 C++ 实现，没有复制其 PySide/OpenCV 代码。系统需安装待识别语言对应的 Windows OCR 语言能力；没有坐标时会明确报错，不会生成破坏原图的伪译图。

临时 OCR 文件位于 `%LOCALAPPDATA%/捷截桀`，使用后立即删除，不会进入截图目录。

## 界面主题

设置窗口提供极光紫、深空黑曜、极光冰霜、落日流光、樱花幻梦、摩登明亮、石墨灰阶、暗室红光、青瓷墨影、陈纸褐墨和深林苔痕。主题会同步应用到截图模式栏、托盘菜单、预览卡片、设置窗口与贴屏边框，并写入 `settings.ini`。

## URL 与本机 API

为兼容旧版本，URL 协议仍使用 `feathershot://`：

```text
feathershot://capture?mode=region
feathershot://capture?mode=scroll&temporary=1
feathershot://capture?mode=translate&temporary=1
feathershot://capture?mode=pin&temporary=1
feathershot://capture?mode=window
feathershot://settings
```

本机 API 只监听 `127.0.0.1`，默认端口为 `37219`。除状态接口外，请求都需要 `settings.ini` 中 `[api] token` 的随机 Token；可通过设置窗口左下角“配置目录”打开所在文件夹。

```powershell
curl.exe http://127.0.0.1:37219/v1/status

curl.exe -X POST `
  -H "Authorization: Bearer YOUR_TOKEN" `
  "http://127.0.0.1:37219/v1/capture?mode=scroll&temporary=1"
```

## 构建与安装

要求 Windows 10/11、Visual Studio 2022（Desktop development with C++）、CMake 3.24+ 和 Windows 10/11 SDK。

```powershell
./scripts/build.ps1
./scripts/build.ps1 -Configuration Release -Install
./scripts/package.ps1
```

安装位置为 `%LOCALAPPDATA%/捷截桀`，主程序为 `捷截桀.exe`。旧 `%LOCALAPPDATA%/FeatherShot` 中的设置和加密密钥会在首次启动时自动迁移。

## 配置与隐私

- 配置：`%LOCALAPPDATA%/捷截桀/settings.ini`
- 加密密钥：`%LOCALAPPDATA%/捷截桀/secret.bin`
- 仅复制模式的跨系统临时图片：`%LOCALAPPDATA%/捷截桀/ClipboardBridge`，24 小时后或超过 24 张时自动清理。
- 截图目录：默认 `%USERPROFILE%/Pictures/捷截桀`，可在设置窗口中改为任意文件夹。
- 本机 API 仅绑定回环地址，Token 不通过状态接口返回。
- 普通截图、长图和贴屏完全离线；只有翻译功能会访问配置的 AI 服务。

## 已知边界

- DRM/硬件保护视频、UAC 安全桌面和部分独占全屏游戏无法通过普通 GDI 捕获。
- 如果其他截图工具抢占 `PrtSc`，程序会优先使用低级键盘钩子；钩子被安全策略禁用时会回退到系统热键注册。
- 内部窗口类名、单实例互斥量和 `feathershot://` 暂时保留旧名称，以兼容已经存在的调用方。
