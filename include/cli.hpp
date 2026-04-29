#pragma once

#include <string>

namespace magi {

class CLI {
public:
    int run();

private:
    bool handleCommand(const std::string& line);
};

} // namespace magi
