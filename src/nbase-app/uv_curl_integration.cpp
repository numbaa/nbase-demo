#include "uv_curl_integration.h"
#include <algorithm>
#include <cassert>

namespace nbase {

UvCurlIntegration::UvCurlIntegration(uv_loop_t* loop)
    : m_loop(loop) {
    m_multi = curl_multi_init();
    assert(m_multi != nullptr);
}

UvCurlIntegration::~UvCurlIntegration() {
    stop();
}

void UvCurlIntegration::start() {
    if (m_started) return;

    curl_multi_setopt(m_multi, CURLMOPT_SOCKETFUNCTION, socketCallback);
    curl_multi_setopt(m_multi, CURLMOPT_SOCKETDATA, this);
    curl_multi_setopt(m_multi, CURLMOPT_TIMERFUNCTION, timerCallback);
    curl_multi_setopt(m_multi, CURLMOPT_TIMERDATA, this);

    m_started = true;
}

void UvCurlIntegration::stop() {
    if (!m_started) return;

    // Remove all socket poll handles
    for (auto& pair : m_sockets) {
        SocketContext* ctx = pair.second;
        if (!uv_is_closing(reinterpret_cast<uv_handle_t*>(&ctx->pollHandle))) {
            uv_poll_stop(&ctx->pollHandle);
            uv_close(reinterpret_cast<uv_handle_t*>(&ctx->pollHandle),
                     [](uv_handle_t* h) {
                         delete static_cast<SocketContext*>(h->data);
                     });
        } else {
            delete ctx;
        }
    }
    m_sockets.clear();

    // Remove timer
    if (m_timer) {
        if (!uv_is_closing(reinterpret_cast<uv_handle_t*>(&m_timer->timerHandle))) {
            uv_timer_stop(&m_timer->timerHandle);
            uv_close(reinterpret_cast<uv_handle_t*>(&m_timer->timerHandle),
                     [](uv_handle_t* h) {
                         delete static_cast<TimerContext*>(h->data);
                     });
        } else {
            delete m_timer;
        }
        m_timer = nullptr;
    }

    if (m_multi) {
        curl_multi_cleanup(m_multi);
        m_multi = nullptr;
    }

    m_started = false;
}

// --- curl callbacks ---

int UvCurlIntegration::socketCallback(CURL* /*easy*/, curl_socket_t s, int action,
                                       void* userp, void* socketp) {
    auto* self = static_cast<UvCurlIntegration*>(userp);

    switch (action) {
    case CURL_POLL_IN:
    case CURL_POLL_OUT:
    case CURL_POLL_INOUT: {
        int events = 0;
        if (action != CURL_POLL_IN) events |= UV_WRITABLE;
        if (action != CURL_POLL_OUT) events |= UV_READABLE;

        SocketContext* ctx;
        if (socketp) {
            ctx = static_cast<SocketContext*>(socketp);
        } else {
            ctx = new SocketContext();
            ctx->self = self;
            ctx->sockfd = s;
            uv_poll_init_socket(self->m_loop, &ctx->pollHandle, s);
            ctx->pollHandle.data = ctx;
            self->m_sockets[s] = ctx;
        }
        uv_poll_start(&ctx->pollHandle, events, onPollEvent);
        break;
    }
    case CURL_POLL_REMOVE: {
        auto it = self->m_sockets.find(s);
        if (it != self->m_sockets.end()) {
            SocketContext* ctx = it->second;
            self->m_sockets.erase(it);
            if (!uv_is_closing(reinterpret_cast<uv_handle_t*>(&ctx->pollHandle))) {
                uv_poll_stop(&ctx->pollHandle);
                uv_close(reinterpret_cast<uv_handle_t*>(&ctx->pollHandle),
                         [](uv_handle_t* h) {
                             delete static_cast<SocketContext*>(h->data);
                         });
            } else {
                delete ctx;
            }
        }
        break;
    }
    default:
        break;
    }
    return 0;
}

int UvCurlIntegration::timerCallback(CURLM* /*multi*/, long timeoutMs, void* userp) {
    auto* self = static_cast<UvCurlIntegration*>(userp);

    if (!self->m_timer) {
        self->m_timer = new TimerContext();
        self->m_timer->self = self;
        uv_timer_init(self->m_loop, &self->m_timer->timerHandle);
        self->m_timer->timerHandle.data = self->m_timer;
    }

    if (timeoutMs < 0) {
        uv_timer_stop(&self->m_timer->timerHandle);
    } else {
        if (timeoutMs == 0) timeoutMs = 1; // libuv needs at least 1ms
        uv_timer_start(&self->m_timer->timerHandle, onTimerEvent,
                       static_cast<uint64_t>(timeoutMs), 0);
    }
    return 0;
}

// --- uv callbacks ---

void UvCurlIntegration::onPollEvent(uv_poll_t* handle, int status, int events) {
    auto* ctx = static_cast<SocketContext*>(handle->data);

    int flags = 0;
    if (status < 0) {
        flags = CURL_CSELECT_ERR;
    }
    if (events & UV_READABLE) flags |= CURL_CSELECT_IN;
    if (events & UV_WRITABLE) flags |= CURL_CSELECT_OUT;

    curl_multi_socket_action(ctx->self->m_multi, ctx->sockfd, flags,
                             &ctx->self->m_runningHandles);
    ctx->self->checkMultiInfo();
}

void UvCurlIntegration::onTimerEvent(uv_timer_t* handle) {
    auto* ctx = static_cast<TimerContext*>(handle->data);
    auto* self = ctx->self;

    curl_multi_socket_action(self->m_multi, CURL_SOCKET_TIMEOUT, 0,
                             &self->m_runningHandles);
    self->checkMultiInfo();
}

void UvCurlIntegration::checkMultiInfo() {
    int msgsLeft;
    CURLMsg* msg;
    while ((msg = curl_multi_info_read(m_multi, &msgsLeft))) {
        if (msg->msg == CURLMSG_DONE) {
            // Transfer completed - the HttpClient layer handles this
            // via easy handle's private data
        }
    }
}

} // namespace nbase
