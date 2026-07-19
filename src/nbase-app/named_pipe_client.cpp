#include "named_pipe_client.h"
#include "jsonrpc_protocol.h"
#include <algorithm>

namespace nbase {

NamedPipeClient::NamedPipeClient(uv_loop_t* loop) : loop_(loop) {
    uv_pipe_init(loop, &pipe_, 0);
    pipe_.data = this;
}

NamedPipeClient::~NamedPipeClient() { disconnect(); }

bool NamedPipeClient::connect(const std::string& pipePath) {
    if (connected_) return false;

    uv_pipe_connect(&connectReq_, &pipe_, pipePath.c_str(), onConnect);
    return true;
}

void NamedPipeClient::disconnect() {
    if (!connected_) return;
    connected_ = false;
    if (!uv_is_closing(reinterpret_cast<uv_handle_t*>(&pipe_))) {
        uv_read_stop(reinterpret_cast<uv_stream_t*>(&pipe_));
        uv_close(reinterpret_cast<uv_handle_t*>(&pipe_),
                 [](uv_handle_t* h) {
                     auto* self = static_cast<NamedPipeClient*>(h->data);
                     if (self->onDisconnect_) self->onDisconnect_();
                 });
    }
}

void NamedPipeClient::sendRequest(const std::string& method, const json& params, int64_t id) {
    if (!connected_) return;
    auto frame = JsonRpcProtocol::encodeRequest(method, params, id);
    // Write must keep data alive until write completes
    auto* copy = new std::string(std::move(frame));
    uv_buf_t buf = uv_buf_init(const_cast<char*>(copy->data()),
                                static_cast<unsigned int>(copy->size()));
    auto* req = new uv_write_t;
    req->data = copy;
    uv_write(req, reinterpret_cast<uv_stream_t*>(&pipe_), &buf, 1,
             [](uv_write_t* req, int) {
                 delete static_cast<std::string*>(req->data);
                 delete req;
             });
}

void NamedPipeClient::sendNotification(const std::string& method, const json& params) {
    if (!connected_) return;
    auto frame = JsonRpcProtocol::encodeNotification(method, params);
    auto* copy = new std::string(std::move(frame));
    uv_buf_t buf = uv_buf_init(const_cast<char*>(copy->data()),
                                static_cast<unsigned int>(copy->size()));
    auto* req = new uv_write_t;
    req->data = copy;
    uv_write(req, reinterpret_cast<uv_stream_t*>(&pipe_), &buf, 1,
             [](uv_write_t* req, int) {
                 delete static_cast<std::string*>(req->data);
                 delete req;
             });
}

void NamedPipeClient::sendResponse(const json& result, int64_t id) {
    if (!connected_) return;
    auto frame = JsonRpcProtocol::encodeResponse(result, id);
    auto* copy = new std::string(std::move(frame));
    uv_buf_t buf = uv_buf_init(const_cast<char*>(copy->data()),
                                static_cast<unsigned int>(copy->size()));
    auto* req = new uv_write_t;
    req->data = copy;
    uv_write(req, reinterpret_cast<uv_stream_t*>(&pipe_), &buf, 1,
             [](uv_write_t* req, int) {
                 delete static_cast<std::string*>(req->data);
                 delete req;
             });
}

void NamedPipeClient::sendError(int code, const std::string& message, int64_t id) {
    if (!connected_) return;
    auto frame = JsonRpcProtocol::encodeError(code, message, id);
    auto* copy = new std::string(std::move(frame));
    uv_buf_t buf = uv_buf_init(const_cast<char*>(copy->data()),
                                static_cast<unsigned int>(copy->size()));
    auto* req = new uv_write_t;
    req->data = copy;
    uv_write(req, reinterpret_cast<uv_stream_t*>(&pipe_), &buf, 1,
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

    self->connected_ = true;
    if (self->onConnect_) self->onConnect_();
    uv_read_start(reinterpret_cast<uv_stream_t*>(&self->pipe_), allocBuffer, onRead);
}

void NamedPipeClient::allocBuffer(uv_handle_t* /*handle*/, size_t suggestedSize, uv_buf_t* buf) {
    static thread_local char buffer[65536];
    size_t len = suggestedSize < sizeof(buffer) ? suggestedSize : sizeof(buffer);
    *buf = uv_buf_init(buffer, static_cast<unsigned int>(len));
}

void NamedPipeClient::onRead(uv_stream_t* stream, ssize_t nread, const uv_buf_t* buf) {
    auto* self = static_cast<NamedPipeClient*>(stream->data);

    if (nread < 0) {
        self->connected_ = false;
        uv_read_stop(stream);
        if (!uv_is_closing(reinterpret_cast<uv_handle_t*>(stream))) {
            uv_close(reinterpret_cast<uv_handle_t*>(stream), [](uv_handle_t* h) {
                auto* c = static_cast<NamedPipeClient*>(h->data);
                if (c->onDisconnect_) c->onDisconnect_();
            });
        }
        return;
    }

    if (nread > 0) {
        self->readBuffer_.append(buf->base, static_cast<size_t>(nread));
        self->processData();
    }
}

void NamedPipeClient::processData() {
    while (true) {
        if (!headerRead_ && readBuffer_.size() >= JsonRpcProtocol::HEADER_SIZE) {
            expectedLength_ = JsonRpcProtocol::readBE32(readBuffer_.data());
            readBuffer_.erase(0, JsonRpcProtocol::HEADER_SIZE);
            headerRead_ = true;
        }

        if (headerRead_ && readBuffer_.size() >= expectedLength_) {
            std::string jsonStr = readBuffer_.substr(0, expectedLength_);
            readBuffer_.erase(0, expectedLength_);
            headerRead_ = false;
            expectedLength_ = 0;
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
        if (onMessage_) onMessage_(decoded.method, decoded.params, decoded.id);
    } else if (decoded.isNotification) {
        if (onMessage_) onMessage_(decoded.method, decoded.params, 0);
    } else if (decoded.isResponse) {
        if (!decoded.error.empty()) {
            if (onError_) {
                int code = decoded.error.value("code", -1);
                std::string msg = decoded.error.value("message", "Unknown error");
                onError_(code, msg, decoded.id);
            }
        } else {
            if (onResponse_) onResponse_(decoded.result, decoded.id);
        }
    }
}

} // namespace nbase
