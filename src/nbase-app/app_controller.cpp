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
    m_logQueue = std::make_unique<LogQueue>();
}

AppController::~AppController() {
    m_running = false;
    if (m_loop) {
        uv_stop(m_loop);
    }
    terminateChildProcess();
}

bool AppController::initialize(HINSTANCE hInstance, int nCmdShow) {
    m_hInstance = hInstance;

    // Create the UI window
    m_window = std::make_unique<AppWindow>(hInstance);

    m_window->setOnDestroy([this]() {
        m_running = false;
        if (m_loop) {
            uv_async_send(&m_asyncHandle);
            uv_stop(m_loop);
        }
    });

    m_window->setOnCommand([this](WORD cmdId) {
        switch (cmdId) {
        case 1001: // HTTP Test
            requestHttpTest("https://httpbin.org/get");
            break;
        case 1002: // WSS Test
            requestWssTest("wss://echo.websocket.org");
            break;
        }
    });

    if (!m_window->create(nCmdShow)) {
        return false;
    }

    m_window->appendLog("[INIT] Window created");

    // Determine client executable path (same directory as app)
    wchar_t exePath[MAX_PATH];
    GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    std::wstring dir(exePath);
    dir = dir.substr(0, dir.find_last_of(L'\\') + 1);
    m_clientExePath = dir + L"nbase-client.exe";

    // Start the libuv thread
    m_running = true;
    uv_thread_create(&m_uvThread, [](void* arg) {
        auto* self = static_cast<AppController*>(arg);
        self->uvThreadFunc();
    }, this);

    m_window->appendLog("[INIT] libuv thread started");
    return true;
}

int AppController::run() {
    // Main message loop with periodic log flushing
    while (m_running) {
        // Process Windows messages
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                m_running = false;
                break;
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }

        // Flush log queue to window
        m_logQueue->flush([this](const std::string& msg) {
            if (m_window) {
                m_window->appendLog(msg);
            }
        });

        // Small sleep to avoid busy-waiting
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }

    // Cleanup
    m_running = false;
    if (m_loop) {
        uv_async_send(&m_asyncHandle);
        uv_stop(m_loop);
    }
    uv_thread_join(&m_uvThread);
    terminateChildProcess();

    return 0;
}

void AppController::uvThreadFunc() {
    g_uvController = this;
    m_loop = uv_default_loop();

    // Create async handle for cross-thread communication
    uv_async_init(m_loop, &m_asyncHandle, onUvAsync);
    m_asyncHandle.data = this;

    m_logQueue->push("[UV] libuv event loop started");

    // Initialize networking components
    initNetworking();

    // Start the libcurl integration
    m_uvCurl = std::make_unique<UvCurlIntegration>(m_loop);
    m_uvCurl->start();

    // Run the event loop
    uv_run(m_loop, UV_RUN_DEFAULT);

    m_logQueue->push("[UV] libuv event loop stopped");

    // Cleanup
    m_pipeServer.reset();
    m_httpClient.reset();
    m_wsClient.reset();
    m_uvCurl.reset();

    uv_loop_close(m_loop);
    m_loop = nullptr;
}

void AppController::initNetworking() {
    // Initialize HTTP client
    m_httpClient = std::make_unique<HttpClient>(m_loop);
    m_httpClient->setInsecure(true); // For testing; use proper CA bundle in production
    m_logQueue->push("[INIT] HTTP client initialized");

    // Initialize WSS client
    m_wsClient = std::make_unique<WsClient>(m_loop);
    m_wsClient->setInsecure(true);
    m_logQueue->push("[INIT] WSS client initialized");

    // Create named pipe server
    m_pipeServer = std::make_unique<NamedPipeServer>(m_loop);

    m_pipeServer->setOnConnect([this](int clientId) {
        std::ostringstream oss;
        oss << "[PIPE] Client " << clientId << " connected";
        m_logQueue->push(oss.str());
    });

    m_pipeServer->setOnDisconnect([this](int clientId) {
        std::ostringstream oss;
        oss << "[PIPE] Client " << clientId << " disconnected";
        m_logQueue->push(oss.str());
    });

    m_pipeServer->setOnMessage([this](int clientId, const std::string& method,
                                       const nlohmann::json& params, int64_t id) {
        onPipeMessage(clientId, method, params, id);
    });

    if (m_pipeServer->listen(m_pipeName)) {
        std::ostringstream oss;
        oss << "[PIPE] Named pipe server listening on \\\\.\\pipe\\" << m_pipeName;
        m_logQueue->push(oss.str());
    } else {
        m_logQueue->push("[PIPE] ERROR: Failed to listen on named pipe");
    }

    // Launch child process after a short delay (give the pipe server time)
    uv_timer_t* launchTimer = new uv_timer_t;
    launchTimer->data = this;
    uv_timer_init(m_loop, launchTimer);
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
    m_logQueue->push(oss.str());

    if (method == "http.request") {
        // C# client requests an HTTP call
        std::string url = params.value("url", "");
        std::string httpMethod = params.value("method", "GET");
        
        if (url.empty()) {
            m_pipeServer->sendError(clientId, -32602, "Missing 'url' parameter", id);
            return;
        }

        if (httpMethod == "GET") {
            m_httpClient->get(url,
                [this, clientId, id](int /*reqId*/, const HttpClient::HttpResponse& resp) {
                    nlohmann::json result;
                    result["status"] = resp.statusCode;
                    result["body"] = resp.body;
                    m_pipeServer->sendResponse(clientId, result, id);
                },
                [this, clientId, id](int /*reqId*/, int curlCode, const std::string& errMsg) {
                    nlohmann::json data;
                    data["curl_code"] = curlCode;
                    m_pipeServer->sendError(clientId, -32000, errMsg, id);
                });
        } else if (httpMethod == "POST") {
            std::string body = params.value("body", "");
            m_httpClient->post(url, body, "application/json",
                [this, clientId, id](int /*reqId*/, const HttpClient::HttpResponse& resp) {
                    nlohmann::json result;
                    result["status"] = resp.statusCode;
                    result["body"] = resp.body;
                    m_pipeServer->sendResponse(clientId, result, id);
                },
                [this, clientId, id](int /*reqId*/, int curlCode, const std::string& errMsg) {
                    nlohmann::json data;
                    data["curl_code"] = curlCode;
                    m_pipeServer->sendError(clientId, -32000, errMsg, id);
                });
        }

    } else if (method == "ws.connect") {
        std::string url = params.value("url", "");
        if (url.empty()) {
            m_pipeServer->sendError(clientId, -32602, "Missing 'url' parameter", id);
            return;
        }

        bool ok = m_wsClient->connect(url);
        nlohmann::json result;
        result["connected"] = ok;
        m_pipeServer->sendResponse(clientId, result, id);

    } else if (method == "ws.send") {
        std::string message = params.value("message", "");
        bool ok = m_wsClient->sendText(message);
        nlohmann::json result;
        result["sent"] = ok;
        m_pipeServer->sendResponse(clientId, result, id);

    } else if (method == "ws.disconnect") {
        m_wsClient->disconnect();
        nlohmann::json result;
        result["disconnected"] = true;
        m_pipeServer->sendResponse(clientId, result, id);

    } else if (method == "get_status") {
        nlohmann::json result;
        result["pipe_clients"] = m_pipeServer ? m_pipeServer->getClientCount() : 0;
        result["uv_running"] = m_running.load();
        m_pipeServer->sendResponse(clientId, result, id);

    } else {
        m_pipeServer->sendError(clientId, -32601,
                                 "Method not found: " + method, id);
    }
}

// --- Child process management ---

bool AppController::launchChildProcess() {
    m_logQueue->push("[PROC] Launching nbase-client.exe...");

    std::wstring cmdLine = L"\"" + m_clientExePath + L"\" --pipe-name=\\\\.\\pipe\\" +
                           std::wstring(m_pipeName.begin(), m_pipeName.end());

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
        m_logQueue->push(oss.str());
        // Try alternative path - maybe it's in the same directory as source
        wchar_t altPath[MAX_PATH];
        GetCurrentDirectoryW(MAX_PATH, altPath);
        std::wstring altExe = std::wstring(altPath) + L"\\nbase-client.exe";
        std::wstring altCmdLine = L"\"" + altExe + L"\" --pipe-name=\\\\.\\pipe\\" +
                                  std::wstring(m_pipeName.begin(), m_pipeName.end());
        ok = CreateProcessW(nullptr, &altCmdLine[0], nullptr, nullptr,
                            FALSE, 0, nullptr, nullptr, &si, &pi);
        if (!ok) {
            m_logQueue->push("[PROC] ERROR: Failed to find nbase-client.exe in alternate path");
            return false;
        }
    }

    m_childProcess = pi.hProcess;
    m_childThread = pi.hThread;
    CloseHandle(pi.hThread); // We don't need the thread handle
    m_childThread = nullptr;

    m_logQueue->push("[PROC] nbase-client.exe launched successfully");
    m_logQueue->push("[PROC] Waiting for client to connect to named pipe...");
    return true;
}

void AppController::terminateChildProcess() {
    if (m_childProcess) {
        TerminateProcess(m_childProcess, 0);
        CloseHandle(m_childProcess);
        m_childProcess = nullptr;
    }
}

// --- Async callback ---

void AppController::onUvAsync(uv_async_t* handle) {
    auto* self = static_cast<AppController*>(handle->data);
    // Currently used for signaling the uv loop to stop
    if (!self->m_running) {
        uv_close(reinterpret_cast<uv_handle_t*>(handle), nullptr);
    }
}

// --- UI-triggered requests ---

void AppController::requestHttpTest(const std::string& url) {
    m_logQueue->push("[TEST] HTTP GET: " + url);
    m_httpClient->get(url,
        [this](int /*reqId*/, const HttpClient::HttpResponse& resp) {
            std::ostringstream oss;
            oss << "[HTTP] Response: status=" << resp.statusCode
                << " body_len=" << resp.body.size();
            m_logQueue->push(oss.str());
        },
        [this](int /*reqId*/, int curlCode, const std::string& errMsg) {
            std::ostringstream oss;
            oss << "[HTTP] Error: " << curlCode << " - " << errMsg;
            m_logQueue->push(oss.str());
        });
}

void AppController::requestWssTest(const std::string& url) {
    m_logQueue->push("[TEST] WSS Connect: " + url);
    m_wsClient->setOnStateChange([this](WsClient::State state) {
        switch (state) {
        case WsClient::State::Connected:
            m_logQueue->push("[WSS] Connected");
            break;
        case WsClient::State::Disconnected:
            m_logQueue->push("[WSS] Disconnected");
            break;
        case WsClient::State::Error:
            m_logQueue->push("[WSS] Error");
            break;
        default: break;
        }
    });
    m_wsClient->setOnMessage([this](const std::string& msg) {
        std::ostringstream oss;
        oss << "[WSS] Received: " << msg;
        m_logQueue->push(oss.str());
    });
    m_wsClient->connect(url);
}

HWND AppController::getWindowHwnd() const {
    return m_window ? m_window->getHwnd() : nullptr;
}

} // namespace nbase
