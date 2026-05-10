#include "cli.hpp"

#include "core/interface.hpp"
#include "core/link.hpp"
#include "core/node.hpp"
#include "core/topology.hpp"
#include "layer2/host.hpp"
#include "layer2/switch.hpp"

#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>

namespace magi {

namespace {

constexpr const char* kDefaultTopologyFile = "topology.json";
constexpr const char* kVersionString       = "Magi System CLI v0.2.0 (Milestone 2)";

std::vector<std::string> tokenize(const std::string& line) {
    std::vector<std::string> tokens;
    std::istringstream iss(line);
    std::string token;
    while (iss >> token) tokens.push_back(token);
    return tokens;
}

const char* nodeTypeName(NodeType t) {
    switch (t) {
        case NodeType::Host:   return "host";
        case NodeType::Switch: return "switch";
        case NodeType::Router: return "router";
    }
    return "unknown";
}

int parseIntegerArgument(const std::string& value, const std::string& argumentName) {
    std::size_t consumed = 0;
    try {
        int parsed = std::stoi(value, &consumed);
        if (consumed != value.size()) {
            throw std::invalid_argument("trailing characters");
        }
        return parsed;
    } catch (const std::invalid_argument&) {
        throw std::runtime_error("Invalid " + argumentName + ": '" + value +
                                 "' is not a valid integer");
    } catch (const std::out_of_range&) {
        throw std::runtime_error("Invalid " + argumentName + ": '" + value +
                                 "' is outside the supported integer range");
    }
}

std::string joinTokens(const std::vector<std::string>& tokens, std::size_t from) {
    std::ostringstream oss;
    for (std::size_t i = from; i < tokens.size(); ++i) {
        if (i > from) oss << ' ';
        oss << tokens[i];
    }
    return oss.str();
}

const char* icmpObservationLabel(IcmpObservationType type) {
    switch (type) {
        case IcmpObservationType::EchoReply:
            return "Echo Reply";
        case IcmpObservationType::TimeExceeded:
            return "Time Exceeded";
        case IcmpObservationType::DestinationUnreachable:
            return "Destination Unreachable";
        case IcmpObservationType::None:
            break;
    }
    return "None";
}

} // namespace

CLI::CLI() : topology_(std::make_unique<Topology>()) {}
CLI::~CLI() = default;

void CLI::loadInitial(const std::string& filename) {
    try {
        topology_->load(filename);
        std::cout << "Loaded topology from " << filename << "\n";
    } catch (const std::exception& e) {
        std::cerr << "Failed to load " << filename << ": " << e.what() << "\n";
    }
}

int CLI::run() {
    std::cout << kVersionString << "\n";
    std::cout << "Type 'help' for commands. 'exit' or 'quit' to leave.\n";

    std::string line;
    while (true) {
        std::cout << "Magi> " << std::flush;
        if (!std::getline(std::cin, line)) {
            std::cout << '\n';
            return 0;
        }
        if (!handleCommand(line)) {
            return 0;
        }
    }
}

bool CLI::handleCommand(const std::string& line) {
    Tokens tokens = tokenize(line);
    if (tokens.empty()) return true;

    try {
        return dispatch(tokens);
    } catch (const std::exception& e) {
        std::cerr << "Error: " << e.what() << "\n";
        return true;
    }
}

bool CLI::dispatch(const Tokens& tokens) {
    const std::string& head = tokens[0];

    if (head == "exit" || head == "quit")  return false;
    if (head == "help" || head == "?")     { cmdHelp(tokens);     return true; }
    if (head == "create")                  { cmdCreate(tokens);   return true; }
    if (head == "link")                    { cmdLink(tokens);     return true; }
    if (head == "unlink")                  { cmdUnlink(tokens);   return true; }
    if (head == "topology")                { cmdTopology(tokens); return true; }
    if (head == "save")                    { cmdSave(tokens);     return true; }
    if (head == "load")                    { cmdLoad(tokens);     return true; }
    if (head == "show")                    { cmdShow(tokens);     return true; }
    if (head == "clear" || head == "cls")  { cmdClear();          return true; }
    if (head == "version")                 { cmdVersion();        return true; }

    if (topology_->hasNode(head)) {
        cmdDeviceAction(tokens);
        return true;
    }

    std::cout << "Unknown command: " << head << ". Type 'help' to see available commands.\n";
    return true;
}

void CLI::cmdHelp(const Tokens& tokens) {
    if (tokens.size() >= 2) {
        const std::string& topic = tokens[1];
        if (topic == "host") {
            std::cout <<
                "Host commands:\n"
                "  <host> ipconfig                          show IP, gateway, MAC\n"
                "  <host> ipconfig <ip/cidr> [gateway]      assign IP / gateway\n"
                "  <host> arp                               show ARP cache\n"
                "  <host> arp -d                            clear ARP cache\n"
                "  <host> arping <ip>                       send ARP request only\n"
                "  <host> ping <ip>                         send ICMP Echo Request\n"
                "  <host> traceroute <ip>                   trace route with increasing TTL\n"
                "  <host> show interface                    show host interface info\n";
            return;
        }
        if (topic == "switch") {
            std::cout <<
                "Switch commands:\n"
                "  <switch> mac                             show MAC address table\n"
                "  <switch> mac -d                          clear MAC address table\n"
                "  <switch> vlan <port> access <vlan_id>    set port mode access\n"
                "  <switch> vlan <port> trunk               set port mode trunk\n"
                "  <switch> show vlan                       show VLAN configuration\n"
                "  <switch> show mac | show mac-address-table   show MAC table\n"
                "  <switch> show interface[s]               show port states\n";
            return;
        }
        if (topic == "router") {
            std::cout <<
                "Router commands (full Layer 3 lands in Milestone 2):\n"
                "  <router> route                           show routing table\n"
                "  <router> show ip interface brief         summary of interface IPs\n"
                "  <router> arp                             (Milestone 2)\n";
            return;
        }
    }

    std::cout <<
        "Topology management:\n"
        "  create <host|switch|router> <name> [num_ports]\n"
        "  link   <dev1[:port]> <dev2[:port]> [delay_ms]\n"
        "  unlink <dev1[:port]> <dev2[:port]>\n"
        "  topology                                 list nodes and links\n"
        "  show <topology|hosts|switches|routers|links>\n"
        "  save  [filename]                         (default: topology.json)\n"
        "  load  [filename]                         (default: topology.json)\n"
        "  clear | cls                              clear screen\n"
        "  version                                  show simulator version\n"
        "  help [host|switch|router]                topic-specific help\n"
        "  exit | quit\n"
        "\n"
        "Layer 3 testing (Milestone 2):\n"
        "  <host> ping <ip>            send ICMP Echo Request\n"
        "  <host> traceroute <ip>      trace route hop-by-hop via ICMP TTL probes\n"
        "\n"
        "Layer 2 inspection:\n"
        "  <host> arping <ip>          send ARP request only\n"
        "  <host> arp [-d]             show or clear ARP cache\n"
        "  <host> ipconfig [<ip/cidr> [gateway]]    show or set IP\n"
        "  <switch> mac [-d]           show or clear MAC address table\n"
        "  <switch> vlan <port> access <id> | trunk\n"
        "  <switch> show vlan | interfaces\n";
}

void CLI::cmdCreate(const Tokens& tokens) {
    if (tokens.size() < 3) {
        std::cout << "Usage: create <host|switch|router> <name> [num_ports]\n";
        return;
    }
    const std::string& kind = tokens[1];
    const std::string& name = tokens[2];

    if (kind == "host") {
        topology_->createHost(name);
        std::cout << "Created host " << name << "\n";
    } else if (kind == "switch") {
        int numPorts = (tokens.size() >= 4)
            ? parseIntegerArgument(tokens[3], "num_ports")
            : 24;
        if (numPorts <= 0) {
            throw std::runtime_error("Invalid num_ports: must be a positive integer");
        }
        topology_->createSwitch(name, numPorts);
        std::cout << "Created switch " << name << " (" << numPorts << " ports)\n";
    } else if (kind == "router") {
        topology_->createRouter(name);
        std::cout << "Created router " << name << "\n";
    } else {
        std::cout << "Unknown device kind: " << kind
                  << ". Expected host | switch | router.\n";
    }
}

void CLI::cmdLink(const Tokens& tokens) {
    if (tokens.size() < 3) {
        std::cout << "Usage: link <device1[:port]> <device2[:port]> [delay_ms]\n";
        return;
    }
    int delay = (tokens.size() >= 4)
        ? parseIntegerArgument(tokens[3], "delay_ms")
        : 0;
    if (delay < 0) {
        throw std::runtime_error("Invalid delay_ms: must be zero or a positive integer");
    }
    Link* link = topology_->link(tokens[1], tokens[2], delay);
    Interface* a = link->interfaceA();
    Interface* b = link->interfaceB();
    std::cout << "Linked " << a->node()->name() << ":" << a->portNumber()
              << " <-> " << b->node()->name() << ":" << b->portNumber()
              << " (delay=" << delay << "ms)\n";
}

void CLI::cmdUnlink(const Tokens& tokens) {
    if (tokens.size() < 3) {
        std::cout << "Usage: unlink <device1[:port]> <device2[:port]>\n";
        return;
    }
    bool ok = topology_->unlink(tokens[1], tokens[2]);
    if (ok) {
        std::cout << "Unlinked " << tokens[1] << " <-> " << tokens[2] << "\n";
    } else {
        std::cout << "No matching link found between "
                  << tokens[1] << " and " << tokens[2] << "\n";
    }
}

void CLI::cmdTopology(const Tokens&) {
    topology_->print(std::cout);
}

void CLI::cmdSave(const Tokens& tokens) {
    std::string filename = (tokens.size() >= 2) ? tokens[1] : kDefaultTopologyFile;
    topology_->save(filename);
    std::cout << "Saved topology to " << filename << "\n";
}

void CLI::cmdLoad(const Tokens& tokens) {
    std::string filename = (tokens.size() >= 2) ? tokens[1] : kDefaultTopologyFile;
    topology_->load(filename);
    std::cout << "Loaded topology from " << filename << "\n";
}

void CLI::cmdShow(const Tokens& tokens) {
    if (tokens.size() < 2) {
        std::cout << "Usage: show <topology|hosts|switches|routers|links>\n";
        return;
    }
    const std::string& what = tokens[1];

    if (what == "topology") {
        topology_->print(std::cout);
        return;
    }
    if (what == "hosts") {
        auto hosts = topology_->hosts();
        std::cout << "Hosts (" << hosts.size() << "):\n";
        for (Node* n : hosts) {
            const auto* meta = topology_->hostMeta(n->name());
            std::cout << "  " << n->name();
            if (meta && !meta->ipAddress.empty()) std::cout << "  ip=" << meta->ipAddress;
            if (meta && !meta->defaultGateway.empty()) std::cout << "  gw=" << meta->defaultGateway;
            std::cout << '\n';
        }
        return;
    }
    if (what == "switches") {
        auto switches = topology_->switches();
        std::cout << "Switches (" << switches.size() << "):\n";
        for (Node* n : switches) {
            const auto* meta = topology_->switchMeta(n->name());
            std::cout << "  " << n->name();
            if (meta) std::cout << "  ports=" << meta->numPorts;
            std::cout << '\n';
        }
        return;
    }
    if (what == "routers") {
        auto routers = topology_->routers();
        std::cout << "Routers (" << routers.size() << "):\n";
        for (Node* n : routers) printRouter(n);
        return;
    }
    if (what == "links") {
        const auto& links = topology_->links();
        std::cout << "Links (" << links.size() << "):\n";
        for (const auto& l : links) {
            Interface* a = l->interfaceA();
            Interface* b = l->interfaceB();
            if (!a || !b) continue;
            std::cout << "  " << a->node()->name() << ":" << a->portNumber()
                      << " <-> " << b->node()->name() << ":" << b->portNumber()
                      << "  delay=" << l->delayMs() << "ms\n";
        }
        return;
    }

    std::cout << "Unknown 'show' target: " << what << "\n";
}

void CLI::cmdClear() {
#ifdef _WIN32
    std::system("cls");
#else
    std::system("clear");
#endif
}

void CLI::cmdVersion() {
    std::cout << kVersionString << "\n";
}

void CLI::cmdDeviceAction(const Tokens& tokens) {
    Node* node = topology_->getNode(tokens[0]);
    if (!node) {
        std::cout << "Unknown device: " << tokens[0] << "\n";
        return;
    }

    if (tokens.size() < 2) {
        std::cout << "Usage: " << tokens[0] << " <action> ...\n";
        std::cout << "Hint: type 'help " << nodeTypeName(node->type())
                  << "' for available actions.\n";
        return;
    }

    switch (node->type()) {
        case NodeType::Host:
            cmdHostAction(dynamic_cast<Host*>(node), tokens);
            break;
        case NodeType::Switch:
            cmdSwitchAction(dynamic_cast<Switch*>(node), tokens);
            break;
        case NodeType::Router:
            cmdRouterAction(node, tokens);
            break;
    }
}

void CLI::cmdHostAction(Host* host, const Tokens& tokens) {
    if (!host) {
        std::cout << "Internal error: node is not a Host\n";
        return;
    }

    const std::string& action = tokens[1];

    if (action == "arp") {
        if (tokens.size() >= 3 && tokens[2] == "-d") {
            host->clearArpCache();
            std::cout << "[" << host->name() << "] ARP cache cleared\n";
            return;
        }
        host->printArpCache(std::cout);
        return;
    }

    if (action == "ipconfig" || action == "ifconfig") {
        if (tokens.size() == 2) {
            std::cout << "[" << host->name() << "] interface configuration\n";
            std::cout << "  IP address      : "
                      << (host->ipAddress().empty() ? "<unset>" : host->ipAddress()) << '\n';
            std::cout << "  Default gateway : "
                      << (host->defaultGateway().empty() ? "<unset>" : host->defaultGateway()) << '\n';
            try {
                std::cout << "  MAC address     : " << host->getMAC() << '\n';
            } catch (const std::exception&) {
                std::cout << "  MAC address     : <unavailable>\n";
            }
            return;
        }
        host->setIpAddress(tokens[2]);
        std::string gateway = (tokens.size() >= 4) ? tokens[3] : host->defaultGateway();
        if (tokens.size() >= 4) host->setDefaultGateway(gateway);
        topology_->updateHostMetadata(host->name(), tokens[2], gateway);
        std::cout << "[" << host->name() << "] IP set to " << tokens[2];
        if (tokens.size() >= 4) std::cout << ", gateway " << tokens[3];
        std::cout << '\n';
        return;
    }

    if (action == "arping") {
        if (tokens.size() < 3) {
            std::cout << "Usage: " << host->name() << " arping <ip>\n";
            return;
        }
        host->sendArpRequest(tokens[2]);
        return;
    }

    if (action == "ping") {
        if (tokens.size() < 3) {
            std::cout << "Usage: " << host->name() << " ping <ip>\n";
            return;
        }
        const std::string& target = tokens[2];

        std::cout << "\n=== [" << host->name() << "] PING " << target
                  << " (ICMP Echo Request) ===\n";

        host->clearLastIcmpObservation();
        auto t0 = std::chrono::steady_clock::now();
        bool ok = true;
        try {
            host->sendIcmpEchoRequest(target, 64, 1);
        } catch (const std::exception& e) {
            std::cout << "[" << host->name() << "] ping gagal: " << e.what() << '\n';
            ok = false;
        }
        auto t1 = std::chrono::steady_clock::now();

        if (ok) {
            auto rtt = std::chrono::duration_cast<std::chrono::milliseconds>(t1 - t0).count();
            std::cout << "--- Hasil ping " << target << " ---\n";
            if (!host->hasLastIcmpObservation()) {
                std::cout << "Request timed out.\n";
            } else {
                const IcmpObservation& obs = host->lastIcmpObservation();
                if (obs.type == IcmpObservationType::EchoReply) {
                    std::cout << "Reply from " << obs.sourceIp
                              << ": bytes=" << obs.payloadBytes
                              << " time=" << rtt << "ms"
                              << " TTL=" << static_cast<int>(obs.ttl) << "\n";
                } else if (obs.type == IcmpObservationType::TimeExceeded) {
                    std::cout << "TTL expired in transit from " << obs.sourceIp
                              << " time=" << rtt << "ms\n";
                } else if (obs.type == IcmpObservationType::DestinationUnreachable) {
                    std::cout << "Destination unreachable from " << obs.sourceIp
                              << " code=" << static_cast<int>(obs.code)
                              << " time=" << rtt << "ms\n";
                } else {
                    std::cout << "Unhandled ICMP observation: "
                              << icmpObservationLabel(obs.type) << "\n";
                }
            }
        }
        std::cout << std::flush;
        return;
    }

    if (action == "traceroute") {
        if (tokens.size() < 3) {
            std::cout << "Usage: " << host->name() << " traceroute <ip>\n";
            return;
        }

        const std::string& target = tokens[2];
        constexpr int kMaxHops = 30;

        std::cout << "\n=== [" << host->name() << "] TRACEROUTE "
                  << target << " (max " << kMaxHops << " hops) ===\n";

        for (int ttl = 1; ttl <= kMaxHops; ++ttl) {
            host->clearLastIcmpObservation();
            auto t0 = std::chrono::steady_clock::now();
            bool ok = true;
            try {
                host->sendIcmpEchoRequest(target,
                                          static_cast<std::uint8_t>(ttl),
                                          static_cast<std::uint16_t>(ttl));
            } catch (const std::exception& e) {
                std::cout << std::setw(2) << ttl
                          << "  error: " << e.what() << "\n";
                ok = false;
            }
            auto t1 = std::chrono::steady_clock::now();

            if (!ok) {
                return;
            }

            auto rtt = std::chrono::duration_cast<std::chrono::milliseconds>(t1 - t0).count();
            if (!host->hasLastIcmpObservation()) {
                std::cout << std::setw(2) << ttl
                          << "  *  Request timed out.\n";
                continue;
            }

            const IcmpObservation& obs = host->lastIcmpObservation();
            std::cout << std::setw(2) << ttl << "  "
                      << std::setw(16) << obs.sourceIp
                      << "  " << rtt << "ms"
                      << "  " << icmpObservationLabel(obs.type);

            if (obs.type == IcmpObservationType::DestinationUnreachable) {
                std::cout << " code=" << static_cast<int>(obs.code);
            }
            std::cout << "\n";

            if (obs.type == IcmpObservationType::EchoReply ||
                obs.type == IcmpObservationType::DestinationUnreachable) {
                break;
            }
        }
        std::cout << std::flush;
        return;
    }

    if (action == "show") {
        if (tokens.size() >= 3 &&
            (tokens[2] == "interface" || tokens[2] == "interfaces")) {
            std::cout << "[" << host->name() << "] interface\n";
            try {
                std::cout << "  port 1  mac=" << host->getMAC();
            } catch (const std::exception&) {
                std::cout << "  port 1  mac=<unavailable>";
            }
            Interface* iface = host->getInterface(1);
            if (iface && iface->isConnected() && iface->link()) {
                Interface* other = iface->link()->oppositeOf(iface);
                if (other && other->node()) {
                    std::cout << "  peer=" << other->node()->name()
                              << ":" << other->portNumber();
                }
                std::cout << "  status=up";
            } else {
                std::cout << "  status=down";
            }
            std::cout << '\n';
            return;
        }
        std::cout << "Unknown 'show' target for host: "
                  << joinTokens(tokens, 2) << "\n";
        return;
    }

    std::cout << "[" << host->name() << "] action '" << action
              << "' is not supported on a host (try 'help host').\n";
}

void CLI::cmdSwitchAction(Switch* sw, const Tokens& tokens) {
    if (!sw) {
        std::cout << "Internal error: node is not a Switch\n";
        return;
    }

    const std::string& action = tokens[1];

    if (action == "mac") {
        if (tokens.size() >= 3 && tokens[2] == "-d") {
            sw->clearMacTable();
            std::cout << "[" << sw->name() << "] MAC table cleared\n";
            return;
        }
        sw->printMacTable(std::cout);
        return;
    }

    if (action == "vlan") {
        if (tokens.size() < 4) {
            std::cout << "Usage: " << sw->name()
                      << " vlan <port> access <vlan_id> | <port> trunk\n";
            return;
        }
        int port = parseIntegerArgument(tokens[2], "port");
        const std::string& mode = tokens[3];
        if (mode == "access") {
            if (tokens.size() < 5) {
                std::cout << "Usage: " << sw->name()
                          << " vlan <port> access <vlan_id>\n";
                return;
            }
            int vlanId = parseIntegerArgument(tokens[4], "vlan_id");
            sw->setAccessPort(port, vlanId);
            topology_->updateSwitchVlan(sw->name(),
                                        VlanConfig{port, "access", vlanId});
            std::cout << "[" << sw->name() << "] port " << port
                      << " set to access VLAN " << vlanId << '\n';
            return;
        }
        if (mode == "trunk") {
            sw->setTrunkPort(port);
            topology_->updateSwitchVlan(sw->name(),
                                        VlanConfig{port, "trunk", 0});
            std::cout << "[" << sw->name() << "] port " << port
                      << " set to trunk\n";
            return;
        }
        std::cout << "Unknown VLAN mode: " << mode
                  << " (expected 'access' or 'trunk')\n";
        return;
    }

    if (action == "show") {
        if (tokens.size() < 3) {
            std::cout << "Usage: " << sw->name()
                      << " show <vlan|mac|mac-address-table|interfaces>\n";
            return;
        }
        const std::string& sub = tokens[2];
        if (sub == "vlan" || sub == "vlans") {
            sw->printVlanConfig(std::cout);
            return;
        }
        if (sub == "mac" || sub == "mac-address-table") {
            sw->printMacTable(std::cout);
            return;
        }
        if (sub == "interface" || sub == "interfaces") {
            sw->printInterfaces(std::cout);
            return;
        }
        std::cout << "Unknown 'show' target for switch: " << sub << "\n";
        return;
    }

    std::cout << "[" << sw->name() << "] action '" << action
              << "' is not supported on a switch (try 'help switch').\n";
}

void CLI::cmdRouterAction(Node* router, const Tokens& tokens) {
    const std::string& action = tokens[1];
    const auto* meta = topology_->routerMeta(router->name());

    if (action == "route" || (action == "show" && tokens.size() >= 3 &&
                              (tokens[2] == "ip" || tokens[2] == "route"))) {
        std::cout << "[" << router->name() << "] Routing table\n";
        if (!meta || meta->routingTable.empty()) {
            std::cout << "  <empty>\n";
            return;
        }
        std::cout << "  " << std::left
                  << std::setw(22) << "DESTINATION"
                  << std::setw(20) << "NEXT HOP"
                  << "INTERFACE\n";
        for (const auto& rt : meta->routingTable) {
            std::cout << "  " << std::left
                      << std::setw(22) << rt.destination
                      << std::setw(20) << rt.nextHop
                      << rt.interfacePort << '\n';
        }
        return;
    }

    if (action == "show") {
        if (tokens.size() >= 5 && tokens[2] == "ip" &&
            tokens[3] == "interface" && tokens[4] == "brief") {
            std::cout << "[" << router->name() << "] IP interfaces\n";
            std::cout << "  " << std::left
                      << std::setw(8)  << "PORT"
                      << std::setw(22) << "IP-ADDRESS"
                      << std::setw(20) << "MAC"
                      << "STATUS\n";
            if (meta) {
                for (const auto& cfg : meta->interfaces) {
                    Interface* iface = router->getInterface(cfg.port);
                    std::string mac = iface ? iface->macAddress() : "-";
                    std::string status = (iface && iface->isConnected()) ? "up" : "down";
                    std::cout << "  " << std::left
                              << std::setw(8)  << cfg.port
                              << std::setw(22) << cfg.ipAddress
                              << std::setw(20) << mac
                              << status << '\n';
                }
            }
            return;
        }
        std::cout << "Unknown 'show' target for router: "
                  << joinTokens(tokens, 2) << "\n";
        return;
    }

    if (action == "arp") {
        std::cout << "[" << router->name()
                  << "] ARP cache will be available in Milestone 2.\n";
        return;
    }

    std::cout << "[" << router->name() << "] action '" << action
              << "' is not supported on a router yet (try 'help router').\n";
}

void CLI::printRouter(Node* router) const {
    const auto* meta = topology_->routerMeta(router->name());
    std::cout << "  " << router->name();
    if (meta) {
        std::cout << "  interfaces=" << meta->interfaces.size();
        std::cout << "  routes=" << meta->routingTable.size();
    }
    std::cout << '\n';
}

} // namespace magi
