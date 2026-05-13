#pragma once

#include "core/packet.hpp"

#include <cstddef>
#include <cstdint>
#include <string>

namespace magi {

inline constexpr std::size_t kUDPHeaderBytes = 8;
inline constexpr std::uint8_t kUDPProtocolNumber = 17;

class UDPDatagram : public Packet {
public:
    std::uint16_t sourcePort = 0;
    std::uint16_t destinationPort = 0;
    std::uint16_t length = kUDPHeaderBytes;
    std::uint16_t checksum = 0;
    ByteBuffer payload;

    UDPDatagram() = default;
    UDPDatagram(std::uint16_t sourcePort,
                std::uint16_t destinationPort,
                ByteBuffer payload = {});

    ByteBuffer toBytes() const override;
    void fromBytes(const ByteBuffer& rawBytes) override;
    std::string type() const override;

    std::size_t datagramLengthBytes() const;
    void recomputeChecksum(const std::string& sourceIp,
                           const std::string& destinationIp);
    bool hasValidChecksum(const std::string& sourceIp,
                          const std::string& destinationIp) const;

    static std::uint16_t computeChecksum(const UDPDatagram& datagram,
                                         const std::string& sourceIp,
                                         const std::string& destinationIp);
    static bool validateChecksum(const UDPDatagram& datagram,
                                 const std::string& sourceIp,
                                 const std::string& destinationIp);
    static ByteBuffer pseudoHeader(const std::string& sourceIp,
                                   const std::string& destinationIp,
                                   std::uint16_t udpLength);
    static std::uint16_t onesComplementChecksum(const ByteBuffer& bytes);
};

} // namespace magi
