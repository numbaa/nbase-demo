#include "http_client.h"
#include "uv_curl_integration.h"
#include <cassert>
#include <algorithm>

namespace nbase {

HttpClient::HttpClient(uv_loop_t* loop) : m_loop(loop) {
    m_multi = curl_multi_init();
    assert(m_multi != nullptr);
}

HttpClient::~HttpClient() {
    auto requests = m_requests;
    for (auto& pair : requests) {
        cleanupRequest(pair.first);
    }
    if (m_multi) {
        curl_multi_cleanup(m_multi);
        m_multi = nullptr;
    }
}

int HttpClient::get(const std::string& url, ResponseCallback onResponse, ErrorCallback onError) {
    auto* ctx = new RequestContext();
    ctx->id = m_nextRequestId++;
    ctx->easy = curl_easy_init();
    ctx->onResponse = std::move(onResponse);
    ctx->onError = std::move(onError);

    curl_easy_setopt(ctx->easy, CURLOPT_URL, url.c_str());
    curl_easy_setopt(ctx->easy, CURLOPT_HTTPGET, 1L);
    curl_easy_setopt(ctx->easy, CURLOPT_PRIVATE, ctx);
    curl_easy_setopt(ctx->easy, CURLOPT_WRITEFUNCTION, writeCallback);
    curl_easy_setopt(ctx->easy, CURLOPT_WRITEDATA, ctx);
    curl_easy_setopt(ctx->easy, CURLOPT_HEADERFUNCTION, headerCallback);
    curl_easy_setopt(ctx->easy, CURLOPT_HEADERDATA, ctx);
    curl_easy_setopt(ctx->easy, CURLOPT_TIMEOUT, m_timeout);
    curl_easy_setopt(ctx->easy, CURLOPT_FOLLOWLOCATION, 1L);

    if (m_insecure) {
        curl_easy_setopt(ctx->easy, CURLOPT_SSL_VERIFYPEER, 0L);
        curl_easy_setopt(ctx->easy, CURLOPT_SSL_VERIFYHOST, 0L);
    } else if (!m_caBundlePath.empty()) {
        curl_easy_setopt(ctx->easy, CURLOPT_CAINFO, m_caBundlePath.c_str());
    }

    m_requests[ctx->id] = ctx;
    startRequest(ctx);
    return ctx->id;
}

int HttpClient::post(const std::string& url, const std::string& body,
                      const std::string& contentType,
                      ResponseCallback onResponse, ErrorCallback onError) {
    auto* ctx = new RequestContext();
    ctx->id = m_nextRequestId++;
    ctx->easy = curl_easy_init();
    ctx->onResponse = std::move(onResponse);
    ctx->onError = std::move(onError);

    curl_easy_setopt(ctx->easy, CURLOPT_URL, url.c_str());
    curl_easy_setopt(ctx->easy, CURLOPT_POST, 1L);
    curl_easy_setopt(ctx->easy, CURLOPT_POSTFIELDS, body.c_str());
    curl_easy_setopt(ctx->easy, CURLOPT_POSTFIELDSIZE, static_cast<long>(body.size()));
    curl_easy_setopt(ctx->easy, CURLOPT_PRIVATE, ctx);
    curl_easy_setopt(ctx->easy, CURLOPT_WRITEFUNCTION, writeCallback);
    curl_easy_setopt(ctx->easy, CURLOPT_WRITEDATA, ctx);
    curl_easy_setopt(ctx->easy, CURLOPT_HEADERFUNCTION, headerCallback);
    curl_easy_setopt(ctx->easy, CURLOPT_HEADERDATA, ctx);
    curl_easy_setopt(ctx->easy, CURLOPT_TIMEOUT, m_timeout);
    curl_easy_setopt(ctx->easy, CURLOPT_FOLLOWLOCATION, 1L);

    // Set content type header
    std::string ctHeader = "Content-Type: " + contentType;
    ctx->headers = curl_slist_append(ctx->headers, ctHeader.c_str());
    curl_easy_setopt(ctx->easy, CURLOPT_HTTPHEADER, ctx->headers);

    if (m_insecure) {
        curl_easy_setopt(ctx->easy, CURLOPT_SSL_VERIFYPEER, 0L);
        curl_easy_setopt(ctx->easy, CURLOPT_SSL_VERIFYHOST, 0L);
    } else if (!m_caBundlePath.empty()) {
        curl_easy_setopt(ctx->easy, CURLOPT_CAINFO, m_caBundlePath.c_str());
    }

    m_requests[ctx->id] = ctx;
    startRequest(ctx);
    return ctx->id;
}

void HttpClient::cancel(int requestId) {
    cleanupRequest(requestId);
}

void HttpClient::startRequest(RequestContext* ctx) {
    curl_multi_add_handle(m_multi, ctx->easy);
    // Poll for completion - in a real app this is driven by the uv event loop
    int running;
    do {
        curl_multi_perform(m_multi, &running);
    } while (running > 0);

    // Check for completed transfers
    int msgsLeft;
    CURLMsg* msg;
    while ((msg = curl_multi_info_read(m_multi, &msgsLeft))) {
        if (msg->msg == CURLMSG_DONE) {
            CURL* easy = msg->easy_handle;
            RequestContext* reqCtx = nullptr;
            curl_easy_getinfo(easy, CURLINFO_PRIVATE, &reqCtx);
            if (reqCtx) {
                completeRequest(reqCtx, msg->data.result);
            }
        }
    }
}

void HttpClient::completeRequest(RequestContext* ctx, CURLcode result) {
    if (ctx->easy) {
        curl_multi_remove_handle(m_multi, ctx->easy);
    }

    if (result == CURLE_OK) {
        if (ctx->onResponse) {
            HttpResponse resp;
            curl_easy_getinfo(ctx->easy, CURLINFO_RESPONSE_CODE, &resp.statusCode);
            resp.body = std::move(ctx->responseBody);
            // Simple header parsing - in production, use a proper parser
            ctx->onResponse(ctx->id, resp);
        }
    } else {
        if (ctx->onError) {
            ctx->onError(ctx->id, static_cast<int>(result), curl_easy_strerror(result));
        }
    }

    cleanupRequest(ctx->id);
}

void HttpClient::cleanupRequest(int requestId) {
    auto it = m_requests.find(requestId);
    if (it == m_requests.end()) return;

    RequestContext* ctx = it->second;
    m_requests.erase(it);

    if (ctx->easy) {
        curl_easy_cleanup(ctx->easy);
    }
    if (ctx->headers) {
        curl_slist_free_all(ctx->headers);
    }
    delete ctx;
}

// --- Static callbacks ---

size_t HttpClient::writeCallback(char* ptr, size_t size, size_t nmemb, void* userdata) {
    auto* ctx = static_cast<RequestContext*>(userdata);
    size_t total = size * nmemb;
    ctx->responseBody.append(ptr, total);
    return total;
}

size_t HttpClient::headerCallback(char* ptr, size_t size, size_t nmemb, void* userdata) {
    auto* ctx = static_cast<RequestContext*>(userdata);
    size_t total = size * nmemb;
    ctx->responseHeader.append(ptr, total);
    return total;
}

} // namespace nbase
