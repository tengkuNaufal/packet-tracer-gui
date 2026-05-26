#include "cli.hpp"

#include "core/interface.hpp"
#include "core/link.hpp"
#include "core/node.hpp"
#include "core/topology.hpp"
#include "layer2/ethernet.hpp"
#include "layer2/host.hpp"
#include "layer2/switch.hpp"
#include "layer3/ipv4.hpp"
#include "layer3/router.hpp"
#include "layer7/dns_server.hpp"
#include "layer7/http_message.hpp"
#include "layer7/http_server.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>

namespace magi {

namespace {

constexpr const char* kDefaultTopologyFile = "topology.json";
constexpr const char* kVersionString       = "Magi System CLI v1.0.0 (Milestone 4)";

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

std::uint16_t parsePortArgument(const std::string& value, const std::string& argumentName) {
    int port = parseIntegerArgument(value, argumentName);
    if (port <= 0 || port > 65535) {
        throw std::runtime_error("Invalid " + argumentName +
                                 ": must be between 1 and 65535");
    }
    return static_cast<std::uint16_t>(port);
}

int parseAclPortArgument(const std::string& value, const std::string& argumentName) {
    if (value == "any") return -1;
    return static_cast<int>(parsePortArgument(value, argumentName));
}

ByteBuffer textToBytes(const std::string& text) {
    return ByteBuffer(text.begin(), text.end());
}

std::string bytesToText(const ByteBuffer& bytes) {
    return std::string(bytes.begin(), bytes.end());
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

const char* dhcpClientStateName(DHCPClientState state) {
    switch (state) {
        case DHCPClientState::Init:
            return "INIT";
        case DHCPClientState::Selecting:
            return "SELECTING";
        case DHCPClientState::Requesting:
            return "REQUESTING";
        case DHCPClientState::Bound:
            return "BOUND";
    }
    return "UNKNOWN";
}

constexpr std::size_t kHelpCommandWidth = 78;
constexpr std::size_t kHelpGapWidth = 4;

void printHelpSection(const std::string& title) {
    std::cout << title << "\n";
}

void printHelpRow(const std::string& command, const std::string& description = "") {
    std::string gap(kHelpGapWidth, ' ');
    if (description.empty()) {
        std::cout << "  " << command << "\n";
        return;
    }

    if (command.size() > kHelpCommandWidth) {
        std::cout << "  " << command << gap << description << "\n";
        return;
    }

    std::cout << "  " << std::left << std::setw(static_cast<int>(kHelpCommandWidth))
              << command << gap << description << std::right << "\n";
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
        if (line.find_first_not_of(" \t\r\n") != std::string::npos) {
            std::cout << '\n';
        }
    }
}

bool CLI::handleCommand(const std::string& line) {
    Tokens tokens = tokenize(line);
    if (tokens.empty()) return true;

    bool keepRunning = true;
    try {
        keepRunning = dispatch(tokens);
    } catch (const std::exception& e) {
        std::cerr << "Error: " << e.what() << "\n";
    }

    if (keepRunning) {
        try {
            topology_->pollAllL7Services();
        } catch (const std::exception& e) {
            std::cerr << "Service tick error: " << e.what() << "\n";
        }
    }
    return keepRunning;
}

bool CLI::dispatch(const Tokens& tokens) {
    const std::string& head = tokens[0];

    if (head == "exit" || head == "quit")  return false;
    if (head == "help" || head == "?")     { cmdHelp(tokens);     return true; }
    if (head == "create")                  { cmdCreate(tokens);   return true; }
    if (head == "delete")                  { cmdRemoveNode(tokens); return true; }
    if (head == "link")                    { cmdLink(tokens);     return true; }
    if (head == "unlink")                  { cmdUnlink(tokens);   return true; }
    if (head == "topology")                { cmdTopology(tokens); return true; }
    if (head == "save")                    { cmdSave(tokens);     return true; }
    if (head == "load")                    { cmdLoad(tokens);     return true; }
    if (head == "show")                    { cmdShow(tokens);     return true; }
    if (head == "visualize")               { cmdVisualize(tokens); return true; }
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
                "  <host> ipconfig                              show IP, gateway, MAC\n"
                "  <host> ipconfig <ip/cidr> [gateway]          assign IP / gateway\n"
                "  <host> arp                                   show ARP cache\n"
                "  <host> arp -d                                clear ARP cache\n"
                "  <host> arping <ip>                           send ARP request only\n"
                "  <host> ping <ip> [count] [ttl]               send ICMP Echo Requests\n"
                "  <host> traceroute <ip> [max_hops]            trace hop-by-hop with TTL probes\n"
                "  <host> udp_listen <port>                     open UDP listener\n"
                "  <host> udp_send <ip> <port> <data>           send UDP datagram\n"
                "  <host> udp_read <port>                       read one UDP payload\n"
                "  <host> dhcp_server start <start> <end> <mask> <gw> <dns> [lease]\n"
                "  <host> dhcp_server stop | poll [max]         manage DHCP server\n"
                "  <host> dhcp_discover                         send DHCP DISCOVER\n"
                "  <host> dhcp_poll [max]                       process DHCP datagrams\n"
                "  <host> tcp_listen <port>                     open TCP listener\n"
                "  <host> tcp_connect <ip> <port>               start TCP handshake\n"
                "  <host> tcp_send <ip> <port> <data>           send TCP PSH data\n"
                "  <host> tcp_send_ooo <ip> <port> <a> <b>      send two PSH chunks out-of-order\n"
                "  <host> tcp_read <ip> <port> [max_bytes]      read TCP receive buffer\n"
                "  <host> tcp_close <ip> <port>                 close TCP connection\n"
                "  <host> sockets                               show transport sockets\n"
                "  <host> dns_config <ip> [port]                set DNS resolver\n"
                "  <host> dns_query <name>                      resolve hostname via DNS\n"
                "  <host> dns_server start [ip] [port]          start local DNS server\n"
                "  <host> dns_server stop | poll [max]          control DNS server loop\n"
                "  <host> dns_server add <name> <ip> [ttl]      add A-record to zone\n"
                "  <host> dns_server remove <name>              remove A-record\n"
                "  <host> dns_server list                       list zone records\n"
                "  <host> http_get <url>                        HTTP GET via DNS+TCP\n"
                "  <host> http_server start [file] [web_root]   start HTTP server :80\n"
                "  <host> http_server stop | poll [max]         control HTTP server loop\n"
                "  <host> show interface                        show host interface info\n";
            return;
        }
        if (topic == "switch") {
            std::cout <<
                "Switch commands:\n"
                "  <switch> mac                                 show MAC address table\n"
                "  <switch> mac -d                              clear MAC address table\n"
                "  <switch> vlan <port> access <vlan_id>        set port mode access\n"
                "  <switch> vlan <port> trunk                   set port mode trunk\n"
                "  <switch> show vlan                           show VLAN configuration\n"
                "  <switch> show mac | show mac-address-table   show MAC table\n"
                "  <switch> show interface[s]                   show port states\n";
            return;
        }
        if (topic == "router") {
            std::cout <<
                "Router commands:\n"
                "  <router> route                               show routing table\n"
                "  <router> show ip route                       show routing table (alt)\n"
                "  <router> show ip interface brief             show IP/CIDR per port\n"
                "  <router> show interface[s]                   show interface details\n"
                "  <router> show arp                            show ARP cache\n"
                "  <router> arp                                 show ARP cache\n"
                "  <router> arp -d                              clear ARP cache\n"
                "  <router> ip address <port> <ip/cidr> [vlan]  add routed interface\n"
                "  <router> ip address remove <port>            remove routed interface\n"
                "  <router> acl add permit|deny <src> <dst> [proto] [src_port] [dst_port]\n"
                "  <router> acl show                            show ACL rules\n"
                "  <router> acl clear                           clear ACL rules\n"
                "  <router> nat inside <port>                   mark NAT inside interface\n"
                "  <router> nat outside <port>                  mark NAT outside interface\n"
                "  <router> nat show                            show NAT/PAT table\n"
                "  <router> rip show                            show RIP local/learned routes\n"
                "  <router> rip update                          broadcast RIP update\n";
            return;
        }
    }

    printHelpSection("General");
    printHelpRow("help [host|switch|router]", "Show topic-specific help");
    printHelpRow("version", "Show simulator version");
    printHelpRow("clear | cls", "Clear screen");
    printHelpRow("exit | quit", "Close simulator");

    std::cout << "\n";
    printHelpSection("Topology");
    printHelpRow("create host <name> [ip/cidr] [gateway]", "Create a host");
    printHelpRow("create switch <name> [num_ports]", "Create a switch");
    printHelpRow("create router <name>", "Create a router");
    printHelpRow("delete <device>", "Remove a device and its links");
    printHelpRow("link <device1> <device2> [delay_ms] [mtu]", "Connect two interfaces; use name or name:port");
    printHelpRow("unlink <device1> <device2>", "Disconnect two interfaces");
    printHelpRow("topology", "List nodes, links, applications");
    printHelpRow("show <topology|hosts|switches|routers|links|applications>", "Show topology data");
    printHelpRow("visualize [filename.svg|.png]", "Export Graphviz topology");
    printHelpRow("save [filename]", "Save topology (default: topology.json)");
    printHelpRow("load [filename]", "Load topology (default: topology.json)");

    std::cout << "\n";
    printHelpSection("Layer 2");
    printHelpRow("<host> arp [-d]", "Show or clear ARP cache");
    printHelpRow("<host> arping <ip>", "Send ARP request only");
    printHelpRow("<host> ipconfig [<ip/cidr> [gateway]]", "Show or set IP config");
    printHelpRow("<host> show interface", "Show host interface state");
    printHelpRow("<switch> mac [-d]", "Show or clear MAC table");
    printHelpRow("<switch> vlan <port> access <id> | trunk", "Configure VLAN mode");
    printHelpRow("<switch> show mac", "Show MAC table");
    printHelpRow("<switch> show vlan | interfaces", "Inspect switch state");

    std::cout << "\n";
    printHelpSection("Layer 3");
    printHelpRow("<host> ping <ip> [count] [ttl]", "Send ICMP Echo Requests");
    printHelpRow("<host> traceroute <ip> [hops]", "Trace route with TTL probes");
    printHelpRow("<router> route", "Show routing table (LPM)");
    printHelpRow("<router> show ip interface brief", "Show IP/CIDR per port");
    printHelpRow("<router> show interfaces", "Show router interface details");
    printHelpRow("<router> arp [-d]", "Show or clear router ARP cache");
    printHelpRow("<router> ip address <port> <ip/cidr> [vlan]", "Add routed interface");
    printHelpRow("<router> ip address remove <port>", "Remove routed interface");
    printHelpRow("<router> rip show", "Show RIP routes");
    printHelpRow("<router> rip update", "Broadcast RIP update");
    printHelpRow("<router> acl add permit|deny <src> <dst> [proto] [src_port] [dst_port]", "Add ACL rule");
    printHelpRow("<router> acl show | clear", "Inspect or clear ACL rules");
    printHelpRow("<router> nat inside <port>", "Mark private-side interface");
    printHelpRow("<router> nat outside <port>", "Mark public-side interface");
    printHelpRow("<router> nat show", "Show PAT translations");

    std::cout << "\n";
    printHelpSection("Layer 4 UDP");
    printHelpRow("<host> udp_listen <port>", "Open UDP listener");
    printHelpRow("<host> udp_send <ip> <port> <data>", "Send UDP datagram");
    printHelpRow("<host> udp_read <port>", "Read one UDP payload");

    std::cout << "\n";
    printHelpSection("Layer 4 TCP");
    printHelpRow("<host> tcp_listen <port>", "Open TCP listener");
    printHelpRow("<host> tcp_connect <ip> <port>", "Start TCP handshake");
    printHelpRow("<host> tcp_send <ip> <port> <data>", "Send TCP data");
    printHelpRow("<host> tcp_send_ooo <ip> <port> <a> <b>", "Send out-of-order chunks");
    printHelpRow("<host> tcp_read <ip> <port> [max_bytes]", "Read TCP receive buffer");
    printHelpRow("<host> tcp_close <ip> <port>", "Close TCP connection");
    printHelpRow("<host> sockets", "Show transport sockets");

    std::cout << "\n";
    printHelpSection("Layer 7 DHCP");
    printHelpRow("<host> dhcp_server start <start_ip> <end_ip> <mask> <gateway> <dns> [lease]", "Start DHCP server");
    printHelpRow("<host> dhcp_server stop | poll [max]", "Control DHCP server loop");
    printHelpRow("<host> dhcp_discover", "Send DHCP DISCOVER");
    printHelpRow("<host> dhcp_poll [max]", "Process DHCP datagrams");

    std::cout << "\n";
    printHelpSection("Layer 7 DNS / HTTP");
    printHelpRow("<host> dns_config <ip> [port]", "Set DNS resolver");
    printHelpRow("<host> dns_query <name>", "Resolve via configured DNS");
    printHelpRow("<host> dns_server start [ip] [port]", "Start local DNS server");
    printHelpRow("<host> dns_server stop | poll [max]", "Control DNS server loop");
    printHelpRow("<host> dns_server add <name> <ip> [ttl]", "Add A-record to zone");
    printHelpRow("<host> dns_server remove <name>", "Remove A-record");
    printHelpRow("<host> dns_server list", "Show zone records");
    printHelpRow("<host> http_get <url>", "Perform HTTP GET");
    printHelpRow("<host> http_server start [file] [root]", "Start static HTTP server :80");
    printHelpRow("<host> http_server stop | poll [max]", "Control HTTP server loop");
}

void CLI::cmdCreate(const Tokens& tokens) {
    if (tokens.size() < 3) {
        std::cout << "Usage: create <host|router|switch> <name> [args]\n";
        return;
    }
    const std::string& kind = tokens[1];
    const std::string& name = tokens[2];

    if (kind == "host") {
        std::string ipAddress = (tokens.size() >= 4) ? tokens[3] : "";
        std::string gateway = (tokens.size() >= 5) ? tokens[4] : "";
        topology_->createHost(name, ipAddress, gateway);
        std::cout << "Created host " << name;
        if (!ipAddress.empty()) std::cout << " ip=" << ipAddress;
        if (!gateway.empty()) std::cout << " gw=" << gateway;
        std::cout << "\n";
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

void CLI::cmdRemoveNode(const Tokens& tokens) {
    if (tokens.size() < 2 || tokens.size() > 3) {
        std::cout << "Usage: delete <device>  |  delete <host|router|switch> <name>\n";
        return;
    }

    std::string expectedKind;
    std::string name;
    if (tokens.size() == 3) {
        expectedKind = tokens[1];
        name = tokens[2];
        if (expectedKind != "host" &&
            expectedKind != "router" &&
            expectedKind != "switch") {
            std::cout << "Usage: delete <device>  |  delete <host|router|switch> <name>\n";
            return;
        }
    } else {
        name = tokens[1];
    }

    Node* node = topology_->getNode(name);
    if (!node) {
        std::cout << "No such device: " << name << "\n";
        return;
    }

    const std::string actualKind = nodeTypeName(node->type());
    if (!expectedKind.empty() && expectedKind != actualKind) {
        std::cout << name << " is a " << actualKind
                  << ", not a " << expectedKind << "\n";
        return;
    }

    bool removed = topology_->removeNode(name);
    if (removed) {
        std::cout << "Deleted " << actualKind << " " << name
                  << " and its connected link(s)\n";
    } else {
        std::cout << "No such device: " << name << "\n";
    }
}

void CLI::cmdLink(const Tokens& tokens) {
    if (tokens.size() < 3) {
        std::cout << "Usage: link <device1> <device2> [delay_ms] [mtu]\n";
        return;
    }
    int delay = (tokens.size() >= 4)
        ? parseIntegerArgument(tokens[3], "delay_ms")
        : 0;
    if (delay < 0) {
        throw std::runtime_error("Invalid delay_ms: must be zero or a positive integer");
    }
    std::size_t mtu = (tokens.size() >= 5)
        ? static_cast<std::size_t>(parseIntegerArgument(tokens[4], "mtu"))
        : 1500;
    Link* link = topology_->link(tokens[1], tokens[2], delay, mtu);
    Interface* a = link->interfaceA();
    Interface* b = link->interfaceB();
    std::cout << "Linked " << a->node()->name() << ":" << a->portNumber()
              << " <-> " << b->node()->name() << ":" << b->portNumber()
              << " (delay=" << delay << "ms, mtu=" << mtu << "B)\n";
    broadcastRipUpdates("link");
}

void CLI::cmdUnlink(const Tokens& tokens) {
    if (tokens.size() < 3) {
        std::cout << "Usage: unlink <device1> <device2>\n";
        return;
    }
    bool ok = topology_->unlink(tokens[1], tokens[2]);
    if (ok) {
        std::cout << "Unlinked " << tokens[1] << " <-> " << tokens[2] << "\n";
        broadcastRipUpdates("unlink");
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
                      << "  delay=" << l->delayMs() << "ms"
                      << "  mtu=" << l->mtu() << "B\n";
        }
        return;
    }
    if (what == "applications" || what == "apps") {
        const auto& apps = topology_->applications();
        std::cout << "Applications (" << apps.size() << "):\n";
        for (const auto& app : apps) {
            std::cout << "  " << app.hostName
                      << "  " << app.protocol
                      << ":" << app.port << '\n';
        }
        return;
    }

    std::cout << "Unknown 'show' target: " << what << "\n";
}

void CLI::cmdVisualize(const Tokens& tokens) {
    std::string filename = (tokens.size() >= 2) ? tokens[1] : "topology.svg";
    topology_->exportVisualization(filename);
    std::cout << "Exported topology visualization to " << filename << "\n";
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
            cmdRouterAction(dynamic_cast<Router*>(node), tokens);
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
        cmdHostPing(host, tokens);
        return;
    }

    if (action == "traceroute" || action == "tracert") {
        cmdHostTraceroute(host, tokens);
        return;
    }

    if (action == "udp_listen") {
        if (tokens.size() < 3) {
            std::cout << "Usage: " << host->name() << " udp_listen <port>\n";
            return;
        }
        host->udpListen(parsePortArgument(tokens[2], "port"));
        return;
    }

    if (action == "udp_send") {
        if (tokens.size() < 5) {
            std::cout << "Usage: " << host->name()
                      << " udp_send <ip> <port> <data>\n";
            return;
        }
        std::uint16_t sourcePort = host->udpSend(tokens[2],
                                                 parsePortArgument(tokens[3], "port"),
                                                 textToBytes(joinTokens(tokens, 4)));
        std::cout << "[" << host->name() << ":UDP] source port "
                  << sourcePort << "\n";
        return;
    }

    if (action == "udp_read") {
        if (tokens.size() < 3) {
            std::cout << "Usage: " << host->name() << " udp_read <port>\n";
            return;
        }
        std::uint16_t port = parsePortArgument(tokens[2], "port");
        ByteBuffer payload = host->udpRead(port);
        if (payload.empty()) {
            std::cout << "[" << host->name() << ":UDP] no data on port "
                      << port << "\n";
        } else {
            std::cout << "[" << host->name() << ":UDP] read "
                      << payload.size() << " byte(s): "
                      << bytesToText(payload) << "\n";
        }
        return;
    }

    if (action == "dhcp_server") {
        if (tokens.size() < 3) {
            std::cout << "Usage: " << host->name()
                      << " dhcp_server <start|stop|poll> ...\n";
            return;
        }

        const std::string& sub = tokens[2];
        if (sub == "start") {
            if (tokens.size() < 8) {
                std::cout << "Usage: " << host->name()
                          << " dhcp_server start <start_ip> <end_ip> "
                          << "<subnet_mask> <gateway> <dns> [lease_seconds]\n";
                return;
            }

            DHCPPoolConfig config;
            config.startIpAddress = tokens[3];
            config.endIpAddress = tokens[4];
            config.subnetMask = tokens[5];
            config.defaultGateway = tokens[6];
            config.dnsServer = tokens[7];
            if (tokens.size() >= 9) {
                int lease = parseIntegerArgument(tokens[8], "lease_seconds");
                if (lease <= 0) {
                    throw std::runtime_error("Invalid lease_seconds: must be positive");
                }
                config.leaseTimeSeconds = static_cast<std::uint32_t>(lease);
            }

            host->dhcpServerStart(std::move(config));
            return;
        }

        if (sub == "stop") {
            host->dhcpServerStop();
            return;
        }

        if (sub == "poll") {
            std::size_t maxDatagrams = 16;
            if (tokens.size() >= 4) {
                int parsed = parseIntegerArgument(tokens[3], "max_datagrams");
                if (parsed <= 0) {
                    throw std::runtime_error("Invalid max_datagrams: must be positive");
                }
                maxDatagrams = static_cast<std::size_t>(parsed);
            }
            std::size_t handled = host->dhcpServerPoll(maxDatagrams);
            std::cout << "[" << host->name() << ":DHCP] server poll handled "
                      << handled << " datagram(s)\n";
            return;
        }

        std::cout << "Unknown dhcp_server action: " << sub << "\n";
        return;
    }

    if (action == "dhcp_discover") {
        host->dhcpDiscover();
        return;
    }

    if (action == "dhcp_poll") {
        std::size_t maxDatagrams = 16;
        if (tokens.size() >= 3) {
            int parsed = parseIntegerArgument(tokens[2], "max_datagrams");
            if (parsed <= 0) {
                throw std::runtime_error("Invalid max_datagrams: must be positive");
            }
            maxDatagrams = static_cast<std::size_t>(parsed);
        }
        std::size_t serverHandled = host->dhcpServerPoll(maxDatagrams);
        std::size_t clientHandled = host->dhcpClientPoll(maxDatagrams);
        if (!host->ipAddress().empty()) {
            topology_->updateHostMetadata(host->name(),
                                          host->ipAddress(),
                                          host->defaultGateway());
        }
        std::cout << "[" << host->name() << ":DHCP] poll handled server="
                  << serverHandled << " client=" << clientHandled
                  << " state=" << dhcpClientStateName(host->dhcpClientState())
                  << "\n";
        if (const auto& lease = host->dhcpLease()) {
            std::cout << "[" << host->name() << ":DHCP] lease ip="
                      << lease->ipAddress
                      << " mask=" << lease->subnetMask;
            if (!lease->defaultGateway.empty()) {
                std::cout << " gw=" << lease->defaultGateway;
            }
            if (!lease->dnsServer.empty()) {
                std::cout << " dns=" << lease->dnsServer;
            }
            std::cout << " lease=" << lease->leaseTimeSeconds << "s\n";
        }
        return;
    }

    if (action == "tcp_listen") {
        if (tokens.size() < 3) {
            std::cout << "Usage: " << host->name() << " tcp_listen <port>\n";
            return;
        }
        host->tcpListen(parsePortArgument(tokens[2], "port"));
        return;
    }

    if (action == "tcp_connect") {
        if (tokens.size() < 4) {
            std::cout << "Usage: " << host->name()
                      << " tcp_connect <ip> <port>\n";
            return;
        }
        host->tcpConnect(tokens[2], parsePortArgument(tokens[3], "port"));
        return;
    }

    if (action == "tcp_send") {
        if (tokens.size() < 5) {
            std::cout << "Usage: " << host->name()
                      << " tcp_send <ip> <port> <data>\n";
            return;
        }
        host->tcpSend(tokens[2],
                      parsePortArgument(tokens[3], "port"),
                      textToBytes(joinTokens(tokens, 4)));
        return;
    }

    if (action == "tcp_send_ooo") {
        if (tokens.size() < 6) {
            std::cout << "Usage: " << host->name()
                      << " tcp_send_ooo <ip> <port> <first_chunk> <second_chunk>\n";
            return;
        }
        host->tcpSendOutOfOrder(tokens[2],
                                parsePortArgument(tokens[3], "port"),
                                textToBytes(tokens[4]),
                                textToBytes(tokens[5]));
        return;
    }

    if (action == "tcp_read") {
        if (tokens.size() < 4) {
            std::cout << "Usage: " << host->name()
                      << " tcp_read <ip> <port> [max_bytes]\n";
            return;
        }
        std::size_t maxBytes = 4096;
        if (tokens.size() >= 5) {
            int parsed = parseIntegerArgument(tokens[4], "max_bytes");
            if (parsed <= 0) {
                throw std::runtime_error("Invalid max_bytes: must be positive");
            }
            maxBytes = static_cast<std::size_t>(parsed);
        }

        std::uint16_t port = parsePortArgument(tokens[3], "port");
        ByteBuffer payload = host->tcpRead(tokens[2], port, maxBytes);
        if (payload.empty()) {
            std::cout << "[" << host->name() << ":TCP] no data for "
                      << tokens[2] << ":" << port
                      << "\n";
        } else {
            std::cout << "[" << host->name() << ":TCP] read "
                      << payload.size() << " byte(s): "
                      << bytesToText(payload) << "\n";
        }
        return;
    }

    if (action == "tcp_close") {
        if (tokens.size() < 4) {
            std::cout << "Usage: " << host->name()
                      << " tcp_close <ip> <port>\n";
            return;
        }
        host->tcpClose(tokens[2], parsePortArgument(tokens[3], "port"));
        return;
    }

    if (action == "sockets") {
        host->printSockets(std::cout);
        return;
    }

    if (action == "dns_config") {
        if (tokens.size() < 3) {
            std::cout << "Usage: " << host->name()
                      << " dns_config <ip> [port]\n";
            return;
        }
        std::uint16_t port = 53;
        if (tokens.size() >= 4) {
            port = parsePortArgument(tokens[3], "port");
        }
        host->setDnsServer(tokens[2], port);
        return;
    }

    if (action == "dns_query") {
        if (tokens.size() < 3) {
            std::cout << "Usage: " << host->name()
                      << " dns_query <hostname>\n";
            return;
        }
        DNSClient* client = host->dnsClient();
        if (client == nullptr) {
            std::cout << "[" << host->name()
                      << ":DNS] resolver is not configured"
                      << " (use 'dns_config <ip>' or run dhcp_discover first).\n";
            return;
        }
        auto resolved = client->resolve(tokens[2]);
        if (!resolved.has_value()) {
            std::cout << "[" << host->name() << ":DNS] query "
                      << tokens[2] << " failed\n";
        } else {
            std::cout << "[" << host->name() << ":DNS] " << tokens[2]
                      << " -> " << *resolved << "\n";
        }
        return;
    }

    if (action == "dns_server") {
        if (tokens.size() < 3) {
            std::cout << "Usage: " << host->name()
                      << " dns_server <start|stop|add|remove|list|poll> ...\n";
            return;
        }

        const std::string& sub = tokens[2];
        if (sub == "start") {
            std::string ip = "0.0.0.0";
            std::uint16_t port = 53;
            if (tokens.size() >= 4) ip = tokens[3];
            if (tokens.size() >= 5) port = parsePortArgument(tokens[4], "port");
            host->dnsServerStart(ip, port);
            return;
        }

        if (sub == "stop") {
            host->dnsServerStop();
            return;
        }

        if (sub == "poll") {
            std::size_t maxDatagrams = 16;
            if (tokens.size() >= 4) {
                int parsed = parseIntegerArgument(tokens[3], "max_datagrams");
                if (parsed <= 0) {
                    throw std::runtime_error("Invalid max_datagrams: must be positive");
                }
                maxDatagrams = static_cast<std::size_t>(parsed);
            }
            std::size_t handled = host->dnsServerPoll(maxDatagrams);
            std::cout << "[" << host->name() << ":DNS] server poll handled "
                      << handled << " datagram(s)\n";
            return;
        }

        if (sub == "add") {
            if (tokens.size() < 5) {
                std::cout << "Usage: " << host->name()
                          << " dns_server add <hostname> <ip> [ttl_seconds]\n";
                return;
            }
            std::uint32_t ttl = 300;
            if (tokens.size() >= 6) {
                int parsed = parseIntegerArgument(tokens[5], "ttl_seconds");
                if (parsed <= 0) {
                    throw std::runtime_error("Invalid ttl_seconds: must be positive");
                }
                ttl = static_cast<std::uint32_t>(parsed);
            }
            host->dnsServerAddRecord(tokens[3], tokens[4], ttl);
            return;
        }

        if (sub == "remove" || sub == "rm" || sub == "delete") {
            if (tokens.size() < 4) {
                std::cout << "Usage: " << host->name()
                          << " dns_server remove <hostname>\n";
                return;
            }
            host->dnsServerRemoveRecord(tokens[3]);
            return;
        }

        if (sub == "list" || sub == "show") {
            const DNSServer* server = host->dnsServer();
            if (server == nullptr) {
                std::cout << "[" << host->name()
                          << ":DNS] server is not configured\n";
                return;
            }
            const auto& records = server->zone();
            std::cout << "[" << host->name() << ":DNS] Zone ("
                      << records.size() << " record"
                      << (records.size() == 1 ? "" : "s") << ")"
                      << (server->isRunning() ? " [running]" : " [stopped]")
                      << "\n";
            for (const auto& entry : records) {
                std::cout << "  " << entry.second.hostname
                          << "  A  " << entry.second.ipAddress
                          << "  ttl=" << entry.second.ttlSeconds << "s\n";
            }
            return;
        }

        std::cout << "Unknown dns_server action: " << sub << "\n";
        return;
    }

    if (action == "http_get") {
        if (tokens.size() < 3) {
            std::cout << "Usage: " << host->name()
                      << " http_get <url>\n";
            return;
        }
        host->httpGet(tokens[2]);
        return;
    }

    if (action == "http_server") {
        if (tokens.size() < 3) {
            std::cout << "Usage: " << host->name()
                      << " http_server <start|stop|poll> ...\n";
            return;
        }

        const std::string& sub = tokens[2];
        if (sub == "start") {
            HTTPServerConfig config;
            if (tokens.size() >= 4) {
                config.defaultFile = tokens[3];
            }
            if (tokens.size() >= 5) {
                config.webRoot = tokens[4];
            }
            host->httpServerStart(std::move(config));
            return;
        }

        if (sub == "stop") {
            host->httpServerStop();
            return;
        }

        if (sub == "poll") {
            std::size_t maxAccepts = 16;
            if (tokens.size() >= 4) {
                int parsed = parseIntegerArgument(tokens[3], "max_accepts");
                if (parsed <= 0) {
                    throw std::runtime_error("Invalid max_accepts: must be positive");
                }
                maxAccepts = static_cast<std::size_t>(parsed);
            }
            std::size_t handled = host->httpServerPoll(maxAccepts);
            std::cout << "[" << host->name() << ":HTTP] server poll completed "
                      << handled << " request(s)\n";
            return;
        }

        std::cout << "Unknown http_server action: " << sub << "\n";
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

void CLI::cmdRouterAction(Router* router, const Tokens& tokens) {
    if (!router) {
        std::cout << "Internal error: node is not a Router\n";
        return;
    }

    const std::string& action = tokens[1];

    if (action == "route") {
        router->printRoutingTable(std::cout);
        return;
    }

    if (action == "arp") {
        if (tokens.size() >= 3 && tokens[2] == "-d") {
            router->clearArpCache();
            std::cout << "[" << router->name() << "] ARP cache cleared\n";
            return;
        }
        router->printArpCache(std::cout);
        return;
    }

    if (action == "rip") {
        if (tokens.size() >= 3 && tokens[2] == "show") {
            router->printRipTable(std::cout);
            return;
        }
        if (tokens.size() >= 3 && tokens[2] == "update") {
            router->sendRipUpdate();
            return;
        }
        std::cout << "Usage: " << router->name()
                  << " rip <show|update>\n";
        return;
    }

    if (action == "ip") {
        if (tokens.size() >= 3 && tokens[2] == "route") {
            router->printRoutingTable(std::cout);
            return;
        }
        if (tokens.size() >= 3 && tokens[2] == "address") {
            // ip address <port> <ip/cidr> [vlan]            -> add interface
            // ip address remove <port>                      -> remove interface
            if (tokens.size() >= 5 && tokens[3] == "remove") {
                int port = parseIntegerArgument(tokens[4], "port");
                bool removed = router->removeRoutedInterface(port);
                if (removed) {
                    std::cout << "[" << router->name()
                              << "] interface removed: port=" << port << "\n";
                    broadcastRipUpdates("ip address remove");
                } else {
                    std::cout << "[" << router->name()
                              << "] no interface on port " << port << "\n";
                }
                return;
            }
            if (tokens.size() < 5) {
                std::cout << "Usage: " << router->name()
                          << " ip address <port> <ip/cidr> [vlan]\n   or: "
                          << router->name()
                          << " ip address remove <port>\n";
                return;
            }
            int port = parseIntegerArgument(tokens[3], "port");
            std::string ipCidr = tokens[4];
            int vlanId = EthernetFrame::kNoVlan;
            if (tokens.size() >= 6) {
                int parsed = parseIntegerArgument(tokens[5], "vlan");
                if (parsed != 0) {
                    vlanId = parsed;
                }
            }
            try {
                router->addRoutedInterface(port, ipCidr, vlanId);
            } catch (const std::exception& e) {
                std::cout << "[" << router->name()
                          << "] ip address failed: " << e.what() << "\n";
                return;
            }
            std::cout << "[" << router->name()
                      << "] interface added: port=" << port
                      << " ip=" << ipCidr;
            if (vlanId != EthernetFrame::kNoVlan) {
                std::cout << " vlan=" << vlanId;
            }
            std::cout << "\n";
            broadcastRipUpdates("ip address");
            return;
        }
        std::cout << "Usage: " << router->name()
                  << " ip route\n   or: "
                  << router->name()
                  << " ip address <port> <ip/cidr> [vlan]\n";
        return;
    }

    if (action == "acl") {
        if (tokens.size() < 3) {
            std::cout << "Usage: " << router->name()
                    << " acl <add|show|clear> ...\n";
            return;
        }

        const std::string& sub = tokens[2];

        if (sub == "show") {
            router->printAclRules(std::cout);
            return;
        }

        if (sub == "clear") {
            router->clearAclRules();
            std::cout << "[" << router->name() << "] ACL cleared\n";
            return;
        }

        if (sub == "add") {
            if (tokens.size() < 6) {
                std::cout << "Usage: " << router->name()
                        << " acl add permit|deny <src_ip/mask> <dst_ip/mask> [proto] [src_port] [dst_port]\n";
                return;
            }

            ACLRule rule;
            if (tokens[3] == "permit") rule.action = ACLAction::Permit;
            else if (tokens[3] == "deny") rule.action = ACLAction::Deny;
            else {
                std::cout << "ACL action must be permit or deny\n";
                return;
            }

            rule.sourceCidr = tokens[4];
            rule.destinationCidr = tokens[5];

            if (tokens.size() >= 7) {
                if (tokens[6] == "any" || tokens[6] == "ip") rule.protocol = -1;
                else if (tokens[6] == "icmp") rule.protocol = kIPProtocolICMP;
                else if (tokens[6] == "tcp") rule.protocol = kIPProtocolTCP;
                else if (tokens[6] == "udp") rule.protocol = kIPProtocolUDP;
                else rule.protocol = parseIntegerArgument(tokens[6], "protocol");
            }

            if (tokens.size() >= 8) {
                rule.sourcePort = parseAclPortArgument(tokens[7], "src_port");
            }
            if (tokens.size() >= 9) {
                rule.destinationPort = parseAclPortArgument(tokens[8], "dst_port");
            }

            router->addAclRule(rule);
            std::cout << "[" << router->name() << "] ACL rule added\n";
            return;
        }

        std::cout << "Unknown ACL action: " << sub << "\n";
        return;
    }

    if (action == "nat") {
        if (tokens.size() < 3) {
            std::cout << "Usage: " << router->name()
                    << " nat <inside|outside|show> ...\n";
            return;
        }

        const std::string& sub = tokens[2];

        if (sub == "inside") {
            if (tokens.size() < 4) {
                std::cout << "Usage: " << router->name()
                        << " nat inside <interface_port>\n";
                return;
            }
            int port = parseIntegerArgument(tokens[3], "interface_port");
            router->markNatInside(port);
            std::cout << "[" << router->name() << "] NAT inside port " << port << "\n";
            return;
        }

        if (sub == "outside") {
            if (tokens.size() < 4) {
                std::cout << "Usage: " << router->name()
                        << " nat outside <interface_port>\n";
                return;
            }
            int port = parseIntegerArgument(tokens[3], "interface_port");
            router->markNatOutside(port);
            std::cout << "[" << router->name() << "] NAT outside port " << port << "\n";
            return;
        }

        if (sub == "show") {
            router->printNatTable(std::cout);
            return;
        }

        std::cout << "Unknown NAT action: " << sub << "\n";
        return;
    }

    if (action == "show") {
        if (tokens.size() < 3) {
            std::cout << "Usage: " << router->name()
                      << " show <ip interface brief | route | arp | interfaces>\n";
            return;
        }
        const std::string& sub = tokens[2];
        if (sub == "interface" || sub == "interfaces") {
            router->printInterfaces(std::cout);
            return;
        }
        if (sub == "route" || sub == "routes") {
            router->printRoutingTable(std::cout);
            return;
        }
        if (sub == "arp") {
            router->printArpCache(std::cout);
            return;
        }
        if (sub == "ip") {
            if (tokens.size() >= 5 &&
                tokens[3] == "interface" && tokens[4] == "brief") {
                router->printInterfaces(std::cout);
                return;
            }
            if (tokens.size() >= 4 && tokens[3] == "route") {
                router->printRoutingTable(std::cout);
                return;
            }
        }
        std::cout << "Unknown 'show' target for router: "
                  << joinTokens(tokens, 2) << "\n";
        return;
    }

    std::cout << "[" << router->name() << "] action '" << action
              << "' is not supported on a router (try 'help router').\n";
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

void CLI::cmdHostPing(Host* host, const Tokens& tokens) {
    if (tokens.size() < 3) {
        std::cout << "Usage: " << host->name()
                  << " ping <ip> [count] [ttl]\n";
        return;
    }

    const std::string& target = tokens[2];

    int count = 4;
    int ttl = 64;
    if (tokens.size() >= 4) {
        count = parseIntegerArgument(tokens[3], "count");
        if (count <= 0 || count > 100) {
            throw std::runtime_error("Invalid count: must be between 1 and 100");
        }
    }
    if (tokens.size() >= 5) {
        int ttlArg = parseIntegerArgument(tokens[4], "ttl");
        if (ttlArg <= 0 || ttlArg > 255) {
            throw std::runtime_error("Invalid ttl: must be between 1 and 255");
        }
        ttl = ttlArg;
    }

    if (host->ipAddress().empty()) {
        std::cout << "[" << host->name()
                  << "] ping failed: host has no IP address. "
                  << "Configure it first with 'ipconfig <ip/cidr> [gateway]'.\n";
        return;
    }

    std::cout << "\nPinging " << target
              << " from " << host->getIP()
              << " with " << 32 << " bytes of data:\n";

    int sent = 0;
    int received = 0;
    long long minMs = -1;
    long long maxMs = 0;
    long long sumMs = 0;

    for (int i = 0; i < count; ++i) {
        host->clearLastIcmpObservation();
        ++sent;

        auto t0 = std::chrono::steady_clock::now();
        bool sendOk = true;
        std::string sendError;
        try {
            host->sendIcmpEchoRequest(target,
                                      static_cast<std::uint8_t>(ttl),
                                      static_cast<std::uint16_t>(i + 1));
        } catch (const std::exception& e) {
            sendOk = false;
            sendError = e.what();
        }
        auto t1 = std::chrono::steady_clock::now();
        long long rtt = std::chrono::duration_cast<std::chrono::milliseconds>(t1 - t0).count();

        if (!sendOk) {
            std::cout << "  Request failed: " << sendError << "\n";
            continue;
        }

        if (!host->hasLastIcmpObservation()) {
            std::cout << "  Request timed out.\n";
            continue;
        }

        const IcmpObservation& obs = host->lastIcmpObservation();
        if (obs.type == IcmpObservationType::EchoReply) {
            std::cout << "Reply from " << obs.sourceIp
                      << ": bytes=" << obs.payloadBytes
                      << " time=" << rtt << "ms"
                      << " TTL=" << static_cast<int>(obs.ttl) << "\n";
            ++received;
            sumMs += rtt;
            if (minMs < 0 || rtt < minMs) minMs = rtt;
            if (rtt > maxMs) maxMs = rtt;
        } else if (obs.type == IcmpObservationType::TimeExceeded) {
            std::cout << "Reply from " << obs.sourceIp
                      << ": TTL expired in transit"
                      << " time=" << rtt << "ms\n";
        } else if (obs.type == IcmpObservationType::DestinationUnreachable) {
            std::cout << "Reply from " << obs.sourceIp
                      << ": Destination host unreachable"
                      << " (code=" << static_cast<int>(obs.code) << ")"
                      << " time=" << rtt << "ms\n";
        } else {
            std::cout << "  Unhandled ICMP observation: "
                      << icmpObservationLabel(obs.type) << "\n";
        }
    }

    std::cout << "\nPing statistics for " << target << ":\n";
    int lost = sent - received;
    int lossPct = sent > 0 ? (lost * 100) / sent : 0;
    std::cout << "    Packets: Sent = " << sent
              << ", Received = " << received
              << ", Lost = " << lost
              << " (" << lossPct << "% loss),\n";
    if (received > 0) {
        long long avg = sumMs / received;
        std::cout << "Approximate round trip times in milli-seconds:\n";
        std::cout << "    Minimum = " << minMs
                  << "ms, Maximum = " << maxMs
                  << "ms, Average = " << avg << "ms\n";
    }
    std::cout << std::flush;
}

void CLI::cmdHostTraceroute(Host* host, const Tokens& tokens) {
    if (tokens.size() < 3) {
        std::cout << "Usage: " << host->name()
                  << " traceroute <ip> [max_hops]\n";
        return;
    }

    const std::string& target = tokens[2];

    int maxHops = 30;
    if (tokens.size() >= 4) {
        int hopsArg = parseIntegerArgument(tokens[3], "max_hops");
        if (hopsArg <= 0 || hopsArg > 64) {
            throw std::runtime_error("Invalid max_hops: must be between 1 and 64");
        }
        maxHops = hopsArg;
    }

    if (host->ipAddress().empty()) {
        std::cout << "[" << host->name()
                  << "] traceroute failed: host has no IP address. "
                  << "Configure it first with 'ipconfig <ip/cidr> [gateway]'.\n";
        return;
    }

    std::cout << "\nTracing route to " << target
              << " from " << host->getIP()
              << " over a maximum of " << maxHops << " hops:\n\n";

    bool reached = false;

    for (int ttl = 1; ttl <= maxHops; ++ttl) {
        host->clearLastIcmpObservation();
        auto t0 = std::chrono::steady_clock::now();
        bool sendOk = true;
        std::string sendError;
        try {
            host->sendIcmpEchoRequest(target,
                                      static_cast<std::uint8_t>(ttl),
                                      static_cast<std::uint16_t>(ttl));
        } catch (const std::exception& e) {
            sendOk = false;
            sendError = e.what();
        }
        auto t1 = std::chrono::steady_clock::now();
        long long rtt = std::chrono::duration_cast<std::chrono::milliseconds>(t1 - t0).count();

        std::cout << " " << std::setw(2) << ttl;

        if (!sendOk) {
            std::cout << "   error: " << sendError << "\n";
            return;
        }

        if (!host->hasLastIcmpObservation()) {
            std::cout << "   *        Request timed out.\n";
            continue;
        }

        const IcmpObservation& obs = host->lastIcmpObservation();
        std::cout << "   " << std::setw(5) << rtt << " ms"
                  << "   " << obs.sourceIp;

        if (obs.type == IcmpObservationType::EchoReply) {
            std::cout << "   [target reached]";
            std::cout << "\n";
            reached = true;
            break;
        } else if (obs.type == IcmpObservationType::DestinationUnreachable) {
            std::cout << "   !H (Destination Unreachable, code="
                      << static_cast<int>(obs.code) << ")";
            std::cout << "\n";
            reached = true;
            break;
        } else if (obs.type == IcmpObservationType::TimeExceeded) {
            std::cout << "\n";
        } else {
            std::cout << "   (" << icmpObservationLabel(obs.type) << ")";
            std::cout << "\n";
        }
    }

    if (!reached) {
        std::cout << "\nTrace stopped after " << maxHops
                  << " hops without reaching " << target << ".\n";
    } else {
        std::cout << "\nTrace complete.\n";
    }
    std::cout << std::flush;
}

void CLI::broadcastRipUpdates(const std::string& reason) const {
    std::vector<Node*> routers = topology_->routers();
    if (routers.empty()) return;

    std::cout << "[RIP] Auto update after " << reason << "\n";
    for (Node* node : routers) {
        auto* router = dynamic_cast<Router*>(node);
        if (!router) continue;
        router->sendRipUpdate();
    }
}

} // namespace magi
