#include "core/interface.hpp"

#include "core/link.hpp"
#include "core/node.hpp"

#include <iomanip>
#include <iostream>
#include <random>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace magi {

Interface::Interface(Node* node, int portNumber, std::string macAddress)
    : node_(node),
      portNumber_(portNumber),
      macAddress_(std::move(macAddress)),
      link_(nullptr) {
    if (node_ == nullptr) {
        throw std::invalid_argument("Interface node cannot be null");
    }

    if (portNumber_ <= 0) {
        throw std::invalid_argument("Interface port number must be positive");
    }

    if (macAddress_.empty()) {
        throw std::invalid_argument("Interface MAC address cannot be empty");
    }
}

Node* Interface::node() const {
    return node_;
}

int Interface::portNumber() const {
    return portNumber_;
}

const std::string& Interface::macAddress() const {
    return macAddress_;
}

Link* Interface::link() const {
    return link_;
}

bool Interface::isConnected() const {
    return link_ != nullptr;
}

void Interface::attachLink(Link* link) {
    if (link == nullptr) {
        throw std::invalid_argument("Cannot attach a null link to interface");
    }

    link_ = link;
}

void Interface::detachLink() {
    link_ = nullptr;
}

void Interface::send(const ByteBuffer& rawBytes) {
    if (link_ == nullptr) {
        std::cout << "[" << node_->name() << ":"
                  << portNumber_ << "] drop "
                  << rawBytes.size()
                  << " bytes: interface is not connected\n";
        return;
    }

    link_->transmit(this, rawBytes);
}

void Interface::receive(const ByteBuffer& rawBytes) {
    node_->handleReceive(this, rawBytes);
}

std::string Interface::generateMacAddress() {
    static std::random_device randomDevice;
    static std::mt19937 generator(randomDevice());
    static std::uniform_int_distribution<int> byteDistribution(0, 255);

    std::ostringstream mac;
    mac << std::hex << std::setfill('0') << std::nouppercase;
    mac << "02";

    for (int i = 0; i < 5; ++i) {
        mac << ':' << std::setw(2) << byteDistribution(generator);
    }

    return mac.str();
}

} // namespace magi
