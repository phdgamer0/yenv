#include "yenv/utils.hpp"
#include <iostream>
#include <cstdlib>
#include <sys/stat.h>
#include <unistd.h>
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
    int res = system(cmd.c_str());
    return res == 0;
}

bool execCommand(const std::string& cmd, bool silent) {
    std::string final_cmd = cmd;
    if (silent) {
        final_cmd += " > /dev/null 2>&1";
    }
    int res = system(final_cmd.c_str());
    return res == 0;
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
    return execCommand("mkdir -p \"" + path + "\"", true);
}

std::string getGlobalDir() {
    const char* home = getenv("HOME");
    if (!home) return "/tmp/.yenv";
    return std::string(home) + "/.yenv";
}

}
}
