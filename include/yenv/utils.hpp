#pragma once
#include <string>
#include <iostream>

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

    // Downloads a file from url to dest with a beautiful UTF-8 progress bar
    bool downloadFile(const std::string& url, const std::string& dest);
    
    // Executes a shell command and optionally streams output
    bool execCommand(const std::string& cmd, bool silent = false);

    // Runs a shell command and returns its exit code (127 if it could not start)
    int runCommand(const std::string& cmd);

    // Input validation for anything that ends up in a shell string
    bool isValidName(const std::string& s);  // ^[A-Za-z0-9_-]+$
    bool isValidRef(const std::string& s);   // ^[A-Za-z0-9._/-]+$, no "..", no leading '-'
    bool isSafeArg(const std::string& s);    // no " ` $ ; & | < > or newlines

    // Executes a shell command and returns its stdout
    std::string execCommandWithOutput(const std::string& cmd);

    // Ensures directory exists
    bool createDir(const std::string& path);

    // Get the global yenv directory (e.g. ~/.yenv)
    std::string getGlobalDir();

} // namespace utils
} // namespace yenv
