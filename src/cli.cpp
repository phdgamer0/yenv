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

void resolveProjectPath(std::vector<std::string>& args) {
    for (auto it = args.begin(); it != args.end(); ++it) {
        if (fs::is_directory(*it) && fs::exists(*it + "/ymm.json")) {
            fs::current_path(*it);
            args.erase(it);
            return;
        }
    }
}

std::string getLatestCommitHash(const std::string& repoUrl) {
    std::string out = utils::execCommandWithOutput("git ls-remote " + repoUrl + " HEAD");
    size_t space = out.find_first_of(" \t");
    if (space != std::string::npos) {
        return out.substr(0, space);
    }
    return "";
}

std::string getCachedHash(const std::string& name) {
    std::string path = utils::getGlobalDir() + "/" + name + "_commit.txt";
    if (!fs::exists(path)) return "";
    std::ifstream f(path);
    std::string hash;
    f >> hash;
    return hash;
}

void setCachedHash(const std::string& name, const std::string& hash) {
    std::string path = utils::getGlobalDir() + "/" + name + "_commit.txt";
    std::ofstream f(path);
    f << hash;
}

void printHelp() {
    std::cout << utils::BOLD << utils::CYAN << "Yenv - Ymm Package & Language Manager\n" << utils::RESET;
    std::cout << "Usage: yenv <command> [options]\n\n";
    std::cout << "Commands:\n";
    std::cout << "  install ymm      Globally installs the Ymm compiler toolchain.\n";
    std::cout << "  init <name>      Initializes a new Ymm project.\n";
    std::cout << "  build [mode]     Builds the project (modes: dev, release).\n";
    std::cout << "  run [mode]       Runs the project (modes: default, dev, release).\n";
    std::cout << "  update           Updates Yenv and the Ymm toolchain.\n";
    std::cout << "  help             Shows this help message.\n";
}

void handleInstall(const std::vector<std::string>& args) {
    if (args.empty()) {
        utils::error("Missing install target. Try 'yenv install ymm' or 'yenv install <libname>'.");
        return;
    }

    std::string libName = args[0];
    if (libName != "ymm") {
        std::string globalDir = utils::getGlobalDir();
        std::string libDir = globalDir + "/src/y-lib-" + libName;
        
        utils::header("Installing external library: " + libName + "...");
        fs::create_directories(globalDir + "/src");
        
        bool needsClone = true;
        if (fs::exists(libDir)) {
            utils::info("Library directory already exists. Pulling latest changes...");
            std::string pullCmd = "cd \"" + libDir + "\" && git pull";
            if (utils::execCommand(pullCmd, false)) {
                needsClone = false;
            } else {
                utils::warn("Git pull failed. Cleaning up for a fresh clone...");
                fs::remove_all(libDir);
            }
        }

        if (needsClone) {
            utils::info("Fetching latest " + libName + " source from GitHub...");
            std::string cloneCmd = "git clone https://github.com/phdgamer0/y-lib-" + libName + ".git \"" + libDir + "\" --progress";
            if (!utils::execCommand(cloneCmd, false)) {
                utils::error("Failed to clone " + libName + " repository.");
                return;
            }
        }

        utils::info("Configuring CMake...");
        std::string cmakeCmd = "cd \"" + libDir + "\" && cmake -B build -DCMAKE_BUILD_TYPE=Release";
        if (!utils::execCommand(cmakeCmd, false)) {
            utils::error("CMake configuration failed.");
            return;
        }

        utils::info("Compiling library...");
        std::string buildCmd = "cd \"" + libDir + "\" && cmake --build build --config Release -j 4";
        if (!utils::execCommand(buildCmd, false)) {
            utils::error("Compilation failed.");
            return;
        }

        utils::info("Installing shared library...");
        std::string outLibDir = globalDir + "/lib";
        fs::create_directories(outLibDir);
        
#ifdef _WIN32
        std::string libFile = libDir + "/build/y-" + libName + ".dll";
        std::string destFile = outLibDir + "/y-" + libName + ".dll";
#else
        std::string libFile = libDir + "/build/liby-" + libName + ".so";
        std::string destFile = outLibDir + "/liby-" + libName + ".so";
#endif
        
        if (fs::exists(libFile)) {
            fs::copy_file(libFile, destFile, fs::copy_options::overwrite_existing);
            utils::success("Library " + libName + " installed successfully!");
        } else {
            utils::error("Could not find compiled shared library for " + libName);
        }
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
    
    // Save the hash so update knows we are at latest
    std::string latestHash = getLatestCommitHash("https://github.com/phdgamer0/y---lang.git");
    if (!latestHash.empty()) setCachedHash("ymm", latestHash);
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

void handleBuild(const std::vector<std::string>& args_in) {
    std::vector<std::string> args = args_in;
    resolveProjectPath(args);

    if (!fs::exists("ymm.json")) {
        utils::error("No ymm.json found in the current directory.");
        return;
    }

    std::ifstream f("ymm.json");
    json data = json::parse(f);
    
    std::string entry = data["project"]["entry_point"];
    std::string name = data["project"]["name"];

    std::string binPath = utils::getGlobalDir() + "/bin/y_lang_new";
#ifdef _WIN32
    binPath += ".exe";
#endif
    if (!fs::exists(binPath)) binPath = "y_lang_new"; 

    std::string buildMode = "dev";
    size_t argStart = 0;
    if (!args.empty() && (args[0] == "dev" || args[0] == "release")) {
        buildMode = args[0];
        argStart = 1;
    }

    utils::header("Building " + name + " in " + buildMode + " mode...");

    std::string cmd;
    if (buildMode == "dev") {
        cmd = "\"" + binPath + "\" -c -h " + entry;
    } else {
        cmd = "\"" + binPath + "\" -c " + entry;
    }

    for (size_t i = argStart; i < args.size(); ++i) {
        cmd += " " + args[i];
    }

    int res = system(cmd.c_str());
    if (res != 0) {
        utils::error("Build failed with code " + std::to_string(res));
    } else {
        fs::create_directories("build");
        fs::path p(entry);
        std::string stem = p.stem().string();
        std::string ext = (buildMode == "dev") ? ".yb" : ".ymc";
        std::string outPath = stem + ext;
        if (fs::exists(outPath)) {
            // Use copy and remove for cross-device support just in case, though rename is fine locally
            fs::rename(outPath, "build/" + outPath);
        }
        utils::success("Build completed. Output saved to build/" + outPath);
    }
}

void handleRun(const std::vector<std::string>& args_in) {
    std::vector<std::string> args = args_in;
    resolveProjectPath(args);

    if (!fs::exists("ymm.json")) {
        utils::error("No ymm.json found in the current directory.");
        return;
    }

    std::ifstream f("ymm.json");
    json data = json::parse(f);
    
    std::string entry = data["project"]["entry_point"];
    std::string name = data["project"]["name"];

    std::string binPath = utils::getGlobalDir() + "/bin/y_lang_new";
#ifdef _WIN32
    binPath += ".exe";
#endif
    if (!fs::exists(binPath)) binPath = "y_lang_new"; 

    std::string runMode = "default";
    size_t argStart = 0;
    if (!args.empty() && (args[0] == "dev" || args[0] == "release")) {
        runMode = args[0];
        argStart = 1;
    }
    
    std::string targetFile = entry;
    fs::path p(entry);
    std::string stem = p.stem().string();

    if (runMode == "dev") {
        targetFile = "build/" + stem + ".yb";
        if (!fs::exists(targetFile)) {
            utils::info("File " + targetFile + " not found. Building it first...");
            std::vector<std::string> buildArgs = {"dev"};
            handleBuild(buildArgs);
        }
    } else if (runMode == "release") {
        targetFile = "build/" + stem + ".ymc";
        if (!fs::exists(targetFile)) {
            utils::info("File " + targetFile + " not found. Building it first...");
            std::vector<std::string> buildArgs = {"release"};
            handleBuild(buildArgs);
        }
    }

    utils::header("Running " + targetFile);
    
    std::string cmd = "\"" + binPath + "\" " + targetFile;
    for (size_t i = argStart; i < args.size(); ++i) {
        cmd += " " + args[i];
    }
    
    int res = system(cmd.c_str());
    if (res != 0) {
        utils::error("Process exited with code " + std::to_string(res));
    } else {
        utils::success("Process completed.");
    }
}

void handleUpdate(const std::vector<std::string>& args) {
    utils::header("Checking for updates...");
    
    std::string ymmUrl = "https://github.com/phdgamer0/y---lang.git";
    std::string yenvUrl = "https://github.com/phdgamer0/yenv.git";

    std::string localYmmHash = getCachedHash("ymm");
    std::string localYenvHash = getCachedHash("yenv");

    utils::info("Fetching remote commit hashes...");
    std::string remoteYmmHash = getLatestCommitHash(ymmUrl);
    std::string remoteYenvHash = getLatestCommitHash(yenvUrl);

    bool updatedYmm = false;
    if (remoteYmmHash.empty()) {
        utils::error("Could not fetch remote hash for Ymm.");
    } else if (localYmmHash == remoteYmmHash) {
        utils::success("Ymm is already at the latest version.");
    } else {
        utils::info("Ymm update available! Updating...");
        std::vector<std::string> instArgs = {"ymm"};
        handleInstall(instArgs);
        updatedYmm = true;
    }

    bool updatedYenv = false;
    if (remoteYenvHash.empty()) {
        utils::error("Could not fetch remote hash for Yenv.");
    } else if (localYenvHash == remoteYenvHash) {
        utils::success("Yenv is already at the latest version.");
    } else {
        utils::info("Yenv update available! Updating...");
        std::string tempDir = utils::getGlobalDir() + "/temp_yenv";
        if (fs::exists(tempDir)) fs::remove_all(tempDir);
        std::string cloneCmd = "git clone " + yenvUrl + " \"" + tempDir + "\" --progress";
        if (utils::execCommand(cloneCmd, false)) {
            utils::info("Building and installing new Yenv...");
            std::string makeCmd = "cd \"" + tempDir + "\" && make && make install";
            if (utils::execCommand(makeCmd, false)) {
                setCachedHash("yenv", remoteYenvHash);
                utils::success("Yenv updated successfully!");
                updatedYenv = true;
            } else {
                utils::error("Failed to build Yenv update.");
            }
        } else {
            utils::error("Failed to clone Yenv for update.");
        }
        if (fs::exists(tempDir)) fs::remove_all(tempDir);
    }

    if (updatedYmm || updatedYenv) {
        utils::success("All updates completed successfully.");
    } else {
        utils::info("Everything is up to date!");
    }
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
    else if (command == "build") handleBuild(args);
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
