#pragma once

#include <string>
#include <functional>
#include <uv.h>
#include <nlohmann/json.hpp>

namespace nbase {

// Named pipe client using libuv.
// Connects to a named pipe server and handles JSON-RPC communication.
class NamedPipeClient {
public:
    using json = nlohmann::json;
    using MessageCallback = std::function<void(const std::string& method, const json& params, int64_t id)>;
    using ResponseCallback = std::function<void(const json& result, int64_t id)>;
    using ErrorCallback = std::function<void(int code, const std::string& message, int64_t id)>;
    using ConnectCallback = std::function<void()>;
    using DisconnectCallback = std::function<void()>;

    explicit NamedPipeClient(uv_loop_t* loop);
    ~NamedPipeClient();

    // Connect to a named pipe (full path e.g., \\.\pipe\nbase-demo)
    bool connect(const std::string& pipePath);

    // Disconnect
    void disconnect();

    // Send a JSON-RPC request
    void sendRequest(const std::string& method, const json& params, int64_t id);
    // Send a JSON-RPC notification
    void sendNotification(const std::string& method, const json& params);
    // Send a JSON-RPC response
    void sendResponse(const json& result, int64_t id);
    void sendError(int code, const std::string& message, int64_t id);

    // Callbacks
    void setOnMessage(MessageCallback cb) { m_onMessage = std::move(cb); }
    void setOnResponse(ResponseCallback cb) { m_onResponse = std::move(cb); }
    void setOnError(ErrorCallback cb) { m_onError = std::move(cb); }
    void setOnConnect(ConnectCallback cb) { m_onConnect = std::move(cb); }
    void setOnDisconnect(DisconnectCallback cb) { m_onDisconnect = std::move(cb); }

    bool isConnected() const { return m_connected; }

private:
    static void onConnect(uv_connect_t* req, int status);
    static void allocBuffer(uv_handle_t* handle, size_t suggestedSize, uv_buf_t* buf);
    static void onRead(uv_stream_t* stream, ssize_t nread, const uv_buf_t* buf);
    static void onClose(uv_handle_t* handle);

    void processData();
    void handleMessage(const std::string& jsonStr);

    uv_loop_t* m_loop;
    uv_pipe_t m_pipe;
    uv_connect_t m_connectReq;
    bool m_connected = false;
    std::string m_readBuffer;
    uint32_t m_expectedLength = 0;
    bool m_headerRead = false;

    MessageCallback m_onMessage;
    ResponseCallback m_onResponse;
    ErrorCallback m_onError;
    ConnectCallback m_onConnect;
    DisconnectCallback m_onDisconnect;

    int64_t m_nextId = 1;
};

} // namespace nbase
