#include "ws_client.h"
#include <cassert>
#include <cstring>

namespace nbase {

WsClient::WsClient(uv_loop_t* loop) : m_loop(loop) {}

WsClient::~WsClient() { disconnect(); }

bool WsClient::connect(const std::string& url) {
    if (m_state != State::Disconnected) return false;

    m_url = url;
    m_easy = curl_easy_init();
    if (!m_easy) return false;

    curl_easy_setopt(m_easy, CURLOPT_URL, url.c_str());
    curl_easy_setopt(m_easy, CURLOPT_CONNECT_ONLY, 2L); // WebSocket mode

    if (m_insecure) {
        curl_easy_setopt(m_easy, CURLOPT_SSL_VERIFYPEER, 0L);
        curl_easy_setopt(m_easy, CURLOPT_SSL_VERIFYHOST, 0L);
    } else if (!m_caBundlePath.empty()) {
        curl_easy_setopt(m_easy, CURLOPT_CAINFO, m_caBundlePath.c_str());
    }

    setState(State::Connecting);

    // Perform the connection (blocking in this simple implementation;
    // for production, integrate with libuv event loop)
    CURLcode res = curl_easy_perform(m_easy);
    if (res != CURLE_OK) {
        if (m_onError) {
            m_onError(static_cast<int>(res), curl_easy_strerror(res));
        }
        curl_easy_cleanup(m_easy);
        m_easy = nullptr;
        setState(State::Error);
        return false;
    }

    setState(State::Connected);
    return true;
}

void WsClient::disconnect() {
    if (m_state == State::Disconnected) return;

    if (m_easy) {
        curl_easy_cleanup(m_easy);
        m_easy = nullptr;
    }
    setState(State::Disconnected);
}

bool WsClient::sendText(const std::string& message) {
    if (m_state != State::Connected || !m_easy) return false;

    size_t sent;
    CURLcode res = curl_ws_send(m_easy, message.c_str(), message.size(),
                                 &sent, 0, CURLWS_TEXT);
    return res == CURLE_OK;
}

bool WsClient::sendBinary(const uint8_t* data, size_t len) {
    if (m_state != State::Connected || !m_easy) return false;

    size_t sent;
    CURLcode res = curl_ws_send(m_easy, data, len, &sent, 0, CURLWS_BINARY);
    return res == CURLE_OK;
}

void WsClient::setState(State state) {
    if (m_state != state) {
        m_state = state;
        if (m_onStateChange) {
            m_onStateChange(state);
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
    m_recvBuffer.append(data);
}

void WsClient::processFrame(const std::string& frame) {
    if (m_onMessage) {
        m_onMessage(frame);
    }
}

} // namespace nbase
