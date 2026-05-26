#include "layer7/http_server.hpp"

#include "layer2/host.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iostream>
#include <optional>
#include <sstream>
#include <stdexcept>

namespace magi {

namespace {

constexpr std::size_t kReadChunkSize = 4096;
constexpr std::size_t kMaxRequestBytes = 64 * 1024;
constexpr std::size_t kMaxIdlePollsWithPartialRequest = 3;

std::string lowercase(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });

    return value;
}

std::string statusReason(int statusCode) {
    switch (statusCode) {
    case 200:
        return "OK";
    
    case 400:
        return "Bad Request";

    case 404:
        return "Not Found";

    case 405:
        return "Method Not Allowed";

    case 500:
        return "Internal Server Error";
    
    default:
        return "Unknown";
    }
}

std::string defaultBody(int statusCode) {
    std::ostringstream out;
    out << "<!doctype html>\n"
        << "<html><head><title>" << statusCode << " "
        << statusReason(statusCode) << "</title></head>\n"
        << "<body><h1>" << statusCode << " "
        << statusReason(statusCode) << "</h1></body></html>\n";
    return out.str();
}

HTTPResponse makeResponse(int statusCode,
                          std::string body,
                          std::string contentType = "text/html; charset=utf-8") {
    HTTPResponse response;
    response.statusCode = statusCode;
    response.reasonPhrase = statusReason(statusCode);
    response.body = std::move(body);
    response.headers["Content-Type"] = std::move(contentType);
    response.headers["Content-Length"] = std::to_string(response.body.size());
    response.headers["Connection"] = "close";
    response.headers["Server"] = "MagiHTTP/1.0";
    return response;
}

std::string contentTypeForPath(const std::string& path) {
    std::string cleanPath = path;
    std::size_t query = cleanPath.find('?');
    if (query != std::string::npos) {
        cleanPath = cleanPath.substr(0, query);
    }

    if (cleanPath.empty() || cleanPath == "/") {
        return "text/html; charset=utf-8";
    }

    std::string lower = lowercase(cleanPath);

    auto endsWith = [&](const std::string& suffix) {
        return lower.size() >= suffix.size() &&
               lower.compare(lower.size() - suffix.size(), suffix.size(), suffix) == 0;
    };

    if (endsWith(".html") || endsWith(".htm")) return "text/html; charset=utf-8";
    if (endsWith(".css")) return "text/css; charset=utf-8";
    if (endsWith(".js")) return "application/javascript; charset=utf-8";
    if (endsWith(".json")) return "application/json; charset=utf-8";
    if (endsWith(".txt")) return "text/plain; charset=utf-8";
    if (endsWith(".png")) return "image/png";
    if (endsWith(".jpg") || endsWith(".jpeg")) return "image/jpeg";
    if (endsWith(".gif")) return "image/gif";
    if (endsWith(".svg")) return "image/svg+xml";
    return "application/octet-stream";
}

std::string percentDecodePath(const std::string& path) {
    std::string decoded;
    decoded.reserve(path.size());

    for (std::size_t i = 0; i < path.size(); ++i) {
        if (path[i] != '%') {
            decoded.push_back(path[i]);
            continue;
        }

        if (i + 2 >= path.size()) {
            throw std::invalid_argument("invalid percent encoding in path");
        }

        auto hexValue = [](char c) -> int {
            if (c >= '0' && c <= '9') return c - '0';
            if (c >= 'a' && c <= 'f') return c - 'a' + 10;
            if (c >= 'A' && c <= 'F') return c - 'A' + 10;
            return -1;
        };

        int hi = hexValue(path[i + 1]);
        int lo = hexValue(path[i + 2]);
        if (hi < 0 || lo < 0) {
            throw std::invalid_argument("invalid percent encoding in path");
        }

        decoded.push_back(static_cast<char>((hi << 4) | lo));
        i += 2;
    }

    return decoded;
}

void closeQuietly(MagiSocket& socket, const std::string& context) {
    try {
        socket.close();
    } catch (const MagiSocketException& ex) {
        std::cout << context << " close cleanup failed: "
                  << ex.what() << "\n";
    }
}

} // namespace

HTTPServer::HTTPServer(Host* hostNode, HTTPServerConfig config)
    : hostNode_(hostNode), config_(std::move(config)) {
    if (hostNode_ == nullptr) {
        throw std::invalid_argument("HTTPServer requires a non-null host");
    }
}

void HTTPServer::start() {
    if (running_) {
        return;
    }

    if (config_.port == 0) {
        config_.port = 80;
    }
    if (config_.bindIpAddress.empty()) {
        config_.bindIpAddress = hostNode_->getIP();
    }

    listener_.emplace(hostNode_, MagiSocket::AF_INET, MagiSocket::SOCK_STREAM);

    try {
        listener_->bind(config_.bindIpAddress, config_.port);
        listener_->listen(16);
    } catch (const MagiSocketException& ex) {
        std::cout << "[" << hostNode_->name()
                  << ":HTTP] start failed: " << ex.what() << "\n";
        closeQuietly(*listener_, "[" + hostNode_->name() + ":HTTP] start cleanup");
        listener_.reset();
        throw;
    } catch (const std::exception& ex) {
        std::cout << "[" << hostNode_->name()
                  << ":HTTP] start failed: " << ex.what() << "\n";
        closeQuietly(*listener_, "[" + hostNode_->name() + ":HTTP] start cleanup");
        listener_.reset();
        throw;
    }

    running_ = true;

    std::cout << "[" << hostNode_->name() << ":HTTP] Listening on "
              << config_.bindIpAddress << ":" << config_.port
              << " web_root=" << config_.webRoot << "\n";
}

void HTTPServer::stop() {
    if (!running_) {
        return;
    }

    for (auto& connection : connections_) {
        closeQuietly(connection.socket,
                     "[" + hostNode_->name() + ":HTTP] stop cleanup");
    }
    connections_.clear();

    if (listener_.has_value()) {
        closeQuietly(*listener_, "[" + hostNode_->name() + ":HTTP] listener cleanup");
        listener_.reset();
    }

    running_ = false;

    std::cout << "[" << hostNode_->name() << ":HTTP] Server stopped\n";
}

bool HTTPServer::isRunning() const {
    return running_;
}

const HTTPServerConfig& HTTPServer::config() const {
    return config_;
}

std::size_t HTTPServer::poll(std::size_t maxAccepts) {
    if (!running_ || !listener_.has_value()) {
        return 0;
    }

    std::size_t completed = 0;
    for (std::size_t i = 0; i < maxAccepts; ++i) {
        if (!acceptPendingConnection()) {
            break;
        }
    }

    for (auto it = connections_.begin(); it != connections_.end();) {
        if (processConnection(*it)) {
            it = connections_.erase(it);
            ++completed;
        } else {
            ++it;
        }
    }

    return completed;
}

bool HTTPServer::acceptPendingConnection() {
    try {
        auto accepted = listener_->accept();
        connections_.emplace_back(std::move(accepted.first), std::move(accepted.second));

        const MagiSocketAddress& peer = connections_.back().peer;
        std::cout << "[" << hostNode_->name() << ":HTTP] Accepted "
                  << peer.ipAddress << ":" << peer.port << "\n";
        return true;
    } catch (const MagiSocketException& ex) {
        if (ex.errorCode() == MagiSocketError::NotConnected) {
            return false;
        }
        std::cout << "[" << hostNode_->name()
                  << ":HTTP] accept failed: " << ex.what() << "\n";
        return false;
    }
}

bool HTTPServer::processConnection(ConnectionState& connection) {
    try {
        if (!HTTPMessage::hasCompleteHeaders(connection.receiveBuffer)) {
            ByteBuffer chunk = connection.socket.recv(kReadChunkSize);
            if (!chunk.empty()) {
                connection.receiveBuffer += HTTPMessage::fromBytes(chunk);
                connection.idlePolls = 0;
            } else {
                if (!connection.receiveBuffer.empty() &&
                    ++connection.idlePolls >= kMaxIdlePollsWithPartialRequest) {
                    HTTPRequest request;
                    request.method = "-";
                    request.path = "-";

                    HTTPResponse response = makeResponse(400, defaultBody(400));
                    connection.socket.send(
                        HTTPMessage::toBytes(HTTPMessage::buildResponse(response)));
                    logRequest(connection.peer, request, response);
                    closeQuietly(connection.socket,
                                 "[" + hostNode_->name() + ":HTTP] connection cleanup");
                    return true;
                }
                return false;
            }
        }

        if (connection.receiveBuffer.size() > kMaxRequestBytes) {
            HTTPRequest request;
            request.method = "-";
            request.path = "-";

            HTTPResponse response = makeResponse(400, defaultBody(400));
            connection.socket.send(
                HTTPMessage::toBytes(HTTPMessage::buildResponse(response)));
            logRequest(connection.peer, request, response);
            closeQuietly(connection.socket,
                         "[" + hostNode_->name() + ":HTTP] connection cleanup");
            return true;
        }

        if (!HTTPMessage::hasCompleteHeaders(connection.receiveBuffer)) {
            return false;
        }

        HTTPRequest request;
        HTTPResponse response;

        try {
            request = HTTPMessage::parseRequest(connection.receiveBuffer);
            response = handleRequest(request);
        } catch (const std::exception& ex) {
            request.method = "-";
            request.path = "-";
            response = makeResponse(400, defaultBody(400));

            std::cout << "[" << hostNode_->name()
                      << ":HTTP] Bad request from "
                      << connection.peer.ipAddress << ":"
                      << connection.peer.port << " - "
                      << ex.what() << "\n";
        }

        connection.socket.send(
            HTTPMessage::toBytes(HTTPMessage::buildResponse(response)));
        logRequest(connection.peer, request, response);
        closeQuietly(connection.socket,
                     "[" + hostNode_->name() + ":HTTP] connection cleanup");
        return true;
    } catch (const MagiSocketException& ex) {
        std::cout << "[" << hostNode_->name()
                  << ":HTTP] connection error from "
                  << connection.peer.ipAddress << ":"
                  << connection.peer.port << " - "
                  << ex.what() << "\n";
        closeQuietly(connection.socket,
                     "[" + hostNode_->name() + ":HTTP] connection cleanup");
        return true;
    }
}

HTTPResponse HTTPServer::handleRequest(const HTTPRequest& request) {
    if (request.method != "GET" && request.method != "HEAD") {
        HTTPResponse response = makeResponse(405, defaultBody(405));
        response.headers["Allow"] = "GET, HEAD";
        return response;
    }

    if (request.version == "HTTP/1.1" &&
        !HTTPMessage::hasHeader(request.headers, "Host")) {
        return makeResponse(400, defaultBody(400));
    }

    std::optional<std::string> resource = loadStaticResource(request.path);
    if (!resource.has_value()) {
        return makeResponse(404, defaultBody(404));
    }

    HTTPResponse response;
    response.statusCode = 200;
    response.reasonPhrase = "OK";
    response.headers["Content-Type"] = contentTypeForPath(request.path);
    response.headers["Content-Length"] = std::to_string(resource->size());
    response.headers["Connection"] = "close";
    response.headers["Server"] = "MagiHTTP/1.0";

    if (request.method == "GET") {
        response.body = std::move(*resource);
    }

    return response;
}

std::optional<std::string> HTTPServer::loadStaticResource(const std::string& path) const {
    std::string cleanPath = path;
    std::size_t query = cleanPath.find('?');
    if (query != std::string::npos) {
        cleanPath = cleanPath.substr(0, query);
    }

    try {
        cleanPath = percentDecodePath(cleanPath);
    } catch (const std::invalid_argument&) {
        return std::nullopt;
    }

    while (!cleanPath.empty() && cleanPath.front() == '/') {
        cleanPath.erase(cleanPath.begin());
    }

    if (cleanPath.empty()) {
        cleanPath = config_.defaultFile;
    }

    if (cleanPath.find('\\') != std::string::npos ||
        cleanPath.find(':') != std::string::npos) {
        return std::nullopt;
    }

    std::istringstream parts(cleanPath);
    std::string part;
    while (std::getline(parts, part, '/')) {
        if (part == "..") {
            return std::nullopt;
        }
    }

    std::string fullPath = config_.webRoot;
    if (!fullPath.empty() && fullPath.back() != '/' && fullPath.back() != '\\') {
        fullPath += "/";
    }
    fullPath += cleanPath;

    std::ifstream file(fullPath, std::ios::binary);
    if (!file) {
        return std::nullopt;
    }

    std::ostringstream buffer;
    buffer << file.rdbuf();
    return buffer.str();
}

void HTTPServer::logRequest(const MagiSocketAddress& peer,
                            const HTTPRequest& request,
                            const HTTPResponse& response) const {
    std::cout << "[" << hostNode_->name() << ":HTTP] "
              << request.method << " " << request.path
              << " -> " << response.statusCode
              << " bytes=" << response.body.size()
              << " peer=" << peer.ipAddress << ":" << peer.port
              << "\n";
}

} // namespace magi
