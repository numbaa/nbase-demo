#include "named_pipe_server.h"
#include "jsonrpc_protocol.h"
#define NOMINMAX
#include <Windows.h>
#include <algorithm>

namespace nbase {

NamedPipeServer::NamedPipeServer(uv_loop_t* loop) : m_loop(loop) {
    uv_pipe_init(loop, &m_serverPipe, 0);
    m_serverPipe.data = this;
}

NamedPipeServer::~NamedPipeServer() { close(); }

bool NamedPipeServer::listen(const std::string& pipeName) {
    if (m_listening) return false;
    m_pipePath = "\\\\.\\pipe\\" + pipeName;
    DeleteFileA(m_pipePath.c_str());
    int r = uv_pipe_bind(&m_serverPipe, m_pipePath.c_str());
    if (r != 0) return false;
    r = uv_listen(reinterpret_cast<uv_stream_t*>(&m_serverPipe), SOMAXCONN, onNewConnection);
    if (r != 0) {
        uv_close(reinterpret_cast<uv_handle_t*>(&m_serverPipe), nullptr);
        return false;
    }
    m_listening = true;
    return true;
}

void NamedPipeServer::close() {
    m_listening = false;
    auto clients = m_clients;
    for (auto& pair : clients) removeClient(pair.first);
    m_clients.clear();
    if (!uv_is_closing(reinterpret_cast<uv_handle_t*>(&m_serverPipe)))
        uv_close(reinterpret_cast<uv_handle_t*>(&m_serverPipe), nullptr);
}

int NamedPipeServer::getClientCount() const {
    return static_cast<int>(m_clients.size());
}

// Helper: write a pre-encoded frame to a pipe stream
static void writeFrame(uv_stream_t* stream, std::string frame) {
    auto* copy = new std::string(std::move(frame));
    uv_buf_t buf = uv_buf_init(const_cast<char*>(copy->data()),
                                static_cast<unsigned int>(copy->size()));
    auto* req = new uv_write_t;
    req->data = copy;
    uv_write(req, stream, &buf, 1, [](uv_write_t* req, int /*status*/) {
        delete static_cast<std::string*>(req->data);
        delete req;
    });
}

void NamedPipeServer::sendResponse(int clientId, const json& result, int64_t id) {
    auto it = m_clients.find(clientId);
    if (it == m_clients.end()) return;
    writeFrame(reinterpret_cast<uv_stream_t*>(&it->second->pipe),
               JsonRpcProtocol::encodeResponse(result, id));
}

void NamedPipeServer::sendError(int clientId, int code, const std::string& message, int64_t id) {
    auto it = m_clients.find(clientId);
    if (it == m_clients.end()) return;
    writeFrame(reinterpret_cast<uv_stream_t*>(&it->second->pipe),
               JsonRpcProtocol::encodeError(code, message, id));
}

void NamedPipeServer::sendRequest(int clientId, const std::string& method,
                                   const json& params, int64_t id) {
    auto it = m_clients.find(clientId);
    if (it == m_clients.end()) return;
    writeFrame(reinterpret_cast<uv_stream_t*>(&it->second->pipe),
               JsonRpcProtocol::encodeRequest(method, params, id));
}

void NamedPipeServer::sendNotification(int clientId, const std::string& method,
                                        const json& params) {
    auto it = m_clients.find(clientId);
    if (it == m_clients.end()) return;
    writeFrame(reinterpret_cast<uv_stream_t*>(&it->second->pipe),
               JsonRpcProtocol::encodeNotification(method, params));
}

void NamedPipeServer::broadcastNotification(const std::string& method, const json& params) {
    auto frame = JsonRpcProtocol::encodeNotification(method, params);
    for (auto& pair : m_clients) {
        writeFrame(reinterpret_cast<uv_stream_t*>(&pair.second->pipe), frame);
    }
}

// --- Static callbacks ---

void NamedPipeServer::onNewConnection(uv_stream_t* server, int status) {
    auto* self = static_cast<NamedPipeServer*>(server->data);
    if (status < 0) return;

    auto* ctx = new ClientContext();
    ctx->server = self;
    ctx->id = self->m_nextClientId++;
    uv_pipe_init(self->m_loop, &ctx->pipe, 0);
    ctx->pipe.data = ctx;

    int r = uv_accept(server, reinterpret_cast<uv_stream_t*>(&ctx->pipe));
    if (r != 0) {
        uv_close(reinterpret_cast<uv_handle_t*>(&ctx->pipe),
                 [](uv_handle_t* h) { delete static_cast<ClientContext*>(h->data); });
        return;
    }

    self->m_clients[ctx->id] = ctx;
    if (self->m_onConnect) self->m_onConnect(ctx->id);
    uv_read_start(reinterpret_cast<uv_stream_t*>(&ctx->pipe), allocBuffer, onRead);
}

void NamedPipeServer::allocBuffer(uv_handle_t* /*handle*/, size_t suggestedSize, uv_buf_t* buf) {
    static thread_local char buffer[65536];
    size_t len = suggestedSize < sizeof(buffer) ? suggestedSize : sizeof(buffer);
    *buf = uv_buf_init(buffer, static_cast<unsigned int>(len));
}

void NamedPipeServer::onRead(uv_stream_t* stream, ssize_t nread, const uv_buf_t* buf) {
    auto* ctx = static_cast<ClientContext*>(stream->data);
    auto* self = ctx->server;

    if (nread < 0) {
        // Client disconnected
        uv_read_stop(stream);
        if (!uv_is_closing(reinterpret_cast<uv_handle_t*>(&ctx->pipe))) {
            uv_close(reinterpret_cast<uv_handle_t*>(&ctx->pipe), [](uv_handle_t* h) {
                auto* c = static_cast<ClientContext*>(h->data);
                auto* s = c->server;
                if (s->m_onDisconnect) s->m_onDisconnect(c->id);
                s->m_clients.erase(c->id);
                delete c;
            });
        }
        return;
    }

    if (nread > 0) {
        ctx->readBuffer.append(buf->base, static_cast<size_t>(nread));
        self->processClientData(ctx);
    }
}

void NamedPipeServer::processClientData(ClientContext* ctx) {
    while (true) {
        if (!ctx->headerRead &&
            ctx->readBuffer.size() >= JsonRpcProtocol::HEADER_SIZE) {
            ctx->expectedLength = JsonRpcProtocol::readBE32(ctx->readBuffer.data());
            ctx->readBuffer.erase(0, JsonRpcProtocol::HEADER_SIZE);
            ctx->headerRead = true;
        }

        if (ctx->headerRead && ctx->readBuffer.size() >= ctx->expectedLength) {
            std::string jsonStr = ctx->readBuffer.substr(0, ctx->expectedLength);
            ctx->readBuffer.erase(0, ctx->expectedLength);
            ctx->headerRead = false;
            ctx->expectedLength = 0;

            auto decoded = JsonRpcProtocol::decode(jsonStr);
            if (decoded.valid && (decoded.isRequest || decoded.isNotification)) {
                if (m_onMessage) {
                    m_onMessage(ctx->id, decoded.method, decoded.params, decoded.id);
                }
            }
        } else {
            break;
        }
    }
}

void NamedPipeServer::removeClient(int clientId) {
    auto it = m_clients.find(clientId);
    if (it == m_clients.end()) return;

    ClientContext* ctx = it->second;
    m_clients.erase(it);

    if (m_onDisconnect) m_onDisconnect(clientId);

    if (!uv_is_closing(reinterpret_cast<uv_handle_t*>(&ctx->pipe))) {
        uv_close(reinterpret_cast<uv_handle_t*>(&ctx->pipe),
                 [](uv_handle_t* h) { delete static_cast<ClientContext*>(h->data); });
    } else {
        delete ctx;
    }
}

} // namespace nbase
