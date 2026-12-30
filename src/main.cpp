#include "yenv/cli.hpp"
#include "yenv/utils.hpp"
#include <cstdlib>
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
    // UTF-8 (the ✓ marks, names typed in) and ANSI colors in the Windows console, which keeps its code pages after we are gone: they are put back
    static const UINT oldOut = GetConsoleOutputCP(), oldIn = GetConsoleCP();
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
    std::atexit([] { SetConsoleOutputCP(oldOut); SetConsoleCP(oldIn); });
    for (DWORD h : {STD_OUTPUT_HANDLE, STD_ERROR_HANDLE}) {
        HANDLE x = GetStdHandle(h);
        DWORD m = 0;
        if (GetConsoleMode(x, &m)) SetConsoleMode(x, m | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
    }
    // files moved aside by an earlier update of a running program
    std::error_code ec, ec2;
    for (const char* d : {"/bin", "/lib"})
        for (const auto& e : std::filesystem::directory_iterator(yenv::utils::getGlobalDir() + d, ec))
            if (e.path().extension() == ".old") std::filesystem::remove(e.path(), ec2);
#endif
    try {
        return yenv::cli::run(argc, argv);
    } catch (const std::exception& e) {
        std::cerr << "\n\033[1;31mFatal Error: \033[0m" << e.what() << "\n";
        return 1;
    }
}
