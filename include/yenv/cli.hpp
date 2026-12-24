#pragma once
#include <string>
#include <vector>

namespace yenv {
    namespace cli {

        void printHelp();
        
        // Command handlers (return process exit code, 0 = success)
        int handleInstall(const std::vector<std::string>& args);
        int handleUninstall(const std::vector<std::string>& args);
        int handleDelete(const std::vector<std::string>& args);
        int handleInit(const std::vector<std::string>& args);
        int handleBuild(const std::vector<std::string>& args);
        int handleRun(const std::vector<std::string>& args);
        int handleSubmit(const std::vector<std::string>& args);
        int handleUpdate(const std::vector<std::string>& args);
        int handleOutdated(const std::vector<std::string>& args);
        int handleList(const std::vector<std::string>& args);

        // Main entry router
        int run(int argc, char** argv);

    }
}
