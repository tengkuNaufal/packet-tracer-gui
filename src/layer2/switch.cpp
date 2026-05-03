#include "layer2/switch.hpp"

#include "core/interface.hpp"
#include "layer2/ethernet.hpp"

#include <algorithm>
#include <cctype>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <utility>
#include <vector>

namespace magi {

namespace {

std::string normalizeMac(std::string mac) {
    std::transform(mac.begin(), mac.end(), mac.begin(),
        [](unsigned char c) {
            return static_cast<char>(std::tolower(c));
        });
    return mac;
}

bool isBroadcastMac(const std::string& mac) {
    return normalizeMac(mac) == "ff:ff:ff:ff:ff:ff";
}

void validateVlanId(int vlanId) {
    if (vlanId < 1 || vlanId > 4094) {
        throw std::invalid_argument("VLAN ID must be in range 1..4094");
    }
}

std::string portListToString(const std::vector<int>& ports) {
    if (ports.empty()) return "-";

    std::ostringstream oss;
    for (std::size_t i = 0; i < ports.size(); ++i) {
        if (i > 0) oss << ", ";
        oss << ports[i];
    }
    return oss.str();
}

} // namespace

Switch::Switch(std::string name, int numPorts)
    : Node(std::move(name), NodeType::Switch),
      numPorts_(numPorts) {
    if (numPorts_ <= 0) {
        throw std::invalid_argument("Switch must have at least one port");
    }

    for (int port = 1; port <= numPorts_; ++port) {
        addInterface(port);
        portConfigs_[port] = SwitchPortConfig{
            port,
            SwitchPortMode::Access,
            1
        };
    }
}

int Switch::numPorts() const {
    return numPorts_;
}

void Switch::validatePort(int port) const {
    if (port < 1 || port > numPorts_) {
        throw std::out_of_range(
            "Switch port out of range: " + std::to_string(port));
    }
}

void Switch::setAccessPort(int port, int vlanId) {
    validatePort(port);
    validateVlanId(vlanId);

    portConfigs_[port] = SwitchPortConfig{
        port,
        SwitchPortMode::Access,
        vlanId
    };
}

void Switch::setTrunkPort(int port) {
    validatePort(port);

    portConfigs_[port] = SwitchPortConfig{
        port,
        SwitchPortMode::Trunk,
        0
    };
}

SwitchPortConfig Switch::portConfig(int port) const {
    validatePort(port);

    auto found = portConfigs_.find(port);
    if (found != portConfigs_.end()) {
        return found->second;
    }

    return SwitchPortConfig{
        port,
        SwitchPortMode::Access,
        1
    };
}

std::string Switch::macTableKey(const std::string& macAddress, int vlanId) const {
    return normalizeMac(macAddress) + "@" + std::to_string(vlanId);
}

void Switch::learnMac(const std::string& macAddress, int port, int vlanId) {
    validatePort(port);
    validateVlanId(vlanId);

    std::string normalizedMac = normalizeMac(macAddress);
    if (normalizedMac.empty() || isBroadcastMac(normalizedMac)) {
        return;
    }

    MacTableEntry entry;
    entry.macAddress = normalizedMac;
    entry.port = port;
    entry.vlanId = vlanId;

    macTable_[macTableKey(normalizedMac, vlanId)] = std::move(entry);
}

bool Switch::lookupMac(const std::string& macAddress, int vlanId, MacTableEntry& entry) const {
    if (vlanId < 1 || vlanId > 4094 || isBroadcastMac(macAddress)) {
        return false;
    }

    auto found = macTable_.find(macTableKey(macAddress, vlanId));
    if (found == macTable_.end()) {
        return false;
    }

    entry = found->second;
    return true;
}

void Switch::printMacTable(std::ostream& out) const {
    out << "[" << name() << "] MAC Address Table\n";

    if (macTable_.empty()) {
        out << "  <empty>\n";
        return;
    }

    std::vector<MacTableEntry> entries;
    entries.reserve(macTable_.size());

    for (const auto& item : macTable_) {
        entries.push_back(item.second);
    }

    std::sort(entries.begin(), entries.end(),
        [](const MacTableEntry& a, const MacTableEntry& b) {
            if (a.vlanId != b.vlanId) return a.vlanId < b.vlanId;
            if (a.port != b.port) return a.port < b.port;
            return a.macAddress < b.macAddress;
        });

    out << "  " << std::left
        << std::setw(20) << "MAC"
        << std::setw(8) << "VLAN"
        << "PORT\n";

    for (const auto& entry : entries) {
        out << "  " << std::left
            << std::setw(20) << entry.macAddress
            << std::setw(8) << entry.vlanId
            << entry.port << '\n';
    }
}

void Switch::handleReceive(Interface* sourceInterface, const ByteBuffer& rawBytes) {
    if (sourceInterface == nullptr) {
        std::cout << "[" << name() << "] Drop frame: source interface null\n";
        return;
    }

    int ingressPort = sourceInterface->portNumber();

    try {
        validatePort(ingressPort);
    } catch (const std::exception& e) {
        std::cout << "[" << name() << "] Drop frame: " << e.what() << "\n";
        return;
    }

    EthernetFrame frame;
    try {
        frame.fromBytes(rawBytes);
    } catch (const std::exception& e) {
        std::cout << "[" << name() << "] Drop malformed Ethernet frame on port "
                  << ingressPort << ": " << e.what() << "\n";
        return;
    }

    SwitchPortConfig ingressConfig = portConfig(ingressPort);
    int vlanId = EthernetFrame::kNoVlan;

    if (ingressConfig.mode == SwitchPortMode::Access) {
        if (frame.vlanId != EthernetFrame::kNoVlan) {
            std::cout << "[" << name() << "] Drop tagged frame on access port "
                      << ingressPort << "\n";
            return;
        }

        vlanId = ingressConfig.vlanId;
    } else {
        if (frame.vlanId == EthernetFrame::kNoVlan) {
            std::cout << "[" << name() << "] Drop untagged frame on trunk port "
                      << ingressPort << "\n";
            return;
        }

        vlanId = frame.vlanId;

        if (vlanId < 1 || vlanId > 4094) {
            std::cout << "[" << name() << "] Drop frame with invalid VLAN "
                      << vlanId << " on trunk port " << ingressPort << "\n";
            return;
        }
    }

    learnMac(frame.srcMac, ingressPort, vlanId);

    auto canEgress = [&](int port) {
        if (port == ingressPort) return false;

        Interface* iface = getInterface(port);
        if (iface == nullptr || !iface->isConnected()) return false;

        SwitchPortConfig cfg = portConfig(port);
        if (cfg.mode == SwitchPortMode::Trunk) return true;

        return cfg.vlanId == vlanId;
    };

    auto sendToPort = [&](int egressPort) {
        Interface* iface = getInterface(egressPort);
        if (iface == nullptr || !iface->isConnected()) return false;

        SwitchPortConfig egressConfig = portConfig(egressPort);
        EthernetFrame outgoing = frame;

        if (egressConfig.mode == SwitchPortMode::Access) {
            if (egressConfig.vlanId != vlanId) return false;
            outgoing.vlanId = EthernetFrame::kNoVlan;
        } else {
            outgoing.vlanId = vlanId;
        }

        iface->send(outgoing.toBytes());
        return true;
    };

    MacTableEntry destination;
    bool knownDestination = lookupMac(frame.destMac, vlanId, destination);

    if (!frame.isBroadcast() && knownDestination) {
        if (destination.port == ingressPort) {
            std::cout << "[" << name() << "] Filter frame for "
                      << normalizeMac(frame.destMac)
                      << " on VLAN " << vlanId
                      << " because destination is on ingress port "
                      << ingressPort << "\n";
            return;
        }

        if (!canEgress(destination.port)) {
            std::cout << "[" << name() << "] Drop frame for "
                      << normalizeMac(frame.destMac)
                      << " on VLAN " << vlanId
                      << ": learned port is not eligible\n";
            return;
        }

        sendToPort(destination.port);

        std::cout << "[" << name() << "] Forwarding frame VLAN "
                  << vlanId << " from port " << ingressPort
                  << " to port " << destination.port << "\n";
        return;
    }

    std::vector<int> floodedPorts;

    for (int port = 1; port <= numPorts_; ++port) {
        if (!canEgress(port)) continue;

        if (sendToPort(port)) {
            floodedPorts.push_back(port);
        }
    }

    std::cout << "[" << name() << "] Flooding frame VLAN "
              << vlanId << " from port " << ingressPort
              << " to port(s) " << portListToString(floodedPorts) << "\n";
}

} // namespace magi
