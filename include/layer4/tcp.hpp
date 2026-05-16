#pragma once

#include "core/packet.hpp"

#include <cstddef>
#include <cstdint>
#include <string>

namespace magi {

inline constexpr std::size_t kTCPMinHeaderBytes = 20;
inline constexpr std::uint8_t kTCPDefaultDataOffset = 5;
inline constexpr std::uint8_t kTCPProtocolNumber = 6;

inline constexpr std::uint8_t kTCPFlagFIN = 0x01;
inline constexpr std::uint8_t kTCPFlagSYN = 0x02;
inline constexpr std::uint8_t kTCPFlagRST = 0x04;
inline constexpr std::uint8_t kTCPFlagPSH = 0x08;
inline constexpr std::uint8_t kTCPFlagACK = 0x10;
inline constexpr std::uint8_t kTCPFlagURG = 0x20;

class TCPSegment : public Packet {
public:
    std::uint16_t sourcePort = 0;
    std::uint16_t destinationPort = 0;
    std::uint32_t sequenceNumber = 0;
    std::uint32_t acknowledgementNumber = 0;
    std::uint8_t dataOffset = kTCPDefaultDataOffset;
    std::uint8_t flags = 0;
    std::uint16_t windowSize = 0;
    std::uint16_t checksum = 0;
    std::uint16_t urgentPointer = 0;
    ByteBuffer payload;

    TCPSegment() = default;
    TCPSegment(std::uint16_t sourcePort,
               std::uint16_t destinationPort,
               std::uint32_t sequenceNumber,
               std::uint32_t acknowledgementNumber,
               std::uint8_t flags,
               ByteBuffer payload = {});

    ByteBuffer toBytes() const override;
    void fromBytes(const ByteBuffer& rawBytes) override;
    std::string type() const override;

    std::size_t headerLengthBytes() const;
    std::size_t segmentLengthBytes() const;
    std::uint32_t sequenceSpaceLength() const;

    void setFlag(std::uint8_t flag);
    void clearFlag(std::uint8_t flag);
    bool hasFlag(std::uint8_t flag) const;

    void recomputeChecksum(const std::string& sourceIp,
                           const std::string& destinationIp);
    bool hasValidChecksum(const std::string& sourceIp,
                          const std::string& destinationIp) const;

    static std::uint16_t computeChecksum(const TCPSegment& segment,
                                         const std::string& sourceIp,
                                         const std::string& destinationIp);
    static bool validateChecksum(const TCPSegment& segment,
                                 const std::string& sourceIp,
                                 const std::string& destinationIp);
    static ByteBuffer pseudoHeader(const std::string& sourceIp,
                                   const std::string& destinationIp,
                                   std::uint16_t tcpLength);
    static std::uint16_t onesComplementChecksum(const ByteBuffer& bytes);
};

} // namespace magi
