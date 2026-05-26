#pragma once

#include "core/packet.hpp"

#include <cstddef>

namespace magi {

class Interface;

class Link {
public:
    Link(Interface* interfaceA, Interface* interfaceB, int delayMs = 0, std::size_t mtu = 1500);

    Interface* interfaceA() const;
    Interface* interfaceB() const;
    int delayMs() const;
    void setDelayMs(int delayMs);
    std::size_t mtu() const;
    void setMtu(std::size_t mtu);

    bool connects(const Interface* interfaceA, const Interface* interfaceB) const;
    Interface* oppositeOf(const Interface* sender) const;
    void transmit(const Interface* sender, const ByteBuffer& rawBytes);
    void disconnect();

private:
    Interface* interfaceA_;
    Interface* interfaceB_;
    int delayMs_;
    std::size_t mtu_;
};

} // namespace magi