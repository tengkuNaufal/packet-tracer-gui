#pragma once

#include "core/packet.hpp"

#include <cstddef>
#include <cstdint>
#include <map>

namespace magi {

struct ReceiveBufferSegment {
    std::uint32_t sequenceNumber = 0;
    ByteBuffer payload;
};

class ReceiveBuffer {
public:
    explicit ReceiveBuffer(std::uint32_t nextExpectedSequence = 0);

    std::uint32_t nextExpectedSequence() const;
    void setNextExpectedSequence(std::uint32_t sequenceNumber);

    bool insert(std::uint32_t sequenceNumber, ByteBuffer payload);
    ByteBuffer readContiguous();
    ByteBuffer peekContiguous() const;

    bool hasContiguousData() const;
    bool empty() const;
    std::size_t pendingSegmentCount() const;
    std::size_t bufferedByteCount() const;
    void clear();

private:
    std::uint32_t nextExpectedSequence_ = 0;
    std::map<std::uint32_t, ByteBuffer> outOfOrderSegments_;
};

} // namespace magi
