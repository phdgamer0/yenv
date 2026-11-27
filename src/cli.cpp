#include <algorithm>
#include <thread>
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
    std::string out = utils::execCommandWithOutput("git ls-remote \"" + repoUrl + "\" HEAD");
    size_t space = out.find_first_of(" \t");
    if (space != std::string::npos) {
        return out.substr(0, space);
    }
    return "";
}

static std::string q(const std::string& s) { return "\"" + s + "\""; }

std::string exeName(const std::string& base) {
#ifdef _WIN32
    return base + ".exe";
#else
    return base;
#endif
}

// Clone dir if absent, otherwise update it. Never deletes an existing install.
bool syncRepo(const std::string& dir, const std::string& url, const std::string& ref) {
    if (fs::exists(dir)) {
        utils::info("Already present. Updating...");
        std::string g = "git -C " + q(dir);
        bool ok = ref.empty() ? utils::execCommand(g + " pull", false)
                              : (utils::execCommand(g + " fetch --tags", false) &&
                                 utils::execCommand(g + " checkout " + q(ref), false));
        if (!ok) utils::error("Update failed. Keeping the existing install at " + dir);
        return ok;
    }
    std::string cmd = "git clone " + q(url) + " " + q(dir) + " --progress";
    if (!ref.empty()) cmd += " --branch " + q(ref);
    if (!utils::execCommand(cmd, false)) {
        utils::error("Failed to clone " + url);
        std::error_code ec;
        fs::remove_all(dir, ec);
        return false;
    }
    return true;
}

bool cmakeBuild(const std::string& dir, const std::string& extraArgs = "") {
    utils::info("Configuring CMake...");
    if (!utils::execCommand("cmake -S " + q(dir) + " -B " + q(dir + "/build") + " -DCMAKE_BUILD_TYPE=Release" + extraArgs, false)) {
        utils::error("CMake configuration failed.");
        return false;
    }
    utils::info("Compiling...");
    // bare --parallel means unlimited jobs with make, which runs CI runners out of memory
    unsigned jobs = std::max(1u, std::thread::hardware_concurrency());
    if (!utils::execCommand("cmake --build " + q(dir + "/build") + " --config Release --parallel " + std::to_string(jobs), false)) {
        utils::error("Compilation failed.");
        return false;
    }
    return true;
}

std::string headHash(const std::string& dir) {
    return utils::execCommandWithOutput("git -C " + q(dir) + " rev-parse HEAD");
}

// Reads ymm.json from cwd. Prints an error and returns false on failure.
bool readProject(json& data, std::string& entry, std::string& name) {
    if (!fs::exists("ymm.json")) {
        utils::error("No ymm.json found in the current directory.");
        return false;
    }
    try {
        std::ifstream f("ymm.json");
        data = json::parse(f);
        entry = data.at("project").at("entry_point").get<std::string>();
        name = data.at("project").at("name").get<std::string>();
    } catch (const json::exception& e) {
        utils::error(std::string("Invalid ymm.json: ") + e.what());
        return false;
    }
    if (data.contains("compiler_options") && data["compiler_options"].contains("include_paths"))
        utils::warn("ymm.json: compiler_options.include_paths is ignored (ymm has no include path option; imports look in ./, build/ and ~/.yenv/lib).");
    if (entry.empty() || !utils::isSafeArg(entry)) {
        utils::error("Unsafe or empty entry_point in ymm.json.");
        return false;
    }
    return true;
}

// Quoted, validated extra args. Returns false if any arg is unsafe.
bool appendArgs(std::string& cmd, const std::vector<std::string>& args, size_t from) {
    for (size_t i = from; i < args.size(); ++i) {
        if (!utils::isSafeArg(args[i])) {
            utils::error("Unsafe argument rejected: " + args[i]);
            return false;
        }
        cmd += " " + q(args[i]);
    }
    return true;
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
    utils::createDir(utils::getGlobalDir());
    std::string path = utils::getGlobalDir() + "/" + name + "_commit.txt";
    std::ofstream f(path);
    f << hash;
}

void printHelp() {
    std::cout << utils::BOLD << utils::CYAN << "Yenv - Ymm Package & Language Manager\n" << utils::RESET;
    std::cout << "Usage: yenv <command> [options]\n\n";
    std::cout << "Commands:\n";
    std::cout << "  install ymm      Globally installs the Ymm compiler toolchain.\n";
    std::cout << "  install <lib>[@ref]  Installs a library (optionally a git tag/branch).\n";
    std::cout << "  install          Inside a project: installs ymm.json dependencies.\n";
    std::cout << "  init <name>      Initializes a new Ymm project.\n";
    std::cout << "  build [mode]     Builds the project (modes: dev, release).\n";
    std::cout << "  run [mode]       Runs the project (modes: default, dev, release).\n";
    std::cout << "  update           Updates Yenv and the Ymm toolchain.\n";
    std::cout << "  help             Shows this help message.\n";
}

bool installToolchain(const std::string& ref) {
    std::string globalDir = utils::getGlobalDir();
    std::string toolchainDir = globalDir + "/toolchain";

    utils::header("Installing Ymm globally...");
    if (!utils::createDir(globalDir)) { utils::error("Cannot create " + globalDir); return false; }

    if (!syncRepo(toolchainDir, "https://github.com/phdgamer0/y---lang.git", ref)) return false;
    if (!cmakeBuild(toolchainDir)) return false;

    utils::info("Setting up binaries and environment...");
    std::string binDir = globalDir + "/bin";
    utils::createDir(binDir);

    std::string exePath = toolchainDir + "/build/release/" + exeName("ymm");
    if (!fs::exists(exePath)) exePath = toolchainDir + "/build/" + exeName("ymm"); // fallback
    if (!fs::exists(exePath)) {
        utils::error("Could not find compiled ymm binary.");
        return false;
    }
    fs::copy_file(exePath, binDir + "/" + exeName("ymm"), fs::copy_options::overwrite_existing);
    // ymm loads libylang_core from its own directory; ship it alongside
    for (const auto& entry : fs::directory_iterator(fs::path(exePath).parent_path())) {
        std::string fname = entry.path().filename().string();
        if (fname.rfind("libylang_core", 0) == 0 || fname.rfind("ylang_core", 0) == 0)
            fs::copy_file(entry.path(), binDir + "/" + fname, fs::copy_options::overwrite_existing);
    }

    // Install docs if available (best effort)
    try {
        std::string docsSrc = toolchainDir + "/docs";
        if (fs::exists(docsSrc)) {
            fs::path manDest = fs::path(globalDir).parent_path() / "Documents" / "y_lang_docs";
            fs::create_directories(manDest);
            for (const auto& entry : fs::directory_iterator(docsSrc)) {
                fs::copy(entry.path(), manDest / entry.path().filename(), fs::copy_options::recursive | fs::copy_options::overwrite_existing);
            }
        }
    } catch (const fs::filesystem_error& e) {
        utils::warn(std::string("Could not install docs: ") + e.what());
    }

    utils::success("Ymm installed successfully!");
    utils::info("Make sure to add " + binDir + " to your PATH environment variable.");
#ifdef _WIN32
    std::cout << utils::YELLOW << "[Environment]::SetEnvironmentVariable(\"Path\", $env:Path + \";" << binDir << "\", \"User\")  # PowerShell\n" << utils::RESET;
#else
    std::cout << utils::YELLOW << "export PATH=\"$HOME/.yenv/bin:$PATH\"\n" << utils::RESET;
#endif

    std::string hash = headHash(toolchainDir);
    if (!hash.empty()) setCachedHash("ymm", hash);
    return true;
}

bool installLibrary(const std::string& libName, const std::string& ref) {
    std::string globalDir = utils::getGlobalDir();
    std::string libDir = globalDir + "/src/y-lib-" + libName;

    utils::header("Installing external library: " + libName + (ref.empty() ? "" : "@" + ref) + "...");
    if (!utils::createDir(globalDir + "/src")) { utils::error("Cannot create " + globalDir + "/src"); return false; }

    // libraries compile against the ymm headers; point them at the installed toolchain
    std::string tc = globalDir + "/toolchain";
    if (!fs::exists(tc + "/include/ylang/vm.hpp")) {
        utils::error("Ymm toolchain not found. Run 'yenv install ymm' first.");
        return false;
    }
    std::string ylangDir = " -DYLANG_DIR=" + q(tc);

    if (!syncRepo(libDir, "https://github.com/phdgamer0/y-lib-" + libName + ".git", ref)) return false;
    if (!cmakeBuild(libDir, ylangDir)) return false;

    utils::info("Installing shared library...");
    std::string outLibDir = globalDir + "/lib";
    utils::createDir(outLibDir);

    // install whatever module the repo builds (repo name and module name can differ, e.g. y-lib-httplib -> liby-http)
#ifdef _WIN32
    const std::string prefix = "y-", altPrefix = "liby-", suffix = ".dll";
#elif defined(__APPLE__)
    const std::string prefix = "liby-", altPrefix = "liby-", suffix = ".dylib";
#else
    const std::string prefix = "liby-", altPrefix = "liby-", suffix = ".so";
#endif
    int installed = 0;
    for (const std::string& dir : {libDir + "/build", libDir + "/build/Release"}) {
        std::error_code ec;
        if (!fs::is_directory(dir, ec)) continue;
        for (const auto& entry : fs::directory_iterator(dir, ec)) {
            std::string fname = entry.path().filename().string();
            const std::string* p = fname.rfind(prefix, 0) == 0 ? &prefix : (fname.rfind(altPrefix, 0) == 0 ? &altPrefix : nullptr);
            if (!p || fname.size() <= p->size() + suffix.size() || fname.compare(fname.size() - suffix.size(), suffix.size(), suffix) != 0) continue;
            std::string module = fname.substr(p->size(), fname.size() - p->size() - suffix.size());
            std::transform(module.begin(), module.end(), module.begin(), [](unsigned char ch) { return std::tolower(ch); });
            fs::copy_file(entry.path(), outLibDir + "/" + prefix + module + suffix, fs::copy_options::overwrite_existing, ec);
            if (ec) { utils::error("Cannot install " + fname + ": " + ec.message()); return false; }
            utils::success("Installed module '" + module + "' from " + libName);
            installed++;
        }
    }
    if (installed > 0) return true;
    utils::error("Could not find compiled shared library for " + libName);
    return false;
}

// shortcut: no lockfile or checksums, refs are whatever git resolves at install time
int handleInstall(const std::vector<std::string>& args) {
    if (args.empty()) {
        json data; std::string entry, name;
        if (!fs::exists("ymm.json")) {
            utils::error("Missing install target. Try 'yenv install ymm' or 'yenv install <libname>'.");
            return 1;
        }
        if (!readProject(data, entry, name)) return 1;
        int rc = 0;
        if (data.contains("dependencies") && data["dependencies"].is_object()) {
            for (auto& [dep, val] : data["dependencies"].items()) {
                std::string ref = val.is_string() ? val.get<std::string>() : "";
                if (ref == "*") ref.clear();
                if (!utils::isValidName(dep) || (!ref.empty() && !utils::isValidRef(ref))) {
                    utils::error("Invalid dependency in ymm.json: " + dep);
                    rc = 1; continue;
                }
                if (!(dep == "ymm" ? installToolchain(ref) : installLibrary(dep, ref))) rc = 1;
            }
        }
        return rc;
    }

    std::string target = args[0], libName = target, ref;
    size_t at = target.find('@');
    if (at != std::string::npos) {
        libName = target.substr(0, at);
        ref = target.substr(at + 1);
    }
    if (!utils::isValidName(libName)) {
        utils::error("Invalid library name: " + libName + " (allowed: letters, digits, '_' and '-').");
        return 1;
    }
    if (at != std::string::npos && !utils::isValidRef(ref)) {
        utils::error("Invalid git ref: " + ref);
        return 1;
    }

    if (libName == "ymm") return installToolchain(ref) ? 0 : 1;
    if (!installLibrary(libName, ref)) return 1;

    // Record in ymm.json when inside a project
    if (fs::exists("ymm.json")) {
        try {
            json data;
            { std::ifstream f("ymm.json"); data = json::parse(f); }
            if (!data.contains("dependencies") || !data["dependencies"].is_object()) data["dependencies"] = json::object();
            data["dependencies"][libName] = ref.empty() ? "*" : ref;
            std::ofstream out("ymm.json");
            out << data.dump(4) << "\n";
            utils::info("Recorded " + libName + " in ymm.json dependencies.");
        } catch (const json::exception& e) {
            utils::warn(std::string("Could not update ymm.json: ") + e.what());
        }
    }
    return 0;
}

int handleInit(const std::vector<std::string>& args) {
    if (args.empty()) {
        utils::error("Missing project name. Try 'yenv init <project_name>'.");
        return 1;
    }

    std::string projName = args[0];
    if (!utils::isValidName(projName)) {
        utils::error("Invalid project name: " + projName + " (allowed: letters, digits, '_' and '-').");
        return 1;
    }
    if (fs::exists(projName)) {
        utils::error("Directory '" + projName + "' already exists.");
        return 1;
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

    std::ofstream jsonFile(projName + "/ymm.json");
    jsonFile << j.dump(4);
    jsonFile.close();
    if (!mainFile || !jsonFile) {
        utils::error("Failed to write project files.");
        return 1;
    }

    utils::success("Project '" + projName + "' created.");
    utils::info("Run 'cd " + projName + " && yenv run' to start.");
    return 0;
}

std::string ymmBinary() {
    std::string binPath = utils::getGlobalDir() + "/bin/" + exeName("ymm");
    if (!fs::exists(binPath)) binPath = "ymm";
    return binPath;
}

int handleBuild(const std::vector<std::string>& args_in) {
    std::vector<std::string> args = args_in;
    resolveProjectPath(args);

    json data; std::string entry, name;
    if (!readProject(data, entry, name)) return 1;

    std::string binPath = ymmBinary();

    std::string buildMode = "dev";
    size_t argStart = 0;
    if (!args.empty() && (args[0] == "dev" || args[0] == "release")) {
        buildMode = args[0];
        argStart = 1;
    }

    utils::header("Building " + name + " in " + buildMode + " mode...");

    std::string cmd = q(binPath) + (buildMode == "dev" ? " -c -h " : " -c ") + q(entry);
    if (!appendArgs(cmd, args, argStart)) return 1;

    int res = utils::runCommand(cmd);
    if (res != 0) {
        utils::error("Build failed with code " + std::to_string(res));
        return res;
    }
    fs::create_directories("build");
    fs::path p(entry);
    std::string stem = p.stem().string();
    std::string ext = (buildMode == "dev") ? ".yb" : ".ymc";
    std::string outPath = stem + ext;
    if (fs::exists(outPath)) {
        fs::rename(outPath, "build/" + outPath);
    }
    utils::success("Build completed. Output saved to build/" + outPath);
    return 0;
}

int handleRun(const std::vector<std::string>& args_in) {
    std::vector<std::string> args = args_in;
    resolveProjectPath(args);

    json data; std::string entry, name;
    if (!readProject(data, entry, name)) return 1;

    std::string binPath = ymmBinary();

    std::string runMode = "default";
    size_t argStart = 0;
    if (!args.empty() && (args[0] == "dev" || args[0] == "release")) {
        runMode = args[0];
        argStart = 1;
    }

    std::string targetFile = entry;
    fs::path p(entry);
    std::string stem = p.stem().string();

    if (runMode == "dev" || runMode == "release") {
        targetFile = "build/" + stem + (runMode == "dev" ? ".yb" : ".ymc");
        if (!fs::exists(targetFile)) {
            utils::info("File " + targetFile + " not found. Building it first...");
            std::vector<std::string> buildArgs = {runMode};
            int rc = handleBuild(buildArgs);
            if (rc != 0) return rc;
        }
    }

    utils::header("Running " + targetFile);

    std::string cmd = q(binPath) + " " + q(targetFile);
    if (!appendArgs(cmd, args, argStart)) return 1;

    int res = utils::runCommand(cmd);
    if (res != 0) {
        utils::error("Process exited with code " + std::to_string(res));
    } else {
        utils::success("Process completed.");
    }
    return res;
}

int handleUpdate(const std::vector<std::string>& args) {
    utils::header("Checking for updates...");

    std::string ymmUrl = "https://github.com/phdgamer0/y---lang.git";
    std::string yenvUrl = "https://github.com/phdgamer0/yenv.git";

    std::string localYmmHash = getCachedHash("ymm");
    std::string localYenvHash = getCachedHash("yenv");

    utils::info("Fetching remote commit hashes...");
    std::string remoteYmmHash = getLatestCommitHash(ymmUrl);
    std::string remoteYenvHash = getLatestCommitHash(yenvUrl);

    bool failed = false, updated = false;
    if (remoteYmmHash.empty()) {
        utils::error("Could not fetch remote hash for Ymm.");
        failed = true;
    } else if (localYmmHash == remoteYmmHash) {
        utils::success("Ymm is already at the latest version.");
    } else {
        utils::info("Ymm update available! Updating...");
        if (installToolchain("")) updated = true; else failed = true;
    }

    if (remoteYenvHash.empty()) {
        utils::error("Could not fetch remote hash for Yenv.");
        failed = true;
    } else if (localYenvHash == remoteYenvHash) {
        utils::success("Yenv is already at the latest version.");
    } else {
        utils::info("Yenv update available! Updating...");
        std::string globalDir = utils::getGlobalDir();
        std::string tempDir = globalDir + "/temp_yenv";
        std::error_code ec;
        fs::remove_all(tempDir, ec);
        bool ok = false;
        if (syncRepo(tempDir, yenvUrl, "") && cmakeBuild(tempDir)) {
            std::string built;
            for (const char* c : {"/build/yenv", "/build/yenv.exe", "/build/Release/yenv.exe"}) {
                if (fs::exists(tempDir + c)) { built = tempDir + c; break; }
            }
            if (built.empty()) {
                utils::error("Could not find built yenv binary.");
            } else {
                utils::createDir(globalDir + "/bin");
                std::string dest = globalDir + "/bin/" + exeName("yenv");
                // copy then rename so a running binary is not overwritten in place
                fs::copy_file(built, dest + ".new", fs::copy_options::overwrite_existing);
                fs::rename(dest + ".new", dest);
                setCachedHash("yenv", headHash(tempDir));
                utils::success("Yenv updated successfully! Installed to " + dest);
                ok = true;
            }
        }
        fs::remove_all(tempDir, ec);
        if (ok) updated = true; else failed = true;
    }

    if (failed) {
        utils::error("Update finished with errors.");
        return 1;
    }
    if (updated) utils::success("All updates completed successfully.");
    else utils::info("Everything is up to date!");
    return 0;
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

    try {
        if (command == "install") return handleInstall(args);
        if (command == "init") return handleInit(args);
        if (command == "build") return handleBuild(args);
        if (command == "run") return handleRun(args);
        if (command == "update") return handleUpdate(args);
        if (command == "help" || command == "--help") { printHelp(); return 0; }
    } catch (const std::exception& e) {
        utils::error(std::string("Error: ") + e.what());
        return 1;
    }

    utils::error("Unknown command: " + command);
    printHelp();
    return 1;
}

}
}
