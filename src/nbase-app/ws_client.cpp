#include "ws_client.h"
#include <cassert>
#include <cstring>

namespace nbase {

WsClient::WsClient(uv_loop_t* loop) : loop_(loop) {}

WsClient::~WsClient() { disconnect(); }

bool WsClient::connect(const std::string& url) {
    if (state_ != State::Disconnected) return false;

    url_ = url;
    easy_ = curl_easy_init();
    if (!easy_) return false;

    curl_easy_setopt(easy_, CURLOPT_URL, url.c_str());
    curl_easy_setopt(easy_, CURLOPT_CONNECT_ONLY, 2L); // WebSocket mode

    if (insecure_) {
        curl_easy_setopt(easy_, CURLOPT_SSL_VERIFYPEER, 0L);
        curl_easy_setopt(easy_, CURLOPT_SSL_VERIFYHOST, 0L);
    } else if (!caBundlePath_.empty()) {
        curl_easy_setopt(easy_, CURLOPT_CAINFO, caBundlePath_.c_str());
    }

    setState(State::Connecting);

    // Perform the connection (blocking in this simple implementation;
    // for production, integrate with libuv event loop)
    CURLcode res = curl_easy_perform(easy_);
    if (res != CURLE_OK) {
        if (onError_) {
            onError_(static_cast<int>(res), curl_easy_strerror(res));
        }
        curl_easy_cleanup(easy_);
        easy_ = nullptr;
        setState(State::Error);
        return false;
    }

    setState(State::Connected);
    return true;
}

void WsClient::disconnect() {
    if (state_ == State::Disconnected) return;

    if (easy_) {
        curl_easy_cleanup(easy_);
        easy_ = nullptr;
    }
    setState(State::Disconnected);
}

bool WsClient::sendText(const std::string& message) {
    if (state_ != State::Connected || !easy_) return false;

    size_t sent;
    CURLcode res = curl_ws_send(easy_, message.c_str(), message.size(),
                                 &sent, 0, CURLWS_TEXT);
    return res == CURLE_OK;
}

bool WsClient::sendBinary(const uint8_t* data, size_t len) {
    if (state_ != State::Connected || !easy_) return false;

    size_t sent;
    CURLcode res = curl_ws_send(easy_, data, len, &sent, 0, CURLWS_BINARY);
    return res == CURLE_OK;
}

void WsClient::setState(State state) {
    if (state_ != state) {
        state_ = state;
        if (onStateChange_) {
            onStateChange_(state);
        }
    }
}

// --- Static callbacks (for potential future libuv integration) ---

size_t WsClient::wsWriteCallback(char* /*ptr*/, size_t /*size*/, size_t /*nmemb*/, void* /*userdata*/) {
    return 0;
}

size_t WsClient::wsReadCallback(char* /*ptr*/, size_t /*size*/, size_t /*nmemb*/, void* /*userdata*/) {
    return 0;
}

void WsClient::handleReceivedData(const std::string& data) {
    recvBuffer_.append(data);
}

void WsClient::processFrame(const std::string& frame) {
    if (onMessage_) {
        onMessage_(frame);
    }
}

} // namespace nbase
