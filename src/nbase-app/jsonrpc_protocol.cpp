#include "jsonrpc_protocol.h"
#include <cstring>
#include <sstream>

namespace nbase {

void JsonRpcProtocol::writeBE32(char* buf, uint32_t val) {
    buf[0] = static_cast<char>((val >> 24) & 0xFF);
    buf[1] = static_cast<char>((val >> 16) & 0xFF);
    buf[2] = static_cast<char>((val >> 8) & 0xFF);
    buf[3] = static_cast<char>(val & 0xFF);
}

uint32_t JsonRpcProtocol::readBE32(const char* buf) {
    return (static_cast<uint32_t>(static_cast<unsigned char>(buf[0])) << 24) |
           (static_cast<uint32_t>(static_cast<unsigned char>(buf[1])) << 16) |
           (static_cast<uint32_t>(static_cast<unsigned char>(buf[2])) << 8) |
           (static_cast<uint32_t>(static_cast<unsigned char>(buf[3])));
}

std::string JsonRpcProtocol::frameMessage(const std::string& jsonStr) {
    char header[HEADER_SIZE];
    writeBE32(header, static_cast<uint32_t>(jsonStr.size()));
    return std::string(header, HEADER_SIZE) + jsonStr;
}

std::string JsonRpcProtocol::encodeRequest(const std::string& method, const json& params, int64_t id) {
    json msg;
    msg["jsonrpc"] = "2.0";
    msg["method"] = method;
    msg["params"] = params;
    msg["id"] = id;
    return frameMessage(msg.dump());
}

std::string JsonRpcProtocol::encodeNotification(const std::string& method, const json& params) {
    json msg;
    msg["jsonrpc"] = "2.0";
    msg["method"] = method;
    msg["params"] = params;
    return frameMessage(msg.dump());
}

std::string JsonRpcProtocol::encodeResponse(const json& result, int64_t id) {
    json msg;
    msg["jsonrpc"] = "2.0";
    msg["result"] = result;
    msg["id"] = id;
    return frameMessage(msg.dump());
}

std::string JsonRpcProtocol::encodeError(int code, const std::string& message, int64_t id) {
    return encodeError(code, message, json::object(), id);
}

std::string JsonRpcProtocol::encodeError(int code, const std::string& message, const json& data, int64_t id) {
    json msg;
    msg["jsonrpc"] = "2.0";
    msg["error"]["code"] = code;
    msg["error"]["message"] = message;
    if (!data.empty()) {
        msg["error"]["data"] = data;
    }
    msg["id"] = id;
    return frameMessage(msg.dump());
}

JsonRpcProtocol::DecodedMessage JsonRpcProtocol::decode(const std::string& jsonStr) {
    DecodedMessage result;
    try {
        result.raw = json::parse(jsonStr);
        if (!result.raw.contains("jsonrpc") || result.raw["jsonrpc"] != "2.0") {
            return result;
        }
        result.valid = true;

        bool hasMethod = result.raw.contains("method");
        bool hasId = result.raw.contains("id");
        bool hasResult = result.raw.contains("result");
        bool hasError = result.raw.contains("error");

        if (hasMethod) {
            result.method = result.raw["method"].get<std::string>();
            if (result.raw.contains("params")) {
                result.params = result.raw["params"];
            }
            if (hasId) {
                result.isRequest = true;
                result.id = result.raw["id"].get<int64_t>();
            } else {
                result.isNotification = true;
            }
        } else if (hasId && (hasResult || hasError)) {
            result.isResponse = true;
            result.id = result.raw["id"].get<int64_t>();
            if (hasResult) {
                result.result = result.raw["result"];
            }
            if (hasError) {
                result.error = result.raw["error"];
            }
        }
    } catch (const std::exception&) {
        result.valid = false;
    }
    return result;
}

} // namespace nbase
