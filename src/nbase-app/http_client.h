#pragma once

#include <string>
#include <functional>
#include <memory>
#include <unordered_map>
#include <uv.h>
#include <curl/curl.h>

namespace nbase {

// HTTP client based on libcurl multi interface + libuv event loop.
// All operations are asynchronous and driven by the libuv event loop.
class HttpClient {
public:
    // Response data from an HTTP request
    struct HttpResponse {
        long statusCode = 0;
        std::string body;
        std::unordered_map<std::string, std::string> headers;
    };

    using ResponseCallback = std::function<void(int requestId, const HttpResponse& response)>;
    using ErrorCallback = std::function<void(int requestId, int curlCode, const std::string& errorMsg)>;

    // Initialize the HTTP client with a libcurl multi handle tied to a libuv loop.
    // Call this once, before making any requests.
    explicit HttpClient(uv_loop_t* loop);
    ~HttpClient();

    // Perform an HTTP GET request. Returns a request ID.
    int get(const std::string& url, 
            ResponseCallback onResponse = nullptr,
            ErrorCallback onError = nullptr);

    // Perform an HTTP POST request with JSON body. Returns a request ID.
    int post(const std::string& url, const std::string& body,
             const std::string& contentType = "application/json",
             ResponseCallback onResponse = nullptr,
             ErrorCallback onError = nullptr);

    // Cancel an ongoing request
    void cancel(int requestId);

    // Set default timeout in seconds (0 = no timeout)
    void setTimeout(long timeoutSecs) { m_timeout = timeoutSecs; }

    // Set CA certificate bundle path for HTTPS verification
    void setCaBundlePath(const std::string& path) { m_caBundlePath = path; }

    // Disable SSL verification (not recommended for production)
    void setInsecure(bool insecure) { m_insecure = insecure; }

private:
    struct RequestContext {
        int id;
        CURL* easy;
        std::string responseBody;
        std::string responseHeader;
        ResponseCallback onResponse;
        ErrorCallback onError;
        curl_slist* headers = nullptr;
    };

    static size_t writeCallback(char* ptr, size_t size, size_t nmemb, void* userdata);
    static size_t headerCallback(char* ptr, size_t size, size_t nmemb, void* userdata);

    void startRequest(RequestContext* ctx);
    void completeRequest(RequestContext* ctx, CURLcode result);
    void cleanupRequest(int requestId);

    uv_loop_t* m_loop;
    CURLM* m_multi;
    long m_timeout = 30;
    std::string m_caBundlePath;
    bool m_insecure = false;
    int m_nextRequestId = 1;
    std::unordered_map<int, RequestContext*> m_requests;
};

} // namespace nbase
