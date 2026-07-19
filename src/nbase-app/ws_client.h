#pragma once

#include <string>
#include <functional>
#include <memory>
#include <uv.h>
#include <curl/curl.h>

namespace nbase {

// WebSocket Secure (WSS) client based on libcurl WebSocket API + libuv event loop.
// Uses curl_ws_send / curl_ws_recv for WebSocket communication.
class WsClient {
public:
    enum class State {
        Disconnected,
        Connecting,
        Connected,
        Error
    };

    using MessageCallback = std::function<void(const std::string& message)>;
    using StateCallback = std::function<void(State state)>;
    using ErrorCallback = std::function<void(int code, const std::string& msg)>;

    explicit WsClient(uv_loop_t* loop);
    ~WsClient();

    // Connect to a WSS endpoint (e.g., "wss://echo.websocket.org")
    bool connect(const std::string& url);

    // Disconnect
    void disconnect();

    // Send a text message
    bool sendText(const std::string& message);

    // Send a binary message
    bool sendBinary(const uint8_t* data, size_t len);

    // Get current state
    State getState() const { return m_state; }

    // Set callbacks
    void setOnMessage(MessageCallback cb) { m_onMessage = std::move(cb); }
    void setOnStateChange(StateCallback cb) { m_onStateChange = std::move(cb); }
    void setOnError(ErrorCallback cb) { m_onError = std::move(cb); }

    // Set CA certificate bundle path
    void setCaBundlePath(const std::string& path) { m_caBundlePath = path; }
    void setInsecure(bool insecure) { m_insecure = insecure; }

private:
    void setState(State state);
    static size_t wsWriteCallback(char* ptr, size_t size, size_t nmemb, void* userdata);
    static size_t wsReadCallback(char* ptr, size_t size, size_t nmemb, void* userdata);

    void handleReceivedData(const std::string& data);
    void processFrame(const std::string& frame);

    uv_loop_t* m_loop;
    CURL* m_easy;
    State m_state = State::Disconnected;
    std::string m_url;
    std::string m_caBundlePath;
    bool m_insecure = false;
    std::string m_recvBuffer;

    MessageCallback m_onMessage;
    StateCallback m_onStateChange;
    ErrorCallback m_onError;
};

} // namespace nbase
