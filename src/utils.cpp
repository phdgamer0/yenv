#include "yenv/utils.hpp"
#include <iostream>
#include <cstdlib>
#include <cstdio>
#include <filesystem>
#ifdef _WIN32
#define popen _popen
#define pclose _pclose
#else
#include <sys/wait.h>
#endif
#include <iomanip>

namespace yenv {
namespace utils {

void info(const std::string& msg) {
    std::cout << BOLD << BLUE << ":: " << RESET << msg << "\n";
}

void success(const std::string& msg) {
    std::cout << BOLD << GREEN << "✓ " << RESET << msg << "\n";
}

void warn(const std::string& msg) {
    std::cerr << BOLD << YELLOW << "⚠ " << RESET << msg << "\n";
}

void error(const std::string& msg) {
    std::cerr << BOLD << RED << "✖ " << RESET << msg << "\n";
}

void header(const std::string& msg) {
    std::cout << "\n" << BOLD << MAGENTA << "==> " << msg << RESET << "\n";
}

bool downloadFile(const std::string& url, const std::string& dest) {
    // Cross platform curl execution with exquisite progress bar
    std::string cmd = "curl -L -# -o \"" + dest + "\" \"" + url + "\"";
    std::cout.flush();
    int res = system(cmd.c_str());
    return res == 0;
}

int runCommand(const std::string& cmd) {
    std::cout.flush(); // our header must not appear after the child's output when piped
    std::cerr.flush();
    int res = system(cmd.c_str());
    if (res == -1) return 127;
#ifndef _WIN32
    if (WIFEXITED(res)) return WEXITSTATUS(res);
    if (WIFSIGNALED(res)) return 128 + WTERMSIG(res);
#endif
    return res;
}

bool execCommand(const std::string& cmd, bool silent) {
    std::string final_cmd = cmd;
    if (silent) {
#ifdef _WIN32
        final_cmd += " > NUL 2>&1";
#else
        final_cmd += " > /dev/null 2>&1";
#endif
    }
    return runCommand(final_cmd) == 0;
}

bool isValidName(const std::string& s) {
    if (s.empty()) return false;
    for (unsigned char c : s) {
        if (!isalnum(c) && c != '_' && c != '-') return false;
    }
    return true;
}

bool isValidRef(const std::string& s) {
    if (s.empty() || s[0] == '-' || s.find("..") != std::string::npos) return false;
    for (unsigned char c : s) {
        if (!isalnum(c) && c != '.' && c != '_' && c != '/' && c != '-') return false;
    }
    return true;
}

bool isSafeArg(const std::string& s) {
    return s.find_first_of("\"`$;&|<>\n\r") == std::string::npos;
}

std::string execCommandWithOutput(const std::string& cmd) {
    std::string result;
    result.reserve(4096); // Pre-allocate to improve speed
    FILE* pipe = popen(cmd.c_str(), "r");
    if (!pipe) return result;
    char buffer[4096];
    while (fgets(buffer, sizeof(buffer), pipe) != nullptr) {
        result += buffer;
    }
    pclose(pipe);
    // Trim trailing newline
    if (!result.empty() && result.back() == '\n') result.pop_back();
    return result;
}

bool createDir(const std::string& path) {
    std::error_code ec;
    std::filesystem::create_directories(path, ec);
    return !ec;
}

std::string getGlobalDir() {
#ifdef _WIN32
    const char* home = getenv("USERPROFILE");
    if (!home) home = getenv("HOME");
#else
    const char* home = getenv("HOME");
    if (!home) home = getenv("USERPROFILE");
#endif
    if (!home || !*home) {
        error("Neither HOME nor USERPROFILE is set; using ./.yenv");
        return (std::filesystem::current_path() / ".yenv").string();
    }
    return std::string(home) + "/.yenv";
}

}
}
