#include "cli.hpp"

#include <cstdlib>
#include <iostream>

int main(int argc, char** argv) {
    if (std::getenv("MAGI_UNBUFFERED")) {
        std::cout.setf(std::ios::unitbuf);
    }

    magi::CLI cli;
    if (argc > 1) {
        cli.loadInitial(argv[1]);
    }
    return cli.run();
}
