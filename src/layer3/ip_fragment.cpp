#include "layer3/ip_fragment.hpp"

#include <iostream>
#include <stdexcept>

namespace magi {

std::vector<IPv4Packet> IPFragmenter::fragment(const IPv4Packet& packet, std::size_t mtu) {
    const std::size_t headerSize = packet.headerLengthBytes();

    if (packet.flags & kIPFlagDF) {
        throw std::runtime_error(
            "IPFragmenter: paket dengan DF bit tidak bisa difragmentasi");
    }

    if (headerSize + packet.payload.size() <= mtu) {
        return {packet};
    }

    std::size_t maxPayloadPerFragment = ((mtu - headerSize) / 8) * 8;
    if (maxPayloadPerFragment == 0) {
        throw std::runtime_error(
            "IPFragmenter: MTU terlalu kecil untuk fragmentasi (min " +
            std::to_string(headerSize + 8) + " byte)");
    }

    std::uint16_t id = packet.identification;
    if (id == 0) {
        std::uint32_t src = IPv4Packet::ipToUint32(packet.sourceIp);
        std::uint32_t dst = IPv4Packet::ipToUint32(packet.destinationIp);
        id = static_cast<std::uint16_t>((src ^ dst ^ 0xABCD) & 0xFFFF);
        if (id == 0) id = 0x1234;
    }

    std::cout << "[IP] Fragmentasi " << packet.sourceIp
              << " -> " << packet.destinationIp
              << " id=" << id
              << " total=" << (headerSize + packet.payload.size()) << "B"
              << " mtu=" << mtu << "B\n";

    std::vector<IPv4Packet> fragments;
    const ByteBuffer& payload = packet.payload;
    std::size_t offset = 0;

    while (offset < payload.size()) {
        std::size_t chunkSize = std::min(maxPayloadPerFragment,
                                         payload.size() - offset);
        bool isLast = (offset + chunkSize >= payload.size());

        IPv4Packet frag;
        frag.version        = packet.version;
        frag.ihl            = packet.ihl;
        frag.tos            = packet.tos;
        frag.identification = id;
        frag.ttl            = packet.ttl;
        frag.protocol       = packet.protocol;
        frag.sourceIp       = packet.sourceIp;
        frag.destinationIp  = packet.destinationIp;
        frag.fragmentOffset = static_cast<std::uint16_t>(offset / 8);
        frag.flags          = isLast ? 0 : kIPFlagMF;
        frag.payload.assign(payload.begin() + offset,
                            payload.begin() + offset + chunkSize);
        frag.totalLength = static_cast<std::uint16_t>(
            frag.headerLengthBytes() + frag.payload.size());
        frag.recomputeChecksum();

        std::cout << "[IP] Fragment " << (fragments.size() + 1)
                  << ": offset=" << frag.fragmentOffset
                  << " (" << (frag.fragmentOffset * 8) << "B)"
                  << " size=" << chunkSize << "B"
                  << " MF=" << (frag.flags & kIPFlagMF ? 1 : 0) << "\n";

        fragments.push_back(std::move(frag));
        offset += chunkSize;
    }

    return fragments;
}

std::string IPReassembler::makeKey(const IPv4Packet& frag) {
    return frag.sourceIp + ":" + std::to_string(frag.identification);
}

std::optional<IPv4Packet> IPReassembler::insert(const IPv4Packet& frag) {
    std::string key = makeKey(frag);
    auto& group = buffer_[key];

    if (frag.fragmentOffset == 0) {
        group.headerTemplate = frag;
    }

    std::uint16_t byteOffset = static_cast<std::uint16_t>(
        frag.fragmentOffset * 8);
    group.fragments[byteOffset] = frag.payload;

    bool isMF = (frag.flags & kIPFlagMF) != 0;
    if (!isMF) {
        group.lastFragmentSeen  = true;
        group.totalPayloadSize  = byteOffset + frag.payload.size();
    }

    std::cout << "[IP] Reassembly " << frag.sourceIp
              << " -> " << frag.destinationIp
              << " id=" << frag.identification
              << " offset=" << frag.fragmentOffset
              << " MF=" << (isMF ? 1 : 0)
              << " collected=" << group.fragments.size() << " frag(s)\n";

    if (!group.lastFragmentSeen) return std::nullopt;

    std::size_t collected = 0;
    for (const auto& [off, pl] : group.fragments) {
        collected += pl.size();
    }
    if (collected < group.totalPayloadSize) return std::nullopt;

    ByteBuffer reassembled(group.totalPayloadSize, 0);
    for (const auto& [off, pl] : group.fragments) {
        std::copy(pl.begin(), pl.end(), reassembled.begin() + off);
    }

    IPv4Packet complete       = group.headerTemplate;
    complete.flags            = 0;
    complete.fragmentOffset   = 0;
    complete.payload          = std::move(reassembled);
    complete.totalLength      = static_cast<std::uint16_t>(complete.headerLengthBytes() + complete.payload.size());
    complete.recomputeChecksum();

    std::cout << "[IP] Reassembly selesai: " << frag.sourceIp
              << " -> " << frag.destinationIp
              << " id=" << frag.identification
              << " total=" << complete.payload.size() << "B\n";

    buffer_.erase(key);
    return complete;
}

void IPReassembler::clear() {
    buffer_.clear();
}

} // namespace magi