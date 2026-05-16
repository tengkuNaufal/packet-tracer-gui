#pragma once

#include "layer7/dhcp_message.hpp"
#include "layer7/magi_socket.hpp"

#include <cstdint>
#include <optional>
#include <string>

namespace magi {

class Host;

enum class DHCPClientState {
    Init,
    Selecting,
    Requesting,
    Bound
};

struct DHCPClientLease {
    std::string ipAddress;
    std::string subnetMask;
    std::string defaultGateway;
    std::string dnsServer;
    std::uint32_t leaseTimeSeconds = 0;
};

class DHCPClient {
public:
    explicit DHCPClient(Host* hostNode);

    DHCPClientState state() const;
    const std::optional<DHCPClientLease>& lease() const;

    void discover();
    void handleOffer(const DHCPMessage& offerMessage);
    void handleAck(const DHCPMessage& ackMessage);
    void reset();

private:
    Host* hostNode_ = nullptr;
    DHCPClientState state_ = DHCPClientState::Init;
    std::uint32_t transactionId_ = 0;
    std::optional<DHCPClientLease> lease_;
};

} // namespace magi
