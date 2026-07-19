#pragma once

#include <uv.h>
#include <curl/curl.h>
#include <unordered_map>
#include <memory>

namespace nbase {

// Integration layer: drives libcurl multi interface via libuv event loop.
// 
// Usage:
//   1. Create an instance with your uv_loop_t
//   2. Call start() once to install curl's socket/timer callbacks
//   3. Use HttpClient / WsClient which internally use this integration
//   4. Call stop() before destroying the uv loop
class UvCurlIntegration {
public:
    explicit UvCurlIntegration(uv_loop_t* loop);
    ~UvCurlIntegration();

    // Install curl callbacks. Must be called before using curl_multi handles.
    void start();

    // Remove curl callbacks and cleanup poll/timer handles.
    void stop();

    // Get the curl multi handle managed by this integration.
    CURLM* getMultiHandle() { return m_multi; }

    // Get the uv loop
    uv_loop_t* getLoop() { return m_loop; }

private:
    // Data associated with each socket curl cares about
    struct SocketContext {
        UvCurlIntegration* self;
        uv_poll_t pollHandle;
        curl_socket_t sockfd;
    };

    struct TimerContext {
        UvCurlIntegration* self;
        uv_timer_t timerHandle;
    };

    // curl callbacks
    static int socketCallback(CURL* easy, curl_socket_t s, int action, void* userp, void* socketp);
    static int timerCallback(CURLM* multi, long timeoutMs, void* userp);

    // uv callbacks
    static void onPollEvent(uv_poll_t* handle, int status, int events);
    static void onTimerEvent(uv_timer_t* handle);

    // Helper: perform curl_multi_socket_action
    void checkMultiInfo();

    uv_loop_t* m_loop;
    CURLM* m_multi;
    bool m_started = false;
    int m_runningHandles = 0;
    TimerContext* m_timer = nullptr;
    std::unordered_map<curl_socket_t, SocketContext*> m_sockets;
};

} // namespace nbase
