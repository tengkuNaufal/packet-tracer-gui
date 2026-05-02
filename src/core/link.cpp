#include "core/link.hpp"

#include "core/interface.hpp"

#include <chrono>
#include <stdexcept>
#include <thread>

namespace magi {

Link::Link(Interface* interfaceA, Interface* interfaceB, int delayMs)
    : interfaceA_(interfaceA),
      interfaceB_(interfaceB),
      delayMs_(delayMs) {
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
