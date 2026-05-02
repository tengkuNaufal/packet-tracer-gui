#include "core/packet.hpp"
 
namespace magi {
 
void Packet::pushUint16Be(ByteBuffer& buf, uint16_t val) {
    buf.push_back(static_cast<uint8_t>((val >> 8) & 0xFF));
    buf.push_back(static_cast<uint8_t>( val       & 0xFF));
}
 
void Packet::pushUint32Be(ByteBuffer& buf, uint32_t val) {
    buf.push_back(static_cast<uint8_t>((val >> 24) & 0xFF));
    buf.push_back(static_cast<uint8_t>((val >> 16) & 0xFF));
    buf.push_back(static_cast<uint8_t>((val >>  8) & 0xFF));
    buf.push_back(static_cast<uint8_t>( val        & 0xFF));
}
 
uint16_t Packet::readUint16Be(const ByteBuffer& buf, size_t offset) {
    if (offset + 1 >= buf.size()) {
        throw std::invalid_argument(
            "Packet::readUint16Be — buffer terlalu pendek pada offset " +
            std::to_string(offset));
    }
    return (static_cast<uint16_t>(buf[offset])     << 8) |
            static_cast<uint16_t>(buf[offset + 1]);
}
 
uint32_t Packet::readUint32Be(const ByteBuffer& buf, size_t offset) {
    if (offset + 3 >= buf.size()) {
        throw std::invalid_argument(
            "Packet::readUint32Be — buffer terlalu pendek pada offset " +
            std::to_string(offset));
    }
    return (static_cast<uint32_t>(buf[offset])     << 24) |
           (static_cast<uint32_t>(buf[offset + 1]) << 16) |
           (static_cast<uint32_t>(buf[offset + 2]) <<  8) |
            static_cast<uint32_t>(buf[offset + 3]);
}
 
} // namespace magi