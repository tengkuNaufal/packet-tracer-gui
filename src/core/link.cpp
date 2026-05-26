#include "core/link.hpp"

#include "core/interface.hpp"
#include "layer3/ip_fragment.hpp"
#include "layer3/ipv4.hpp"

#include <chrono>
#include <iostream>
#include <stdexcept>
#include <thread>

namespace magi {

Link::Link(Interface* interfaceA, Interface* interfaceB, int delayMs, std::size_t mtu)
    : interfaceA_(interfaceA), interfaceB_(interfaceB), delayMs_(delayMs), mtu_(mtu) {
    if (interfaceA_ == nullptr || interfaceB_ == nullptr) {
        throw std::invalid_argument("Link endpoints cannot be null");
    }

    if (interfaceA_ == interfaceB_) {
        throw std::invalid_argument("Link endpoints must be different interfaces");
    }

    if (delayMs_ < 0) {
        throw std::invalid_argument("Link delay cannot be negative");
    }

    if (interfaceA_->isConnected() || interfaceB_->isConnected()) {
        throw std::invalid_argument("Link endpoints must be disconnected first");
    }

    interfaceA_->attachLink(this);
    interfaceB_->attachLink(this);
}

Interface* Link::interfaceA() const {
    return interfaceA_;
}

Interface* Link::interfaceB() const {
    return interfaceB_;
}

int Link::delayMs() const {
    return delayMs_;
}

void Link::setDelayMs(int delayMs) {
    if (delayMs < 0) {
        throw std::invalid_argument("Link delay cannot be negative");
    }
    delayMs_ = delayMs;
}

std::size_t Link::mtu() const {
    return mtu_;
}

void Link::setMtu(std::size_t mtu) {
    if (mtu < 68) {
        throw std::invalid_argument("Minimum MTU is 68 bytes (RFC 791)");
    }
    mtu_ = mtu;
}

bool Link::connects(const Interface* interfaceA, const Interface* interfaceB) const {
    return (interfaceA == interfaceA_ && interfaceB == interfaceB_) ||
           (interfaceA == interfaceB_ && interfaceB == interfaceA_);
}

Interface* Link::oppositeOf(const Interface* sender) const {
    if (sender == interfaceA_) {
        return interfaceB_;
    }

    if (sender == interfaceB_) {
        return interfaceA_;
    }

    throw std::invalid_argument("Sender interface is not connected to this link");
}

void Link::transmit(const Interface* sender, const ByteBuffer& rawBytes) {
    Interface* receiver = oppositeOf(sender);

    if (receiver == nullptr) {
        throw std::invalid_argument("Cannot transmit on a disconnected link");
    }

    if (delayMs_ > 0) {
        std::this_thread::sleep_for(std::chrono::milliseconds(delayMs_));
    }

    constexpr std::size_t kEthHdr = 14;
    bool isIPv4 = rawBytes.size() >= kEthHdr + 20 && rawBytes[12] == 0x08 && rawBytes[13] == 0x00;

    if (isIPv4 && mtu_ > 0 && (rawBytes.size() - kEthHdr) > mtu_) {
        ByteBuffer ipRaw(rawBytes.begin() + kEthHdr, rawBytes.end());
        IPv4Packet ipPkt;
        try {
            ipPkt.fromBytes(ipRaw);
        } catch (...) {
            receiver->receive(rawBytes);
            return;
        }
        std::vector<IPv4Packet> frags;
        try {
            frags = IPFragmenter::fragment(ipPkt, mtu_);
        } catch (const std::runtime_error& e) {
            std::cout << "[Link] Fragmentation failed: " << e.what() << "\n";
            receiver->receive(rawBytes);
            return;
        }
        ByteBuffer ethHdr(rawBytes.begin(), rawBytes.begin() + kEthHdr);
        for (const IPv4Packet& frag : frags) {
            ByteBuffer fragBytes = frag.toBytes();
            ByteBuffer frame;
            frame.reserve(ethHdr.size() + fragBytes.size());
            frame.insert(frame.end(), ethHdr.begin(), ethHdr.end());
            frame.insert(frame.end(), fragBytes.begin(), fragBytes.end());
            receiver->receive(frame);
        }
        return;
    }

    receiver->receive(rawBytes);
}

void Link::disconnect() {
    if (interfaceA_ != nullptr && interfaceA_->link() == this) {
        interfaceA_->detachLink();
    }

    if (interfaceB_ != nullptr && interfaceB_->link() == this) {
        interfaceB_->detachLink();
    }

    interfaceA_ = nullptr;
    interfaceB_ = nullptr;
}

} // namespace magi
