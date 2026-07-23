#include "yenv/cli.hpp"
#include <iostream>

int main(int argc, char** argv) {
    try {
        return yenv::cli::run(argc, argv);
    } catch (const std::exception& e) {
        std::cerr << "\n\033[1;31mFatal Error: \033[0m" << e.what() << "\n";
        return 1;
    }
}
