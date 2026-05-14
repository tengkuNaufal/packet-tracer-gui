#include "layer4/receive_buffer.hpp"

namespace magi {

ReceiveBuffer::ReceiveBuffer(std::uint32_t nextExpectedSeq)
    : nextExpectedSequence_(nextExpectedSeq) {}

std::uint32_t ReceiveBuffer::nextExpectedSequence() const {
    return nextExpectedSequence_;
}

void ReceiveBuffer::setNextExpectedSequence(std::uint32_t seq) {
    nextExpectedSequence_ = seq;
}

bool ReceiveBuffer::insert(std::uint32_t sequenceNumber, ByteBuffer payload) {
    if (sequenceNumber < nextExpectedSequence_) {
        return false;
    }

    if (outOfOrderSegments_.count(sequenceNumber) > 0) {
        return false;
    }

    outOfOrderSegments_[sequenceNumber] = std::move(payload);
    return true;
}

ByteBuffer ReceiveBuffer::readContiguous() {
    ByteBuffer result;

    auto it = outOfOrderSegments_.begin();
    while (it != outOfOrderSegments_.end()) {
        if (it->first != nextExpectedSequence_) {
            break; 
        }

        result.insert(result.end(), it->second.begin(), it->second.end());

        nextExpectedSequence_ += static_cast<std::uint32_t>(it->second.size());

        it = outOfOrderSegments_.erase(it);
    }

    return result;
}

ByteBuffer ReceiveBuffer::peekContiguous() const {
    ByteBuffer result;
    std::uint32_t expectedSeq = nextExpectedSequence_;

    for (const auto& [seq, payload] : outOfOrderSegments_) {
        if (seq != expectedSeq) break;
        result.insert(result.end(), payload.begin(), payload.end());
        expectedSeq += static_cast<std::uint32_t>(payload.size());
    }

    return result;
}

bool ReceiveBuffer::hasContiguousData() const {
    if (outOfOrderSegments_.empty()) return false;
    return outOfOrderSegments_.begin()->first == nextExpectedSequence_;
}

bool ReceiveBuffer::empty() const {
    return outOfOrderSegments_.empty();
}

std::size_t ReceiveBuffer::pendingSegmentCount() const {
    return outOfOrderSegments_.size();
}

std::size_t ReceiveBuffer::bufferedByteCount() const {
    std::size_t total = 0;
    for (const auto& [seq, payload] : outOfOrderSegments_) {
        total += payload.size();
    }
    return total;
}

void ReceiveBuffer::clear() {
    outOfOrderSegments_.clear();
    nextExpectedSequence_ = 0;
}

} // namespace magi