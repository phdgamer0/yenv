#pragma once
#include <string>
#include <vector>

namespace yenv {
    namespace cli {

        void printHelp();
        
        // Command handlers
        void handleInstall(const std::vector<std::string>& args);
        void handleInit(const std::vector<std::string>& args);
        void handleBuild(const std::vector<std::string>& args);
        void handleRun(const std::vector<std::string>& args);
        void handleUpdate(const std::vector<std::string>& args);

        // Main entry router
        int run(int argc, char** argv);

    }
}
