#include "cli.hpp"

#include "core/interface.hpp"
#include "core/link.hpp"
#include "core/node.hpp"
#include "core/topology.hpp"

#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>

namespace magi {

namespace {

constexpr const char* kDefaultTopologyFile = "topology.json";

std::vector<std::string> tokenize(const std::string& line) {
    std::vector<std::string> tokens;
    std::istringstream iss(line);
    std::string token;
    while (iss >> token) tokens.push_back(token);
    return tokens;
}

const char* nodeTypeName(NodeType t) {
    switch (t) {
        case NodeType::Host: return "host";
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
    std::cout << "Magi System CLI - Milestone 0 (Fondasi Simulasi)\n";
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

    if (head == "exit" || head == "quit") return false;
    if (head == "help" || head == "?")    { cmdHelp();           return true; }
    if (head == "create")                  { cmdCreate(tokens);   return true; }
    if (head == "link")                    { cmdLink(tokens);     return true; }
    if (head == "unlink")                  { cmdUnlink(tokens);   return true; }
    if (head == "topology")                { cmdTopology(tokens); return true; }
    if (head == "save")                    { cmdSave(tokens);     return true; }
    if (head == "load")                    { cmdLoad(tokens);     return true; }

    if (topology_->hasNode(head)) {
        cmdDeviceAction(tokens);
        return true;
    }

    std::cout << "Unknown command: " << head << ". Type 'help' to see available commands.\n";
    return true;
}

void CLI::cmdHelp() {
    std::cout <<
        "Topology management:\n"
        "  create <host|switch|router> <name> [num_ports]\n"
        "  link   <dev1[:port]> <dev2[:port]> [delay_ms]\n"
        "  unlink <dev1[:port]> <dev2[:port]>\n"
        "  topology\n"
        "  save   [filename]   (default: topology.json)\n"
        "  load   [filename]   (default: topology.json)\n"
        "  exit | quit\n"
        "\n"
        "Network testing (akan tersedia di Milestone 1+):\n"
        "  <host> ping <ip>\n"
        "  <host> traceroute <ip>\n"
        "  <host> tcp_connect <ip> <port>\n"
        "  <host> http_get <url>\n"
        "  <host> http_server <start|stop> [file]\n"
        "  <host> dhcp_discover\n"
        "  <router> route\n"
        "  <switch> mac\n"
        "  <host|router> arp\n";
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

void CLI::cmdDeviceAction(const Tokens& tokens) {
    if (tokens.size() < 2) {
        std::cout << "Usage: " << tokens[0] << " <action> ...\n";
        return;
    }
    Node* node = topology_->getNode(tokens[0]);
    std::cout << "[" << node->name() << "] (" << nodeTypeName(node->type())
              << ") action '" << tokens[1]
              << "' belum diimplementasikan pada Milestone 0.\n";
}

} // namespace magi
