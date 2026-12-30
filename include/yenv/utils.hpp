#pragma once
#include <string>
#include <iostream>
#include <vector>

namespace yenv {
namespace utils {

    // Colors
    const std::string RESET   = "\033[0m";
    const std::string BOLD    = "\033[1m";
    const std::string RED     = "\033[31m";
    const std::string GREEN   = "\033[32m";
    const std::string YELLOW  = "\033[33m";
    const std::string BLUE    = "\033[34m";
    const std::string MAGENTA = "\033[35m";
    const std::string CYAN    = "\033[36m";

    void info(const std::string& msg);
    void success(const std::string& msg);
    void warn(const std::string& msg);
    void error(const std::string& msg);
    void header(const std::string& msg);

    using Argv = std::vector<std::string>;

    // Run a program from an argument vector (no shell). Output goes to the terminal.
    // runArgs returns the exit code (127 if it could not start); execArgs is "exit code == 0".
    int runArgs(const Argv& argv);
    bool execArgs(const Argv& argv);
    // Same, but stdout is captured (trailing newline trimmed) and stderr is dropped. True on exit code 0.
    bool captureArgs(const Argv& argv, std::string& out);
#ifdef _WIN32
    bool findsProgram(const std::string& prog); // what runArgs would start
#endif

    // Input validation for anything that becomes a path or a git ref
    bool isValidName(const std::string& s);  // ^[A-Za-z0-9_-]+$
    bool isValidRef(const std::string& s);   // ^[A-Za-z0-9._/-]+$, no "..", no leading '-'

    // Ensures directory exists
    bool createDir(const std::string& path);

    // Get the global yenv directory (e.g. ~/.yenv)
    std::string getGlobalDir();

} // namespace utils
} // namespace yenv
