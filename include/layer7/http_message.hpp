#pragma once

#include "core/packet.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>

namespace magi {

struct HTTPRequest {
    std::string method = "GET";
    std::string path = "/";
    std::string version = "HTTP/1.1";
    std::unordered_map<std::string, std::string> headers;
    std::string body;
};

struct HTTPResponse {
    std::string version = "HTTP/1.1";
    int statusCode = 200;
    std::string reasonPhrase = "OK";
    std::unordered_map<std::string, std::string> headers;
    std::string body;
};

struct ParsedURL {
    std::string scheme = "http";
    std::string host;
    std::string path = "/";
    std::uint16_t port = 80;
};

class HTTPMessage {
public:
    static bool hasCompleteHeaders(const std::string& rawMessage);
    static bool hasHeader(const std::unordered_map<std::string, std::string>& headers,
                          const std::string& key);
    static std::optional<std::string> headerValue(
        const std::unordered_map<std::string, std::string>& headers,
        const std::string& key);

    static ParsedURL parseUrl(const std::string& url);
    static HTTPRequest parseRequest(const std::string& rawRequest);
    static HTTPResponse parseResponse(const std::string& rawResponse);

    static std::string buildRequest(const HTTPRequest& request);
    static std::string buildResponse(const HTTPResponse& response);

    static ByteBuffer toBytes(const std::string& text);
    static std::string fromBytes(const ByteBuffer& bytes);
};

} // namespace magi
