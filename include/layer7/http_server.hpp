#pragma once

#include "layer7/http_message.hpp"
#include "layer7/magi_socket.hpp"

#include <cstdint>
#include <optional>
#include <string>

namespace magi {

class Host;

struct HTTPServerConfig {
    std::string bindIpAddress;
    std::uint16_t port = 80;
    std::string webRoot = "topologies/web_root";
    std::string defaultFile = "index.html";
};

class HTTPServer {
public:
    HTTPServer(Host* hostNode, HTTPServerConfig config);

    void start();
    void stop();
    bool isRunning() const;
    const HTTPServerConfig& config() const;

    HTTPResponse handleRequest(const HTTPRequest& request);
    std::optional<std::string> loadStaticResource(const std::string& path) const;

private:
    Host* hostNode_ = nullptr;
    HTTPServerConfig config_;
    bool running_ = false;
};

} // namespace magi
