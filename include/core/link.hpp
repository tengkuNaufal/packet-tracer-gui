#pragma once

#include "core/packet.hpp"

namespace magi {

class Interface;

class Link {
public:
    Link(Interface* interfaceA, Interface* interfaceB, int delayMs = 0);

    Interface* interfaceA() const;
    Interface* interfaceB() const;
    int delayMs() const;

    bool connects(const Interface* interfaceA, const Interface* interfaceB) const;
    Interface* oppositeOf(const Interface* sender) const;
    void transmit(const Interface* sender, const ByteBuffer& rawBytes);
    void disconnect();

private:
    Interface* interfaceA_;
    Interface* interfaceB_;
    int delayMs_;
};

} // namespace magi
