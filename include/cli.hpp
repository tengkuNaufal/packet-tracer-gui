#pragma once

#include <memory>
#include <string>
#include <vector>

namespace magi {

class Topology;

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

    void cmdHelp();
    void cmdCreate(const Tokens& tokens);
    void cmdLink(const Tokens& tokens);
    void cmdUnlink(const Tokens& tokens);
    void cmdTopology(const Tokens& tokens);
    void cmdSave(const Tokens& tokens);
    void cmdLoad(const Tokens& tokens);
    void cmdDeviceAction(const Tokens& tokens);

    std::unique_ptr<Topology> topology_;
};

} // namespace magi
