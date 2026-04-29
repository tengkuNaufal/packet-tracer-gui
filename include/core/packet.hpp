#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace magi {

using ByteBuffer = std::vector<std::uint8_t>;

class Packet {
public:
    virtual ~Packet() = default;

    virtual ByteBuffer toBytes() const = 0;
    virtual void fromBytes(const ByteBuffer& rawBytes) = 0;
    virtual std::string type() const = 0;
};

} // namespace magi
