#pragma once

#include <memory>
#include <string>
#include <vector>

namespace magi {

class Topology;
class Node;
class Host;
class Switch;
class Router;

class CLI {
public:
    CLI();
    ~CLI();

    CLI(const CLI&) = delete;
    CLI& operator=(const CLI&) = delete;

    int run();
    void loadInitial(const std::string& filename);

private:
    using Tokens = std::vector<std::string>;

    bool handleCommand(const std::string& line);
    bool dispatch(const Tokens& tokens);

    void cmdHelp(const Tokens& tokens);
    void cmdCreate(const Tokens& tokens);
    void cmdRemoveNode(const Tokens& tokens);
    void cmdLink(const Tokens& tokens);
    void cmdUnlink(const Tokens& tokens);
    void cmdTopology(const Tokens& tokens);
    void cmdSave(const Tokens& tokens);
    void cmdLoad(const Tokens& tokens);
    void cmdShow(const Tokens& tokens);
    void cmdVisualize(const Tokens& tokens);
    void cmdClear();
    void cmdReset();
    void cmdVersion();

    void cmdDeviceAction(const Tokens& tokens);
    void cmdHostAction(Host* host, const Tokens& tokens);
    void cmdSwitchAction(Switch* sw, const Tokens& tokens);
    void cmdRouterAction(Router* router, const Tokens& tokens);

    void cmdHostPing(Host* host, const Tokens& tokens);
    void cmdHostTraceroute(Host* host, const Tokens& tokens);

    void printRouter(Node* router) const;
    void broadcastRipUpdates(const std::string& reason) const;

    std::unique_ptr<Topology> topology_;
};

} // namespace magi
