#pragma once

#include <string>

#include "core/packet.hpp"

namespace magi {

class Link;
class Node;

class Interface {
public:
    Interface(Node* node, int portNumber, std::string macAddress = generateMacAddress());

    Node* node() const;
    int portNumber() const;
    const std::string& macAddress() const;
    Link* link() const;

    bool isConnected() const;
    void attachLink(Link* link);
    void detachLink();

    void send(const ByteBuffer& rawBytes);
    void receive(const ByteBuffer& rawBytes);

    static std::string generateMacAddress();

private:
    Node* node_;
    int portNumber_;
    std::string macAddress_;
    Link* link_;
};

} // namespace magi
