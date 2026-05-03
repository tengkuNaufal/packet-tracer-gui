#pragma once

#include "core/node.hpp"

#include <iosfwd>
#include <string>
#include <unordered_map>

namespace magi {

enum class SwitchPortMode {
    Access,
    Trunk
};

struct SwitchPortConfig {
    int port = 0;
    SwitchPortMode mode = SwitchPortMode::Access;
    int vlanId = 1;
};

struct MacTableEntry {
    std::string macAddress;
    int port = 0;
    int vlanId = 1;
};

class Switch : public Node {
public:
    Switch(std::string name, int numPorts = 24);

    int numPorts() const;

    void setAccessPort(int port, int vlanId);
    void setTrunkPort(int port);
    SwitchPortConfig portConfig(int port) const;

    void learnMac(const std::string& macAddress, int port, int vlanId);
    bool lookupMac(const std::string& macAddress, int vlanId, MacTableEntry& entry) const;
    void printMacTable(std::ostream& out) const;
    void clearMacTable();
    void printVlanConfig(std::ostream& out) const;
    void printInterfaces(std::ostream& out) const;

    void handleReceive(Interface* sourceInterface, const ByteBuffer& rawBytes) override;

private:
    void validatePort(int port) const;
    std::string macTableKey(const std::string& macAddress, int vlanId) const;

    int numPorts_;
    std::unordered_map<int, SwitchPortConfig> portConfigs_;
    std::unordered_map<std::string, MacTableEntry> macTable_;
};

} // namespace magi
