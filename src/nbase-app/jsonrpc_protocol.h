#pragma once

#include <string>
#include <cstdint>
#include <functional>
#include <nlohmann/json.hpp>

namespace nbase {

// JSON-RPC 2.0 protocol with 4-byte big-endian length prefix framing.
// Frame format: [4-byte BE length] [UTF-8 JSON-RPC message]
class JsonRpcProtocol {
public:
    using json = nlohmann::json;

    // Error codes per JSON-RPC 2.0 spec
    static constexpr int ERR_PARSE_ERROR = -32700;
    static constexpr int ERR_INVALID_REQUEST = -32600;
    static constexpr int ERR_METHOD_NOT_FOUND = -32601;
    static constexpr int ERR_INVALID_PARAMS = -32602;
    static constexpr int ERR_INTERNAL_ERROR = -32603;

    // Encode a request: {"jsonrpc":"2.0","method":...,"params":...,"id":...}
    // Returns frame: 4-byte BE length + JSON string
    static std::string encodeRequest(const std::string& method, const json& params, int64_t id);
    // Encode a notification (no id field)
    static std::string encodeNotification(const std::string& method, const json& params);
    // Encode a success response
    static std::string encodeResponse(const json& result, int64_t id);
    // Encode an error response
    static std::string encodeError(int code, const std::string& message, int64_t id);
    // Encode an error response with optional data
    static std::string encodeError(int code, const std::string& message, const json& data, int64_t id);

    // Decode a raw frame (without the 4-byte length prefix) into a JSON object.
    // Returns true on success; on failure, sets isRequest/isNotification/isResponse accordingly.
    struct DecodedMessage {
        bool valid = false;
        bool isRequest = false;       // has "method" and "id"
        bool isNotification = false;  // has "method" but no "id"
        bool isResponse = false;      // has "result" or "error", and "id"
        std::string method;
        json params;
        json result;
        json error;
        int64_t id = 0;
        json raw;
    };
    static DecodedMessage decode(const std::string& jsonStr);

    // Frame helpers: prepend/detect 4-byte big-endian length
    static std::string frameMessage(const std::string& jsonStr);
    
    // Write a 32-bit big-endian integer to buffer
    static void writeBE32(char* buf, uint32_t val);
    // Read a 32-bit big-endian integer from buffer
    static uint32_t readBE32(const char* buf);

    // Header size constant
    static constexpr size_t HEADER_SIZE = 4;
};

} // namespace nbase
