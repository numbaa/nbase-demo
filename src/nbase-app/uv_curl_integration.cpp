#include "uv_curl_integration.h"
#include <algorithm>
#include <cassert>

namespace nbase {

UvCurlIntegration::UvCurlIntegration(uv_loop_t* loop)
    : loop_(loop) {
    multi_ = curl_multi_init();
    assert(multi_ != nullptr);
}

UvCurlIntegration::~UvCurlIntegration() {
    stop();
}

void UvCurlIntegration::start() {
    if (started_) return;

    curl_multi_setopt(multi_, CURLMOPT_SOCKETFUNCTION, socketCallback);
    curl_multi_setopt(multi_, CURLMOPT_SOCKETDATA, this);
    curl_multi_setopt(multi_, CURLMOPT_TIMERFUNCTION, timerCallback);
    curl_multi_setopt(multi_, CURLMOPT_TIMERDATA, this);

    started_ = true;
}

void UvCurlIntegration::stop() {
    if (!started_) return;

    // Remove all socket poll handles
    for (auto& pair : sockets_) {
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
    sockets_.clear();

    // Remove timer
    if (timer_) {
        if (!uv_is_closing(reinterpret_cast<uv_handle_t*>(&timer_->timerHandle))) {
            uv_timer_stop(&timer_->timerHandle);
            uv_close(reinterpret_cast<uv_handle_t*>(&timer_->timerHandle),
                     [](uv_handle_t* h) {
                         delete static_cast<TimerContext*>(h->data);
                     });
        } else {
            delete timer_;
        }
        timer_ = nullptr;
    }

    if (multi_) {
        curl_multi_cleanup(multi_);
        multi_ = nullptr;
    }

    started_ = false;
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
            uv_poll_init_socket(self->loop_, &ctx->pollHandle, s);
            ctx->pollHandle.data = ctx;
            self->sockets_[s] = ctx;
        }
        uv_poll_start(&ctx->pollHandle, events, onPollEvent);
        break;
    }
    case CURL_POLL_REMOVE: {
        auto it = self->sockets_.find(s);
        if (it != self->sockets_.end()) {
            SocketContext* ctx = it->second;
            self->sockets_.erase(it);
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

    if (!self->timer_) {
        self->timer_ = new TimerContext();
        self->timer_->self = self;
        uv_timer_init(self->loop_, &self->timer_->timerHandle);
        self->timer_->timerHandle.data = self->timer_;
    }

    if (timeoutMs < 0) {
        uv_timer_stop(&self->timer_->timerHandle);
    } else {
        if (timeoutMs == 0) timeoutMs = 1; // libuv needs at least 1ms
        uv_timer_start(&self->timer_->timerHandle, onTimerEvent,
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

    curl_multi_socket_action(ctx->self->multi_, ctx->sockfd, flags,
                             &ctx->self->runningHandles_);
    ctx->self->checkMultiInfo();
}

void UvCurlIntegration::onTimerEvent(uv_timer_t* handle) {
    auto* ctx = static_cast<TimerContext*>(handle->data);
    auto* self = ctx->self;

    curl_multi_socket_action(self->multi_, CURL_SOCKET_TIMEOUT, 0,
                             &self->runningHandles_);
    self->checkMultiInfo();
}

void UvCurlIntegration::checkMultiInfo() {
    int msgsLeft;
    CURLMsg* msg;
    while ((msg = curl_multi_info_read(multi_, &msgsLeft))) {
        if (msg->msg == CURLMSG_DONE) {
            // Transfer completed - the HttpClient layer handles this
            // via easy handle's private data
        }
    }
}

} // namespace nbase
