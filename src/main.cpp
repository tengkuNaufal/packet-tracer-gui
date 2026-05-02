#include "cli.hpp"

int main(int argc, char** argv) {
    magi::CLI cli;
    if (argc > 1) {
        cli.loadInitial(argv[1]);
    }
    return cli.run();
}
