#include "layer7/http_message.hpp"

#include <algorithm>
#include <cctype>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <unordered_map>
#include <utility>

namespace magi {
    
namespace {

std::string trim(std::string value) {
    auto isSpace = [](unsigned char c) {
        return std::isspace(c) != 0;
    };

    value.erase(value.begin(),
                std::find_if(value.begin(), value.end(), [&](char c) {
                    return !isSpace(static_cast<unsigned char>(c));
                }));

    value.erase(std::find_if(value.rbegin(), value.rend(), [&](char c) {
                    return !isSpace(static_cast<unsigned char>(c));
                }).base(),
                value.end());

    return value;
}

std::string lowercase(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(),
                   [](unsigned char c) {
                       return static_cast<char>(std::tolower(c));
                   });
    return value;
}

std::optional<std::string> findHeader(
    const std::unordered_map<std::string, std::string>& headers,
    const std::string& key) {
    std::string wanted = lowercase(key);
    for (const auto& item : headers) {
        if (lowercase(item.first) == wanted) {
            return item.second;
        }
    }
    return std::nullopt;
}

std::uint16_t parsePort(const std::string& text) {
    if (text.empty()) {
        throw std::invalid_argument("HTTP URL port cannot be empty");
    }

    std::size_t consumed = 0;
    int value = std::stoi(text, &consumed);
    if (consumed != text.size() || value <= 0 || value > 65535) {
        throw std::invalid_argument("Invalid HTTP URL port: " + text);
    }

    return static_cast<std::uint16_t>(value);
}

std::pair<std::string, std::string> splitHeadAndBody(const std::string& rawMessage) {
    std::size_t end = rawMessage.find("\r\n\r\n");
    if (end == std::string::npos) {
        throw std::invalid_argument("HTTP message headers incomplete");
    }

    return {rawMessage.substr(0, end), rawMessage.substr(end + 4)};
}

void parseHeaders(std::istringstream& stream,
                  std::unordered_map<std::string, std::string>& headers) {
    std::string line;
    while (std::getline(stream, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (line.empty()) {
            break;
        }

        std::size_t colon = line.find(':');
        if (colon == std::string::npos) {
            throw std::invalid_argument("Invalid HTTP header: " + line);
        }

        std::string name = trim(line.substr(0, colon));
        std::string value = trim(line.substr(colon + 1));
        if (name.empty()) {
            throw std::invalid_argument("HTTP header name cannot be empty");
        }

        headers[name] = value;
    }
}

} // namespace

bool HTTPMessage::hasCompleteHeaders(const std::string& rawMessage) {
    return rawMessage.find("\r\n\r\n") != std::string::npos;
}

bool HTTPMessage::hasHeader(
    const std::unordered_map<std::string, std::string>& headers,
    const std::string& key) {
    return findHeader(headers, key).has_value();
}

std::optional<std::string> HTTPMessage::headerValue(
    const std::unordered_map<std::string, std::string>& headers,
    const std::string& key) {
    return findHeader(headers, key);
}

ParsedURL HTTPMessage::parseUrl(const std::string& url) {
    std::string work = trim(url);
    if (work.empty()) {
        throw std::invalid_argument("HTTP URL cannot be empty");
    }

    ParsedURL parsed;

    std::size_t schemePos = work.find("://");
    if (schemePos != std::string::npos) {
        parsed.scheme = lowercase(work.substr(0, schemePos));
        work = work.substr(schemePos + 3);
    }

    if (parsed.scheme != "http") {
        throw std::invalid_argument("Only http:// URLs are supported");
    }

    std::size_t fragmentPos = work.find('#');
    if (fragmentPos != std::string::npos) {
        work = work.substr(0, fragmentPos);
    }

    std::size_t slashPos = work.find('/');
    std::string authority = slashPos == std::string::npos
                                ? work
                                : work.substr(0, slashPos);
    parsed.path = slashPos == std::string::npos ? "/" : work.substr(slashPos);

    if (parsed.path.empty()) {
        parsed.path = "/";
    }

    std::size_t colonPos = authority.rfind(':');
    if (colonPos != std::string::npos) {
        parsed.host = authority.substr(0, colonPos);
        parsed.port = parsePort(authority.substr(colonPos + 1));
    } else {
        parsed.host = authority;
        parsed.port = 80;
    }

    parsed.host = trim(parsed.host);
    if (parsed.host.empty()) {
        throw std::invalid_argument("HTTP URL host cannot be empty");
    }

    return parsed;
}

HTTPRequest HTTPMessage::parseRequest(const std::string& rawRequest) {
    auto parts = splitHeadAndBody(rawRequest);
    std::istringstream stream(parts.first);

    std::string line;
    if (!std::getline(stream, line)) {
        throw std::invalid_argument("HTTP request is empty");
    }
    if (!line.empty() && line.back() == '\r') {
        line.pop_back();
    }

    HTTPRequest request;
    std::string extra;
    std::istringstream requestLine(line);
    if (!(requestLine >> request.method >> request.path >> request.version) ||
        (requestLine >> extra)) {
        throw std::invalid_argument("Invalid HTTP request line");
    }

    if (request.method.empty() || request.path.empty()) {
        throw std::invalid_argument("HTTP method and path are required");
    }

    if (request.version != "HTTP/1.0" && request.version != "HTTP/1.1") {
        throw std::invalid_argument("Unsupported HTTP request version: " +
                                    request.version);
    }

    if (request.path.rfind("http://", 0) == 0) {
        ParsedURL absolute = parseUrl(request.path);
        request.path = absolute.path;
        request.headers["Host"] = absolute.host;
    }

    if (request.path.empty() || request.path.front() != '/') {
        throw std::invalid_argument("HTTP request path must be absolute");
    }

    parseHeaders(stream, request.headers);
    request.body = std::move(parts.second);

    if (request.version == "HTTP/1.1" && !HTTPMessage::hasHeader(request.headers, "Host")) {
        throw std::invalid_argument("HTTP/1.1 request requires Host header");
    }

    return request;
}

HTTPResponse HTTPMessage::parseResponse(const std::string& rawResponse) {
    auto parts = splitHeadAndBody(rawResponse);
    std::istringstream stream(parts.first);

    std::string line;
    if (!std::getline(stream, line)) {
        throw std::invalid_argument("HTTP response is empty");
    }
    if (!line.empty() && line.back() == '\r') {
        line.pop_back();
    }

    HTTPResponse response;
    std::istringstream statusLine(line);
    if (!(statusLine >> response.version >> response.statusCode)) {
        throw std::invalid_argument("Invalid HTTP status line");
    }

    std::getline(statusLine, response.reasonPhrase);
    response.reasonPhrase = trim(response.reasonPhrase);
    if (response.reasonPhrase.empty()) {
        response.reasonPhrase = "Unknown";
    }

    if (response.version != "HTTP/1.0" && response.version != "HTTP/1.1") {
        throw std::invalid_argument("Unsupported HTTP response version: " +
                                    response.version);
    }

    if (response.statusCode < 100 || response.statusCode > 599) {
        throw std::invalid_argument("Invalid HTTP status code");
    }

    parseHeaders(stream, response.headers);
    response.body = std::move(parts.second);
    return response;
}

std::string HTTPMessage::buildRequest(const HTTPRequest& request) {
    if (request.method.empty()) {
        throw std::invalid_argument("HTTP request method cannot be empty");
    }
    if (request.path.empty() || request.path.front() != '/') {
        throw std::invalid_argument("HTTP request path must be absolute");
    }
    if (request.version != "HTTP/1.0" && request.version != "HTTP/1.1") {
        throw std::invalid_argument("Unsupported HTTP request version: " +
                                    request.version);
    }
    if (request.version == "HTTP/1.1" && !HTTPMessage::hasHeader(request.headers, "Host")) {
        throw std::invalid_argument("HTTP/1.1 request requires Host header");
    }

    std::unordered_map<std::string, std::string> headers = request.headers;
    if (!request.body.empty() && !HTTPMessage::hasHeader(headers, "Content-Length")) {
        headers["Content-Length"] = std::to_string(request.body.size());
    }

    std::ostringstream out;
    out << request.method << " " << request.path << " "
        << request.version << "\r\n";

    for (const auto& header : headers) {
        out << header.first << ": " << header.second << "\r\n";
    }

    out << "\r\n" << request.body;
    return out.str();
}

std::string HTTPMessage::buildResponse(const HTTPResponse& response) {
    if (response.version != "HTTP/1.0" && response.version != "HTTP/1.1") {
        throw std::invalid_argument("Unsupported HTTP response version: " +
                                    response.version);
    }
    if (response.statusCode < 100 || response.statusCode > 599) {
        throw std::invalid_argument("Invalid HTTP response status code");
    }

    std::unordered_map<std::string, std::string> headers = response.headers;
    if (!HTTPMessage::hasHeader(headers, "Content-Length")) {
        headers["Content-Length"] = std::to_string(response.body.size());
    }
    if (!HTTPMessage::hasHeader(headers, "Connection")) {
        headers["Connection"] = "close";
    }

    std::ostringstream out;
    out << response.version << " "
        << response.statusCode << " "
        << response.reasonPhrase << "\r\n";

    for (const auto& header : headers) {
        out << header.first << ": " << header.second << "\r\n";
    }

    out << "\r\n" << response.body;
    return out.str();
}

ByteBuffer HTTPMessage::toBytes(const std::string& text) {
    return ByteBuffer(text.begin(), text.end());
}

std::string HTTPMessage::fromBytes(const ByteBuffer& bytes) {
    return std::string(bytes.begin(), bytes.end());
}

} // namespace magi
