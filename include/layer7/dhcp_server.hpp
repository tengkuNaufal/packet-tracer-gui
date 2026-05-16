#pragma once

#include "layer7/dhcp_message.hpp"
#include "layer7/magi_socket.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>

namespace magi {

class Host;

struct DHCPPoolConfig {
    std::string startIpAddress;
    std::string endIpAddress;
    std::string subnetMask;
    std::string defaultGateway;
    std::string dnsServer;
    std::uint32_t leaseTimeSeconds = 3600;
};

struct DHCPLease {
    std::string macAddress;
    std::string ipAddress;
    std::uint32_t leaseTimeSeconds = 0;
    std::uint64_t expiresAtTick = 0;
};

class DHCPServer {
public:
    DHCPServer(Host* hostNode, DHCPPoolConfig poolConfig);

    void start(const std::string& listenIpAddress = "0.0.0.0");
    void stop();
    bool isRunning() const;

    const DHCPPoolConfig& poolConfig() const;
    std::optional<DHCPLease> leaseForMac(const std::string& macAddress) const;
    std::optional<DHCPLease> leaseForIp(const std::string& ipAddress) const;

    void handleMessage(const DHCPMessage& message,
                       const MagiSocketAddress& sourceAddress);

private:
    Host* hostNode_ = nullptr;
    DHCPPoolConfig poolConfig_;
    bool running_ = false;
    std::unordered_map<std::string, DHCPLease> leasesByMac_;
};

} // namespace magi
