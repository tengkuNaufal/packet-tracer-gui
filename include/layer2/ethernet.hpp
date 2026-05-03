#pragma once

#include "core/packet.hpp"

#include <cstdint>
#include <string>

namespace magi {

inline constexpr std::uint16_t kEtherTypeIPv4 = 0x0800;
inline constexpr std::uint16_t kEtherTypeARP  = 0x0806;

class EthernetFrame : public Packet {
public:
    static constexpr int kNoVlan = -1;

    std::string destMac;
    std::string srcMac;
    std::uint16_t etherType = 0;
    int vlanId = kNoVlan;
    ByteBuffer payload;

    EthernetFrame() = default;
    EthernetFrame(std::string destMac,
                  std::string srcMac,
                  std::uint16_t etherType,
                  ByteBuffer payload,
                  int vlanId = kNoVlan);

    ByteBuffer toBytes() const override;
    void fromBytes(const ByteBuffer& rawBytes) override;
    std::string type() const override;

    bool isBroadcast() const;
};

} // namespace magi
