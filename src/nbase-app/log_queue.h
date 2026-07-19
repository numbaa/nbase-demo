#pragma once

#include <string>
#include <vector>
#include <mutex>
#include <functional>

namespace nbase {

// Thread-safe log queue.
// One thread (e.g., libuv thread) writes log messages,
// another thread (e.g., main/UI thread) reads and displays them.
class LogQueue {
public:
    using LogCallback = std::function<void(const std::string& message)>;

    LogQueue() = default;
    ~LogQueue() = default;

    // Push a log message (thread-safe)
    void push(const std::string& msg);

    // Push a formatted log message (thread-safe)
    void pushf(const char* fmt, ...);

    // Flush all pending messages to the callback.
    // Returns the number of messages flushed.
    size_t flush(const LogCallback& callback);

    // Get current count without flushing
    size_t count() const;

    // Clear all messages
    void clear();

    // Set maximum number of buffered messages (old ones are dropped)
    void setMaxSize(size_t maxSize) { m_maxSize = maxSize; }

private:
    mutable std::mutex m_mutex;
    std::vector<std::string> m_queue;
    size_t m_maxSize = 10000;
};

} // namespace nbase
