#pragma once

#include "layer7/http_message.hpp"
#include "layer7/magi_socket.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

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

    // Non-blocking server step for this simulator.
    // Call after network packets are delivered, e.g. from CLI integration.
    std::size_t poll(std::size_t maxAccepts = 16);

    HTTPResponse handleRequest(const HTTPRequest& request);
    std::optional<std::string> loadStaticResource(const std::string& path) const;

private:
    struct ConnectionState {
        MagiSocket socket;
        MagiSocketAddress peer;
        std::string receiveBuffer;
        std::size_t idlePolls = 0;

        ConnectionState(MagiSocket socketValue, MagiSocketAddress peerValue)
            : socket(std::move(socketValue)), peer(std::move(peerValue)) {}
    };

    Host* hostNode_ = nullptr;
    HTTPServerConfig config_;
    bool running_ = false;
    std::optional<MagiSocket> listener_;
    std::vector<ConnectionState> connections_;

    bool acceptPendingConnection();
    bool processConnection(ConnectionState& connection);
    void logRequest(const MagiSocketAddress& peer,
                    const HTTPRequest& request,
                    const HTTPResponse& response) const;
};

} // namespace magi
