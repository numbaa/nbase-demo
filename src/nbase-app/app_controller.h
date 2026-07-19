#pragma once

// Must be defined before any Windows.h inclusion (libuv includes windows.h internally)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

// STL headers before Windows/uv
#include <string>
#include <thread>
#include <memory>
#include <atomic>

// libuv (includes windows.h, winsock2.h correctly)
#include <uv.h>

// Windows types needed directly (HWND, HANDLE, etc.)
#include <Windows.h>

// Paranoia: ensure min/max are not macros before including json
#pragma push_macro("min")
#pragma push_macro("max")
#undef min
#undef max

// nlohmann/json (uses <algorithm> - must not have min/max macros)
#include <nlohmann/json.hpp>

#pragma pop_macro("min")
#pragma pop_macro("max")

namespace nbase {

class NamedPipeServer;
class HttpClient;
class WsClient;
class UvCurlIntegration;
class LogQueue;

// Application controller: orchestrates the main window (UI thread)
// and the libuv event loop (worker thread).
class AppController {
public:
    AppController();
    ~AppController();

    // Initialize: create window, start libuv thread, set up named pipe
    bool initialize(HINSTANCE hInstance, int nCmdShow);

    // Run the main message loop
    int run();

    // Called from UI to request something from the libuv thread
    void requestHttpTest(const std::string& url);
    void requestWssTest(const std::string& url);

    // Get the log queue for polling from UI
    LogQueue& getLogQueue() { return *logQueue_; }

    HWND getWindowHwnd() const;

private:
    // libuv thread function
    void uvThreadFunc();

    // Initialize networking on the uv thread
    void initNetworking();

    // Named pipe message handler
    void onPipeMessage(int clientId, const std::string& method,
                       const nlohmann::json& params, int64_t id);

    // Launch the C# WPF child process
    bool launchChildProcess();

    // Cleanup child process
    void terminateChildProcess();

    // Async callback from libuv thread
    static void onUvAsync(uv_async_t* handle);

    HINSTANCE hInstance_;
    std::unique_ptr<class AppWindow> window_;

    // libuv
    uv_loop_t* loop_ = nullptr;
    uv_thread_t uvThread_;
    uv_async_t asyncHandle_;
    std::atomic<bool> running_{false};

    // Core components
    std::unique_ptr<NamedPipeServer> pipeServer_;
    std::unique_ptr<HttpClient> httpClient_;
    std::unique_ptr<WsClient> wsClient_;
    std::unique_ptr<UvCurlIntegration> uvCurl_;
    std::unique_ptr<LogQueue> logQueue_;

    // Child process
    HANDLE childProcess_ = nullptr;
    HANDLE childThread_ = nullptr;

    std::string pipeName_ = "nbase-demo-pipe";
    std::wstring clientExePath_;
};

} // namespace nbase
