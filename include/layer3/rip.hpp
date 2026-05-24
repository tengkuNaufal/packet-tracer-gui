#pragma once

#include "core/packet.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace magi {

inline constexpr std::uint16_t kRIPPort = 520;
inline constexpr std::uint8_t kRIPVersion = 2;
inline constexpr std::uint32_t kRIPMaxMetric = 16;

enum class RIPCommand : std::uint8_t {
    Request = 1,
    Response = 2
};

struct RIPEntry {
    std::string destinationNetwork;
    int prefixLen = 0;
    std::string nextHop;
    std::uint32_t metric = 1;
};

struct RIPLearnedRoute {
    RIPEntry entry;
    std::string learnedFromIp;
    int learnedInterface = 0;
    int learnedVlanId = -1;
};

class RIPMessage : public Packet {
public:
    RIPCommand command = RIPCommand::Response;
    std::uint8_t version = kRIPVersion;
    std::vector<RIPEntry> entries;

    ByteBuffer toBytes() const override;
    void fromBytes(const ByteBuffer& rawBytes) override;
    std::string type() const override;

    static RIPMessage response(std::vector<RIPEntry> routes);
};

} // namespace magi
