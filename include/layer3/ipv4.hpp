#pragma once

#include "core/packet.hpp"

#include <cstdint>
#include <string>

namespace magi {

inline constexpr std::uint8_t kIPv4Version = 4;
inline constexpr std::uint8_t kIPv4MinIhl = 5;
inline constexpr std::uint8_t kIPProtocolICMP = 1;
inline constexpr std::uint8_t kIPProtocolTCP = 6;
inline constexpr std::uint8_t kIPProtocolUDP = 17;

class IPv4Packet : public Packet {
public:
    std::uint8_t version = kIPv4Version;
    std::uint8_t ihl = kIPv4MinIhl;
    std::uint8_t tos = 0;
    std::uint16_t totalLength = 0;
    std::uint16_t identification = 0;
    std::uint8_t flags = 0;
    std::uint16_t fragmentOffset = 0;
    std::uint8_t ttl = 64;
    std::uint8_t protocol = 0;
    std::uint16_t headerChecksum = 0;
    std::string sourceIp;
    std::string destinationIp;
    ByteBuffer payload;

    IPv4Packet() = default;
    IPv4Packet(std::string sourceIp,
               std::string destinationIp,
               std::uint8_t protocol,
               ByteBuffer payload,
               std::uint8_t ttl = 64);

    ByteBuffer toBytes() const override;
    void fromBytes(const ByteBuffer& rawBytes) override;
    std::string type() const override;

    std::size_t headerLengthBytes() const;
    bool isFragmented() const;
    bool hasValidChecksum() const;
    bool decrementTtl();
    void recomputeChecksum();

    static std::uint16_t computeHeaderChecksum(const ByteBuffer& headerBytes);
    static bool validateHeaderChecksum(const ByteBuffer& headerBytes);
    static std::uint32_t ipToUint32(const std::string& ipAddress);
    static std::string uint32ToIp(std::uint32_t ipAddress);
    static std::string stripCidr(const std::string& ipAddress);
    static int prefixLength(const std::string& cidrAddress);
    static std::uint32_t prefixMask(int prefixLen);
    static bool sameSubnet(const std::string& leftCidr,
                           const std::string& rightIp);
};

} // namespace magi
