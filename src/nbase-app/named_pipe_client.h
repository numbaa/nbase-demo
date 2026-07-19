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
    void setOnMessage(MessageCallback cb) { onMessage_ = std::move(cb); }
    void setOnResponse(ResponseCallback cb) { onResponse_ = std::move(cb); }
    void setOnError(ErrorCallback cb) { onError_ = std::move(cb); }
    void setOnConnect(ConnectCallback cb) { onConnect_ = std::move(cb); }
    void setOnDisconnect(DisconnectCallback cb) { onDisconnect_ = std::move(cb); }

    bool isConnected() const { return connected_; }

private:
    static void onConnect(uv_connect_t* req, int status);
    static void allocBuffer(uv_handle_t* handle, size_t suggestedSize, uv_buf_t* buf);
    static void onRead(uv_stream_t* stream, ssize_t nread, const uv_buf_t* buf);
    static void onClose(uv_handle_t* handle);

    void processData();
    void handleMessage(const std::string& jsonStr);

    uv_loop_t* loop_;
    uv_pipe_t pipe_;
    uv_connect_t connectReq_;
    bool connected_ = false;
    std::string readBuffer_;
    uint32_t expectedLength_ = 0;
    bool headerRead_ = false;

    MessageCallback onMessage_;
    ResponseCallback onResponse_;
    ErrorCallback onError_;
    ConnectCallback onConnect_;
    DisconnectCallback onDisconnect_;

    int64_t nextId_ = 1;
};

} // namespace nbase
