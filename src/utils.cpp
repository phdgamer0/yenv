#include "yenv/utils.hpp"
#include <iostream>
#include <cstdlib>
#include <cstdio>
#include <filesystem>
#ifndef _WIN32
#include <sys/wait.h>
#include <spawn.h>
#include <fcntl.h>
#include <unistd.h>
#include <cerrno>
extern char** environ;
#endif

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

// Processes run from an argument vector: no shell ever sees these strings.
#ifdef _WIN32
// shortcut: Windows path quotes each arg and rejects embedded quotes; untested, upgrade to CreateProcessW if needed
static bool winLine(const Argv& a, std::string& line) {
    for (const auto& x : a) {
        if (x.find('"') != std::string::npos) return false;
        line += (line.empty() ? "\"" : " \"") + x + "\"";
    }
    return true;
}
int runArgs(const Argv& a) {
    std::cout.flush(); std::cerr.flush();
    std::string line;
    if (a.empty() || !winLine(a, line)) return 127;
    int r = system(("\"" + line + "\"").c_str());
    return r == -1 ? 127 : r;
}
bool captureArgs(const Argv& a, std::string& out) {
    out.clear();
    std::string line;
    if (a.empty() || !winLine(a, line)) return false;
    FILE* p = _popen(("\"" + line + " 2>NUL\"").c_str(), "r");
    if (!p) return false;
    char buf[4096];
    while (fgets(buf, sizeof buf, p)) out += buf;
    int rc = _pclose(p);
    while (!out.empty() && (out.back() == '\n' || out.back() == '\r')) out.pop_back();
    return rc == 0;
}
#else
static int spawnArgs(const Argv& a, int outFd) {
    if (a.empty()) return 127;
    std::vector<char*> av;
    for (const auto& x : a) av.push_back(const_cast<char*>(x.c_str()));
    av.push_back(nullptr);
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    if (outFd >= 0) {
        posix_spawn_file_actions_adddup2(&fa, outFd, 1);
        posix_spawn_file_actions_addopen(&fa, 2, "/dev/null", O_WRONLY, 0);
        posix_spawn_file_actions_addclose(&fa, outFd);
    }
    pid_t pid;
    int rc = posix_spawnp(&pid, av[0], &fa, nullptr, av.data(), environ);
    posix_spawn_file_actions_destroy(&fa);
    if (rc != 0) return 127;
    return pid;
}
static int waitCode(pid_t pid) {
    int st = 0;
    while (waitpid(pid, &st, 0) < 0) if (errno != EINTR) return 127;
    if (WIFEXITED(st)) return WEXITSTATUS(st);
    if (WIFSIGNALED(st)) return 128 + WTERMSIG(st);
    return 127;
}
int runArgs(const Argv& a) {
    std::cout.flush(); std::cerr.flush(); // our header must not appear after the child's output when piped
    int pid = spawnArgs(a, -1);
    return pid == 127 ? 127 : waitCode(pid);
}
bool captureArgs(const Argv& a, std::string& out) {
    out.clear();
    int fd[2];
    if (pipe(fd) != 0) return false;
    std::cout.flush(); std::cerr.flush();
    int pid = spawnArgs(a, fd[1]);
    close(fd[1]);
    if (pid == 127) { close(fd[0]); return false; }
    char buf[4096];
    ssize_t n;
    while ((n = read(fd[0], buf, sizeof buf)) > 0 || (n < 0 && errno == EINTR)) if (n > 0) out.append(buf, n);
    close(fd[0]);
    while (!out.empty() && out.back() == '\n') out.pop_back();
    return waitCode(pid) == 0;
}
#endif

bool execArgs(const Argv& a) { return runArgs(a) == 0; }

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
