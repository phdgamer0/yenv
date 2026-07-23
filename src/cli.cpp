#include "yenv/cli.hpp"
#include "yenv/utils.hpp"
#include <iostream>
#include <fstream>
#include <nlohmann/json.hpp>
#include <filesystem>

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace yenv {
namespace cli {

void printHelp() {
    std::cout << utils::BOLD << utils::CYAN << "Yenv - Ymm Package & Language Manager\n" << utils::RESET;
    std::cout << "Usage: yenv <command> [options]\n\n";
    std::cout << "Commands:\n";
    std::cout << "  install ymm      Globally installs the Ymm compiler toolchain.\n";
    std::cout << "  init <name>      Initializes a new Ymm project.\n";
    std::cout << "  run              Runs the current Ymm project based on ymm.json.\n";
    std::cout << "  update           Updates Yenv and the Ymm toolchain.\n";
    std::cout << "  help             Shows this help message.\n";
}

void handleInstall(const std::vector<std::string>& args) {
    if (args.empty() || args[0] != "ymm") {
        utils::error("Invalid install target. Try 'yenv install ymm'.");
        return;
    }

    std::string globalDir = utils::getGlobalDir();
    std::string toolchainDir = globalDir + "/toolchain";
    
    utils::header("Installing Ymm globally...");
    fs::create_directories(globalDir);

    bool needsClone = true;
    if (fs::exists(toolchainDir)) {
        utils::info("Toolchain directory already exists. Pulling latest changes instead of re-downloading...");
        std::string pullCmd = "cd \"" + toolchainDir + "\" && git pull";
        if (utils::execCommand(pullCmd, false)) {
            needsClone = false;
        } else {
            utils::warn("Git pull failed. Cleaning up for a fresh clone...");
            fs::remove_all(toolchainDir);
        }
    }

    if (needsClone) {
        utils::info("Fetching latest Ymm source from GitHub...");
        // Cross platform git clone with progress
        std::string cloneCmd = "git clone https://github.com/phdgamer0/y---lang.git \"" + toolchainDir + "\" --progress";
        if (!utils::execCommand(cloneCmd, false)) {
            utils::error("Failed to clone Ymm repository.");
            return;
        }
    }

    utils::info("Configuring CMake...");
    std::string cmakeCmd = "cd \"" + toolchainDir + "\" && cmake -B build -DCMAKE_BUILD_TYPE=Release";
    if (!utils::execCommand(cmakeCmd, false)) {
        utils::error("CMake configuration failed.");
        return;
    }

    utils::info("Compiling Ymm (this may take a while)...");
    std::string buildCmd = "cd \"" + toolchainDir + "\" && cmake --build build --config Release -j 4";
    if (!utils::execCommand(buildCmd, false)) {
        utils::error("Compilation failed.");
        return;
    }

    utils::info("Setting up binaries and environment...");
    std::string binDir = globalDir + "/bin";
    fs::create_directories(binDir);
    
    // Copy the executable
    std::string exePath = toolchainDir + "/build/release/y_lang_new";
#ifdef _WIN32
    exePath += ".exe";
#endif
    if (!fs::exists(exePath) && fs::exists(toolchainDir + "/build/y_lang_new")) { // fallback
        exePath = toolchainDir + "/build/y_lang_new";
#ifdef _WIN32
        exePath += ".exe";
#endif
    }
    
    if (fs::exists(exePath)) {
        std::string destExe = binDir + "/y_lang_new";
#ifdef _WIN32
        destExe += ".exe";
#endif
        fs::copy_file(exePath, destExe, fs::copy_options::overwrite_existing);
    } else {
        utils::error("Could not find compiled y_lang_new binary.");
        return;
    }
    
    // Install Man pages if available
    std::string manDest = std::string(getenv("HOME") ? getenv("HOME") : (getenv("USERPROFILE") ? getenv("USERPROFILE") : "")) + "/Documents/y_lang_docs";
    if (!manDest.empty()) {
        fs::create_directories(manDest);
        std::string docsSrc = toolchainDir + "/docs";
        if (fs::exists(docsSrc)) {
            for (const auto& entry : fs::directory_iterator(docsSrc)) {
                fs::copy(entry.path(), manDest + "/" + entry.path().filename().string(), fs::copy_options::recursive | fs::copy_options::overwrite_existing);
            }
        }
    }

    utils::success("Ymm installed successfully!");
    utils::info("Make sure to add " + binDir + " to your PATH environment variable.");
    std::cout << utils::YELLOW << "export PATH=\"$HOME/.yenv/bin:$PATH\"\n" << utils::RESET;
}

void handleInit(const std::vector<std::string>& args) {
    if (args.empty()) {
        utils::error("Missing project name. Try 'yenv init <project_name>'.");
        return;
    }

    std::string projName = args[0];
    if (fs::exists(projName)) {
        utils::error("Directory '" + projName + "' already exists.");
        return;
    }

    utils::header("Initializing Ymm project: " + projName);
    fs::create_directories(projName + "/src");

    // Create main.ymm
    std::ofstream mainFile(projName + "/src/main.ymm");
    mainFile << "define function main():{\n";
    mainFile << "    print(\"Hello, Ymm! Welcome to " << projName << "\")\n";
    mainFile << "}\n";
    mainFile.close();

    // Create ymm.json
    json j;
    j["project"]["name"] = projName;
    j["project"]["version"] = "0.1.0";
    j["project"]["entry_point"] = "src/main.ymm";
    j["dependencies"] = json::object();
    j["compiler_options"]["include_paths"] = json::array({"include/", "src/"});

    std::ofstream jsonFile(projName + "/ymm.json");
    jsonFile << j.dump(4);
    jsonFile.close();

    utils::success("Project '" + projName + "' created.");
    utils::info("Run 'cd " + projName + " && yenv run' to start.");
}

void handleRun(const std::vector<std::string>& args) {
    if (!fs::exists("ymm.json")) {
        utils::error("No ymm.json found in the current directory.");
        return;
    }

    std::ifstream f("ymm.json");
    json data = json::parse(f);
    
    std::string entry = data["project"]["entry_point"];
    std::string name = data["project"]["name"];

    utils::header("Running " + name);

    std::string binPath = utils::getGlobalDir() + "/bin/y_lang_new";
#ifdef _WIN32
    binPath += ".exe";
#endif

    if (!fs::exists(binPath)) {
        // Fallback for dev mode
        binPath = "y_lang_new"; 
    }

    std::string cmd = "\"" + binPath + "\" " + entry;
    // We could append includes here if y_lang_new supports -I
    
    // Execute interactively
    int res = system(cmd.c_str());
    if (res != 0) {
        utils::error("Process exited with code " + std::to_string(res));
    } else {
        utils::success("Process completed.");
    }
}

void handleUpdate(const std::vector<std::string>& args) {
    utils::header("Updating Yenv and Ymm Toolchain...");
    // Just trigger install again for simplicity in this prototype
    std::vector<std::string> instArgs = {"ymm"};
    handleInstall(instArgs);
    utils::success("Update complete.");
}

int run(int argc, char** argv) {
    if (argc < 2) {
        printHelp();
        return 1;
    }

    std::string command = argv[1];
    std::vector<std::string> args;
    for (int i = 2; i < argc; ++i) {
        args.push_back(argv[i]);
    }

    if (command == "install") handleInstall(args);
    else if (command == "init") handleInit(args);
    else if (command == "run") handleRun(args);
    else if (command == "update") handleUpdate(args);
    else if (command == "help" || command == "--help") printHelp();
    else {
        utils::error("Unknown command: " + command);
        printHelp();
        return 1;
    }

    return 0;
}

}
}
