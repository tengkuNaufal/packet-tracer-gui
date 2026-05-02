#pragma once

#include "core/packet.hpp"

#include <cstdint>
#include <string>

namespace magi {

inline constexpr const char* kBroadcastMac = "ff:ff:ff:ff:ff:ff";
inline constexpr std::uint16_t kARPHardwareTypeEthernet = 1;
inline constexpr std::uint16_t kARPProtocolTypeIPv4 = 0x0800;

enum class ARPOperation : std::uint16_t {
    Request = 1,
    Reply = 2
};

class ARPPacket : public Packet {
public:
    ARPOperation operation = ARPOperation::Request;
    std::string senderMac;
    std::string senderIp;
    std::string targetMac;
    std::string targetIp;

    ARPPacket() = default;
    ARPPacket(ARPOperation operation,
              std::string senderMac,
              std::string senderIp,
              std::string targetMac,
              std::string targetIp);

    ByteBuffer toBytes() const override;
    void fromBytes(const ByteBuffer& rawBytes) override;
    std::string type() const override;

    bool isRequest() const;
    bool isReply() const;
};

} // namespace magi
