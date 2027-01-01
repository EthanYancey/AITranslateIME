#include "AiTranslatePicker.h"

#include <algorithm>

namespace
{
constexpr wchar_t kPickerClass[] = L"MetasequoiaAiTranslatePicker";
constexpr int kWidthDip = 400;
constexpr int kHeaderHeight = 34;
constexpr int kRowHeight = 56;
constexpr int kFooterHeight = 40;
constexpr UINT_PTR kAnimationTimer = 1;
constexpr UINT kAnimationIntervalMs = 80;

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
    _pending = !error;
    _translations.assign(_items.size(), std::wstring{});
    const int dpi = GetDpiForWindow(_window);
    const int width = Scale(kWidthDip, dpi);
    const int rows = (std::max)(1, static_cast<int>(_items.size()));
    const int height = Scale(kHeaderHeight + rows * kRowHeight + kFooterHeight, dpi);
    PlaceNearCaret(width, height);
    if (_pending)
        StartAnimation();
    RefreshAccessibleText();
    InvalidateRect(_window, nullptr, TRUE);
    UpdateWindow(_window);
}

void CAiTranslatePicker::Update(std::size_t selected, const std::wstring &status, bool error)
{
    _selected = _items.empty() ? 0 : (std::min)(selected, _items.size() - 1);
    _status = status;
    _error = error;
    if (error)
    {
        _pending = false;
        StopAnimation();
    }
    if (_window && IsWindow(_window))
    {
        RefreshAccessibleText();
        InvalidateRect(_window, nullptr, TRUE);
    }
}

void CAiTranslatePicker::SetPending()
{
    _pending = true;
    _error = false;
    _frame = 0;
    _translations.assign(_items.size(), std::wstring{});
    if (_window && IsWindow(_window))
    {
        StartAnimation();
        InvalidateRect(_window, nullptr, FALSE);
    }
}

void CAiTranslatePicker::SetTranslations(const std::vector<std::wstring> &translations)
{
    _translations = translations;
    _translations.resize(_items.size());
    _pending = false;
    StopAnimation();
    if (_window && IsWindow(_window))
        InvalidateRect(_window, nullptr, TRUE);
}

void CAiTranslatePicker::StartAnimation()
{
    if (!_window || !IsWindow(_window))
        return;
    if (_timer == 0)
        _timer = SetTimer(_window, kAnimationTimer, kAnimationIntervalMs, nullptr);
    RefreshAccessibleText();
}

void CAiTranslatePicker::StopAnimation()
{
    if (_timer != 0 && _window && IsWindow(_window))
        KillTimer(_window, kAnimationTimer);
    _timer = 0;
    RefreshAccessibleText();
}

void CAiTranslatePicker::RefreshAccessibleText()
{
    if (!_window || !IsWindow(_window))
        return;
    std::wstring summary = _status.empty() ? L"选择翻译目标语言" : _status;
    for (std::size_t i = 0; i < _items.size(); ++i)
    {
        summary += L"\n" + _items[i] + L": ";
        if (i < _translations.size() && !_translations[i].empty())
            summary += _translations[i];
        else if (_pending)
        {
            summary += L"译文生成中";
            const unsigned dots = _frame % 4;
            summary.append(dots, L'·');
            summary.append(3 - dots, L' ');
        }
        else
            summary += _error ? L"翻译失败" : L"等待译文…";
    }
    SetWindowTextW(_window, summary.c_str());
}

void CAiTranslatePicker::Hide()
{
    StopAnimation();
    if (_window && IsWindow(_window))
        ShowWindow(_window, SW_HIDE);
}

void CAiTranslatePicker::Destroy()
{
    StopAnimation();
    if (_window && IsWindow(_window))
        DestroyWindow(_window);
    _window = nullptr;
    _items.clear();
    _translations.clear();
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
    HFONT labelFont =
        CreateFontW(-Scale(15, dpi), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                    CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Microsoft YaHei UI");
    HFONT bodyFont =
        CreateFontW(-Scale(14, dpi), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                    CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Microsoft YaHei UI");
    HFONT oldFont = labelFont ? static_cast<HFONT>(SelectObject(dc, labelFont)) : nullptr;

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
        RECT row{Scale(8, dpi), top + Scale(1, dpi), bounds.right - Scale(8, dpi), top + Scale(kRowHeight - 1, dpi)};
        RECT label = row;
        RECT detail = row;
        label.left += Scale(14, dpi);
        label.right -= Scale(14, dpi);
        label.top += Scale(5, dpi);
        label.bottom = label.top + Scale(22, dpi);
        detail.left = label.left;
        detail.right = label.right;
        detail.top = label.bottom;
        detail.bottom = detail.top + Scale(22, dpi);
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
        if (labelFont)
            SelectObject(dc, labelFont);
        DrawTextW(dc, _items[i].c_str(), -1, &label,
                  DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
        if (bodyFont)
            SelectObject(dc, bodyFont);

        const std::wstring &translated = i < _translations.size() ? _translations[i] : std::wstring{};
        if (_pending)
        {
            SetTextColor(dc, i == _selected ? RGB(224, 236, 255) : RGB(148, 176, 232));
            const unsigned dots = _frame % 4;
            std::wstring loading = L"译文生成中";
            loading.append(dots, L'·');
            loading.append(3 - dots, L' ');
            DrawTextW(dc, loading.c_str(), -1, &detail, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
            // Moving pulse under the row makes progress visible even while the
            // request has not streamed any language yet.
            RECT track{detail.left, detail.bottom + Scale(1, dpi), detail.right, detail.bottom + Scale(3, dpi)};
            const int trackWidth = track.right - track.left;
            if (trackWidth > Scale(40, dpi))
            {
                const int segment = trackWidth / 3;
                const int travel = (std::max)(1, trackWidth - segment);
                const unsigned phase = _frame % 24;
                const int offset = static_cast<int>((phase < 12 ? phase : 23 - phase) * travel / 12);
                RECT trackBg = track;
                const HBRUSH bg = CreateSolidBrush(i == _selected ? RGB(70, 118, 214) : RGB(47, 54, 72));
                FillRect(dc, &trackBg, bg);
                DeleteObject(bg);
                RECT pulse{track.left + offset, track.top, track.left + offset + segment, track.bottom};
                const HBRUSH bar = CreateSolidBrush(i == _selected ? RGB(210, 228, 255) : RGB(120, 164, 240));
                FillRect(dc, &pulse, bar);
                DeleteObject(bar);
            }
        }
        else if (!translated.empty())
        {
            SetTextColor(dc, i == _selected ? RGB(255, 255, 255) : RGB(190, 216, 255));
            DrawTextW(dc, translated.c_str(), -1, &detail,
                      DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
        }
        else
        {
            SetTextColor(dc, _error ? RGB(255, 166, 166) : RGB(150, 160, 182));
            const wchar_t *fallback = _error ? L"翻译失败，Enter 重试" : L"等待译文…";
            DrawTextW(dc, fallback, -1, &detail, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        }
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
    DrawTextW(dc, footer.c_str(), -1, &status, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);

    if (oldFont)
        SelectObject(dc, oldFont);
    if (labelFont)
        DeleteObject(labelFont);
    if (bodyFont)
        DeleteObject(bodyFont);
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
    if (message == WM_TIMER && self && wparam == kAnimationTimer)
    {
        if (self->_pending && self->Visible())
        {
            ++self->_frame;
            self->RefreshAccessibleText();
            InvalidateRect(window, nullptr, FALSE);
        }
        return 0;
    }
    if (message == WM_NCDESTROY && self)
    {
        self->_timer = 0;
        self->_window = nullptr;
        SetWindowLongPtrW(window, GWLP_USERDATA, 0);
    }
    return DefWindowProcW(window, message, wparam, lparam);
}
