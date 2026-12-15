#include "yenv/cli.hpp"
#include "yenv/utils.hpp"
#include <filesystem>
#include <iostream>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#ifndef ENABLE_VIRTUAL_TERMINAL_PROCESSING
#define ENABLE_VIRTUAL_TERMINAL_PROCESSING 0x0004
#endif
#endif

int main(int argc, char** argv) {
#ifdef _WIN32
    // UTF-8 output (the ✓ marks) and ANSI colors in the Windows console
    SetConsoleOutputCP(CP_UTF8);
    for (DWORD h : {STD_OUTPUT_HANDLE, STD_ERROR_HANDLE}) {
        HANDLE x = GetStdHandle(h);
        DWORD m = 0;
        if (GetConsoleMode(x, &m)) SetConsoleMode(x, m | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
    }
    // binaries moved aside by an earlier update of a running program
    std::error_code ec;
    for (const auto& e : std::filesystem::directory_iterator(yenv::utils::getGlobalDir() + "/bin", ec))
        if (e.path().extension() == ".old") std::filesystem::remove(e.path(), ec);
#endif
    try {
        return yenv::cli::run(argc, argv);
    } catch (const std::exception& e) {
        std::cerr << "\n\033[1;31mFatal Error: \033[0m" << e.what() << "\n";
        return 1;
    }
}
