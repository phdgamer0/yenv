#include "yenv/utils.hpp"
#include <iostream>
#include <cstdlib>
#include <cstdio>
#include <filesystem>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <cwctype>
#else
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
static std::wstring widen(const std::string& s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    std::wstring w(n > 0 ? n - 1 : 0, L'\0');
    if (n > 1) MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, &w[0], n);
    return w;
}

// One argument quoted the way the MSVC runtime / CommandLineToArgvW split it back.
static void quoteArg(const std::wstring& a, std::wstring& line, bool always) {
    if (!line.empty()) line += L' ';
    if (!always && !a.empty() && a.find_first_of(L" \t\n\v\"") == std::wstring::npos) { line += a; return; }
    line += L'"';
    for (auto it = a.begin();; ++it) {
        size_t bs = 0;
        while (it != a.end() && *it == L'\\') { ++it; ++bs; }
        if (it == a.end()) { line.append(bs * 2, L'\\'); break; }
        if (*it == L'"') { line.append(bs * 2 + 1, L'\\'); line += L'"'; }
        else { line.append(bs, L'\\'); line += *it; }
    }
    line += L'"';
}

// The program file: a path as given, else searched on PATH as .exe, .com, .cmd, .bat.
static std::wstring findProgram(const std::string& prog) {
    std::wstring p = widen(prog);
    wchar_t buf[MAX_PATH * 4];
    bool hasExt = std::filesystem::path(p).has_extension();
    for (const wchar_t* ext : {L"", L".exe", L".com", L".cmd", L".bat"}) {
        if (hasExt != (*ext == 0)) continue;
        if (SearchPathW(nullptr, p.c_str(), *ext ? ext : nullptr, MAX_PATH * 4, buf, nullptr)) return buf;
    }
    return L"";
}

// Starts a[0] with the rest as arguments. out: where stdout goes (nullptr = inherit); stderr then goes to NUL.
static bool spawnWin(const Argv& a, HANDLE out, PROCESS_INFORMATION& pi) {
    if (a.empty()) return false;
    std::wstring app = findProgram(a[0]), line;
    if (app.empty()) return false;
    std::wstring ext = std::filesystem::path(app).extension().wstring();
    for (auto& c : ext) c = (wchar_t)towlower(c);
    if (ext == L".cmd" || ext == L".bat") {
        // a batch file runs only through cmd.exe, which reads its own line: every part is quoted
        // shortcut: cmd still expands %VAR% inside quotes; fine for the paths and flags yenv passes (code.cmd)
        std::wstring inner;
        quoteArg(app, inner, true);
        for (size_t i = 1; i < a.size(); i++) quoteArg(widen(a[i]), inner, true);
        wchar_t comspec[MAX_PATH];
        DWORD n = GetEnvironmentVariableW(L"ComSpec", comspec, MAX_PATH);
        app = (n > 0 && n < MAX_PATH) ? comspec : L"C:\\Windows\\System32\\cmd.exe";
        line = L"cmd.exe /d /s /c \"" + inner + L"\"";
    } else {
        quoteArg(app, line, false);
        for (size_t i = 1; i < a.size(); i++) quoteArg(widen(a[i]), line, false);
    }
    STARTUPINFOW si{};
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES;
    // our own handles (a console, or the file or pipe of `yenv run > log`): copies that a child can inherit
    HANDLE std3[3] = {};
    const DWORD which[3] = {STD_INPUT_HANDLE, STD_OUTPUT_HANDLE, STD_ERROR_HANDLE};
    for (int i = 0; i < 3; i++) {
        HANDLE h = GetStdHandle(which[i]);
        if (out && i > 0) continue;
        if (h && h != INVALID_HANDLE_VALUE) DuplicateHandle(GetCurrentProcess(), h, GetCurrentProcess(), &std3[i], 0, TRUE, DUPLICATE_SAME_ACCESS);
    }
    if (out) {
        SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
        std3[2] = CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);
    }
    si.hStdInput = std3[0];
    si.hStdOutput = out ? out : std3[1];
    si.hStdError = std3[2];
    BOOL ok = CreateProcessW(app.c_str(), &line[0], nullptr, nullptr, TRUE, 0, nullptr, nullptr, &si, &pi);
    for (HANDLE h : std3) if (h && h != INVALID_HANDLE_VALUE) CloseHandle(h);
    return ok != 0;
}

static int waitWin(PROCESS_INFORMATION& pi) {
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 127;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return (int)code;
}

bool findsProgram(const std::string& prog) { return !findProgram(prog).empty(); }

int runArgs(const Argv& a) {
    std::cout.flush(); std::cerr.flush();
    PROCESS_INFORMATION pi{};
    if (!spawnWin(a, nullptr, pi)) { error("Cannot start " + (a.empty() ? std::string() : a[0]) + "."); return 127; }
    return waitWin(pi);
}

bool captureArgs(const Argv& a, std::string& out) {
    out.clear();
    std::cout.flush(); std::cerr.flush();
    SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
    HANDLE rd = nullptr, wr = nullptr;
    if (!CreatePipe(&rd, &wr, &sa, 0)) return false;
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0); // only the child's end is inherited
    PROCESS_INFORMATION pi{};
    bool started = spawnWin(a, wr, pi);
    CloseHandle(wr);
    if (!started) { CloseHandle(rd); return false; }
    char buf[4096];
    DWORD n = 0;
    while (ReadFile(rd, buf, sizeof buf, &n, nullptr) && n > 0) out.append(buf, n);
    CloseHandle(rd);
    while (!out.empty() && (out.back() == '\n' || out.back() == '\r')) out.pop_back();
    return waitWin(pi) == 0;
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
    if (const char* y = getenv("YENV_HOME")) if (*y) return y; // the folder itself (tests, or a second install)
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
