#include "pin_window.h"
#include "config.h"
#include "theme.h"
#include <array>
#include <dwmapi.h>

namespace feather {
namespace {

constexpr wchar_t kPinClass[] = L"FeatherShot.PinWindow";
constexpr UINT kMenuCopy = 1, kMenuSave = 2, kMenuOpacity = 3, kMenuClose = 4,
               kMenuToggleOriginal = 5, kMenuCopyTranslatedText = 6, kMenuCopySourceText = 7;
constexpr UINT kMenuPen = 10, kMenuRectangle = 11, kMenuArrow = 12,
               kMenuMosaic = 13, kMenuUndo = 14, kMenuRotate = 15,
               kMenuFinishEdit = 16;
constexpr UINT kMenuNewGroup = 100, kMenuRenameGroup = 101,
               kMenuDeleteGroup = 102, kMenuUngroup = 103,
               kMenuToggleGroup = 104, kMenuArrangeGroup = 105,
               kMenuCloseGroup = 106, kMenuGroupBase = 1000;

constexpr std::array<COLORREF, 8> kGroupColors = {
  RGB(69, 199, 255), RGB(255, 174, 66), RGB(193, 117, 255), RGB(75, 225, 158),
  RGB(255, 105, 140), RGB(96, 165, 250), RGB(250, 204, 21), RGB(45, 212, 191)
};

struct PinGroupDefinition {
  int id{};
  std::wstring name;
};

std::vector<PinGroupDefinition> g_groups;
int g_nextGroupId{1};
std::function<void(std::wstring)> g_groupsChanged;

PinGroupDefinition* FindGroup(int id) {
  const auto found = std::find_if(g_groups.begin(), g_groups.end(),
      [id](const PinGroupDefinition& group) { return group.id == id; });
  return found == g_groups.end() ? nullptr : &*found;
}

std::wstring SerializeGroups() {
  std::wstring result;
  for (const auto& group : g_groups) {
    if (!result.empty()) result.push_back(L'|');
    for (wchar_t value : group.name) {
      if (value == L'|' || value == L'\\') result.push_back(L'\\');
      result.push_back(value);
    }
  }
  return result;
}

std::vector<std::wstring> DeserializeGroups(std::wstring_view serialized) {
  std::vector<std::wstring> result;
  std::wstring current;
  bool escaped = false;
  for (wchar_t value : serialized) {
    if (escaped) { current.push_back(value); escaped = false; }
    else if (value == L'\\') escaped = true;
    else if (value == L'|') {
      if (!current.empty()) result.push_back(std::move(current));
      current.clear();
    } else current.push_back(value);
  }
  if (escaped) current.push_back(L'\\');
  if (!current.empty()) result.push_back(std::move(current));
  return result;
}

void PersistGroups() {
  const std::wstring serialized = SerializeGroups();
  const fs::path settings = Config::IniPath();
  WritePrivateProfileStringW(L"pins", L"groups", serialized.c_str(), settings.c_str());
  WritePrivateProfileStringW(nullptr, nullptr, nullptr, settings.c_str());
  if (g_groupsChanged) g_groupsChanged(serialized);
}

struct GroupDialogState {
  bool accepted{};
  std::wstring value;
  std::wstring initial;
};

INT_PTR CALLBACK GroupDialogProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
  auto* state = reinterpret_cast<GroupDialogState*>(GetWindowLongPtrW(window, DWLP_USER));
  switch (message) {
    case WM_INITDIALOG: {
      state = reinterpret_cast<GroupDialogState*>(lParam);
      SetWindowLongPtrW(window, DWLP_USER, reinterpret_cast<LONG_PTR>(state));
      HWND edit = GetDlgItem(window, 10);
      SetWindowTextW(edit, state->initial.c_str());
      SendMessageW(edit, EM_SETLIMITTEXT, 40, 0);
      SetFocus(edit);
      SendMessageW(edit, EM_SETSEL, 0, -1);
      BOOL dark = CurrentTheme().win32Bg != RGB(241, 245, 249);
      DwmSetWindowAttribute(window, 20, &dark, sizeof(dark));
      return FALSE;
    }
    case WM_COMMAND:
      if (state && LOWORD(wParam) == IDOK) {
        wchar_t value[64]{};
        GetWindowTextW(GetDlgItem(window, 10), value, _countof(value));
        std::wstring name(value);
        const auto first = name.find_first_not_of(L" \t\r\n");
        const auto last = name.find_last_not_of(L" \t\r\n");
        if (first == std::wstring::npos) {
          MessageBeep(MB_ICONWARNING); SetFocus(GetDlgItem(window, 10)); return 0;
        }
        state->value = name.substr(first, last - first + 1);
        state->accepted = true;
        EndDialog(window, IDOK);
      } else if (LOWORD(wParam) == IDCANCEL) EndDialog(window, IDCANCEL);
      return TRUE;
    case WM_CLOSE: EndDialog(window, IDCANCEL); return TRUE;
    case WM_CTLCOLORSTATIC: {
      HDC dc = reinterpret_cast<HDC>(wParam);
      SetBkMode(dc, TRANSPARENT); SetTextColor(dc, CurrentTheme().win32Text);
      return reinterpret_cast<LRESULT>(GetStockObject(HOLLOW_BRUSH));
    }
    case WM_CTLCOLORDLG: {
      static HBRUSH brush = nullptr;
      static COLORREF color = 0;
      if (!brush || color != CurrentTheme().win32Bg) {
        if (brush) DeleteObject(brush);
        color = CurrentTheme().win32Bg;
        brush = CreateSolidBrush(color);
      }
      return reinterpret_cast<LRESULT>(brush);
    }
  }
  return FALSE;
}

void AppendWord(std::vector<uint8_t>& bytes, WORD value) {
  const size_t offset = bytes.size();
  bytes.resize(offset + sizeof(value));
  std::memcpy(bytes.data() + offset, &value, sizeof(value));
}

void AppendWide(std::vector<uint8_t>& bytes, std::wstring_view value) {
  const size_t offset = bytes.size();
  bytes.resize(offset + (value.size() + 1) * sizeof(wchar_t));
  std::memcpy(bytes.data() + offset, value.data(), value.size() * sizeof(wchar_t));
  std::memset(bytes.data() + offset + value.size() * sizeof(wchar_t), 0, sizeof(wchar_t));
}

void AlignDword(std::vector<uint8_t>& bytes) {
  bytes.resize((bytes.size() + 3) & ~size_t(3));
}

void AppendDialogItem(std::vector<uint8_t>& bytes, DWORD style, short x, short y,
                      short width, short height, WORD id, WORD classAtom,
                      std::wstring_view title) {
  AlignDword(bytes);
  DLGITEMTEMPLATE item{};
  item.style = style; item.x = x; item.y = y; item.cx = width; item.cy = height; item.id = id;
  const size_t offset = bytes.size();
  bytes.resize(offset + sizeof(item));
  std::memcpy(bytes.data() + offset, &item, sizeof(item));
  AppendWord(bytes, 0xffff); AppendWord(bytes, classAtom);
  AppendWide(bytes, title);
  AppendWord(bytes, 0);
}

std::vector<uint8_t> BuildGroupDialogTemplate(std::wstring_view title) {
  std::vector<uint8_t> bytes;
  DLGTEMPLATE dialog{};
  dialog.style = WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER | DS_SETFONT;
  dialog.dwExtendedStyle = WS_EX_TOPMOST | WS_EX_TOOLWINDOW;
  dialog.cdit = 4; dialog.cx = 230; dialog.cy = 90;
  bytes.resize(sizeof(dialog));
  std::memcpy(bytes.data(), &dialog, sizeof(dialog));
  AppendWord(bytes, 0); AppendWord(bytes, 0); AppendWide(bytes, title);
  AppendWord(bytes, 9); AppendWide(bytes, L"Microsoft YaHei UI");
  AppendDialogItem(bytes, WS_CHILD | WS_VISIBLE | SS_LEFT,
                   12, 10, 80, 12, static_cast<WORD>(-1), 0x0082, L"分组名称");
  AppendDialogItem(bytes, WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL,
                   12, 27, 206, 16, 10, 0x0081, L"");
  AppendDialogItem(bytes, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                   116, 57, 48, 18, IDCANCEL, 0x0080, L"取消");
  AppendDialogItem(bytes, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
                   170, 57, 48, 18, IDOK, 0x0080, L"确定");
  return bytes;
}

std::optional<std::wstring> PromptGroupName(HINSTANCE instance, HWND owner,
                                             const wchar_t* title,
                                             std::wstring initial = {}) {
  GroupDialogState state{}; state.initial = std::move(initial);
  const std::vector<uint8_t> bytes = BuildGroupDialogTemplate(title);
  DialogBoxIndirectParamW(instance, reinterpret_cast<const DLGTEMPLATE*>(bytes.data()), owner,
                          GroupDialogProc, reinterpret_cast<LPARAM>(&state));
  return state.accepted ? std::optional<std::wstring>(state.value) : std::nullopt;
}

const wchar_t* EditToolName(int tool) {
  switch (tool) {
    case 0: return L"画笔";
    case 1: return L"矩形";
    case 2: return L"箭头";
    case 3: return L"马赛克";
    default: return L"编辑";
  }
}

}  // namespace

std::vector<PinWindow*> PinWindow::pins_;

PinWindow::PinWindow(HINSTANCE instance, Image image, RECT screenRect,
                     fs::path captureDirectory, std::optional<PinTranslation> translation)
    : instance_(instance), image_(std::move(image)), screenRect_(screenRect),
      captureDirectory_(std::move(captureDirectory)), translation_(std::move(translation)) {}

PinWindow::~PinWindow() {
  if (bitmap_) DeleteObject(bitmap_);
  std::erase(pins_, this);
}

bool PinWindow::Create(HINSTANCE instance, Image image, const RECT& screenRect,
                       fs::path captureDirectory, std::optional<PinTranslation> translation) {
  if (image.empty()) return false;
  auto* pin = new PinWindow(instance, std::move(image), screenRect,
                            std::move(captureDirectory), std::move(translation));
  if (!pin->Show()) { delete pin; return false; }
  return true;
}

void PinWindow::ConfigureGroups(std::wstring_view serialized,
                                std::function<void(std::wstring)> changed) {
  g_groups.clear();
  g_nextGroupId = 1;
  for (std::wstring& name : DeserializeGroups(serialized)) {
    if (g_groups.size() >= 24) break;
    g_groups.push_back({g_nextGroupId++, std::move(name)});
  }
  for (PinWindow* pin : pins_) pin->group_ = -1;
  g_groupsChanged = std::move(changed);
}

size_t PinWindow::Count() { return pins_.size(); }

bool PinWindow::ToggleAll() {
  const bool shouldShow = std::none_of(pins_.begin(), pins_.end(), [](PinWindow* pin) {
    return IsWindowVisible(pin->window_) != FALSE;
  });
  for (PinWindow* pin : pins_) ShowWindow(pin->window_, shouldShow ? SW_SHOWNOACTIVATE : SW_HIDE);
  return shouldShow;
}

void PinWindow::ArrangeAll() {
  ArrangeGroup(-1);
  for (const auto& group : g_groups) ArrangeGroup(group.id);
}

void PinWindow::CloseAll() {
  const auto copy = pins_;
  for (PinWindow* pin : copy) if (IsWindow(pin->window_)) DestroyWindow(pin->window_);
}

bool PinWindow::Show() {
  WNDCLASSEXW cls{sizeof(cls)};
  cls.style = CS_DBLCLKS;
  cls.hInstance = instance_;
  cls.lpfnWndProc = WindowProc;
  cls.lpszClassName = kPinClass;
  cls.hCursor = LoadCursorW(nullptr, IDC_SIZEALL);
  if (!RegisterClassExW(&cls) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;
  bitmap_ = CreateBitmap(image_);
  const int width = image_.width;
  const int height = image_.height;
  const int x = screenRect_.left;
  const int y = screenRect_.top;
  window_ = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_LAYERED,
      kPinClass, L"捷截桀 贴屏", WS_POPUP, x, y, width, height,
      nullptr, nullptr, instance_, this);
  if (!window_) return false;
  pins_.push_back(this);
  SetLayeredWindowAttributes(window_, 0, opacity_, LWA_ALPHA);
  ShowWindow(window_, SW_SHOWNOACTIVATE);
  UpdateWindow(window_);
  return true;
}

void PinWindow::Paint() {
  PAINTSTRUCT paint{};
  HDC target = BeginPaint(window_, &paint);
  RECT client{}; GetClientRect(window_, &client);
  const int width = RectWidth(client), height = RectHeight(client);
  HDC buffer = CreateCompatibleDC(target);
  HBITMAP bufferBitmap = CreateCompatibleBitmap(target, width, height);
  HGDIOBJ oldBuffer = SelectObject(buffer, bufferBitmap);
  HDC source = CreateCompatibleDC(target);
  HGDIOBJ old = SelectObject(source, bitmap_);
  PatBlt(buffer, 0, 0, width, height, BLACKNESS);
  SetStretchBltMode(buffer, HALFTONE);
  SetBrushOrgEx(buffer, 0, 0, nullptr);
  const Image& active = ActiveDisplayImage();
  StretchBlt(buffer, 1, 1, width - 2, height - 2,
             source, 0, 0, active.width, active.height, SRCCOPY);
  SelectObject(source, old);
  DeleteDC(source);

  COLORREF borderColor = CurrentTheme().pinBorder;
  if (const PinGroupDefinition* group = FindGroup(group_)) {
    const size_t index = static_cast<size_t>(group->id - 1) % kGroupColors.size();
    borderColor = kGroupColors[index];
  }
  HBRUSH border = CreateSolidBrush(borderColor);
  FrameRect(buffer, &client, border);
  DeleteObject(border);

  if (editing_) {
    Gdiplus::Graphics graphics(buffer);
    graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    const int barWidth = std::min(width - 12, 260);
    Gdiplus::SolidBrush shadow(Gdiplus::Color(205, 8, 10, 18));
    graphics.FillRectangle(&shadow, 6, 6, barWidth, 31);
    Gdiplus::Pen accent(CurrentTheme().accentPrimary, 1.5f);
    graphics.DrawRectangle(&accent, 6, 6, barWidth, 31);
    std::wstring status = L"编辑 · ";
    status += EditToolName(static_cast<int>(editTool_));
    status += L"   1–4 切换  Ctrl+Z 撤销  Enter 完成";
    Gdiplus::Font font(L"Microsoft YaHei UI", 12.0f, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    Gdiplus::SolidBrush text(CurrentTheme().textPrimary);
    Gdiplus::RectF box(15.0f, 7.0f, static_cast<float>(barWidth - 18), 29.0f);
    Gdiplus::StringFormat format;
    format.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    graphics.DrawString(status.c_str(), -1, &font, box, &format, &text);
  }

  BitBlt(target, 0, 0, width, height, buffer, 0, 0, SRCCOPY);
  SelectObject(buffer, oldBuffer);
  DeleteObject(bufferBitmap);
  DeleteDC(buffer);
  EndPaint(window_, &paint);
}

const Image& PinWindow::ActiveDisplayImage() const {
  if (showingOriginal_ && translation_ && !translation_->originalImage.empty()) {
    return translation_->originalImage;
  }
  return image_;
}

void PinWindow::RefreshBitmap() {
  if (bitmap_) DeleteObject(bitmap_);
  bitmap_ = CreateBitmap(ActiveDisplayImage());
  InvalidateRect(window_, nullptr, FALSE);
}

void PinWindow::ResizeBy(double factor, POINT anchor) {
  RECT window{}; GetWindowRect(window_, &window);
  const int oldWidth = RectWidth(window), oldHeight = RectHeight(window);
  zoom_ = std::clamp(zoom_ * factor, 0.15, 8.0);
  const int width = std::max(40, static_cast<int>(std::lround(image_.width * zoom_)));
  const int height = std::max(30, static_cast<int>(std::lround(image_.height * zoom_)));
  const double relativeX = oldWidth > 0 ? static_cast<double>(anchor.x - window.left) / oldWidth : 0.5;
  const double relativeY = oldHeight > 0 ? static_cast<double>(anchor.y - window.top) / oldHeight : 0.5;
  const int x = anchor.x - static_cast<int>(std::lround(relativeX * width));
  const int y = anchor.y - static_cast<int>(std::lround(relativeY * height));
  SetWindowPos(window_, HWND_TOPMOST, x, y, width, height,
               SWP_NOACTIVATE | SWP_NOCOPYBITS);
  RedrawWindow(window_, nullptr, nullptr,
               RDW_INVALIDATE | RDW_FRAME | RDW_UPDATENOW | RDW_ALLCHILDREN);
}

void PinWindow::SetEditTool(EditTool tool) {
  if (showingOriginal_) {
    showingOriginal_ = false;
    RefreshBitmap();
  }
  editing_ = true;
  editTool_ = tool;
  SetCursor(LoadCursorW(nullptr, IDC_CROSS));
  InvalidateRect(window_, nullptr, FALSE);
}

void PinWindow::PushUndo() {
  if (undo_.size() >= 12) undo_.erase(undo_.begin());
  undo_.push_back(image_);
}

void PinWindow::Undo() {
  if (undo_.empty()) return;
  image_ = std::move(undo_.back());
  undo_.pop_back();
  RefreshBitmap();
}

POINT PinWindow::ImagePoint(POINT client) const {
  RECT bounds{}; GetClientRect(window_, &bounds);
  const int clientWidth = std::max(1, RectWidth(bounds) - 2);
  const int clientHeight = std::max(1, RectHeight(bounds) - 2);
  return POINT{
    std::clamp(static_cast<LONG>((client.x - 1) * image_.width / clientWidth), 0L,
               static_cast<LONG>(std::max(0, image_.width - 1))),
    std::clamp(static_cast<LONG>((client.y - 1) * image_.height / clientHeight), 0L,
               static_cast<LONG>(std::max(0, image_.height - 1)))
  };
}

void PinWindow::UpdateEdit(POINT client) {
  if (!editDragging_) return;
  const POINT current = ImagePoint(client);
  const int thickness = std::clamp(std::min(image_.width, image_.height) / 140, 3, 12);
  const COLORREF color = CurrentTheme().win32Accent;
  if (editTool_ == EditTool::Pen) {
    DrawImageLine(image_, editLast_, current, color, thickness);
    editLast_ = current;
  } else {
    image_ = editBase_;
    if (editTool_ == EditTool::Rectangle) {
      DrawImageRectangle(image_, RECT{editStart_.x, editStart_.y, current.x, current.y},
                         color, thickness);
    } else if (editTool_ == EditTool::Arrow) {
      DrawImageArrow(image_, editStart_, current, color, thickness);
    } else {
      PixelateImageRect(image_, RECT{editStart_.x, editStart_.y, current.x, current.y},
                        std::clamp(std::min(image_.width, image_.height) / 45, 7, 24));
    }
  }
  RefreshBitmap();
}

void PinWindow::RotateClockwise() {
  PushUndo();
  image_ = feather::RotateImageClockwise(image_);
  RefreshBitmap();
  RECT window{}; GetWindowRect(window_, &window);
  const int width = std::max(40, static_cast<int>(std::lround(image_.width * zoom_)));
  const int height = std::max(30, static_cast<int>(std::lround(image_.height * zoom_)));
  SetWindowPos(window_, HWND_TOPMOST, window.left, window.top, width, height,
               SWP_NOACTIVATE | SWP_NOCOPYBITS);
}

void PinWindow::SetGroup(int group) {
  group_ = (group < 0 || FindGroup(group)) ? group : -1;
  InvalidateRect(window_, nullptr, FALSE);
}

void PinWindow::ToggleGroup(int group) {
  bool anyVisible = false;
  for (PinWindow* pin : pins_) if (pin->group_ == group && IsWindowVisible(pin->window_)) anyVisible = true;
  for (PinWindow* pin : pins_) if (pin->group_ == group) {
    ShowWindow(pin->window_, anyVisible ? SW_HIDE : SW_SHOWNOACTIVATE);
  }
}

void PinWindow::ArrangeGroup(int group) {
  std::vector<PinWindow*> groupPins;
  for (PinWindow* pin : pins_) if (pin->group_ == group) groupPins.push_back(pin);
  if (groupPins.empty()) return;
  RECT first{}; GetWindowRect(groupPins.front()->window_, &first);
  MONITORINFO monitor{sizeof(monitor)};
  GetMonitorInfoW(MonitorFromRect(&first, MONITOR_DEFAULTTONEAREST), &monitor);
  int slot = 0;
  if (group >= 0) {
    const auto found = std::find_if(g_groups.begin(), g_groups.end(),
        [group](const PinGroupDefinition& value) { return value.id == group; });
    if (found != g_groups.end()) slot = static_cast<int>(found - g_groups.begin()) + 1;
  }
  int x = monitor.rcWork.left + 24 + slot * 18;
  int y = monitor.rcWork.top + 24 + slot * 18;
  for (PinWindow* pin : groupPins) {
    RECT rect{}; GetWindowRect(pin->window_, &rect);
    const int width = RectWidth(rect), height = RectHeight(rect);
    if (x + width > monitor.rcWork.right - 16) x = monitor.rcWork.left + 24 + slot * 18;
    if (y + height > monitor.rcWork.bottom - 16) y = monitor.rcWork.top + 24 + slot * 18;
    SetWindowPos(pin->window_, HWND_TOPMOST, x, y, width, height,
                 SWP_NOACTIVATE | SWP_SHOWWINDOW);
    x += 30; y += 30;
  }
}

void PinWindow::CloseGroup(int group) {
  const auto copy = pins_;
  for (PinWindow* pin : copy) if (pin->group_ == group && IsWindow(pin->window_)) {
    DestroyWindow(pin->window_);
  }
}

void PinWindow::ShowMenu(POINT screen) {
  HMENU menu = CreatePopupMenu();
  HMENU edit = CreatePopupMenu();
  HMENU groups = CreatePopupMenu();
  if (translation_) {
    if (!translation_->originalImage.empty()) {
      AppendMenuW(menu, MF_STRING, kMenuToggleOriginal,
                  showingOriginal_ ? L"显示译文画面" : L"对比原图画面");
    }
    if (!translation_->translatedText.empty()) {
      AppendMenuW(menu, MF_STRING, kMenuCopyTranslatedText, L"复制译文文本");
    }
    if (!translation_->sourceText.empty()) {
      AppendMenuW(menu, MF_STRING, kMenuCopySourceText, L"复制原文文本");
    }
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
  }
  AppendMenuW(menu, MF_STRING, kMenuCopy, L"复制到剪贴板");
  AppendMenuW(menu, MF_STRING, kMenuSave, L"另存为…");
  AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

  AppendMenuW(edit, MF_STRING | (editTool_ == EditTool::Pen ? MF_CHECKED : 0), kMenuPen, L"画笔\t1");
  AppendMenuW(edit, MF_STRING | (editTool_ == EditTool::Rectangle ? MF_CHECKED : 0), kMenuRectangle, L"矩形\t2");
  AppendMenuW(edit, MF_STRING | (editTool_ == EditTool::Arrow ? MF_CHECKED : 0), kMenuArrow, L"箭头\t3");
  AppendMenuW(edit, MF_STRING | (editTool_ == EditTool::Mosaic ? MF_CHECKED : 0), kMenuMosaic, L"马赛克\t4");
  AppendMenuW(edit, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(edit, MF_STRING | (undo_.empty() ? MF_GRAYED : 0), kMenuUndo, L"撤销\tCtrl+Z");
  AppendMenuW(edit, MF_STRING, kMenuRotate, L"顺时针旋转");
  if (editing_) AppendMenuW(edit, MF_STRING, kMenuFinishEdit, L"完成编辑\tEnter");
  AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(edit), L"编辑图片");

  AppendMenuW(groups, MF_STRING | (group_ < 0 ? MF_CHECKED : 0), kMenuUngroup, L"未分组");
  if (g_groups.empty()) {
    AppendMenuW(groups, MF_STRING | MF_GRAYED, 0, L"尚未创建分组");
  } else {
    for (size_t i = 0; i < g_groups.size(); ++i) {
      AppendMenuW(groups, MF_STRING | (g_groups[i].id == group_ ? MF_CHECKED : 0),
                  kMenuGroupBase + i, g_groups[i].name.c_str());
    }
  }
  AppendMenuW(groups, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(groups, MF_STRING | (g_groups.size() >= 24 ? MF_GRAYED : 0),
              kMenuNewGroup, L"新建分组…");
  AppendMenuW(groups, MF_STRING | (group_ < 0 ? MF_GRAYED : 0),
              kMenuRenameGroup, L"重命名当前分组…");
  AppendMenuW(groups, MF_STRING | (group_ < 0 ? MF_GRAYED : 0),
              kMenuDeleteGroup, L"删除当前分组");
  AppendMenuW(groups, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(groups, MF_STRING | (group_ < 0 ? MF_GRAYED : 0),
              kMenuToggleGroup, L"隐藏/显示本组");
  AppendMenuW(groups, MF_STRING | (group_ < 0 ? MF_GRAYED : 0),
              kMenuArrangeGroup, L"整理本组");
  AppendMenuW(groups, MF_STRING | (group_ < 0 ? MF_GRAYED : 0),
              kMenuCloseGroup, L"关闭本组贴图");
  AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(groups), L"贴图分组");

  AppendMenuW(menu, MF_STRING, kMenuOpacity, opacity_ == 255 ? L"半透明" : L"恢复不透明");
  AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(menu, MF_STRING, kMenuClose, L"关闭贴图");
  SetForegroundWindow(window_);
  const UINT command = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON,
                                      screen.x, screen.y, 0, window_, nullptr);
  DestroyMenu(menu);
  ExecuteMenuCommand(command);
}

void PinWindow::ExecuteMenuCommand(UINT command) {
  if (command == kMenuToggleOriginal && translation_ && !translation_->originalImage.empty()) {
    showingOriginal_ = !showingOriginal_;
    RefreshBitmap();
  } else if (command == kMenuCopyTranslatedText && translation_ && !translation_->translatedText.empty()) {
    CopyTextToClipboard(window_, translation_->translatedText);
  } else if (command == kMenuCopySourceText && translation_ && !translation_->sourceText.empty()) {
    CopyTextToClipboard(window_, translation_->sourceText);
  } else if (command == kMenuCopy) {
    if (!CopyImageToClipboard(window_, ActiveDisplayImage())) {
      MessageBoxW(window_, L"剪贴板暂时被其他程序占用，请稍后重试。",
                  L"复制图片失败", MB_OK | MB_ICONWARNING);
    }
  } else if (command == kMenuSave) {
    wchar_t file[MAX_PATH] = L"捷截桀.png";
    OPENFILENAMEW dialog{sizeof(dialog)};
    dialog.hwndOwner = window_;
    dialog.lpstrFilter = L"PNG 图片\0*.png\0\0";
    dialog.lpstrFile = file;
    dialog.nMaxFile = MAX_PATH;
    const fs::path initialDirectory = captureDirectory_.empty()
        ? DefaultCaptureDirectory() : captureDirectory_;
    dialog.lpstrInitialDir = initialDirectory.c_str();
    dialog.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
    dialog.lpstrDefExt = L"png";
    if (GetSaveFileNameW(&dialog)) SavePng(ActiveDisplayImage(), file);
  } else if (command == kMenuOpacity) {
    opacity_ = opacity_ == 255 ? 170 : 255;
    SetLayeredWindowAttributes(window_, 0, opacity_, LWA_ALPHA);
  } else if (command == kMenuPen) SetEditTool(EditTool::Pen);
  else if (command == kMenuRectangle) SetEditTool(EditTool::Rectangle);
  else if (command == kMenuArrow) SetEditTool(EditTool::Arrow);
  else if (command == kMenuMosaic) SetEditTool(EditTool::Mosaic);
  else if (command == kMenuUndo) Undo();
  else if (command == kMenuRotate) RotateClockwise();
  else if (command == kMenuFinishEdit) { editing_ = false; InvalidateRect(window_, nullptr, FALSE); }
  else if (command == kMenuUngroup) SetGroup(-1);
  else if (command >= kMenuGroupBase &&
           command < kMenuGroupBase + static_cast<UINT>(g_groups.size())) {
    SetGroup(g_groups[command - kMenuGroupBase].id);
  } else if (command == kMenuNewGroup) {
    if (auto name = PromptGroupName(instance_, window_, L"新建贴图分组")) {
      const bool duplicate = std::any_of(g_groups.begin(), g_groups.end(),
          [&](const PinGroupDefinition& group) { return _wcsicmp(group.name.c_str(), name->c_str()) == 0; });
      if (duplicate) {
        MessageBoxW(window_, L"已经存在同名分组。", L"无法新建分组", MB_OK | MB_ICONWARNING);
      } else {
        const int id = g_nextGroupId++;
        g_groups.push_back({id, std::move(*name)});
        SetGroup(id);
        PersistGroups();
      }
    }
  } else if (command == kMenuRenameGroup) {
    if (PinGroupDefinition* group = FindGroup(group_)) {
      const int groupId = group->id;
      if (auto name = PromptGroupName(instance_, window_, L"重命名贴图分组", group->name)) {
        const bool duplicate = std::any_of(g_groups.begin(), g_groups.end(),
            [&](const PinGroupDefinition& value) {
              return value.id != groupId && _wcsicmp(value.name.c_str(), name->c_str()) == 0;
            });
        if (duplicate) {
          MessageBoxW(window_, L"已经存在同名分组。", L"无法重命名", MB_OK | MB_ICONWARNING);
        } else if (PinGroupDefinition* current = FindGroup(groupId)) {
          current->name = std::move(*name);
          PersistGroups();
        }
      }
    }
  } else if (command == kMenuDeleteGroup) {
    if (PinGroupDefinition* group = FindGroup(group_)) {
      const int id = group->id;
      const std::wstring prompt = L"删除分组“" + group->name + L"”？\n组内贴图会保留并变为未分组。";
      if (MessageBoxW(window_, prompt.c_str(), L"删除贴图分组",
                      MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) == IDYES) {
        for (PinWindow* pin : pins_) if (pin->group_ == id) {
          pin->group_ = -1; InvalidateRect(pin->window_, nullptr, FALSE);
        }
        std::erase_if(g_groups, [id](const PinGroupDefinition& value) { return value.id == id; });
        PersistGroups();
      }
    }
  } else if (command == kMenuToggleGroup) ToggleGroup(group_);
  else if (command == kMenuArrangeGroup) ArrangeGroup(group_);
  else if (command == kMenuCloseGroup) CloseGroup(group_);
  else if (command == kMenuClose) DestroyWindow(window_);
}

LRESULT CALLBACK PinWindow::WindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
  auto* self = reinterpret_cast<PinWindow*>(GetWindowLongPtrW(window, GWLP_USERDATA));
  if (message == WM_NCCREATE) {
    self = static_cast<PinWindow*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
    self->window_ = window;
    SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
  }
  if (!self) return DefWindowProcW(window, message, wParam, lParam);
  LRESULT result = self->Handle(message, wParam, lParam);
  if (message == WM_NCDESTROY) {
    SetWindowLongPtrW(window, GWLP_USERDATA, 0);
    delete self;
  }
  return result;
}

LRESULT PinWindow::Handle(UINT message, WPARAM wParam, LPARAM lParam) {
  switch (message) {
    case WM_PAINT: Paint(); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_COMMAND: ExecuteMenuCommand(LOWORD(wParam)); return 0;
    case WM_NCHITTEST: return editing_ ? HTCLIENT : HTCAPTION;
    case WM_MOUSEWHEEL: {
      POINT anchor{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
      ResizeBy(GET_WHEEL_DELTA_WPARAM(wParam) > 0 ? 1.1 : (1.0 / 1.1), anchor);
      return 0;
    }
    case WM_LBUTTONDOWN:
      if (editing_) {
        SetFocus(window_);
        SetCapture(window_);
        editDragging_ = true;
        editStart_ = editLast_ = ImagePoint(POINT{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)});
        PushUndo();
        editBase_ = image_;
        if (editTool_ == EditTool::Pen) UpdateEdit(POINT{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)});
      }
      return 0;
    case WM_MOUSEMOVE:
      if (editing_ && editDragging_) UpdateEdit(POINT{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)});
      return 0;
    case WM_LBUTTONUP:
      if (editing_ && editDragging_) {
        UpdateEdit(POINT{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)});
        editDragging_ = false;
        editBase_ = {};
        ReleaseCapture();
      }
      return 0;
    case WM_RBUTTONUP: {
      POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
      ClientToScreen(window_, &point);
      ShowMenu(point);
      return 0;
    }
    case WM_NCRBUTTONUP: {
      POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
      ShowMenu(point);
      return 0;
    }
    case WM_LBUTTONDBLCLK: if (!editing_) DestroyWindow(window_); return 0;
    case WM_NCLBUTTONDBLCLK: if (!editing_) DestroyWindow(window_); return 0;
    case WM_KEYDOWN:
      if (editing_ && (GetKeyState(VK_CONTROL) & 0x8000) && wParam == 'Z') Undo();
      else if (editing_ && wParam >= '1' && wParam <= '4') SetEditTool(static_cast<EditTool>(wParam - '1'));
      else if (editing_ && (wParam == VK_RETURN || wParam == VK_ESCAPE)) {
        editing_ = false; editDragging_ = false; ReleaseCapture(); InvalidateRect(window_, nullptr, FALSE);
      } else if (wParam == VK_ESCAPE) DestroyWindow(window_);
      return 0;
    case WM_SETCURSOR:
      if (editing_) { SetCursor(LoadCursorW(nullptr, IDC_CROSS)); return TRUE; }
      break;
    case WM_NCDESTROY: return DefWindowProcW(window_, message, wParam, lParam);
  }
  return DefWindowProcW(window_, message, wParam, lParam);
}

}  // namespace feather
