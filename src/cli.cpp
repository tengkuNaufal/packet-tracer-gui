#include "cli.hpp"

#include <iostream>
#include <string>

namespace magi {

int CLI::run() {
    std::cout << "Magi System CLI\n";
    std::cout << "Type 'exit' or 'quit' to stop.\n";

    std::string line;
    while (true) {
        std::cout << "Magi> ";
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
    if (line == "exit" || line == "quit") {
        return false;
    }

    if (line.empty()) {
        return true;
    }

    std::cout << "Command belum diimplementasikan: " << line << '\n';
    return true;
}

} // namespace magi
