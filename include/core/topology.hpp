#pragma once

#include <iosfwd>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace magi {
namespace json { class Value; }
}

#include "core/link.hpp"
#include "core/node.hpp"

namespace magi {

struct VlanConfig {
    int port = 0;
    std::string mode;
    int vlanId = 0;
};

struct RouterInterfaceConfig {
    int port = 0;
    std::string ipAddress;
    int vlanId = -1;
};

struct RouteEntry {
    std::string destination;
    std::string nextHop;
    int interfacePort = 0;
    int vlanId = -1;
};

struct HostMetadata {
    std::string ipAddress;
    std::string defaultGateway;
};

struct SwitchMetadata {
    int numPorts = 24;
    std::vector<VlanConfig> vlans;
};

struct RouterMetadata {
    std::vector<RouterInterfaceConfig> interfaces;
    std::vector<RouteEntry> routingTable;
};

struct ApplicationConfig {
    std::string hostName;
    std::string protocol;
    int port = 0;
};

class Topology {
public:
    Topology();
    ~Topology();

    Topology(const Topology&) = delete;
    Topology& operator=(const Topology&) = delete;

    Node* createHost(const std::string& name,
                     std::string ipAddress = {},
                     std::string defaultGateway = {});
    Node* createSwitch(const std::string& name,
                       int numPorts = 24,
                       std::vector<VlanConfig> vlans = {});
    Node* createRouter(const std::string& name,
                       std::vector<RouterInterfaceConfig> interfaces = {},
                       std::vector<RouteEntry> routingTable = {});

    bool removeNode(const std::string& name);

    Node* getNode(const std::string& name) const;
    bool hasNode(const std::string& name) const;

    Link* link(const std::string& deviceA, int portA,
               const std::string& deviceB, int portB,
               int delayMs = 0, std::size_t mtu = 1500);
    Link* link(const std::string& endpointA,
               const std::string& endpointB,
               int delayMs = 0, std::size_t mtu = 1500);

    bool unlink(const std::string& deviceA, int portA,
                const std::string& deviceB, int portB);
    bool unlink(const std::string& endpointA, const std::string& endpointB);

    void clear();

    std::vector<Node*> hosts() const;
    std::vector<Node*> switches() const;
    std::vector<Node*> routers() const;
    const std::vector<std::unique_ptr<Link>>& links() const;

    const HostMetadata* hostMeta(const std::string& name) const;
    const SwitchMetadata* switchMeta(const std::string& name) const;
    const RouterMetadata* routerMeta(const std::string& name) const;
    const std::vector<ApplicationConfig>& applications() const;
    void addApplication(const ApplicationConfig& cfg);
    bool removeApplication(const std::string& hostName,
                           const std::string& protocol,
                           int port);

    void updateHostMetadata(const std::string& name,
                            const std::string& ipAddress,
                            const std::string& defaultGateway);
    void updateSwitchVlan(const std::string& name, const VlanConfig& cfg);
    void updateRouterInterface(const std::string& name,
                               const RouterInterfaceConfig& cfg);
    void updateRouterRoute(const std::string& name, const RouteEntry& entry);
    bool removeRouterRoute(const std::string& name,
                           const std::string& destination);

    void print(std::ostream& out) const;
    void exportVisualization(const std::string& filename) const;

    void save(const std::string& filename) const;
    void load(const std::string& filename);

    void pollAllL7Services(int iterations = 4);
    void installServiceTickHooks();

private:
    void applyJson(const json::Value& root);

    std::map<std::string, std::shared_ptr<Node>> nodes_;
    std::map<std::string, HostMetadata> hostMeta_;
    std::map<std::string, SwitchMetadata> switchMeta_;
    std::map<std::string, RouterMetadata> routerMeta_;
    std::vector<std::unique_ptr<Link>> links_;
    std::vector<ApplicationConfig> applications_;
};

} // namespace magi