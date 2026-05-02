#pragma once

#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

namespace magi {

using ByteBuffer = std::vector<std::uint8_t>;

class Packet {
protected:
    static void pushUint16Be(ByteBuffer& buf, uint16_t val);
    static void pushUint32Be(ByteBuffer& buf, uint32_t val);
    static uint16_t readUint16Be(const ByteBuffer& buf, size_t offset);
    static uint32_t readUint32Be(const ByteBuffer& buf, size_t offset);

public:
    virtual ~Packet() = default;

    virtual ByteBuffer toBytes() const = 0;
    virtual void fromBytes(const ByteBuffer& rawBytes) = 0;
    virtual std::string type() const = 0;
};

} 
