#include "log_queue.h"
#include <cstdarg>
#include <cstdio>

namespace nbase {

void LogQueue::push(const std::string& msg) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_queue.push_back(msg);
    while (m_queue.size() > m_maxSize) {
        m_queue.erase(m_queue.begin());
    }
}

void LogQueue::pushf(const char* fmt, ...) {
    char buf[4096];
    va_list args;
    va_start(args, fmt);
    vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    push(std::string(buf));
}

size_t LogQueue::flush(const LogCallback& callback) {
    std::vector<std::string> pending;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        pending.swap(m_queue);
    }
    if (callback) {
        for (const auto& msg : pending) {
            callback(msg);
        }
    }
    return pending.size();
}

size_t LogQueue::count() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_queue.size();
}

void LogQueue::clear() {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_queue.clear();
}

} // namespace nbase
