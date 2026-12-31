#include "AiTranslatePicker.h"

#include <algorithm>

namespace
{
constexpr wchar_t kPickerClass[] = L"MetasequoiaAiTranslatePicker";
constexpr int kWidthDip = 360;
constexpr int kHeaderHeight = 34;
constexpr int kRowHeight = 32;
constexpr int kFooterHeight = 40;

int SystemDpi()
{
    const HDC screen = GetDC(nullptr);
    if (!screen)
        return 96;
    const int dpi = GetDeviceCaps(screen, LOGPIXELSX);
    ReleaseDC(nullptr, screen);
    return dpi > 0 ? dpi : 96;
}

int Scale(int value, int dpi)
{
    return MulDiv(value, dpi, 96);
}
} // namespace

CAiTranslatePicker::~CAiTranslatePicker()
{
    Destroy();
}

bool CAiTranslatePicker::Visible() const
{
    return _window && IsWindow(_window) && IsWindowVisible(_window);
}

bool CAiTranslatePicker::EnsureWindow(HINSTANCE instance)
{
    if (_window && IsWindow(_window))
        return true;
    static bool registered = false;
    if (!registered)
    {
        WNDCLASSEXW cls = {};
        cls.cbSize = sizeof(cls);
        cls.lpfnWndProc = &CAiTranslatePicker::WindowProc;
        cls.hInstance = instance;
        cls.lpszClassName = kPickerClass;
        cls.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        if (RegisterClassExW(&cls) || GetLastError() == ERROR_CLASS_ALREADY_EXISTS)
            registered = true;
    }
    if (!registered)
        return false;
    _window = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW | WS_EX_TOPMOST, kPickerClass, L"",
                              WS_POPUP | WS_BORDER, 0, 0, 1, 1, nullptr, nullptr, instance, this);
    return _window != nullptr;
}

void CAiTranslatePicker::PlaceNearCaret(int width, int height) const
{
    POINT point{0, 0};
    GUITHREADINFO info = {};
    info.cbSize = sizeof(info);
    if (GetGUIThreadInfo(GetCurrentThreadId(), &info) && info.hwndCaret)
    {
        point.x = info.rcCaret.left;
        point.y = info.rcCaret.bottom;
    }
    else if (GetCursorPos(&point))
    {
        point.y += 18;
    }
    const HMONITOR monitor = MonitorFromPoint(point, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi = {};
    mi.cbSize = sizeof(mi);
    RECT work{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    if (monitor && GetMonitorInfoW(monitor, &mi))
        work = mi.rcWork;
    int x = point.x;
    int y = point.y + 8;
    if (x + width > work.right)
        x = work.right - width;
    if (x < work.left)
        x = work.left;
    if (y + height > work.bottom)
        y = point.y - height - 8;
    if (y < work.top)
        y = work.top;
    SetWindowPos(_window, HWND_TOPMOST, x, y, width, height, SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

void CAiTranslatePicker::Show(HINSTANCE instance, const std::vector<std::wstring> &items, std::size_t selected,
                              const std::wstring &status, bool error)
{
    if (!EnsureWindow(instance))
        return;
    _items = items;
    _selected = items.empty() ? 0 : (std::min)(selected, items.size() - 1);
    _status = status;
    _error = error;
    const int dpi = GetDpiForWindow(_window);
    const int width = Scale(kWidthDip, dpi);
    const int rows = (std::max)(1, static_cast<int>(_items.size()));
    const int height = Scale(kHeaderHeight + rows * kRowHeight + kFooterHeight, dpi);
    PlaceNearCaret(width, height);
    InvalidateRect(_window, nullptr, TRUE);
    UpdateWindow(_window);
}

void CAiTranslatePicker::Update(std::size_t selected, const std::wstring &status, bool error)
{
    _selected = _items.empty() ? 0 : (std::min)(selected, _items.size() - 1);
    _status = status;
    _error = error;
    if (_window && IsWindow(_window))
        InvalidateRect(_window, nullptr, TRUE);
}

void CAiTranslatePicker::Hide()
{
    if (_window && IsWindow(_window))
        ShowWindow(_window, SW_HIDE);
}

void CAiTranslatePicker::Destroy()
{
    if (_window && IsWindow(_window))
        DestroyWindow(_window);
    _window = nullptr;
    _items.clear();
    _status.clear();
}

void CAiTranslatePicker::Paint(HDC dc, const RECT &bounds) const
{
    const int dpi = (std::max)(96, static_cast<int>(GetDpiForWindow(_window)));
    RECT all = bounds;
    const HBRUSH background = CreateSolidBrush(RGB(24, 27, 36));
    FillRect(dc, &all, background);
    DeleteObject(background);
    SetBkMode(dc, TRANSPARENT);
    HFONT font = CreateFontW(-Scale(16, dpi), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                             OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS,
                             L"Microsoft YaHei UI");
    HFONT oldFont = font ? static_cast<HFONT>(SelectObject(dc, font)) : nullptr;

    SetTextColor(dc, RGB(166, 178, 202));
    RECT header{Scale(14, dpi), Scale(7, dpi), bounds.right - Scale(12, dpi), Scale(kHeaderHeight, dpi)};
    DrawTextW(dc, L"选择翻译目标语言", -1, &header, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

    const int listTop = Scale(kHeaderHeight, dpi);
    if (_items.empty())
    {
        SetTextColor(dc, RGB(200, 206, 220));
        RECT empty{Scale(16, dpi), listTop, bounds.right - Scale(12, dpi), listTop + Scale(kRowHeight, dpi)};
        DrawTextW(dc, L"没有可用的目标语言", -1, &empty, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    }
    for (std::size_t i = 0; i < _items.size(); ++i)
    {
        const int top = listTop + Scale(static_cast<int>(i) * kRowHeight, dpi);
        RECT row{Scale(8, dpi), top + Scale(1, dpi), bounds.right - Scale(8, dpi),
                 top + Scale(kRowHeight - 1, dpi)};
        if (i == _selected)
        {
            const HBRUSH highlight = CreateSolidBrush(RGB(44, 100, 214));
            FillRect(dc, &row, highlight);
            DeleteObject(highlight);
            SetTextColor(dc, RGB(255, 255, 255));
        }
        else
        {
            SetTextColor(dc, RGB(230, 234, 243));
        }
        RECT text = row;
        text.left += Scale(14, dpi);
        DrawTextW(dc, _items[i].c_str(), -1, &text, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    }

    const int footerTop = bounds.bottom - Scale(kFooterHeight, dpi);
    HPEN line = CreatePen(PS_SOLID, 1, RGB(54, 61, 78));
    HPEN oldPen = static_cast<HPEN>(SelectObject(dc, line));
    MoveToEx(dc, Scale(12, dpi), footerTop, nullptr);
    LineTo(dc, bounds.right - Scale(12, dpi), footerTop);
    SelectObject(dc, oldPen);
    DeleteObject(line);
    SetTextColor(dc, _error ? RGB(255, 133, 133) : RGB(166, 178, 202));
    const std::wstring footer = _status.empty() ? L"↑ / ↓ 切换    Enter 确认    Esc 取消" : _status;
    RECT status{Scale(14, dpi), footerTop, bounds.right - Scale(12, dpi), bounds.bottom - Scale(3, dpi)};
    DrawTextW(dc, footer.c_str(), -1, &status,
              DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);

    if (oldFont)
        SelectObject(dc, oldFont);
    if (font)
        DeleteObject(font);
}

LRESULT CALLBACK CAiTranslatePicker::WindowProc(HWND window, UINT message, WPARAM wparam, LPARAM lparam)
{
    CAiTranslatePicker *self = reinterpret_cast<CAiTranslatePicker *>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE)
    {
        auto *create = reinterpret_cast<CREATESTRUCTW *>(lparam);
        self = static_cast<CAiTranslatePicker *>(create->lpCreateParams);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        if (self)
            self->_window = window;
        return TRUE;
    }
    if (message == WM_MOUSEACTIVATE)
        return MA_NOACTIVATE;
    if (message == WM_ERASEBKGND)
        return 1;
    if (message == WM_PAINT && self)
    {
        PAINTSTRUCT paint = {};
        HDC dc = BeginPaint(window, &paint);
        RECT bounds = {};
        GetClientRect(window, &bounds);
        self->Paint(dc, bounds);
        EndPaint(window, &paint);
        return 0;
    }
    if (message == WM_NCDESTROY && self)
    {
        self->_window = nullptr;
        SetWindowLongPtrW(window, GWLP_USERDATA, 0);
    }
    return DefWindowProcW(window, message, wparam, lparam);
}
