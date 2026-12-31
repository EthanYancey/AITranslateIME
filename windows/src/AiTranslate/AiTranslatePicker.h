#pragma once

#include <Windows.h>

#include <cstddef>
#include <string>
#include <vector>

// Keyboard-driven, non-activating target-language list owned by the TSF UI
// thread. It never takes focus from the host and carries no text controls.
class CAiTranslatePicker
{
  public:
    ~CAiTranslatePicker();
    void Show(HINSTANCE instance, const std::vector<std::wstring> &items, std::size_t selected,
              const std::wstring &status, bool error = false);
    void Update(std::size_t selected, const std::wstring &status, bool error = false);
    void Hide();
    void Destroy();
    bool Visible() const;

  private:
    static LRESULT CALLBACK WindowProc(HWND window, UINT message, WPARAM wparam, LPARAM lparam);
    void Paint(HDC dc, const RECT &bounds) const;
    bool EnsureWindow(HINSTANCE instance);
    void PlaceNearCaret(int width, int height) const;

    HWND _window = nullptr;
    std::vector<std::wstring> _items;
    std::size_t _selected = 0;
    std::wstring _status;
    bool _error = false;
};
