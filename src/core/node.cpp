#include "core/node.hpp"

#include "core/interface.hpp"
#include "core/link.hpp"

#include <iostream>
#include <stdexcept>
#include <utility>

namespace magi {
    
Node::Node(std::string name, NodeType type) 
    : name_(std::move(name)), 
      type_(type) {
    if (name_.empty()) {
        throw std::invalid_argument("Node name cannot be empty");
    }
}

const std::string& Node::name() const {
    return name_;
}

NodeType Node::type() const {
    return type_;
}

Interface* Node::addInterface(int portNumber) {
    if (portNumber <= 0) {
        throw std::invalid_argument("Port number must be positive");
    }

    auto existing = interfaces_.find(portNumber);
    if (existing != interfaces_.end()) {
        return existing->second.get();
    }

    auto interface = std::make_shared<Interface>(this, portNumber);
    Interface* rawInterface = interface.get();
    
    interfaces_.emplace(portNumber, std::move(interface));
    return rawInterface;
}

Interface* Node::getInterface(int portNumber) const {
    auto found = interfaces_.find(portNumber);

    if (found == interfaces_.end()) {
        return nullptr;
    }

    return found->second.get();
}
    
bool Node::removeInterface(int portNumber) {
    auto found = interfaces_.find(portNumber);

    if (found == interfaces_.end()) {
        return false;
    }

    if (found->second->link() != nullptr) {
        found->second->link()->disconnect();
    }

    interfaces_.erase(found);
    return true;
}

void Node::handleReceive(Interface* sourceInterface, const ByteBuffer& rawBytes) {
    std::cout << "[" << name_ << "] received " << rawBytes.size() << " bytes";

    if (sourceInterface != nullptr) {
        std::cout << " on port " << sourceInterface->portNumber();
    }

    std::cout << "\n";
}

} // namespace magi