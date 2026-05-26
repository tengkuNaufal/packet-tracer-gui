#include "core/topology.hpp"

#include "core/interface.hpp"
#include "layer2/ethernet.hpp"
#include "layer2/host.hpp"
#include "layer2/switch.hpp"
#include "layer3/ipv4.hpp"
#include "layer3/router.hpp"
#include "lib/json.hpp"

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <ostream>
#include <set>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace magi {

namespace {

struct EndpointSpec {
    std::string name;
    int port;
};

EndpointSpec parseEndpointSpec(const std::string& spec) {
    auto colon = spec.find(':');
    if (colon == std::string::npos) {
        return EndpointSpec{spec, -1};
    }
    std::string name = spec.substr(0, colon);
    std::string portStr = spec.substr(colon + 1);
    if (name.empty() || portStr.empty()) {
        throw std::runtime_error("Invalid endpoint specification: " + spec);
    }
    std::size_t consumed = 0;
    int port = 0;
    try {
        port = std::stoi(portStr, &consumed);
    } catch (const std::exception&) {
        throw std::runtime_error("Invalid port number in endpoint: " + spec);
    }
    if (consumed != portStr.size() || port <= 0) {
        throw std::runtime_error("Invalid port number in endpoint: " + spec);
    }
    return EndpointSpec{std::move(name), port};
}

void validateNodeName(const std::string& name) {
    if (name.empty()) {
        throw std::runtime_error("Node name cannot be empty");
    }
    if (name.find_first_of(": \t\r\n") != std::string::npos) {
        throw std::runtime_error(
            "Node name cannot contain ':' or whitespace: " + name);
    }
}

std::string vlanLabel(int vlanId) {
    if (vlanId == EthernetFrame::kNoVlan) return "-";
    return std::to_string(vlanId);
}

void validateRouterInterfaceConfig(const std::string& routerName,
                                   const RouterInterfaceConfig& cfg) {
    if (cfg.port <= 0) {
        throw std::runtime_error("Router " + routerName +
                                 " interface port must be positive");
    }
    if (cfg.ipAddress.empty()) {
        throw std::runtime_error("Router " + routerName +
                                 " interface on port " + std::to_string(cfg.port) +
                                 " is missing ip_address");
    }
    if (cfg.vlanId != EthernetFrame::kNoVlan &&
        (cfg.vlanId < 1 || cfg.vlanId > 4094)) {
        throw std::runtime_error("Router " + routerName +
                                 " interface on port " + std::to_string(cfg.port) +
                                 ": vlan_id must be in 1..4094");
    }
    try {
        (void)IPv4Packet::ipToUint32(cfg.ipAddress);
        (void)IPv4Packet::prefixLength(cfg.ipAddress);
    } catch (const std::exception& e) {
        throw std::runtime_error("Router " + routerName +
                                 " interface on port " + std::to_string(cfg.port) +
                                 ": invalid ip/cidr '" + cfg.ipAddress +
                                 "' (" + e.what() + ")");
    }
}

void validateRouteEntry(const std::string& routerName,
                        const RouteEntry& entry) {
    if (entry.destination.empty()) {
        throw std::runtime_error("Router " + routerName +
                                 " route is missing destination");
    }
    if (entry.interfacePort <= 0) {
        throw std::runtime_error("Router " + routerName +
                                 " route to '" + entry.destination +
                                 "' must specify a positive interface port");
    }
    if (entry.vlanId != EthernetFrame::kNoVlan &&
        (entry.vlanId < 1 || entry.vlanId > 4094)) {
        throw std::runtime_error("Router " + routerName +
                                 " route to '" + entry.destination +
                                 "': vlan_id must be in 1..4094");
    }
    try {
        (void)IPv4Packet::ipToUint32(entry.destination);
        (void)IPv4Packet::prefixLength(entry.destination);
        if (!entry.nextHop.empty() && entry.nextHop != "0.0.0.0") {
            (void)IPv4Packet::ipToUint32(entry.nextHop);
        }
    } catch (const std::exception& e) {
        throw std::runtime_error("Router " + routerName +
                                 " route to '" + entry.destination +
                                 "': invalid IP (" + e.what() + ")");
    }
}

std::string normalizeProtocol(const std::string& raw) {
    std::string lower;
    lower.reserve(raw.size());
    for (char ch : raw) {
        lower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
    }
    return lower;
}

void validateApplicationConfig(const ApplicationConfig& cfg) {
    if (cfg.hostName.empty()) {
        throw std::runtime_error("Application entry is missing host name");
    }
    std::string protocol = normalizeProtocol(cfg.protocol);
    if (protocol != "tcp" && protocol != "udp") {
        throw std::runtime_error("Application protocol must be 'tcp' or 'udp' (got '" +
                                 cfg.protocol + "') for host " + cfg.hostName);
    }
    if (cfg.port <= 0 || cfg.port > 65535) {
        throw std::runtime_error("Application port out of range for host " +
                                 cfg.hostName + ": " + std::to_string(cfg.port));
    }
}

std::string formatEndpoint(const Interface* iface) {
    NodeType type = iface->node()->type();
    if (type == NodeType::Host && iface->portNumber() == 1) {
        return iface->node()->name();
    }
    return iface->node()->name() + ":" + std::to_string(iface->portNumber());
}

std::string dotEscape(const std::string& text) {
    std::string out;
    out.reserve(text.size());
    for (char ch : text) {
        switch (ch) {
            case '\\': out += "\\\\"; break;
            case '"': out += "\\\""; break;
            case '\n': out += "\\n"; break;
            case '\r': break;
            default: out += ch; break;
        }
    }
    return out;
}

std::string dotHtmlEscape(const std::string& text) {
    std::string out;
    out.reserve(text.size());
    for (char ch : text) {
        switch (ch) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '"': out += "&quot;"; break;
            case '\'': out += "&apos;"; break;
            default: out += ch; break;
        }
    }
    return out;
}

std::string dotId(const std::string& name, const std::string& suffix) {
    std::string id = "node_";
    for (char ch : name) {
        if (std::isalnum(static_cast<unsigned char>(ch))) {
            id.push_back(ch);
        } else {
            id.push_back('_');
        }
    }
    id += "_" + suffix;
    return id;
}

std::string dotQuoted(const std::string& text) {
    return "\"" + dotEscape(text) + "\"";
}

std::string shellQuoted(const std::string& text) {
    std::string out = "\"";
    for (char ch : text) {
        if (ch == '"') {
            out += "\\\"";
        } else {
            out += ch;
        }
    }
    out += '"';
    return out;
}

std::string lowercase(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

std::string extensionOf(const std::string& filename) {
    std::size_t dot = filename.find_last_of('.');
    if (dot == std::string::npos) return "";
    return lowercase(filename.substr(dot + 1));
}

bool graphvizDotAvailable() {
#ifdef _WIN32
    return std::system("dot -V >NUL 2>NUL") == 0;
#else
    return std::system("dot -V >/dev/null 2>&1") == 0;
#endif
}

const char* iconLabel(NodeType type) {
    switch (type) {
        case NodeType::Host:
            return "H";
        case NodeType::Switch:
            return "SW";
        case NodeType::Router:
            return "R";
    }
    return "?";
}

const char* graphvizShape(NodeType type) {
    switch (type) {
        case NodeType::Host:
            return "circle";
        case NodeType::Switch:
            return "box";
        case NodeType::Router:
            return "hexagon";
    }
    return "ellipse";
}

const char* graphvizFill(NodeType type) {
    switch (type) {
        case NodeType::Host:
            return "#e8f5e9";
        case NodeType::Switch:
            return "#e3f2fd";
        case NodeType::Router:
            return "#fff3e0";
    }
    return "#f5f5f5";
}

const char* graphvizStroke(NodeType type) {
    switch (type) {
        case NodeType::Host:
            return "#2e7d32";
        case NodeType::Switch:
            return "#1565c0";
        case NodeType::Router:
            return "#ef6c00";
    }
    return "#616161";
}

const char* graphvizText(NodeType type) {
    switch (type) {
        case NodeType::Host:
            return "#1b5e20";
        case NodeType::Switch:
            return "#0d47a1";
        case NodeType::Router:
            return "#bf360c";
    }
    return "#263238";
}

const char* graphvizIconStyle(NodeType type) {
    if (type == NodeType::Switch) {
        return "rounded,filled";
    }
    return "filled";
}

std::string htmlInfoLabel(const std::vector<std::string>& lines) {
    std::ostringstream html;
    html << "<<TABLE BORDER=\"0\" CELLBORDER=\"0\" CELLSPACING=\"0\" CELLPADDING=\"4\">";
    for (std::size_t i = 0; i < lines.size(); ++i) {
        html << "<TR><TD ALIGN=\"LEFT\">";
        if (i == 0) {
            html << "<B>" << dotHtmlEscape(lines[i]) << "</B>";
        } else {
            html << "<FONT POINT-SIZE=\"10\">"
                 << dotHtmlEscape(lines[i])
                 << "</FONT>";
        }
        html << "</TD></TR>";
    }
    html << "</TABLE>>";
    return html.str();
}

} // namespace

Topology::Topology() = default;
Topology::~Topology() {
    clear();
}

Node* Topology::createHost(const std::string& name,
                           std::string ipAddress,
                           std::string defaultGateway) {
    validateNodeName(name);
    if (nodes_.count(name)) {
        throw std::runtime_error("Node already exists: " + name);
    }
    auto host = std::make_shared<Host>(name, ipAddress, defaultGateway);
    Host* rawHost = host.get();
    Node* raw = host.get();
    nodes_.emplace(name, std::move(host));
    hostMeta_[name] = HostMetadata{std::move(ipAddress), std::move(defaultGateway)};
    rawHost->setServiceTickHook([this]() { this->pollAllL7Services(); });
    return raw;
}

Node* Topology::createSwitch(const std::string& name,
                             int numPorts,
                             std::vector<VlanConfig> vlans) {
    validateNodeName(name);
    if (nodes_.count(name)) {
        throw std::runtime_error("Node already exists: " + name);
    }
    if (numPorts <= 0) {
        throw std::invalid_argument("Switch must have at least one port");
    }
    for (const auto& v : vlans) {
        if (v.port < 1 || v.port > numPorts) {
            throw std::runtime_error("Switch " + name + " VLAN config references "
                                     "out-of-range port " + std::to_string(v.port));
        }
    }
    auto sw = std::make_shared<Switch>(name, numPorts);
    for (const auto& v : vlans) {
        if (v.mode == "trunk") {
            sw->setTrunkPort(v.port);
        } else {
            sw->setAccessPort(v.port, v.vlanId);
        }
    }
    Node* raw = sw.get();
    nodes_.emplace(name, std::move(sw));
    switchMeta_[name] = SwitchMetadata{numPorts, std::move(vlans)};
    return raw;
}

Node* Topology::createRouter(const std::string& name,
                             std::vector<RouterInterfaceConfig> interfaces,
                             std::vector<RouteEntry> routingTable) {
    validateNodeName(name);
    if (nodes_.count(name)) {
        throw std::runtime_error("Node already exists: " + name);
    }
    std::set<std::pair<int, int>> seenInterfaces;
    for (const auto& cfg : interfaces) {
        validateRouterInterfaceConfig(name, cfg);
        auto key = std::make_pair(cfg.port, cfg.vlanId);
        if (!seenInterfaces.insert(key).second) {
            throw std::runtime_error("Router " + name +
                                     " has duplicate interface on port " +
                                     std::to_string(cfg.port) +
                                     " VLAN " + vlanLabel(cfg.vlanId));
        }
    }
    for (const auto& entry : routingTable) {
        validateRouteEntry(name, entry);
    }

    auto router = std::make_shared<Router>(name);
    for (const auto& cfg : interfaces) {
        router->addRoutedInterface(cfg.port, cfg.ipAddress, cfg.vlanId);
    }
    for (const auto& entry : routingTable) {
        router->addRoute(entry.destination,
                         entry.nextHop,
                         entry.interfacePort,
                         entry.vlanId);
    }

    Node* raw = router.get();
    nodes_.emplace(name, std::move(router));
    routerMeta_[name] = RouterMetadata{std::move(interfaces), std::move(routingTable)};
    return raw;
}

bool Topology::removeNode(const std::string& name) {
    auto it = nodes_.find(name);
    if (it == nodes_.end()) return false;

    Node* node = it->second.get();
    auto removed = std::remove_if(links_.begin(), links_.end(),
        [node](const std::unique_ptr<Link>& link) {
            bool touches =
                (link->interfaceA() && link->interfaceA()->node() == node) ||
                (link->interfaceB() && link->interfaceB()->node() == node);
            if (touches) link->disconnect();
            return touches;
        });
    links_.erase(removed, links_.end());

    nodes_.erase(it);
    hostMeta_.erase(name);
    switchMeta_.erase(name);
    routerMeta_.erase(name);
    applications_.erase(
        std::remove_if(applications_.begin(), applications_.end(),
            [&name](const ApplicationConfig& app) {
                return app.hostName == name;
            }),
        applications_.end());
    return true;
}

Node* Topology::getNode(const std::string& name) const {
    auto it = nodes_.find(name);
    return it != nodes_.end() ? it->second.get() : nullptr;
}

bool Topology::hasNode(const std::string& name) const {
    return nodes_.count(name) > 0;
}

Link* Topology::link(const std::string& deviceA, int portA,
                     const std::string& deviceB, int portB,
                     int delayMs, std::size_t mtu) {
    Node* a = getNode(deviceA);
    Node* b = getNode(deviceB);
    if (!a) throw std::runtime_error("Unknown device: " + deviceA);
    if (!b) throw std::runtime_error("Unknown device: " + deviceB);
    if (a == b && portA == portB) {
        throw std::runtime_error("Cannot link an interface to itself");
    }

    auto resolveInterface = [this](Node* node, int port) -> Interface* {
        if (node->type() == NodeType::Host && port != 1) {
            throw std::runtime_error(node->name() +
                ": host interfaces are limited to port 1");
        }
        if (node->type() == NodeType::Switch) {
            const auto* meta = switchMeta(node->name());
            if (meta && (port < 1 || port > meta->numPorts)) {
                throw std::runtime_error(node->name() + ": port " +
                    std::to_string(port) + " is out of range (1.." +
                    std::to_string(meta->numPorts) + ")");
            }
        }
        Interface* iface = node->getInterface(port);
        if (!iface) iface = node->addInterface(port);
        return iface;
    };

    Interface* ifaceA = resolveInterface(a, portA);
    Interface* ifaceB = resolveInterface(b, portB);

    if (ifaceA->isConnected()) {
        throw std::runtime_error(deviceA + ":" + std::to_string(portA) + " is already connected");
    }
    if (ifaceB->isConnected()) {
        throw std::runtime_error(deviceB + ":" + std::to_string(portB) + " is already connected");
    }

    auto linkPtr = std::make_unique<Link>(ifaceA, ifaceB, delayMs, mtu);
    Link* raw = linkPtr.get();
    links_.push_back(std::move(linkPtr));
    return raw;
}

Link* Topology::link(const std::string& endpointA,
                     const std::string& endpointB,
                     int delayMs, std::size_t mtu) {
    EndpointSpec a = parseEndpointSpec(endpointA);
    EndpointSpec b = parseEndpointSpec(endpointB);
    Node* nodeA = getNode(a.name);
    Node* nodeB = getNode(b.name);
    if (!nodeA) throw std::runtime_error("Unknown device: " + a.name);
    if (!nodeB) throw std::runtime_error("Unknown device: " + b.name);

    auto isReserved = [](int port, const std::vector<int>& reserved) {
        return std::find(reserved.begin(), reserved.end(), port) != reserved.end();
    };

    auto firstAvailablePort = [this, &isReserved](Node* node,
                                                  const std::vector<int>& reserved) -> int {
        if (node->type() == NodeType::Host) {
            if (isReserved(1, reserved)) {
                throw std::runtime_error(node->name() + ": no available host interface");
            }
            return 1;
        }

        if (node->type() == NodeType::Switch) {
            const auto* meta = switchMeta(node->name());
            int maxPorts = meta ? meta->numPorts : 24;
            for (int port = 1; port <= maxPorts; ++port) {
                if (isReserved(port, reserved)) continue;
                Interface* iface = node->getInterface(port);
                if (!iface || !iface->isConnected()) return port;
            }
            throw std::runtime_error(node->name() + ": no available switch port");
        }

        for (int port = 1; port <= 1024; ++port) {
            if (isReserved(port, reserved)) continue;
            Interface* iface = node->getInterface(port);
            if (!iface || !iface->isConnected()) return port;
        }
        throw std::runtime_error(node->name() + ": no available router interface");
    };

    std::vector<int> reservedForA;
    if (nodeA == nodeB && b.port > 0) reservedForA.push_back(b.port);
    int portA = (a.port < 0) ? firstAvailablePort(nodeA, reservedForA) : a.port;

    std::vector<int> reservedForB;
    if (nodeA == nodeB) reservedForB.push_back(portA);
    int portB = (b.port < 0) ? firstAvailablePort(nodeB, reservedForB) : b.port;

    return link(a.name, portA, b.name, portB, delayMs, mtu);
}

bool Topology::unlink(const std::string& deviceA, int portA,
                      const std::string& deviceB, int portB) {
    Node* a = getNode(deviceA);
    Node* b = getNode(deviceB);
    if (!a || !b) return false;

    Interface* ifaceA = a->getInterface(portA);
    Interface* ifaceB = b->getInterface(portB);
    if (!ifaceA || !ifaceB) return false;

    auto it = std::find_if(links_.begin(), links_.end(),
        [ifaceA, ifaceB](const std::unique_ptr<Link>& link) {
            return link->connects(ifaceA, ifaceB);
        });
    if (it == links_.end()) return false;

    auto purgeRouterRipRoutes = [](Interface* iface) {
        if (!iface || !iface->node()) return;
        if (iface->node()->type() != NodeType::Router) return;
        auto* router = static_cast<Router*>(iface->node());
        router->purgeRipRoutesForInterface(iface->portNumber());
    };
    purgeRouterRipRoutes(ifaceA);
    purgeRouterRipRoutes(ifaceB);

    (*it)->disconnect();
    links_.erase(it);
    return true;
}

bool Topology::unlink(const std::string& endpointA, const std::string& endpointB) {
    EndpointSpec a = parseEndpointSpec(endpointA);
    EndpointSpec b = parseEndpointSpec(endpointB);
    Node* nodeA = getNode(a.name);
    Node* nodeB = getNode(b.name);
    if (!nodeA || !nodeB) return false;

    auto findConnectedImplicitPort = [this](Node* node, Node* peer) -> int {
        if (node->type() == NodeType::Host) return 1;

        int upperBound = 1024;
        if (node->type() == NodeType::Switch) {
            const auto* meta = switchMeta(node->name());
            upperBound = meta ? meta->numPorts : 24;
        }

        for (int port = 1; port <= upperBound; ++port) {
            Interface* iface = node->getInterface(port);
            if (!iface || !iface->isConnected() || !iface->link()) continue;
            Interface* other = iface->link()->oppositeOf(iface);
            if (other && other->node() == peer) return port;
        }
        return -1;
    };

    int portA = (a.port < 0) ? findConnectedImplicitPort(nodeA, nodeB) : a.port;
    int portB = (b.port < 0) ? findConnectedImplicitPort(nodeB, nodeA) : b.port;
    if (portA < 0 || portB < 0) return false;
    return unlink(a.name, portA, b.name, portB);
}

void Topology::clear() {
    for (auto& l : links_) l->disconnect();
    links_.clear();
    nodes_.clear();
    hostMeta_.clear();
    switchMeta_.clear();
    routerMeta_.clear();
    applications_.clear();
}

std::vector<Node*> Topology::hosts() const {
    std::vector<Node*> result;
    for (const auto& entry : nodes_) {
        if (entry.second->type() == NodeType::Host) {
            result.push_back(entry.second.get());
        }
    }
    return result;
}

std::vector<Node*> Topology::switches() const {
    std::vector<Node*> result;
    for (const auto& entry : nodes_) {
        if (entry.second->type() == NodeType::Switch) {
            result.push_back(entry.second.get());
        }
    }
    return result;
}

std::vector<Node*> Topology::routers() const {
    std::vector<Node*> result;
    for (const auto& entry : nodes_) {
        if (entry.second->type() == NodeType::Router) {
            result.push_back(entry.second.get());
        }
    }
    return result;
}

const std::vector<std::unique_ptr<Link>>& Topology::links() const {
    return links_;
}

const HostMetadata* Topology::hostMeta(const std::string& name) const {
    auto it = hostMeta_.find(name);
    return it != hostMeta_.end() ? &it->second : nullptr;
}

const SwitchMetadata* Topology::switchMeta(const std::string& name) const {
    auto it = switchMeta_.find(name);
    return it != switchMeta_.end() ? &it->second : nullptr;
}

const RouterMetadata* Topology::routerMeta(const std::string& name) const {
    auto it = routerMeta_.find(name);
    return it != routerMeta_.end() ? &it->second : nullptr;
}

const std::vector<ApplicationConfig>& Topology::applications() const {
    return applications_;
}

void Topology::addApplication(const ApplicationConfig& cfg) {
    ApplicationConfig normalized = cfg;
    normalized.protocol = normalizeProtocol(cfg.protocol);
    validateApplicationConfig(normalized);

    auto* host = dynamic_cast<Host*>(getNode(normalized.hostName));
    if (!host) {
        throw std::runtime_error("Application references unknown host: " +
                                 normalized.hostName);
    }

    for (const auto& existing : applications_) {
        if (existing.hostName == normalized.hostName &&
            existing.protocol == normalized.protocol &&
            existing.port == normalized.port) {
            return;
        }
    }

    bool started = false;
    if (normalized.protocol == "tcp") {
        started = host->tcpListen(static_cast<std::uint16_t>(normalized.port));
    } else {
        started = host->udpListen(static_cast<std::uint16_t>(normalized.port));
    }

    if (started) {
        applications_.push_back(std::move(normalized));
    }
}

bool Topology::removeApplication(const std::string& hostName,
                                 const std::string& protocol,
                                 int port) {
    std::string normalized = normalizeProtocol(protocol);
    auto it = std::find_if(applications_.begin(), applications_.end(),
        [&](const ApplicationConfig& cfg) {
            return cfg.hostName == hostName &&
                   cfg.protocol == normalized &&
                   cfg.port == port;
        });
    if (it == applications_.end()) return false;
    applications_.erase(it);
    return true;
}

void Topology::updateHostMetadata(const std::string& name,
                                  const std::string& ipAddress,
                                  const std::string& defaultGateway) {
    auto it = hostMeta_.find(name);
    if (it == hostMeta_.end()) {
        throw std::runtime_error("Unknown host: " + name);
    }
    it->second.ipAddress = ipAddress;
    it->second.defaultGateway = defaultGateway;
}

void Topology::updateSwitchVlan(const std::string& name, const VlanConfig& cfg) {
    auto it = switchMeta_.find(name);
    if (it == switchMeta_.end()) {
        throw std::runtime_error("Unknown switch: " + name);
    }
    auto& vlans = it->second.vlans;
    for (auto& existing : vlans) {
        if (existing.port == cfg.port) {
            existing = cfg;
            return;
        }
    }
    vlans.push_back(cfg);
}

void Topology::updateRouterInterface(const std::string& name,
                                     const RouterInterfaceConfig& cfg) {
    auto it = routerMeta_.find(name);
    if (it == routerMeta_.end()) {
        throw std::runtime_error("Unknown router: " + name);
    }
    validateRouterInterfaceConfig(name, cfg);

    auto* router = dynamic_cast<Router*>(getNode(name));
    if (!router) {
        throw std::runtime_error("Router " + name + " is not initialized");
    }

    auto& interfaces = it->second.interfaces;
    for (auto& existing : interfaces) {
        if (existing.port == cfg.port && existing.vlanId == cfg.vlanId) {
            existing = cfg;
            router->removeRoutedInterface(cfg.port);
            router->addRoutedInterface(cfg.port, cfg.ipAddress, cfg.vlanId);
            return;
        }
    }
    interfaces.push_back(cfg);
    router->addRoutedInterface(cfg.port, cfg.ipAddress, cfg.vlanId);
}

void Topology::updateRouterRoute(const std::string& name, const RouteEntry& entry) {
    auto it = routerMeta_.find(name);
    if (it == routerMeta_.end()) {
        throw std::runtime_error("Unknown router: " + name);
    }
    validateRouteEntry(name, entry);

    auto* router = dynamic_cast<Router*>(getNode(name));
    if (!router) {
        throw std::runtime_error("Router " + name + " is not initialized");
    }

    auto& routes = it->second.routingTable;
    for (auto& existing : routes) {
        if (existing.destination == entry.destination) {
            existing = entry;
            router->clearRoutingTable();
            for (const auto& r : routes) {
                router->addRoute(r.destination, r.nextHop, r.interfacePort, r.vlanId);
            }
            return;
        }
    }
    routes.push_back(entry);
    router->addRoute(entry.destination, entry.nextHop,
                     entry.interfacePort, entry.vlanId);
}

bool Topology::removeRouterRoute(const std::string& name,
                                 const std::string& destination) {
    auto it = routerMeta_.find(name);
    if (it == routerMeta_.end()) return false;

    auto* router = dynamic_cast<Router*>(getNode(name));
    if (!router) return false;

    auto& routes = it->second.routingTable;
    auto removed = std::remove_if(routes.begin(), routes.end(),
        [&destination](const RouteEntry& r) {
            return r.destination == destination;
        });
    if (removed == routes.end()) return false;

    routes.erase(removed, routes.end());
    router->clearRoutingTable();
    for (const auto& r : routes) {
        router->addRoute(r.destination, r.nextHop, r.interfacePort, r.vlanId);
    }
    return true;
}

void Topology::print(std::ostream& out) const {
    auto hostList = hosts();
    auto switchList = switches();
    auto routerList = routers();

    out << "Topology snapshot\n";
    out << "  Hosts (" << hostList.size() << "):\n";
    for (Node* h : hostList) {
        const auto* meta = hostMeta(h->name());
        out << "    - " << h->name();
        if (meta && !meta->ipAddress.empty()) out << "  ip=" << meta->ipAddress;
        if (meta && !meta->defaultGateway.empty()) out << "  gw=" << meta->defaultGateway;
        if (Interface* iface = h->getInterface(1)) {
            out << "  mac=" << iface->macAddress();
        }
        out << '\n';
    }

    out << "  Switches (" << switchList.size() << "):\n";
    for (Node* s : switchList) {
        const auto* meta = switchMeta(s->name());
        out << "    - " << s->name();
        if (meta) out << "  ports=" << meta->numPorts;
        out << '\n';
        if (meta) {
            for (const auto& v : meta->vlans) {
                out << "        port " << v.port << " " << v.mode;
                if (v.mode == "access") out << " vlan=" << v.vlanId;
                out << '\n';
            }
        }
    }

    out << "  Routers (" << routerList.size() << "):\n";
    for (Node* r : routerList) {
        const auto* meta = routerMeta(r->name());
        out << "    - " << r->name() << '\n';
        if (meta) {
            for (const auto& iface : meta->interfaces) {
                out << "        port " << iface.port
                    << " ip=" << iface.ipAddress
                    << " vlan=" << vlanLabel(iface.vlanId);
                if (Interface* intf = r->getInterface(iface.port)) {
                    out << " mac=" << intf->macAddress();
                }
                out << '\n';
            }
            if (!meta->routingTable.empty()) {
                out << "        routing table:\n";
                for (const auto& rt : meta->routingTable) {
                    out << "          " << rt.destination
                        << " via "
                        << (rt.nextHop.empty() ? "connected" : rt.nextHop)
                        << " (port " << rt.interfacePort
                        << ", vlan " << vlanLabel(rt.vlanId) << ")\n";
                }
            }
        }
    }

    out << "  Links (" << links_.size() << "):\n";
    for (const auto& l : links_) {
        Interface* a = l->interfaceA();
        Interface* b = l->interfaceB();
        if (!a || !b) continue;
        out << "    - " << formatEndpoint(a)
            << " <-> " << formatEndpoint(b)
            << "  delay=" << l->delayMs() << "ms"
            << "  mtu=" << l->mtu() << "B\n";
    }

    if (!applications_.empty()) {
        out << "  Applications (" << applications_.size() << "):\n";
        for (const auto& app : applications_) {
            out << "    - " << app.hostName
                << " " << app.protocol
                << ":" << app.port << '\n';
        }
    }
}

void Topology::exportVisualization(const std::string& filename) const {
    std::string extension = extensionOf(filename);
    if (extension != "svg" && extension != "png") {
        throw std::runtime_error(
            "Unsupported visualization format: expected .svg or .png");
    }
    if (!graphvizDotAvailable()) {
        throw std::runtime_error(
            "Graphviz 'dot' is required for visualize. Install Graphviz and "
            "make sure 'dot' is available in PATH.");
    }

    const std::string dotFilename = filename + ".dot.tmp";
    std::ofstream out(dotFilename);
    if (!out.is_open()) {
        throw std::runtime_error("Cannot write Graphviz DOT file: " + dotFilename);
    }

    auto allNodes = hosts();
    auto switchList = switches();
    auto routerList = routers();
    allNodes.insert(allNodes.end(), switchList.begin(), switchList.end());
    allNodes.insert(allNodes.end(), routerList.begin(), routerList.end());

    auto infoLinesFor = [&](const Node* node) {
        std::vector<std::string> lines;
        lines.push_back(node->name());

        if (node->type() == NodeType::Host) {
            const auto* meta = hostMeta(node->name());
            if (meta && !meta->ipAddress.empty()) {
                lines.push_back("IP " + meta->ipAddress);
            }
            if (meta && !meta->defaultGateway.empty()) {
                lines.push_back("GW " + meta->defaultGateway);
            }
            if (Interface* iface = node->getInterface(1)) {
                lines.push_back("MAC " + iface->macAddress());
            }
            return lines;
        }

        if (node->type() == NodeType::Switch) {
            const auto* meta = switchMeta(node->name());
            int numPorts = meta ? meta->numPorts : 0;
            lines.push_back("Ports " + std::to_string(numPorts));

            int shown = 0;
            for (int port = 1; port <= numPorts; ++port) {
                Interface* iface = node->getInterface(port);
                if (iface == nullptr || !iface->isConnected()) continue;
                lines.push_back("p" + std::to_string(port) + " " +
                                iface->macAddress());
                ++shown;
                if (shown == 3) break;
            }
            if (shown == 3) {
                lines.push_back("...");
            }
            return lines;
        }

        const auto* meta = routerMeta(node->name());
        if (meta) {
            for (const auto& cfg : meta->interfaces) {
                lines.push_back("p" + std::to_string(cfg.port) +
                                " " + cfg.ipAddress +
                                " VLAN " + vlanLabel(cfg.vlanId));
            }
            lines.push_back("Routes " +
                            std::to_string(meta->routingTable.size()));
        }
        return lines;
    };

    out << "graph MagiTopology {\n";
    out << "  graph [\n";
    out << "    bgcolor=\"#fafafa\",\n";
    out << "    label=\"Magi Topology\\n" << allNodes.size()
        << " node(s), " << links_.size() << " link(s)\",\n";
    out << "    labelloc=t,\n";
    out << "    fontname=\"Arial Bold\",\n";
    out << "    fontsize=24,\n";
    out << "    fontcolor=\"#263238\",\n";
    out << "    overlap=false,\n";
    out << "    splines=true,\n";
    out << "    sep=\"+34\",\n";
    out << "    pad=0.45,\n";
    out << "    nodesep=0.9,\n";
    out << "    ranksep=1.15,\n";
    out << "    outputorder=edgesfirst\n";
    out << "  ];\n";
    out << "  node [fontname=\"Arial\", margin=0.06];\n";
    out << "  edge [fontname=\"Arial\", fontsize=10, color=\"#78909c\", "
        << "fontcolor=\"#37474f\", penwidth=1.7];\n\n";

    for (const Node* node : allNodes) {
        NodeType type = node->type();
        std::string iconId = dotId(node->name(), "icon");
        std::string infoId = dotId(node->name(), "info");

        out << "  " << dotQuoted(iconId) << " ["
            << "shape=" << graphvizShape(type)
            << ", label=" << dotQuoted(iconLabel(type))
            << ", width=0.82, height=0.82, fixedsize=true"
            << ", fontsize=22, fontname=\"Arial Bold\""
            << ", fontcolor=\"" << graphvizText(type) << "\""
            << ", fillcolor=\"" << graphvizFill(type) << "\""
            << ", color=\"" << graphvizStroke(type) << "\""
            << ", penwidth=2.2, style=\"" << graphvizIconStyle(type) << "\""
            << ", tooltip=" << dotQuoted(node->name())
            << "];\n";

        out << "  " << dotQuoted(infoId) << " ["
            << "shape=box, style=\"rounded,filled\""
            << ", fillcolor=\"#ffffff\", color=\"#cfd8dc\""
            << ", penwidth=1.1, margin=\"0.08,0.05\""
            << ", label=" << htmlInfoLabel(infoLinesFor(node))
            << "];\n";

        out << "  " << dotQuoted(iconId) << " -- " << dotQuoted(infoId)
            << " [style=invis, weight=30, len=0.35];\n\n";
    }

    for (const auto& link : links_) {
        Interface* a = link->interfaceA();
        Interface* b = link->interfaceB();
        if (!a || !b) continue;

        std::string aIcon = dotId(a->node()->name(), "icon");
        std::string bIcon = dotId(b->node()->name(), "icon");
        std::string endpointA = formatEndpoint(a);
        std::string endpointB = formatEndpoint(b);

        out << "  " << dotQuoted(aIcon) << " -- " << dotQuoted(bIcon)
            << " [label=<"
            << dotHtmlEscape(endpointA)
            << " &lt;-&gt; "
            << dotHtmlEscape(endpointB)
            << "<BR/><FONT POINT-SIZE=\"9\">delay="
            << link->delayMs()
            << "ms, MTU "
            << link->mtu()
            << "B</FONT>>"
            << ", tooltip=" << dotQuoted(endpointA + " <-> " + endpointB)
            << ", len=1.8];\n";
    }

    out << "}\n";
    out.close();

    std::string command = "dot -Kneato -T" + extension + " " +
                          shellQuoted(dotFilename) + " -o " +
                          shellQuoted(filename);
    int status = std::system(command.c_str());
    if (status != 0) {
        throw std::runtime_error(
            "Graphviz 'dot' is required for visualize. Install Graphviz and "
            "make sure 'dot' is available in PATH.");
    }

    std::remove(dotFilename.c_str());
}

void Topology::save(const std::string& filename) const {
    json::Value root = json::Value::makeObject();

    json::Value hostsArr = json::Value::makeArray();
    for (Node* h : hosts()) {
        const auto* meta = hostMeta(h->name());
        json::Value entry = json::Value::makeObject();
        entry["name"] = h->name();
        if (meta) {
            if (!meta->ipAddress.empty()) entry["ip_address"] = meta->ipAddress;
            if (!meta->defaultGateway.empty()) entry["default_gateway"] = meta->defaultGateway;
        }
        hostsArr.push(std::move(entry));
    }
    root["hosts"] = std::move(hostsArr);

    json::Value switchesArr = json::Value::makeArray();
    for (Node* s : switches()) {
        const auto* meta = switchMeta(s->name());
        json::Value entry = json::Value::makeObject();
        entry["name"] = s->name();
        if (meta) {
            entry["num_ports"] = meta->numPorts;
            json::Value vlansArr = json::Value::makeArray();
            for (const auto& v : meta->vlans) {
                json::Value vlanEntry = json::Value::makeObject();
                vlanEntry["port"] = v.port;
                vlanEntry["mode"] = v.mode;
                if (v.mode == "access") vlanEntry["vlan_id"] = v.vlanId;
                vlansArr.push(std::move(vlanEntry));
            }
            entry["vlans"] = std::move(vlansArr);
        }
        switchesArr.push(std::move(entry));
    }
    root["switches"] = std::move(switchesArr);

    json::Value routersArr = json::Value::makeArray();
    for (Node* r : routers()) {
        const auto* meta = routerMeta(r->name());
        json::Value entry = json::Value::makeObject();
        entry["name"] = r->name();
        if (meta) {
            json::Value ifsArr = json::Value::makeArray();
            for (const auto& cfg : meta->interfaces) {
                json::Value ifEntry = json::Value::makeObject();
                ifEntry["port"] = cfg.port;
                ifEntry["ip_address"] = cfg.ipAddress;
                if (cfg.vlanId != EthernetFrame::kNoVlan) {
                    ifEntry["vlan_id"] = cfg.vlanId;
                }
                ifsArr.push(std::move(ifEntry));
            }
            entry["interfaces"] = std::move(ifsArr);

            json::Value routesArr = json::Value::makeArray();
            for (const auto& rt : meta->routingTable) {
                json::Value rEntry = json::Value::makeObject();
                rEntry["destination"] = rt.destination;
                rEntry["next_hop"] = rt.nextHop;
                rEntry["interface"] = rt.interfacePort;
                if (rt.vlanId != EthernetFrame::kNoVlan) {
                    rEntry["vlan_id"] = rt.vlanId;
                }
                routesArr.push(std::move(rEntry));
            }
            entry["routing_table"] = std::move(routesArr);
        }
        routersArr.push(std::move(entry));
    }
    root["routers"] = std::move(routersArr);

    json::Value linksArr = json::Value::makeArray();
    for (const auto& l : links_) {
        Interface* a = l->interfaceA();
        Interface* b = l->interfaceB();
        if (!a || !b) continue;
        json::Value entry = json::Value::makeObject();
        json::Value endpoints = json::Value::makeArray();
        endpoints.push(formatEndpoint(a));
        endpoints.push(formatEndpoint(b));
        entry["endpoints"] = std::move(endpoints);
        entry["delay"] = l->delayMs();
        entry["mtu"] = static_cast<int>(l->mtu());
        linksArr.push(std::move(entry));
    }
    root["links"] = std::move(linksArr);

    if (!applications_.empty()) {
        json::Value appsArr = json::Value::makeArray();
        for (const auto& app : applications_) {
            json::Value entry = json::Value::makeObject();
            entry["host"] = app.hostName;
            entry["protocol"] = app.protocol;
            entry["port"] = app.port;
            appsArr.push(std::move(entry));
        }
        root["applications"] = std::move(appsArr);
    }

    root.saveFile(filename, 2);
}

void Topology::applyJson(const json::Value& root) {
    if (root.contains("hosts")) {
        for (const auto& h : root.at("hosts").asArray()) {
            std::string name = h.at("name").asString();
            std::string ip = h.contains("ip_address") ? h.at("ip_address").asString() : "";
            std::string gw = h.contains("default_gateway") ? h.at("default_gateway").asString() : "";
            createHost(name, std::move(ip), std::move(gw));
        }
    }

    if (root.contains("switches")) {
        for (const auto& s : root.at("switches").asArray()) {
            std::string name = s.at("name").asString();
            int numPorts = s.contains("num_ports") ? s.at("num_ports").asInt() : 24;
            std::vector<VlanConfig> vlans;
            if (s.contains("vlans")) {
                for (const auto& v : s.at("vlans").asArray()) {
                    VlanConfig cfg;
                    cfg.port = v.at("port").asInt();
                    cfg.mode = v.at("mode").asString();
                    cfg.vlanId = v.contains("vlan_id") ? v.at("vlan_id").asInt() : 0;
                    vlans.push_back(std::move(cfg));
                }
            }
            createSwitch(name, numPorts, std::move(vlans));
        }
    }

    if (root.contains("routers")) {
        for (const auto& r : root.at("routers").asArray()) {
            std::string name = r.at("name").asString();
            std::vector<RouterInterfaceConfig> ifs;
            if (r.contains("interfaces")) {
                for (const auto& i : r.at("interfaces").asArray()) {
                    RouterInterfaceConfig cfg;
                    cfg.port = i.at("port").asInt();
                    cfg.ipAddress = i.at("ip_address").asString();
                    cfg.vlanId = i.contains("vlan_id")
                        ? i.at("vlan_id").asInt()
                        : EthernetFrame::kNoVlan;
                    ifs.push_back(std::move(cfg));
                }
            }
            std::vector<RouteEntry> routes;
            if (r.contains("routing_table")) {
                for (const auto& rt : r.at("routing_table").asArray()) {
                    RouteEntry e;
                    e.destination = rt.at("destination").asString();
                    e.nextHop = rt.contains("next_hop")
                        ? rt.at("next_hop").asString()
                        : "";
                    e.interfacePort = rt.at("interface").asInt();
                    e.vlanId = rt.contains("vlan_id")
                        ? rt.at("vlan_id").asInt()
                        : EthernetFrame::kNoVlan;
                    routes.push_back(std::move(e));
                }
            }
            createRouter(name, std::move(ifs), std::move(routes));
        }
    }

    if (root.contains("links")) {
        for (const auto& l : root.at("links").asArray()) {
            const auto& endpoints = l.at("endpoints").asArray();
            if (endpoints.size() != 2) {
                throw std::runtime_error("Each link entry must contain exactly 2 endpoints");
            }
            int delay = l.contains("delay") ? l.at("delay").asInt() : 0;
            std::size_t mtu = l.contains("mtu")
                ? static_cast<std::size_t>(l.at("mtu").asInt())
                : 1500;
            link(endpoints[0].asString(), endpoints[1].asString(), delay, mtu);
        }
    }

    if (root.contains("applications")) {
        for (const auto& a : root.at("applications").asArray()) {
            ApplicationConfig cfg;
            cfg.hostName = a.at("host").asString();
            cfg.protocol = a.at("protocol").asString();
            cfg.port = a.at("port").asInt();
            addApplication(cfg);
        }
    }
}

void Topology::load(const std::string& filename) {
    json::Value root = json::Value::loadFile(filename);
    if (!root.isObject()) {
        throw std::runtime_error("Topology JSON root must be an object");
    }

    Topology staging;
    staging.applyJson(root);

    clear();
    nodes_     = std::move(staging.nodes_);
    hostMeta_  = std::move(staging.hostMeta_);
    switchMeta_ = std::move(staging.switchMeta_);
    routerMeta_ = std::move(staging.routerMeta_);
    links_     = std::move(staging.links_);
    applications_ = std::move(staging.applications_);
    installServiceTickHooks();
}

void Topology::pollAllL7Services(int iterations) {
    if (iterations <= 0) iterations = 1;

    for (int i = 0; i < iterations; ++i) {
        std::size_t totalHandled = 0;
        for (const auto& entry : nodes_) {
            auto* host = dynamic_cast<Host*>(entry.second.get());
            if (host == nullptr) continue;

            if (host->dhcpServerRunning()) {
                totalHandled += host->dhcpServerPoll(16);
            }
            if (host->dnsServerRunning()) {
                totalHandled += host->dnsServerPoll(16);
            }
            if (host->httpServerRunning()) {
                totalHandled += host->httpServerPoll(16);
            }
            totalHandled += host->dhcpClientPoll(16);
        }
        if (totalHandled == 0) {
            break;
        }
    }
}

void Topology::installServiceTickHooks() {
    auto hook = [this]() { this->pollAllL7Services(); };
    for (const auto& entry : nodes_) {
        auto* host = dynamic_cast<Host*>(entry.second.get());
        if (host != nullptr) {
            host->setServiceTickHook(hook);
        }
    }
}

} // namespace magi
