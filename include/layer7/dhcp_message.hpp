#pragma once

#include "core/packet.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>

namespace magi {

inline constexpr std::uint16_t kDHCPServerPort = 67;
inline constexpr std::uint16_t kDHCPClientPort = 68;

enum class DHCPMessageType : std::uint8_t {
    Discover = 1,
    Offer = 2,
    Request = 3,
    Decline = 4,
    Ack = 5,
    Nak = 6,
    Release = 7,
    Inform = 8
};

struct DHCPOptions {
    std::optional<DHCPMessageType> messageType;
    std::optional<std::string> serverIdentifier;
    std::optional<std::string> requestedIpAddress;
    std::optional<std::string> subnetMask;
    std::optional<std::string> router;
    std::optional<std::string> dnsServer;
    std::optional<std::uint32_t> leaseTimeSeconds;
    std::unordered_map<std::uint8_t, ByteBuffer> rawOptions;
};

class DHCPMessage {
public:
    std::uint8_t op = 1;
    std::uint8_t htype = 1;
    std::uint8_t hlen = 6;
    std::uint32_t xid = 0;
    std::string clientIpAddress = "0.0.0.0";
    std::string yourIpAddress = "0.0.0.0";
    std::string serverIpAddress = "0.0.0.0";
    std::string gatewayIpAddress = "0.0.0.0";
    std::string clientHardwareAddress;
    DHCPOptions options;

    static DHCPMessage discover(std::uint32_t transactionId,
                                const std::string& clientMacAddress);
    static DHCPMessage request(std::uint32_t transactionId,
                               const std::string& clientMacAddress,
                               const std::string& requestedIpAddress,
                               const std::string& serverIdentifier);
    static DHCPMessage offerFor(const DHCPMessage& discoverMessage,
                                const std::string& offeredIpAddress,
                                const std::string& serverIdentifier);
    static DHCPMessage ackFor(const DHCPMessage& requestMessage,
                              const std::string& leasedIpAddress,
                              const std::string& serverIdentifier);

    ByteBuffer toBytes() const;
    static DHCPMessage fromBytes(const ByteBuffer& bytes);
};

} // namespace magi
