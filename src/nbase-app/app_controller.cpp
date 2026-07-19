#include "app_controller.h"
#include "app_window.h"
#include "nbase_core.h"
#include <thread>
#include <chrono>
#include <sstream>

namespace nbase {

// Thread-local pointer to the controller for the uv thread
static AppController* g_uvController = nullptr;

AppController::AppController() {
    logQueue_ = std::make_unique<LogQueue>();
}

AppController::~AppController() {
    running_ = false;
    if (loop_) {
        uv_stop(loop_);
    }
    terminateChildProcess();
}

bool AppController::initialize(HINSTANCE hInstance, int nCmdShow) {
    hInstance_ = hInstance;

    // Create the UI window
    window_ = std::make_unique<AppWindow>(hInstance);

    window_->setOnDestroy([this]() {
        running_ = false;
        if (loop_) {
            uv_async_send(&asyncHandle_);
            uv_stop(loop_);
        }
    });

    window_->setOnCommand([this](WORD cmdId) {
        switch (cmdId) {
        case 1001: // HTTP Test
            requestHttpTest("https://httpbin.org/get");
            break;
        case 1002: // WSS Test
            requestWssTest("wss://echo.websocket.org");
            break;
        }
    });

    if (!window_->create(nCmdShow)) {
        return false;
    }

    window_->appendLog("[INIT] Window created");

    // Determine client executable path (same directory as app)
    wchar_t exePath[MAX_PATH];
    GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    std::wstring dir(exePath);
    dir = dir.substr(0, dir.find_last_of(L'\\') + 1);
    clientExePath_ = dir + L"nbase-client.exe";

    // Start the libuv thread
    running_ = true;
    uv_thread_create(&uvThread_, [](void* arg) {
        auto* self = static_cast<AppController*>(arg);
        self->uvThreadFunc();
    }, this);

    window_->appendLog("[INIT] libuv thread started");
    return true;
}

int AppController::run() {
    // Main message loop with periodic log flushing
    while (running_) {
        // Process Windows messages
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                running_ = false;
                break;
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }

        // Flush log queue to window
        logQueue_->flush([this](const std::string& msg) {
            if (window_) {
                window_->appendLog(msg);
            }
        });

        // Small sleep to avoid busy-waiting
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }

    // Cleanup
    running_ = false;
    if (loop_) {
        uv_async_send(&asyncHandle_);
        uv_stop(loop_);
    }
    uv_thread_join(&uvThread_);
    terminateChildProcess();

    return 0;
}

void AppController::uvThreadFunc() {
    g_uvController = this;
    loop_ = uv_default_loop();

    // Create async handle for cross-thread communication
    uv_async_init(loop_, &asyncHandle_, onUvAsync);
    asyncHandle_.data = this;

    logQueue_->push("[UV] libuv event loop started");

    // Initialize networking components
    initNetworking();

    // Start the libcurl integration
    uvCurl_ = std::make_unique<UvCurlIntegration>(loop_);
    uvCurl_->start();

    // Run the event loop
    uv_run(loop_, UV_RUN_DEFAULT);

    logQueue_->push("[UV] libuv event loop stopped");

    // Cleanup
    pipeServer_.reset();
    httpClient_.reset();
    wsClient_.reset();
    uvCurl_.reset();

    uv_loop_close(loop_);
    loop_ = nullptr;
}

void AppController::initNetworking() {
    // Initialize HTTP client
    httpClient_ = std::make_unique<HttpClient>(loop_);
    httpClient_->setInsecure(true); // For testing; use proper CA bundle in production
    logQueue_->push("[INIT] HTTP client initialized");

    // Initialize WSS client
    wsClient_ = std::make_unique<WsClient>(loop_);
    wsClient_->setInsecure(true);
    logQueue_->push("[INIT] WSS client initialized");

    // Create named pipe server
    pipeServer_ = std::make_unique<NamedPipeServer>(loop_);

    pipeServer_->setOnConnect([this](int clientId) {
        std::ostringstream oss;
        oss << "[PIPE] Client " << clientId << " connected";
        logQueue_->push(oss.str());
    });

    pipeServer_->setOnDisconnect([this](int clientId) {
        std::ostringstream oss;
        oss << "[PIPE] Client " << clientId << " disconnected";
        logQueue_->push(oss.str());
    });

    pipeServer_->setOnMessage([this](int clientId, const std::string& method,
                                       const nlohmann::json& params, int64_t id) {
        onPipeMessage(clientId, method, params, id);
    });

    if (pipeServer_->listen(pipeName_)) {
        std::ostringstream oss;
        oss << "[PIPE] Named pipe server listening on \\\\.\\pipe\\" << pipeName_;
        logQueue_->push(oss.str());
    } else {
        logQueue_->push("[PIPE] ERROR: Failed to listen on named pipe");
    }

    // Launch child process after a short delay (give the pipe server time)
    uv_timer_t* launchTimer = new uv_timer_t;
    launchTimer->data = this;
    uv_timer_init(loop_, launchTimer);
    uv_timer_start(launchTimer, [](uv_timer_t* handle) {
        auto* self = static_cast<AppController*>(handle->data);
        self->launchChildProcess();
        uv_close(reinterpret_cast<uv_handle_t*>(handle), [](uv_handle_t* h) { delete h; });
    }, 500, 0);
}

void AppController::onPipeMessage(int clientId, const std::string& method,
                                   const nlohmann::json& params, int64_t id) {
    std::ostringstream oss;
    oss << "[RPC] Received: method=" << method << " from client " << clientId;
    logQueue_->push(oss.str());

    if (method == "http.request") {
        // C# client requests an HTTP call
        std::string url = params.value("url", "");
        std::string httpMethod = params.value("method", "GET");
        
        if (url.empty()) {
            pipeServer_->sendError(clientId, -32602, "Missing 'url' parameter", id);
            return;
        }

        if (httpMethod == "GET") {
            httpClient_->get(url,
                [this, clientId, id](int /*reqId*/, const HttpClient::HttpResponse& resp) {
                    nlohmann::json result;
                    result["status"] = resp.statusCode;
                    result["body"] = resp.body;
                    pipeServer_->sendResponse(clientId, result, id);
                },
                [this, clientId, id](int /*reqId*/, int curlCode, const std::string& errMsg) {
                    nlohmann::json data;
                    data["curl_code"] = curlCode;
                    pipeServer_->sendError(clientId, -32000, errMsg, id);
                });
        } else if (httpMethod == "POST") {
            std::string body = params.value("body", "");
            httpClient_->post(url, body, "application/json",
                [this, clientId, id](int /*reqId*/, const HttpClient::HttpResponse& resp) {
                    nlohmann::json result;
                    result["status"] = resp.statusCode;
                    result["body"] = resp.body;
                    pipeServer_->sendResponse(clientId, result, id);
                },
                [this, clientId, id](int /*reqId*/, int curlCode, const std::string& errMsg) {
                    nlohmann::json data;
                    data["curl_code"] = curlCode;
                    pipeServer_->sendError(clientId, -32000, errMsg, id);
                });
        }

    } else if (method == "ws.connect") {
        std::string url = params.value("url", "");
        if (url.empty()) {
            pipeServer_->sendError(clientId, -32602, "Missing 'url' parameter", id);
            return;
        }

        bool ok = wsClient_->connect(url);
        nlohmann::json result;
        result["connected"] = ok;
        pipeServer_->sendResponse(clientId, result, id);

    } else if (method == "ws.send") {
        std::string message = params.value("message", "");
        bool ok = wsClient_->sendText(message);
        nlohmann::json result;
        result["sent"] = ok;
        pipeServer_->sendResponse(clientId, result, id);

    } else if (method == "ws.disconnect") {
        wsClient_->disconnect();
        nlohmann::json result;
        result["disconnected"] = true;
        pipeServer_->sendResponse(clientId, result, id);

    } else if (method == "get_status") {
        nlohmann::json result;
        result["pipe_clients"] = pipeServer_ ? pipeServer_->getClientCount() : 0;
        result["uv_running"] = running_.load();
        pipeServer_->sendResponse(clientId, result, id);

    } else {
        pipeServer_->sendError(clientId, -32601,
                                 "Method not found: " + method, id);
    }
}

// --- Child process management ---

bool AppController::launchChildProcess() {
    logQueue_->push("[PROC] Launching nbase-client.exe...");

    std::wstring cmdLine = L"\"" + clientExePath_ + L"\" --pipe-name=\\\\.\\pipe\\" +
                           std::wstring(pipeName_.begin(), pipeName_.end());

    STARTUPINFOW si = {};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi = {};

    BOOL ok = CreateProcessW(
        nullptr,                       // lpApplicationName
        &cmdLine[0],                   // lpCommandLine
        nullptr,                       // lpProcessAttributes
        nullptr,                       // lpThreadAttributes
        FALSE,                         // bInheritHandles
        0,                             // dwCreationFlags
        nullptr,                       // lpEnvironment
        nullptr,                       // lpCurrentDirectory
        &si,                           // lpStartupInfo
        &pi                            // lpProcessInformation
    );

    if (!ok) {
        DWORD err = GetLastError();
        std::ostringstream oss;
        oss << "[PROC] ERROR: Failed to launch nbase-client.exe (error " << err << ")";
        logQueue_->push(oss.str());
        // Try alternative path - maybe it's in the same directory as source
        wchar_t altPath[MAX_PATH];
        GetCurrentDirectoryW(MAX_PATH, altPath);
        std::wstring altExe = std::wstring(altPath) + L"\\nbase-client.exe";
        std::wstring altCmdLine = L"\"" + altExe + L"\" --pipe-name=\\\\.\\pipe\\" +
                                  std::wstring(pipeName_.begin(), pipeName_.end());
        ok = CreateProcessW(nullptr, &altCmdLine[0], nullptr, nullptr,
                            FALSE, 0, nullptr, nullptr, &si, &pi);
        if (!ok) {
            logQueue_->push("[PROC] ERROR: Failed to find nbase-client.exe in alternate path");
            return false;
        }
    }

    childProcess_ = pi.hProcess;
    childThread_ = pi.hThread;
    CloseHandle(pi.hThread); // We don't need the thread handle
    childThread_ = nullptr;

    logQueue_->push("[PROC] nbase-client.exe launched successfully");
    logQueue_->push("[PROC] Waiting for client to connect to named pipe...");
    return true;
}

void AppController::terminateChildProcess() {
    if (childProcess_) {
        TerminateProcess(childProcess_, 0);
        CloseHandle(childProcess_);
        childProcess_ = nullptr;
    }
}

// --- Async callback ---

void AppController::onUvAsync(uv_async_t* handle) {
    auto* self = static_cast<AppController*>(handle->data);
    // Currently used for signaling the uv loop to stop
    if (!self->running_) {
        uv_close(reinterpret_cast<uv_handle_t*>(handle), nullptr);
    }
}

// --- UI-triggered requests ---

void AppController::requestHttpTest(const std::string& url) {
    logQueue_->push("[TEST] HTTP GET: " + url);
    httpClient_->get(url,
        [this](int /*reqId*/, const HttpClient::HttpResponse& resp) {
            std::ostringstream oss;
            oss << "[HTTP] Response: status=" << resp.statusCode
                << " body_len=" << resp.body.size();
            logQueue_->push(oss.str());
        },
        [this](int /*reqId*/, int curlCode, const std::string& errMsg) {
            std::ostringstream oss;
            oss << "[HTTP] Error: " << curlCode << " - " << errMsg;
            logQueue_->push(oss.str());
        });
}

void AppController::requestWssTest(const std::string& url) {
    logQueue_->push("[TEST] WSS Connect: " + url);
    wsClient_->setOnStateChange([this](WsClient::State state) {
        switch (state) {
        case WsClient::State::Connected:
            logQueue_->push("[WSS] Connected");
            break;
        case WsClient::State::Disconnected:
            logQueue_->push("[WSS] Disconnected");
            break;
        case WsClient::State::Error:
            logQueue_->push("[WSS] Error");
            break;
        default: break;
        }
    });
    wsClient_->setOnMessage([this](const std::string& msg) {
        std::ostringstream oss;
        oss << "[WSS] Received: " << msg;
        logQueue_->push(oss.str());
    });
    wsClient_->connect(url);
}

HWND AppController::getWindowHwnd() const {
    return window_ ? window_->getHwnd() : nullptr;
}

} // namespace nbase
