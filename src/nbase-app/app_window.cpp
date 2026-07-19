#include "app_window.h"
#include <CommCtrl.h>
#include <sstream>
#include <algorithm>

#pragma comment(lib, "comctl32.lib")

namespace nbase {

static const wchar_t* WINDOW_CLASS = L"nbaseAppWindow";

AppWindow::AppWindow(HINSTANCE hInstance) : hInstance_(hInstance) {
    // Register window class
    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(WNDCLASSEXW);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = wndProc;
    wc.hInstance = hInstance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    wc.lpszClassName = WINDOW_CLASS;
    RegisterClassExW(&wc);

    // Initialize common controls for the edit control
    INITCOMMONCONTROLSEX icc = {};
    icc.dwSize = sizeof(icc);
    icc.dwICC = ICC_STANDARD_CLASSES;
    InitCommonControlsEx(&icc);
}

AppWindow::~AppWindow() {
    UnregisterClassW(WINDOW_CLASS, hInstance_);
}

bool AppWindow::create(int nCmdShow) {
    windowTitle_ = L"nbase-demo - Debug Console";

    hwnd_ = CreateWindowExW(0, WINDOW_CLASS, windowTitle_.c_str(),
                              WS_OVERLAPPEDWINDOW,
                              CW_USEDEFAULT, CW_USEDEFAULT,
                              900, 600,
                              nullptr, nullptr, hInstance_, this);
    if (!hwnd_) return false;

    ShowWindow(hwnd_, nCmdShow);
    UpdateWindow(hwnd_);
    return true;
}

int AppWindow::run() {
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return static_cast<int>(msg.wParam);
}

void AppWindow::appendLog(const std::string& text) {
    // Use explicit length to avoid including the null terminator in output
    int len = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), nullptr, 0);
    if (len <= 0) return;
    std::wstring wtext(len, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), &wtext[0], len);
    appendLog(wtext);
}

void AppWindow::appendLog(const std::wstring& text) {
    if (!hLogEdit_) return;

    // Read current text
    int len = GetWindowTextLengthW(hLogEdit_);
    std::wstring content(len + 1, L'\0');
    if (len > 0) {
        GetWindowTextW(hLogEdit_, &content[0], len + 1);
    }
    content.resize(len);

    // Trim from beginning if too large
    if (content.size() > 50000) {
        size_t cut = content.size() - 40000;
        // Cut at next newline to avoid splitting a line
        size_t nl = content.find(L'\n', cut);
        if (nl != std::wstring::npos) {
            content.erase(0, nl + 1);
        } else {
            content.erase(0, cut);
        }
    }

    // Append new line
    content += text + L"\r\n";

    // Replace entire content
    SetWindowTextW(hLogEdit_, content.c_str());

    // Scroll to the very bottom
    int newLen = static_cast<int>(content.size());
    SendMessageW(hLogEdit_, EM_SETSEL, (WPARAM)newLen, (LPARAM)newLen);
    SendMessageW(hLogEdit_, EM_SCROLLCARET, 0, 0);
}

void AppWindow::addButton(const std::wstring& text, WORD cmdId) {
    if (!hButtonBar_) return;

    HWND btn = CreateWindowExW(0, L"BUTTON", text.c_str(),
                                WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                                nextButtonX_, 5, 110, 25,
                                hButtonBar_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(cmdId)),
                                hInstance_, nullptr);
    // Set button font same as parent
    LRESULT parentFont = SendMessageW(hButtonBar_, WM_GETFONT, 0, 0);
    SendMessageW(btn, WM_SETFONT, (WPARAM)parentFont, TRUE);
    nextButtonX_ += 120;
}

// --- Window procedure and message handlers ---

void AppWindow::onCreate(HWND hwnd) {
    // Create button bar at the bottom
    hButtonBar_ = CreateWindowExW(0, L"STATIC", L"",
                                    WS_CHILD | WS_VISIBLE,
                                    0, 0, 0, 0,
                                    hwnd, nullptr, hInstance_, nullptr);

    // Add buttons
    addButton(L"HTTP Test", 1001);
    addButton(L"WSS Test", 1002);
    addButton(L"Clear Log", 1003);

    // Create log edit control (multi-line, read-only, with vertical scroll)
    hLogEdit_ = CreateWindowExW(0, L"EDIT", L"",
                                  WS_CHILD | WS_VISIBLE | ES_MULTILINE |
                                  ES_AUTOVSCROLL | ES_READONLY | WS_VSCROLL,
                                  0, 0, 0, 0,
                                  hwnd, nullptr, hInstance_, nullptr);

    // Set a monospace font for the log
    HFONT hFont = CreateFontW(16, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                               ANSI_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                               DEFAULT_QUALITY, FIXED_PITCH | FF_MODERN,
                               L"Consolas");
    SendMessageW(hLogEdit_, WM_SETFONT, reinterpret_cast<WPARAM>(hFont), TRUE);
}

void AppWindow::onSize(int width, int height) {
    if (hButtonBar_) {
        SetWindowPos(hButtonBar_, nullptr, 0, height - 40, width, 40, SWP_NOZORDER);
    }
    if (hLogEdit_) {
        SetWindowPos(hLogEdit_, nullptr, 0, 0, width, height - 45, SWP_NOZORDER);
    }
}

void AppWindow::onDestroy() {
    if (onDestroy_) onDestroy_();
    PostQuitMessage(0);
}

void AppWindow::onCommand(WORD cmdId) {
    if (cmdId == 1003) {
        // Clear log
        if (hLogEdit_) {
            SetWindowTextW(hLogEdit_, L"");
        }
        return;
    }
    if (onCommand_) onCommand_(cmdId);
}

LRESULT AppWindow::handleMessage(UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_CREATE:
        onCreate(hwnd_);
        return 0;
    case WM_SIZE:
        onSize(LOWORD(lParam), HIWORD(lParam));
        return 0;
    case WM_DESTROY:
        onDestroy();
        return 0;
    case WM_COMMAND:
        if (HIWORD(wParam) == BN_CLICKED) {
            onCommand(LOWORD(wParam));
        }
        return 0;
    case WM_CLOSE:
        DestroyWindow(hwnd_);
        return 0;
    }
    return DefWindowProcW(hwnd_, msg, wParam, lParam);
}

LRESULT CALLBACK AppWindow::wndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    AppWindow* self = nullptr;

    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<AppWindow*>(cs->lpCreateParams);
        self->hwnd_ = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    } else {
        self = reinterpret_cast<AppWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }

    if (self) {
        return self->handleMessage(msg, wParam, lParam);
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

} // namespace nbase
