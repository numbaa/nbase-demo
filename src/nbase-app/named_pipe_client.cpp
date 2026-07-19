#include "named_pipe_client.h"
#include "jsonrpc_protocol.h"
#include <algorithm>

namespace nbase {

NamedPipeClient::NamedPipeClient(uv_loop_t* loop) : m_loop(loop) {
    uv_pipe_init(loop, &m_pipe, 0);
    m_pipe.data = this;
}

NamedPipeClient::~NamedPipeClient() { disconnect(); }

bool NamedPipeClient::connect(const std::string& pipePath) {
    if (m_connected) return false;

    uv_pipe_connect(&m_connectReq, &m_pipe, pipePath.c_str(), onConnect);
    return true;
}

void NamedPipeClient::disconnect() {
    if (!m_connected) return;
    m_connected = false;
    if (!uv_is_closing(reinterpret_cast<uv_handle_t*>(&m_pipe))) {
        uv_read_stop(reinterpret_cast<uv_stream_t*>(&m_pipe));
        uv_close(reinterpret_cast<uv_handle_t*>(&m_pipe),
                 [](uv_handle_t* h) {
                     auto* self = static_cast<NamedPipeClient*>(h->data);
                     if (self->m_onDisconnect) self->m_onDisconnect();
                 });
    }
}

void NamedPipeClient::sendRequest(const std::string& method, const json& params, int64_t id) {
    if (!m_connected) return;
    auto frame = JsonRpcProtocol::encodeRequest(method, params, id);
    // Write must keep data alive until write completes
    auto* copy = new std::string(std::move(frame));
    uv_buf_t buf = uv_buf_init(const_cast<char*>(copy->data()),
                                static_cast<unsigned int>(copy->size()));
    auto* req = new uv_write_t;
    req->data = copy;
    uv_write(req, reinterpret_cast<uv_stream_t*>(&m_pipe), &buf, 1,
             [](uv_write_t* req, int) {
                 delete static_cast<std::string*>(req->data);
                 delete req;
             });
}

void NamedPipeClient::sendNotification(const std::string& method, const json& params) {
    if (!m_connected) return;
    auto frame = JsonRpcProtocol::encodeNotification(method, params);
    auto* copy = new std::string(std::move(frame));
    uv_buf_t buf = uv_buf_init(const_cast<char*>(copy->data()),
                                static_cast<unsigned int>(copy->size()));
    auto* req = new uv_write_t;
    req->data = copy;
    uv_write(req, reinterpret_cast<uv_stream_t*>(&m_pipe), &buf, 1,
             [](uv_write_t* req, int) {
                 delete static_cast<std::string*>(req->data);
                 delete req;
             });
}

void NamedPipeClient::sendResponse(const json& result, int64_t id) {
    if (!m_connected) return;
    auto frame = JsonRpcProtocol::encodeResponse(result, id);
    auto* copy = new std::string(std::move(frame));
    uv_buf_t buf = uv_buf_init(const_cast<char*>(copy->data()),
                                static_cast<unsigned int>(copy->size()));
    auto* req = new uv_write_t;
    req->data = copy;
    uv_write(req, reinterpret_cast<uv_stream_t*>(&m_pipe), &buf, 1,
             [](uv_write_t* req, int) {
                 delete static_cast<std::string*>(req->data);
                 delete req;
             });
}

void NamedPipeClient::sendError(int code, const std::string& message, int64_t id) {
    if (!m_connected) return;
    auto frame = JsonRpcProtocol::encodeError(code, message, id);
    auto* copy = new std::string(std::move(frame));
    uv_buf_t buf = uv_buf_init(const_cast<char*>(copy->data()),
                                static_cast<unsigned int>(copy->size()));
    auto* req = new uv_write_t;
    req->data = copy;
    uv_write(req, reinterpret_cast<uv_stream_t*>(&m_pipe), &buf, 1,
             [](uv_write_t* req, int) {
                 delete static_cast<std::string*>(req->data);
                 delete req;
             });
}

// --- Static callbacks ---

void NamedPipeClient::onConnect(uv_connect_t* req, int status) {
    auto* self = static_cast<NamedPipeClient*>(req->handle->data);

    if (status < 0) {
        // Connection failed
        return;
    }

    self->m_connected = true;
    if (self->m_onConnect) self->m_onConnect();
    uv_read_start(reinterpret_cast<uv_stream_t*>(&self->m_pipe), allocBuffer, onRead);
}

void NamedPipeClient::allocBuffer(uv_handle_t* /*handle*/, size_t suggestedSize, uv_buf_t* buf) {
    static thread_local char buffer[65536];
    size_t len = suggestedSize < sizeof(buffer) ? suggestedSize : sizeof(buffer);
    *buf = uv_buf_init(buffer, static_cast<unsigned int>(len));
}

void NamedPipeClient::onRead(uv_stream_t* stream, ssize_t nread, const uv_buf_t* buf) {
    auto* self = static_cast<NamedPipeClient*>(stream->data);

    if (nread < 0) {
        self->m_connected = false;
        uv_read_stop(stream);
        if (!uv_is_closing(reinterpret_cast<uv_handle_t*>(stream))) {
            uv_close(reinterpret_cast<uv_handle_t*>(stream), [](uv_handle_t* h) {
                auto* c = static_cast<NamedPipeClient*>(h->data);
                if (c->m_onDisconnect) c->m_onDisconnect();
            });
        }
        return;
    }

    if (nread > 0) {
        self->m_readBuffer.append(buf->base, static_cast<size_t>(nread));
        self->processData();
    }
}

void NamedPipeClient::processData() {
    while (true) {
        if (!m_headerRead && m_readBuffer.size() >= JsonRpcProtocol::HEADER_SIZE) {
            m_expectedLength = JsonRpcProtocol::readBE32(m_readBuffer.data());
            m_readBuffer.erase(0, JsonRpcProtocol::HEADER_SIZE);
            m_headerRead = true;
        }

        if (m_headerRead && m_readBuffer.size() >= m_expectedLength) {
            std::string jsonStr = m_readBuffer.substr(0, m_expectedLength);
            m_readBuffer.erase(0, m_expectedLength);
            m_headerRead = false;
            m_expectedLength = 0;
            handleMessage(jsonStr);
        } else {
            break;
        }
    }
}

void NamedPipeClient::handleMessage(const std::string& jsonStr) {
    auto decoded = JsonRpcProtocol::decode(jsonStr);
    if (!decoded.valid) return;

    if (decoded.isRequest) {
        if (m_onMessage) m_onMessage(decoded.method, decoded.params, decoded.id);
    } else if (decoded.isNotification) {
        if (m_onMessage) m_onMessage(decoded.method, decoded.params, 0);
    } else if (decoded.isResponse) {
        if (!decoded.error.empty()) {
            if (m_onError) {
                int code = decoded.error.value("code", -1);
                std::string msg = decoded.error.value("message", "Unknown error");
                m_onError(code, msg, decoded.id);
            }
        } else {
            if (m_onResponse) m_onResponse(decoded.result, decoded.id);
        }
    }
}

} // namespace nbase
