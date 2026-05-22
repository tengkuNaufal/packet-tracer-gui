#include "layer7/http_client.hpp"

#include "layer2/host.hpp"

#include <cctype>
#include <iostream>
#include <limits>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>

namespace magi {

namespace {

constexpr std::size_t kRecvChunkSize = 4096;
constexpr int kMaxEmptyReads = 6;
constexpr int kMaxTotalReads = 64;

std::optional<std::size_t> expectedResponseSize(const std::string& rawResponse) {
    if (!HTTPMessage::hasCompleteHeaders(rawResponse)) {
        return std::nullopt;
    }

    std::size_t headerEnd = rawResponse.find("\r\n\r\n");
    HTTPResponse response = HTTPMessage::parseResponse(rawResponse);
    auto contentLength = HTTPMessage::headerValue(response.headers, "Content-Length");
    if (!contentLength.has_value()) {
        return std::nullopt;
    }

    std::size_t consumed = 0;
    unsigned long long parsedBodyBytes = std::stoull(*contentLength, &consumed);
    if (consumed != contentLength->size()) {
        throw std::invalid_argument("Invalid HTTP Content-Length header");
    }
    if (parsedBodyBytes > std::numeric_limits<std::size_t>::max()) {
        throw std::invalid_argument("HTTP Content-Length is too large");
    }

    std::size_t bodyBytes = static_cast<std::size_t>(parsedBodyBytes);
    std::size_t headerBytes = headerEnd + 4;
    if (bodyBytes > std::numeric_limits<std::size_t>::max() - headerBytes) {
        throw std::invalid_argument("HTTP response size is too large");
    }

    return headerBytes + bodyBytes;
}

bool isIPv4Literal(const std::string& value) {
    int dots = 0;
    int digitsInPart = 0;
    int current = 0;

    if (value.empty()) {
        return false;
    }

    for (char c : value) {
        if (c == '.') {
            if (digitsInPart == 0 || current > 255) {
                return false;
            }
            ++dots;
            digitsInPart = 0;
            current = 0;
            continue;
        }

        if (!std::isdigit(static_cast<unsigned char>(c))) {
            return false;
        }

        current = current * 10 + (c - '0');
        ++digitsInPart;
        if (digitsInPart > 3 || current > 255) {
            return false;
        }
    }

    return dots == 3 && digitsInPart > 0 && current <= 255;
}

std::string hostHeaderValue(const ParsedURL& url) {
    if (url.port == 80) {
        return url.host;
    }

    return url.host + ":" + std::to_string(url.port);
}

void closeWithLog(MagiSocket& socket, const std::string& context) {
    try {
        socket.close();
    } catch (const MagiSocketException& ex) {
        std::cout << context << " close cleanup failed: "
                  << ex.what() << "\n";
    }
}

} // namespace

HTTPClient::HTTPClient(Host* hostNode, DNSClient* dnsClient)
    : hostNode_(hostNode), dnsClient_(dnsClient) {
    if (hostNode_ == nullptr) {
        throw std::invalid_argument("HTTPClient requires a non-null host");
    }
}

HTTPClientResult HTTPClient::get(const std::string& urlText) {
    HTTPClientResult result;

    try {
        result.url = HTTPMessage::parseUrl(urlText);
    } catch (const std::exception& ex) {
        result.errorMessage = ex.what();
        std::cout << "[HTTP:CLIENT] invalid URL: "
                  << result.errorMessage << "\n";
        return result;
    }

    std::string destinationIp;
    if (isIPv4Literal(result.url.host)) {
        destinationIp = result.url.host;
    } else {
        if (dnsClient_ == nullptr) {
            result.errorMessage = "DNS client is not configured";
            std::cout << "[" << hostNode_->name()
                      << ":HTTP] GET failed: "
                      << result.errorMessage << "\n";
            return result;
        }

        std::optional<std::string> resolved = dnsClient_->resolve(result.url.host);
        if (!resolved.has_value()) {
            result.errorMessage = "DNS resolution failed for " + result.url.host;
            std::cout << "[" << hostNode_->name()
                      << ":HTTP] GET failed: "
                      << result.errorMessage << "\n";
            return result;
        }

        destinationIp = *resolved;
    }

    MagiSocket socket(hostNode_, MagiSocket::AF_INET, MagiSocket::SOCK_STREAM);

    try {
        std::cout << "[" << hostNode_->name() << ":HTTP] GET "
                  << result.url.host << result.url.path
                  << " via " << destinationIp << ":"
                  << result.url.port << "\n";

        socket.connect(destinationIp, result.url.port);

        HTTPRequest request;
        request.method = "GET";
        request.path = result.url.path.empty() ? "/" : result.url.path;
        request.version = "HTTP/1.1";
        request.headers["Host"] = hostHeaderValue(result.url);
        request.headers["Connection"] = "close";
        request.headers["Accept"] = "text/html,*/*";
        request.headers["User-Agent"] = "MagiHTTP/1.0";

        socket.send(HTTPMessage::toBytes(HTTPMessage::buildRequest(request)));

        std::string rawResponse;
        int emptyReads = 0;

        for (int reads = 0; reads < kMaxTotalReads; ++reads) {
            hostNode_->runServiceTick();
            ByteBuffer chunk = socket.recv(kRecvChunkSize);
            if (chunk.empty()) {
                ++emptyReads;
                if (emptyReads >= kMaxEmptyReads) {
                    break;
                }
                continue;
            }

            emptyReads = 0;
            rawResponse += HTTPMessage::fromBytes(chunk);

            std::optional<std::size_t> expectedBytes = expectedResponseSize(rawResponse);
            if (expectedBytes.has_value() && rawResponse.size() >= *expectedBytes) {
                rawResponse.resize(*expectedBytes);
                break;
            }
        }

        closeWithLog(socket, "[" + hostNode_->name() + ":HTTP] client cleanup");

        if (rawResponse.empty()) {
            result.errorMessage = "HTTP server closed without response";
            std::cout << "[" << hostNode_->name()
                      << ":HTTP] GET failed: "
                      << result.errorMessage << "\n";
            return result;
        }

        result.response = HTTPMessage::parseResponse(rawResponse);
        result.success = result.response.statusCode == 200;

        std::cout << "[" << hostNode_->name() << ":HTTP] Response "
                  << result.response.statusCode << " "
                  << result.response.reasonPhrase
                  << " bytes=" << result.response.body.size() << "\n";

        if (!result.response.body.empty()) {
            std::cout << result.response.body << "\n";
        }

        if (!result.success) {
            std::ostringstream message;
            message << "HTTP " << result.response.statusCode
                    << " " << result.response.reasonPhrase;
            result.errorMessage = message.str();
        }

        return result;
    } catch (const MagiSocketException& ex) {
        result.errorMessage = ex.what();
        std::cout << "[" << hostNode_->name()
                  << ":HTTP] socket error: "
                  << result.errorMessage << "\n";
        closeWithLog(socket, "[" + hostNode_->name() + ":HTTP] client cleanup");
        return result;
    } catch (const std::exception& ex) {
        result.errorMessage = ex.what();
        std::cout << "[" << hostNode_->name()
                  << ":HTTP] GET failed: "
                  << result.errorMessage << "\n";
        closeWithLog(socket, "[" + hostNode_->name() + ":HTTP] client cleanup");
        return result;
    }
}

} // namespace magi
