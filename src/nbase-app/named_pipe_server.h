#pragma once

#include <string>
#include <functional>
#include <memory>
#include <unordered_map>
#include <uv.h>
#include <nlohmann/json.hpp>

namespace nbase {

// Named pipe server using libuv.
// Listens on a named pipe, accepts connections, and handles JSON-RPC messages.
class NamedPipeServer {
public:
    using json = nlohmann::json;
    using MessageCallback = std::function<void(int clientId, const std::string& method, const json& params, int64_t id)>;
    using ConnectionCallback = std::function<void(int clientId)>;
    using DisconnectionCallback = std::function<void(int clientId)>;

    explicit NamedPipeServer(uv_loop_t* loop);
    ~NamedPipeServer();

    // Start listening on the given pipe name (e.g., "nbase-demo" 鈫?\\.\pipe\nbase-demo)
    bool listen(const std::string& pipeName);

    // Close the server and all client connections
    void close();

    // Send a JSON-RPC response to a specific client
    void sendResponse(int clientId, const json& result, int64_t id);
    void sendError(int clientId, int code, const std::string& message, int64_t id);
    // Send a notification/request to a specific client
    void sendRequest(int clientId, const std::string& method, const json& params, int64_t id);
    void sendNotification(int clientId, const std::string& method, const json& params);

    // Broadcast notification to all connected clients
    void broadcastNotification(const std::string& method, const json& params);

    // Callbacks
    void setOnMessage(MessageCallback cb) { m_onMessage = std::move(cb); }
    void setOnConnect(ConnectionCallback cb) { m_onConnect = std::move(cb); }
    void setOnDisconnect(DisconnectionCallback cb) { m_onDisconnect = std::move(cb); }

    // Get the full pipe path
    std::string getPipePath() const { return m_pipePath; }
    int getClientCount() const;

private:
    struct ClientContext {
        NamedPipeServer* server;
        int id;
        uv_pipe_t pipe;
        std::string readBuffer;
        uint32_t expectedLength = 0;
        bool headerRead = false;
    };

    static void onNewConnection(uv_stream_t* server, int status);
    static void allocBuffer(uv_handle_t* handle, size_t suggestedSize, uv_buf_t* buf);
    static void onRead(uv_stream_t* stream, ssize_t nread, const uv_buf_t* buf);
    static void onClose(uv_handle_t* handle);

    void processClientData(ClientContext* ctx);
    void removeClient(int clientId);

    uv_loop_t* m_loop;
    uv_pipe_t m_serverPipe;
    std::string m_pipePath;
    bool m_listening = false;
    int m_nextClientId = 1;

    MessageCallback m_onMessage;
    ConnectionCallback m_onConnect;
    DisconnectionCallback m_onDisconnect;

    // Using raw pointer map for simplicity; would use unique_ptr in production
    std::unordered_map<int, ClientContext*> m_clients;
};

} // namespace nbase
