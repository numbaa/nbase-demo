#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include <string>
#include <functional>

namespace nbase {

// Simple Win32 window for displaying debug information.
// Contains a multi-line read-only edit control (log display) and status bar.
class AppWindow {
public:
    AppWindow(HINSTANCE hInstance);
    ~AppWindow();

    // Create and show the window
    bool create(int nCmdShow);

    // Run the message loop (blocks until window closes)
    int run();

    // Append a line to the debug log
    void appendLog(const std::string& text);
    void appendLog(const std::wstring& text);

    // Set a callback for when the window is being destroyed
    void setOnDestroy(std::function<void()> callback) { onDestroy_ = std::move(callback); }

    // Set a callback for custom commands (e.g., button clicks)
    void setOnCommand(std::function<void(WORD cmd)> callback) { onCommand_ = std::move(callback); }

    // Add a button to the button bar area
    void addButton(const std::wstring& text, WORD cmdId);

    // Get the window handle
    HWND getHwnd() const { return hwnd_; }
    HINSTANCE getInstance() const { return hInstance_; }

private:
    static LRESULT CALLBACK wndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

    void onCreate(HWND hwnd);
    void onSize(int width, int height);
    void onDestroy();
    void onCommand(WORD cmdId);
    LRESULT handleMessage(UINT msg, WPARAM wParam, LPARAM lParam);

    HINSTANCE hInstance_;
    HWND hwnd_ = nullptr;
    HWND hLogEdit_ = nullptr;
    HWND hButtonBar_ = nullptr;
    std::wstring windowTitle_;
    std::function<void()> onDestroy_;
    std::function<void(WORD cmd)> onCommand_;
    int nextButtonX_ = 5;
    int logMaxLines_ = 1000;
};

} // namespace nbase
