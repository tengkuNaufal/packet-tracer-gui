#pragma once

#include "core/packet.hpp"

#include <cstdint>
#include <string>

namespace magi {

enum class ICMPType : std::uint8_t {
    EchoReply = 0,
    DestinationUnreachable = 3,
    EchoRequest = 8,
    TimeExceeded = 11
};

inline constexpr std::uint8_t kICMPCodeNetUnreachable = 0;
inline constexpr std::uint8_t kICMPCodeHostUnreachable = 1;
inline constexpr std::uint8_t kICMPCodeTtlExceeded = 0;

class ICMPMessage : public Packet {
public:
    ICMPType messageType = ICMPType::EchoRequest;
    std::uint8_t code = 0;
    std::uint16_t checksum = 0;
    std::uint16_t identifier = 0;
    std::uint16_t sequenceNumber = 0;
    ByteBuffer payload;

    ICMPMessage() = default;
    ICMPMessage(ICMPType messageType,
                std::uint8_t code,
                std::uint16_t identifier,
                std::uint16_t sequenceNumber,
                ByteBuffer payload);

    ByteBuffer toBytes() const override;
    void fromBytes(const ByteBuffer& rawBytes) override;
    std::string type() const override;

    bool isEchoRequest() const;
    bool isEchoReply() const;
    bool isError() const;
    bool hasValidChecksum() const;
    void recomputeChecksum();

    static ICMPMessage echoRequest(std::uint16_t identifier,
                                   std::uint16_t sequenceNumber,
                                   ByteBuffer payload);
    static ICMPMessage echoReply(const ICMPMessage& request);
    static ICMPMessage timeExceeded(const ByteBuffer& originalIpHeaderAndPayload);
    static ICMPMessage destinationUnreachable(const ByteBuffer& originalIpHeaderAndPayload,
                                              std::uint8_t code = kICMPCodeHostUnreachable);
    static std::uint16_t computeChecksum(const ByteBuffer& messageBytes);
};

} // namespace magi
