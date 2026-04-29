#pragma once

#include <memory>
#include <string>
#include <unordered_map>

#include "core/packet.hpp"

namespace magi {

class Interface;

enum class NodeType {
    Host,
    Switch,
    Router
};

class Node {
public:
    Node(std::string name, NodeType type);

    const std::string& name() const;
    NodeType type() const;

    Interface* addInterface(int portNumber);
    Interface* getInterface(int portNumber) const;
    bool removeInterface(int portNumber);

    void handleReceive(Interface* sourceInterface, const ByteBuffer& rawBytes);

private:
    std::string name_;
    NodeType type_;
    std::unordered_map<int, std::shared_ptr<Interface>> interfaces_;
};

} // namespace magi
