#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <map>
#include <set>
#include <regex>
#include <sstream>
#include <stdexcept>
#include <thread>
#include "yenv/cli.hpp"
#include "yenv/utils.hpp"
#include <iostream>
#include <fstream>
#include <nlohmann/json.hpp>
#include <filesystem>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shlobj.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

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

using utils::Argv;

std::string exeName(const std::string& base) {
#ifdef _WIN32
    return base + ".exe";
#else
    return base;
#endif
}

static std::string G() { return utils::getGlobalDir(); }
static std::string homeDir() { return fs::path(G()).parent_path().string(); }
static fs::path docsDir() {
#ifdef _WIN32
    PWSTR w = nullptr; // the Documents folder may have moved (OneDrive); with YENV_HOME everything stays next to that folder
    const char* y = getenv("YENV_HOME");
    if (!(y && *y) && SHGetKnownFolderPath(FOLDERID_Documents, 0, nullptr, &w) == S_OK) {
        fs::path p = fs::path(w) / "y_lang_docs";
        CoTaskMemFree(w);
        return p;
    }
#endif
    return fs::path(homeDir()) / "Documents" / "y_lang_docs";
}

// ---------------------------------------------------------------- repositories
// One table: component key -> repository name. Libraries not listed are "y-lib-<name>".
static const std::map<std::string, std::string> kRepos = {
    {"ymm", "y---lang"}, {"kit", "y-lib-kit"}, {"lsp", "ymm-lsp"},
    {"editors", "vscode-support-for-y--"}, {"yenv", "yenv"},
    {"lib:crypto", "y-lib-cryppto"}, // spelled so on GitHub
};
static const std::vector<std::string> kLibs = {"raylib", "sdl3", "audio", "tui", "httplib", "crypto", "json", "qrgen", "opennn"};

static bool isLib(const std::string& key) { return key.rfind("lib:", 0) == 0; }

static std::string repoOf(const std::string& key) {
    auto it = kRepos.find(key);
    if (it != kRepos.end()) return it->second;
    return "y-lib-" + key.substr(4);
}

static bool validRepoName(const std::string& s) {
    if (s.empty() || s[0] == '.' || s[0] == '-') return false;
    for (unsigned char c : s) if (!isalnum(c) && c != '.' && c != '_' && c != '-') return false;
    return true;
}

// URL = base + (mapped) repo name. YENV_REPO_BASE overrides the base, YENV_REPO_MAP "a=b,c=d" renames repos.
static std::string repoUrl(const std::string& repo) {
    const char* b = getenv("YENV_REPO_BASE");
    std::string base = (b && *b) ? b : "https://github.com/phdgamer0/";
    if (base.back() != '/') base += '/';
    if (base[0] == '-') throw std::runtime_error("Invalid YENV_REPO_BASE");
    std::string name = repo;
    if (const char* m = getenv("YENV_REPO_MAP")) {
        std::stringstream ss(m);
        std::string item;
        while (std::getline(ss, item, ',')) {
            size_t eq = item.find('=');
            if (eq == std::string::npos || !validRepoName(item.substr(0, eq)) || !validRepoName(item.substr(eq + 1))) {
                if (!item.empty()) utils::warn("Ignoring bad YENV_REPO_MAP entry: " + item);
                continue;
            }
            if (item.substr(0, eq) == repo) name = item.substr(eq + 1);
        }
    }
    return base + name;
}

static std::string srcDir(const std::string& key) {
    return key == "ymm" ? G() + "/toolchain" : G() + "/src/" + repoOf(key);
}

// ---------------------------------------------------------------- state file
// ~/.yenv/state.json: {"version":1,"components":{"<key>":{"branch":"","commit":"<sha>", ...}}}
// keys: ymm, kit, lsp, editors, yenv, lib:<name>. branch "" = remote default branch.
static std::string statePath() { return G() + "/state.json"; }

static json loadState() {
    json s;
    try { std::ifstream f(statePath()); if (f) s = json::parse(f); } catch (...) { s = json(); }
    if (!s.is_object() || !s.contains("components") || !s["components"].is_object())
        s = json{{"version", 1}, {"components", json::object()}};
    return s;
}

static bool saveState(const json& s) {
    utils::createDir(G());
    std::string tmp = statePath() + ".new";
    { std::ofstream f(tmp); f << s.dump(2) << "\n"; if (!f) return false; }
    std::error_code ec;
    fs::rename(tmp, statePath(), ec);
    return !ec;
}

static std::string legacyCommit(const std::string& key) {
    std::ifstream f(G() + "/" + key + "_commit.txt");
    std::string h;
    f >> h;
    return h;
}

// Installed? Also recognises installs made before state.json existed (ymm, yenv).
static bool installedInfo(const std::string& key, std::string& branch, std::string& commit) {
    json s = loadState();
    branch.clear(); commit.clear();
    if (s["components"].contains(key)) {
        const json& c = s["components"][key];
        if (c.contains("branch") && c["branch"].is_string()) branch = c["branch"].get<std::string>();
        if (c.contains("commit") && c["commit"].is_string()) commit = c["commit"].get<std::string>();
        if (!branch.empty() && !utils::isValidRef(branch)) branch.clear(); // never trust the file blindly
        return true;
    }
    if (key == "yenv" || key == "ymm") {
        commit = legacyCommit(key);
        return key == "yenv" || !commit.empty();
    }
    return false;
}

static void record(const std::string& key, const std::string& branch, const std::string& commit, const json& extra = json::object()) {
    json s = loadState();
    json c = extra.is_object() ? extra : json::object();
    c["branch"] = branch;
    c["commit"] = commit;
    s["components"][key] = c;
    if (!saveState(s)) utils::warn("Could not write " + statePath());
}

static std::vector<std::string> installedKeys() {
    json s = loadState();
    std::vector<std::string> libs, out;
    for (auto& [k, v] : s["components"].items()) if (isLib(k)) libs.push_back(k);
    std::sort(libs.begin(), libs.end());
    // order matters for update: kit and ymm first, so libraries build against new headers
    for (const char* k : {"kit", "ymm"}) if (s["components"].contains(k)) out.push_back(k);
    std::string b, c;
    if (!s["components"].contains("ymm") && installedInfo("ymm", b, c)) out.push_back("ymm");
    out.insert(out.end(), libs.begin(), libs.end());
    for (const char* k : {"lsp", "editors"}) if (s["components"].contains(k)) out.push_back(k);
    out.push_back("yenv");
    return out;
}

// Explicit ref wins, then the stored branch, then "" (remote default).
static std::string resolveRef(const std::string& key, const std::string& ref) {
    if (!ref.empty()) return ref;
    std::string b, c;
    installedInfo(key, b, c);
    return b;
}

// ---------------------------------------------------------------- git and cmake
static std::string headHash(const std::string& dir) {
    std::string out;
    return utils::captureArgs({"git", "-C", dir, "rev-parse", "HEAD"}, out) ? out : "";
}

// Remote head of a branch or tag (empty ref = default branch). Empty string if unreachable.
static std::string remoteHead(const std::string& url, const std::string& ref) {
    std::string out;
    Argv a = {"git", "ls-remote", "--", url};
    if (ref.empty()) a.push_back("HEAD");
    else for (const std::string& p : {"refs/heads/" + ref, "refs/tags/" + ref, "refs/tags/" + ref + "^{}"}) a.push_back(p);
    if (!utils::captureArgs(a, out)) return "";
    std::stringstream ss(out);
    std::string line, head, tag, peeled;
    while (std::getline(ss, line)) {
        size_t sp = line.find_first_of(" \t");
        if (sp == std::string::npos) continue;
        std::string h = line.substr(0, sp), name = line.substr(line.find_first_not_of(" \t", sp));
        if (name.size() > 3 && name.compare(name.size() - 3, 3, "^{}") == 0) peeled = h;
        else if (name.rfind("refs/tags/", 0) == 0) tag = h;
        else head = h;
    }
    return !head.empty() ? head : (!peeled.empty() ? peeled : tag);
}

// One yenv at a time changes ~/.yenv: two builds in the same folder destroy each other's files, and a library of 0 bytes counts as up to date for make.
// Held while the outermost of these objects lives; the system frees it when the process ends in any way.
class HomeLock {
    const bool held;
    inline static int depth = 0;
#ifdef _WIN32
    inline static HANDLE h = INVALID_HANDLE_VALUE;
    static bool take(const fs::path& p, bool) {
        h = CreateFileW(p.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        return h != INVALID_HANDLE_VALUE || GetLastError() != ERROR_SHARING_VIOLATION; // another error (a folder that cannot be written) speaks for itself later
    }
    static void drop() { if (h != INVALID_HANDLE_VALUE) CloseHandle(h); h = INVALID_HANDLE_VALUE; }
#else
    inline static int fd = -1;
    static bool take(const fs::path& p, bool first) {
        if (first) fd = open(p.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0644);
        return fd < 0 || flock(fd, LOCK_EX | LOCK_NB) == 0 || errno != EWOULDBLOCK;
    }
    static void drop() { if (fd >= 0) close(fd); fd = -1; }
#endif
public:
    // create = false (a command whose input is not checked yet): no ~/.yenv, no lock; the first step that writes there takes it
    explicit HomeLock(bool create = true) : held(create || fs::exists(utils::getGlobalDir())) {
        if (!held || depth++) return;
        utils::createDir(utils::getGlobalDir());
        const fs::path p = fs::path(utils::getGlobalDir()) / ".lock";
        for (bool first = true; !take(p, first); first = false) {
            if (first) utils::info("Another yenv is changing " + utils::getGlobalDir() + "; waiting for it...");
            std::this_thread::sleep_for(std::chrono::milliseconds(300));
        }
    }
    ~HomeLock() { if (held && --depth == 0) drop(); }
    HomeLock(const HomeLock&) = delete;
    HomeLock& operator=(const HomeLock&) = delete;
};

// Clone if absent, then fetch ref (branch, tag or default) and check it out detached.
// A branch is followed by fetching it again, so there is no merge and no local branch to clash with.
static bool syncRepo(const std::string& dir, const std::string& url, const std::string& ref) {
    HomeLock lock;
    if (!utils::isValidRef(ref.empty() ? "HEAD" : ref)) { utils::error("Invalid git ref: " + ref); return false; }
    std::error_code ec;
    if (!fs::exists(dir, ec)) {
        utils::createDir(fs::path(dir).parent_path().string());
        if (!utils::execArgs({"git", "clone", "--no-checkout", "--quiet", "--", url, dir})) {
            utils::error("Failed to clone " + url);
            fs::remove_all(dir, ec);
            return false;
        }
    } else if (!fs::exists(dir + "/.git", ec)) {
        utils::error(dir + " exists but is not a git clone.");
        return false;
    } else {
        utils::execArgs({"git", "-C", dir, "remote", "set-url", "origin", url});
    }
    bool ok = utils::execArgs({"git", "-C", dir, "fetch", "--quiet", "--tags", "--force", "origin", ref.empty() ? "HEAD" : ref}) &&
              utils::execArgs({"git", "-C", dir, "checkout", "--quiet", "--detach", "FETCH_HEAD"});
    // a commit sha (what yenv records for a repo without tags): a short sha cannot be fetched, so fetch every branch
    if (!ok && ref.size() >= 7 && ref.size() <= 40 && ref.find_first_not_of("0123456789abcdef") == std::string::npos)
        ok = utils::execArgs({"git", "-C", dir, "fetch", "--quiet", "--tags", "--force", "origin", "+refs/heads/*:refs/remotes/origin/*"}) &&
             utils::execArgs({"git", "-C", dir, "checkout", "--quiet", "--detach", ref});
    if (!ok) utils::error("Could not fetch " + (ref.empty() ? std::string("the default branch") : "'" + ref + "'") + " from " + url + ". Keeping the existing install.");
    return ok;
}

// Puts a clone back on the commit it had before a failed install.
struct Rollback {
    std::string dir, old;
    bool armed = true;
    explicit Rollback(const std::string& d) : dir(d), old(headHash(d)) {}
    ~Rollback() { if (armed && !old.empty()) utils::execArgs({"git", "-C", dir, "checkout", "--quiet", "--detach", old}); }
};

// ---------------------------------------------------------------- system packages
// What a fresh machine needs before a part can be built: "tools" (git, cmake, a C++ compiler) for everything, plus
// per part the development packages its build looks for. Missing ones are installed before the build (sudo on
// Linux, brew on macOS, winget or choco on Windows). YENV_NO_SYSTEM_PACKAGES=1 skips the step.
struct SysPkgs { std::vector<std::string> apt, dnf, pacman, zypper, brew; };
static const std::map<std::string, SysPkgs> kSysPkgs = {
    {"tools", {{"git", "cmake", "g++", "make", "pkg-config"}, {"git", "cmake", "gcc-c++", "make", "pkgconf-pkg-config"},
               {"git", "cmake", "gcc", "make", "pkgconf"}, {"git", "cmake", "gcc-c++", "make", "pkg-config"}, {"cmake", "pkg-config"}}},
    // X11/XTest power the Events module (it builds without them as a no-op)
    {"ymm", {{"libx11-dev", "libxtst-dev"}, {"libX11-devel", "libXtst-devel"}, {"libx11", "libxtst"}, {"libX11-devel", "libXtst-devel"}, {}}},
    {"lib:raylib", {{"libx11-dev", "libxrandr-dev", "libxinerama-dev", "libxcursor-dev", "libxi-dev", "libgl1-mesa-dev"},
                    {"libX11-devel", "libXrandr-devel", "libXinerama-devel", "libXcursor-devel", "libXi-devel", "mesa-libGL-devel"},
                    {"libx11", "libxrandr", "libxinerama", "libxcursor", "libxi", "mesa"},
                    {"libX11-devel", "libXrandr-devel", "libXinerama-devel", "libXcursor-devel", "libXi-devel", "Mesa-libGL-devel"}, {}}},
    {"lib:sdl3", {{"libx11-dev", "libxext-dev", "libxrandr-dev", "libxcursor-dev", "libxi-dev", "libxss-dev", "libxfixes-dev", "libxkbcommon-dev",
                   "libwayland-dev", "wayland-protocols", "libegl1-mesa-dev", "libgl1-mesa-dev", "libasound2-dev", "libpulse-dev", "libudev-dev", "libdbus-1-dev"},
                  {"libX11-devel", "libXext-devel", "libXrandr-devel", "libXcursor-devel", "libXi-devel", "libXScrnSaver-devel", "libXfixes-devel",
                   "libxkbcommon-devel", "wayland-devel", "wayland-protocols-devel", "mesa-libEGL-devel", "mesa-libGL-devel", "alsa-lib-devel",
                   "pulseaudio-libs-devel", "systemd-devel", "dbus-devel"},
                  {"libx11", "libxext", "libxrandr", "libxcursor", "libxi", "libxss", "libxfixes", "libxkbcommon", "wayland", "wayland-protocols",
                   "mesa", "alsa-lib", "libpulse", "systemd-libs", "dbus"},
                  {"libX11-devel", "libXext-devel", "libXrandr-devel", "libXcursor-devel", "libXi-devel", "libXss-devel", "libXfixes-devel",
                   "libxkbcommon-devel", "wayland-devel", "wayland-protocols-devel", "Mesa-libEGL-devel", "Mesa-libGL-devel", "alsa-devel",
                   "libpulse-devel", "libudev-devel", "dbus-1-devel"}, {}}},
    {"lib:crypto", {{"libssl-dev"}, {"openssl-devel"}, {"openssl"}, {"libopenssl-devel"}, {"openssl@3"}}},
    // Boost is not here: its headers come from the library's own "header_deps" (below), which needs no root and no package manager
    {"lib:sqlite", {{"libsqlite3-dev"}, {"sqlite-devel"}, {"sqlite"}, {"sqlite3-devel"}, {"sqlite"}}},
    {"lib:curl", {{"libcurl4-openssl-dev"}, {"libcurl-devel"}, {"curl"}, {"libcurl-devel"}, {"curl"}}},
    {"lib:zlib", {{"zlib1g-dev"}, {"zlib-devel"}, {"zlib"}, {"zlib-devel"}, {}}},
    {"lib:treesitter", {{"libtree-sitter-dev", "libpcre2-dev"}, {"libtree-sitter-devel", "pcre2-devel"}, {"tree-sitter", "pcre2"}, {"tree-sitter-devel", "pcre2-devel"}, {"tree-sitter", "pcre2"}}},
    {"lib:protobuf", {{"libprotobuf-dev"}, {"protobuf-devel"}, {"protobuf"}, {"protobuf-devel"}, {"protobuf"}}},
    {"lib:ncurses", {{"libncurses-dev"}, {"ncurses-devel"}, {"ncurses"}, {"ncurses-devel"}, {}}},
    {"lib:httplib", {{"libssl-dev", "zlib1g-dev"}, {"openssl-devel", "zlib-devel"}, {"openssl", "zlib"}, {"libopenssl-devel", "zlib-devel"}, {"openssl@3"}}},
};

static bool onPath(const std::string& prog);
// An exit status as text: a crash on Windows is 0xC0000005, not -1073741819.
static std::string codeText(int code) {
    if (code >= 0) return std::to_string(code);
    char b[16];
    std::snprintf(b, sizeof b, "0x%08X", (unsigned)code);
    return b;
}
static bool versionLess(const std::string& a, const std::string& b);

static bool systemPackagesOff() {
    const char* off = getenv("YENV_NO_SYSTEM_PACKAGES");
    return off && *off && std::string(off) != "0";
}

#ifdef _WIN32
// A property of the newest Visual Studio with the C++ compiler, "" when there is none. CMake finds it without PATH.
static std::string vsProperty(const std::string& name) {
    const char* pf = getenv("ProgramFiles(x86)");
    std::string vswhere = std::string(pf ? pf : "C:\\Program Files (x86)") + "\\Microsoft Visual Studio\\Installer\\vswhere.exe";
    std::string out;
    return fs::exists(vswhere) && utils::captureArgs({vswhere, "-latest", "-products", "*", "-requires",
                                                      "Microsoft.VisualStudio.Component.VC.Tools.x86.x64", "-property", name}, out) ? out : "";
}
static int visualStudio() { return atoi(vsProperty("installationVersion").c_str()); } // 17 = 2022, 18 = 2026, 0 = none
// CMake 4.2 is the first that can use Visual Studio 2026. An older one (Strawberry Perl, pip) may come first on PATH: then the official installer's is put before it.
static bool cmakeKnows2026() {
    auto knows = [](const std::string& exe) {
        std::string out;
        const std::string key = "cmake version ";
        return utils::captureArgs({exe, "--version"}, out) && out.rfind(key, 0) == 0 && !versionLess(out.substr(key.size()), "4.2");
    };
    if (knows("cmake")) return true;
    const char* pf = getenv("ProgramFiles");
    const std::string dir = std::string(pf ? pf : "C:\\Program Files") + "\\CMake\\bin";
    if (!knows(dir + "\\cmake.exe")) return false;
    const char* path = getenv("PATH");
    _putenv_s("PATH", (dir + ";" + (path ? path : "")).c_str());
    return true;
}
#endif

static bool haveCompiler() {
#ifdef _WIN32
    return onPath("cl") || onPath("g++") || onPath("clang++") || visualStudio() > 0;
#else
    return onPath("c++") || onPath("g++") || onPath("clang++");
#endif
}

#ifdef _WIN32
// Programs installed by winget or choco are on the registry PATH, not yet in this process's PATH.
static void refreshPathFromRegistry() {
    auto read = [](HKEY root, const wchar_t* key) {
        wchar_t buf[32767];
        DWORD n = sizeof buf;
        if (RegGetValueW(root, key, L"Path", RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ, nullptr, buf, &n) != ERROR_SUCCESS) return std::wstring();
        wchar_t exp[32767];
        DWORD m = ExpandEnvironmentStringsW(buf, exp, 32767);
        return (m > 0 && m <= 32767) ? std::wstring(exp) : std::wstring(buf);
    };
    std::wstring p = read(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Environment") + L";" +
                     read(HKEY_CURRENT_USER, L"Environment");
    static const std::wstring start = [] { const wchar_t* w = _wgetenv(L"PATH"); return std::wstring(w ? w : L""); }(); // the PATH we were started with
    _wputenv_s(L"PATH", (p + L";" + start).c_str());
}

static bool wingetOrChoco(const std::string& wingetId, const Argv& chocoNames, const Argv& wingetExtra = {}) {
    bool ok = false;
    if (onPath("winget")) {
        Argv a = {"winget", "install", "--id", wingetId, "-e", "--accept-package-agreements", "--accept-source-agreements", "--disable-interactivity"};
        a.insert(a.end(), wingetExtra.begin(), wingetExtra.end());
        ok = utils::execArgs(a);
    }
    if (!ok && onPath("choco")) {
        Argv a = {"choco", "upgrade", "-y"}; // upgrade also installs what is missing
        a.insert(a.end(), chocoNames.begin(), chocoNames.end());
        ok = utils::execArgs(a);
    }
    refreshPathFromRegistry();
    return ok;
}

// `yenv update`: the newest version of the Visual Studio 2026 that is used and of CMake.
static void updateTools() {
    if (systemPackagesOff() || getenv("CMAKE_GENERATOR") || visualStudio() < 18) return;
    std::string edition = vsProperty("productId"); // Microsoft.VisualStudio.Product.BuildTools, ...Community
    edition = edition.substr(edition.rfind('.') + 1);
    utils::header("Checking for updates of Visual Studio and CMake...");
    for (const std::string& id : {"Microsoft.VisualStudio." + edition, std::string("Kitware.CMake")}) // a failure only means that there is nothing newer
        if (onPath("winget")) utils::runArgs({"winget", "upgrade", "--id", id, "-e", "--accept-package-agreements", "--accept-source-agreements", "--disable-interactivity"});
    if (!onPath("winget") && onPath("choco")) utils::runArgs({"choco", "upgrade", "-y", "--only-upgrade-installed", "visualstudio2026buildtools", "cmake"});
    refreshPathFromRegistry();
}

// The folder of an OpenSSL install with headers and import libraries (a folder with only headers does not count).
static std::string opensslRoot() {
    std::vector<std::string> dirs;
    if (const char* r = getenv("OPENSSL_ROOT_DIR")) dirs.push_back(r);
    for (const char* d : {"C:/Program Files/OpenSSL-Win64", "C:/Program Files/OpenSSL", "C:/OpenSSL-Win64"}) dirs.push_back(d);
    for (const auto& d : dirs) {
        if (!fs::exists(d + "/include/openssl/ssl.h")) continue;
        for (const char* lib : {"/lib/libcrypto.lib", "/lib/VC/x64/MD/libcrypto.lib", "/lib/VC/libcrypto64MD.lib"})
            if (fs::exists(d + lib)) return d;
    }
    return "";
}
static bool haveOpenSSL() { return !opensslRoot().empty(); }
#endif

// Installs what `keys` need and is missing. False only when something needed could not be installed.
static bool ensureSystemPackages(std::vector<std::string> keys) {
    if (systemPackagesOff()) return true;
    static std::set<std::string> done; // once per run
    keys.insert(keys.begin(), "tools");
    std::vector<std::string> todo;
    for (const auto& k : keys) if (done.insert(k).second) todo.push_back(k);
    if (todo.empty()) return true;
    bool needTools = std::find(todo.begin(), todo.end(), "tools") != todo.end() && (!onPath("git") || !onPath("cmake") || !haveCompiler());
#ifdef _WIN32
    // The compiler CI builds with: Visual Studio 2026, and a CMake that knows it. With CMAKE_GENERATOR set the compiler is the user's own choice.
    const bool newest = todo[0] == "tools" && !getenv("CMAKE_GENERATOR") && (visualStudio() < 18 || !cmakeKnows2026());
    if (needTools || newest) {
        const int had = visualStudio();
        utils::header("Installing build tools...");
        if (!onPath("git")) wingetOrChoco("Git.Git", {"git"});
        // an older CMake that winget knows is upgraded; for one that it does not know the installer (wix) puts a second one into Program Files
        for (const Argv& kind : {Argv{}, Argv{"--installer-type", "wix"}})
            if (!onPath("cmake") || (newest && !cmakeKnows2026())) wingetOrChoco("Kitware.CMake", {"cmake"}, kind);
        if (!haveCompiler() || (newest && had < 18)) {
            utils::info("Visual Studio 2026 C++ Build Tools: a few GB, this takes a while.");
            if (had > 0) utils::info("The older Visual Studio stays as it is. To build with it instead, set YENV_NO_SYSTEM_PACKAGES=1.");
            wingetOrChoco("Microsoft.VisualStudio.BuildTools", {"visualstudio2026buildtools", "visualstudio2026-workload-vctools"},
                          {"--override", "--wait --passive --add Microsoft.VisualStudio.Workload.VCTools --includeRecommended"});
        }
        if (!onPath("git") || !onPath("cmake") || !haveCompiler()) {
            utils::error("Git, CMake and the Visual Studio C++ Build Tools are needed; install them (winget or choco was not able to) and open a new terminal.");
            return false;
        }
        if (newest && (visualStudio() < 18 || !cmakeKnows2026()))
            utils::warn("Could not get Visual Studio 2026 (C++ Build Tools) with CMake 4.2 or newer; going on with the compiler that is here.");
    }
    for (const auto& k : todo)
        if ((k == "lib:crypto" || k == "lib:httplib") && !haveOpenSSL()) {
            utils::header("Installing OpenSSL (needed by " + k.substr(4) + ")...");
            if (!wingetOrChoco("ShiningLight.OpenSSL.Dev", {"openssl"}) || !haveOpenSSL()) {
                utils::error("OpenSSL 3 with headers is needed: install it (https://slproweb.com/products/Win32OpenSSL.html) or set OPENSSL_ROOT_DIR.");
                return false;
            }
        }
    return true;
#else
    // the package manager and how to ask it whether a package is there
    enum Mgr { None, Apt, Dnf, Pacman, Zypper, Brew } mgr = None;
#ifdef __APPLE__
    if (needTools && !haveCompiler()) {
        utils::error("A C++ compiler is needed: run 'xcode-select --install', then try again.");
        return false;
    }
    if (onPath("brew")) mgr = Brew;
#else
    if (onPath("apt-get")) mgr = Apt;
    else if (onPath("dnf")) mgr = Dnf;
    else if (onPath("pacman")) mgr = Pacman;
    else if (onPath("zypper")) mgr = Zypper;
#endif
    std::vector<std::string> wanted;
    for (const auto& k : todo) {
        auto it = kSysPkgs.find(k);
        if (it == kSysPkgs.end() || (k == "tools" && !needTools)) continue;
        const auto& p = it->second;
        const auto& list = mgr == Apt ? p.apt : mgr == Dnf ? p.dnf : mgr == Pacman ? p.pacman : mgr == Zypper ? p.zypper : p.brew;
        for (const auto& x : list) if (std::find(wanted.begin(), wanted.end(), x) == wanted.end()) wanted.push_back(x);
    }
    if (wanted.empty()) return true;
    if (mgr == None) {
        if (needTools) { utils::error("git, cmake and a C++17 compiler are needed and no known package manager was found."); return false; }
        return true; // unknown distribution: let the build say what it misses
    }
    std::vector<std::string> missing;
    for (const auto& x : wanted) {
        std::string out;
        bool have = mgr == Apt      ? (utils::captureArgs({"dpkg-query", "-W", "-f=${Status}", x}, out) && out.find("ok installed") != std::string::npos)
                  : mgr == Pacman   ? utils::captureArgs({"pacman", "-T", x}, out)
                  : mgr == Brew     ? utils::captureArgs({"brew", "list", "--versions", x}, out)
                                    : utils::captureArgs({"rpm", "-q", "--whatprovides", x}, out);
        if (!have) missing.push_back(x);
    }
    if (missing.empty()) return true;
    std::string names;
    for (const auto& x : missing) names += " " + x;
    utils::header("Installing system packages:" + names);
    Argv pre;
    if (mgr != Brew && geteuid() != 0) {
        if (!onPath("sudo")) { utils::error("Not root and no sudo: install these as root, then try again:" + names); return false; }
        pre = {"sudo"};
    }
    auto run = [&](Argv a) { a.insert(a.begin(), pre.begin(), pre.end()); return utils::execArgs(a); };
    bool ok = false;
    if (mgr == Apt) {
        Argv a = {"env", "DEBIAN_FRONTEND=noninteractive", "apt-get", "install", "-y", "--no-install-recommends"};
        a.insert(a.end(), missing.begin(), missing.end());
        ok = run(a);
        if (!ok) { run({"apt-get", "update"}); ok = run(a); } // a fresh machine may have no package lists yet
    } else if (mgr == Dnf) {
        Argv a = {"dnf", "install", "-y"}; a.insert(a.end(), missing.begin(), missing.end()); ok = run(a);
    } else if (mgr == Pacman) {
        Argv a = {"pacman", "-S", "--needed", "--noconfirm"}; a.insert(a.end(), missing.begin(), missing.end());
        ok = run(a);
        if (!ok) { a[1] = "-Syu"; ok = run(a); } // no package database yet
    } else if (mgr == Zypper) {
        Argv a = {"zypper", "--non-interactive", "install"}; a.insert(a.end(), missing.begin(), missing.end()); ok = run(a);
    } else {
        Argv a = {"brew", "install"}; a.insert(a.end(), missing.begin(), missing.end()); ok = run(a);
    }
    if (!ok) { utils::error("Could not install the system packages:" + names); return false; }
    return true;
#endif
}


static json readJsonFile(const fs::path& p);
// ---------------------------------------------------------------- header-only dependencies
// A library's ylib.json may list "header_deps": header-only libraries (Boost for httplib) that it needs and that no
// package manager call should have to provide. Each entry:
//   {"name": "boost", "version_file": "boost/version.hpp", "version_macro": "BOOST_VERSION", "min": "1.83.0",
//    "env": "BOOST_ROOT", "url": "https://...tar.gz", "sha256": "<64 hex>", "pin": "1.92.0",
//    "member": "boost_1_92_0/boost", "root": "boost_1_92_0", "cmake_var": "YHTTP_BOOST_ROOT"}
//    (.tar.gz, not .tar.bz2: the tar of Windows before 2025 waits for ever on one)
// A system copy that is new enough is used (BOOST_ROOT, /usr/include, /usr/local/include, brew's, MacPorts', C:/local/boost_*, C:/Boost);
// otherwise the pinned archive is downloaded (https or file), its SHA-256 is checked, and only `member` is unpacked into
// ~/.yenv/deps/<name>-<pin>/. The same version rule (min) is in the library's CMake, so a build outside yenv checks the same.
// The version macro has the form major*100000 + minor*100 + patch (Boost's).
static bool versionLess(const std::string& a, const std::string& b) {
    auto parts = [](const std::string& v) {
        std::vector<long> r;
        std::stringstream ss(v);
        std::string t;
        while (std::getline(ss, t, '.')) r.push_back(atol(t.c_str()));
        r.resize(3, 0);
        return r;
    };
    return parts(a) < parts(b);
}
static std::string headerVersion(const std::string& root, const json& d) {
    std::ifstream f(root + "/" + d.value("version_file", ""));
    std::string line, macro = d.value("version_macro", "");
    while (f && std::getline(f, line)) {
        std::string key = "#define " + macro + " ";
        if (line.compare(0, key.size(), key) == 0) {
            long n = atol(line.c_str() + key.size());
            return std::to_string(n / 100000) + "." + std::to_string(n / 100 % 1000) + "." + std::to_string(n % 100);
        }
    }
    return "";
}
static std::string sha256Of(const std::string& file) {
    std::string out;
    Argv a;
#ifdef _WIN32
    a = {"certutil", "-hashfile", file, "SHA256"};
#elif defined(__APPLE__)
    a = {"shasum", "-a", "256", file};
#else
    a = {"sha256sum", file};
#endif
    if (!utils::captureArgs(a, out)) return "";
    // sha256sum / shasum: "<hash>  <file>"; certutil: a line with the 64 digits after a header line. The first word of 64 hex digits is it.
    std::stringstream ss(out);
    std::string w;
    while (ss >> w) {
        if (w.size() != 64) continue;
        bool hex = true;
        for (char c : w) hex = hex && isxdigit((unsigned char)c);
        if (hex) { for (char& c : w) c = (char)tolower((unsigned char)c); return w; }
    }
    return "";
}
// The folder that holds `version_file` for this dependency, installed on demand; "" on failure. Sets cmakeArg to -D<var>=<folder>.
static std::string ensureHeaderDep(const json& d, std::string& cmakeArg) {
    std::string name = d.value("name", ""), min = d.value("min", "0"), pin = d.value("pin", ""), vf = d.value("version_file", "");
    if (name.empty() || vf.empty()) { utils::error("A header_deps entry of ylib.json needs name and version_file."); return ""; }
    auto good = [&](const std::string& root) {
        std::string v = headerVersion(root, d);
        return !v.empty() && !versionLess(v, min);
    };
    std::vector<std::string> roots;
    if (d.contains("env")) if (const char* e = getenv(d["env"].get<std::string>().c_str())) roots.push_back(e);
    for (const char* r : {"/usr/include", "/usr/local/include", "/opt/homebrew/include", "/opt/local/include", "C:/Boost", "C:/Boost/include"}) roots.push_back(r);
    std::error_code ec;
#ifdef _WIN32
    for (auto& e : fs::directory_iterator("C:/local", ec))
        if (e.path().filename().string().rfind("boost_", 0) == 0) roots.push_back(e.path().string());
#endif
    for (const auto& r : roots)
        if (!r.empty() && good(r)) {
            utils::info(name + " " + headerVersion(r, d) + " found in " + r);
            if (d.contains("cmake_var")) cmakeArg = "-D" + d["cmake_var"].get<std::string>() + "=" + r;
            return r;
        }
    std::string url = d.value("url", ""), sha = d.value("sha256", ""), member = d.value("member", ""), root = d.value("root", "");
    if (url.empty() || sha.size() != 64 || member.empty() || pin.empty()) {
        utils::error(name + " " + min + " or newer is needed (headers only) and no copy was found; set " + d.value("env", "its root variable") + " to one.");
        return "";
    }
    bool https = url.rfind("https://", 0) == 0, file = url.rfind("file://", 0) == 0;
    if (!https && !file) { utils::error("header_deps url must be https:// or file://"); return ""; }
    std::string base = G() + "/deps/" + name + "-" + pin, top = root.empty() ? base : base + "/" + root;
    if (fs::exists(top + "/" + vf) && good(top)) {
        if (d.contains("cmake_var")) cmakeArg = "-D" + d["cmake_var"].get<std::string>() + "=" + top;
        return top;
    }
    utils::header("Downloading " + name + " " + pin + " (only its headers are kept; checked against SHA-256 " + sha.substr(0, 12) + "...)");
    fs::remove_all(base, ec);
    fs::create_directories(base, ec);
    std::string arch = base + "/download.tmp";
    if (!utils::execArgs({"curl", "-fL", "--proto", https ? "=https" : "=file", "--retry", "2", "-o", arch, url})) {
        utils::error("Download failed: " + url);
        return "";
    }
    std::string got = sha256Of(arch);
    if (got != sha) {
        fs::remove(arch, ec);
        utils::error("The checksum of the " + name + " archive is wrong (got " + (got.empty() ? "none" : got) + ", wanted " + sha + "); not used.");
        return "";
    }
    std::string tar = "tar";
#ifdef _WIN32
    // Windows' own tar: the one of Git needs minutes for the many small files
    if (const char* root = getenv("SystemRoot")) if (fs::exists(std::string(root) + "\\System32\\tar.exe")) tar = std::string(root) + "\\System32\\tar.exe";
#endif
    // From inside the folder: Windows' tar does not find a path with letters that its code page lacks (C:\Users\Ağaç)
    const fs::path before = fs::current_path(ec);
    fs::current_path(base, ec);
    bool ok = !ec && utils::execArgs({tar, "-xf", "download.tmp", member});
    fs::current_path(before, ec);
    fs::remove(arch, ec);
    if (!ok || !good(top)) { utils::error("Cannot unpack " + name + " (needs a tar that reads this kind of archive)."); fs::remove_all(base, ec); return ""; }
    if (d.contains("cmake_var")) cmakeArg = "-D" + d["cmake_var"].get<std::string>() + "=" + top;
    return top;
}
// every header dependency of the library in `dir` (its ylib.json); adds the cmake arguments
static bool ensureHeaderDeps(const std::string& dir, Argv& cfg) {
    json m = readJsonFile(dir + "/ylib.json");
    if (!m.is_object() || !m.contains("header_deps") || !m["header_deps"].is_array()) return true;
    for (const auto& d : m["header_deps"]) {
        std::string arg;
        if (ensureHeaderDep(d, arg).empty()) return false;
        if (!arg.empty()) cfg.push_back(arg);
    }
    return true;
}

static bool cmakeBuild(const std::string& dir, const Argv& extra = {}) {
    HomeLock lock;
#ifdef _WIN32
    // A build folder stays with the Visual Studio it was made with (so do the projects below its _deps): a newer one starts a new folder.
    // The old one waits next to it until the new build is good: `ymm -t` needs it.
    std::ifstream cache(dir + "/build/CMakeCache.txt");
    const std::string key = "CMAKE_GENERATOR:INTERNAL=Visual Studio ";
    std::string line;
    bool older = false;
    while (std::getline(cache, line)) older = older || (line.rfind(key, 0) == 0 && atoi(line.c_str() + key.size()) < visualStudio());
    cache.close();
    if (older && !getenv("CMAKE_GENERATOR") && cmakeKnows2026()) {
        const fs::path build = dir + "/build", old = dir + "/build.old";
        std::error_code ec;
        fs::remove_all(old, ec);
        fs::rename(build, old, ec);
        if (ec) { utils::error("Cannot move " + build.string() + " (is a program from it running?): " + ec.message()); return false; }
        const bool ok = cmakeBuild(dir, extra);
        if (!ok) { fs::remove_all(build, ec); fs::rename(old, build, ec); }
        fs::remove_all(old, ec);
        return ok;
    }
#endif
    utils::info("Configuring CMake...");
    Argv cfg = {"cmake", "-S", dir, "-B", dir + "/build", "-DCMAKE_BUILD_TYPE=Release"};
    cfg.insert(cfg.end(), extra.begin(), extra.end());
    if (!utils::execArgs(cfg)) { utils::error("CMake configuration failed."); return false; }
    utils::info("Compiling...");
    // bare --parallel means unlimited jobs with make, which runs CI runners out of memory
    unsigned jobs = std::max(1u, std::thread::hardware_concurrency());
    if (const char* j = getenv("YENV_JOBS")) { int n = atoi(j); if (n >= 1 && n <= 256) jobs = n; }
    Argv build = {"cmake", "--build", dir + "/build", "--config", "Release", "--parallel", std::to_string(jobs)};
#ifdef _WIN32
    // The file tracking of Visual Studio 2022 loses paths with letters outside ASCII (a user name): a changed header rebuilt nothing, and the libraries stayed old.
    if (visualStudio() < 18 && std::any_of(dir.begin(), dir.end(), [](unsigned char c) { return c > 127; })) build.push_back("--clean-first");
#endif
    if (!utils::execArgs(build)) {
        utils::error("Compilation failed.");
        return false;
    }
    return true;
}

// Copy each file next to its destination, then rename over it (a running binary is never overwritten in place).
using FileList = std::vector<std::pair<fs::path, fs::path>>;
#ifdef _WIN32
// A free name for a file that a running program still holds; main.cpp removes *.old at the next start.
static fs::path asideName(const fs::path& p) {
    std::error_code ec;
    for (int i = 0;; i++) {
        fs::path old = p;
        old += (i ? "." + std::to_string(i) : std::string()) + ".old";
        fs::remove(old, ec);
        if (!fs::exists(old, ec)) return old;
    }
}
#endif
static bool placeFiles(const FileList& files) {
    for (const auto& [from, to] : files) {
        std::error_code ec;
        fs::create_directories(to.parent_path(), ec);
        fs::path tmp = to; tmp += ".new";
        fs::copy_file(from, tmp, fs::copy_options::overwrite_existing, ec);
        if (!ec) fs::rename(tmp, to, ec);
#ifdef _WIN32
        if (ec) { // a running .exe (yenv itself, an open ymm-lsp) cannot be replaced, but it can be moved aside
            std::error_code e2;
            fs::rename(to, asideName(to), e2);
            if (!e2) { ec.clear(); fs::rename(tmp, to, ec); }
        }
#endif
        if (ec) { utils::error("Cannot install " + to.string() + ": " + ec.message()); return false; }
    }
    return true;
}

// ---------------------------------------------------------------- ymm
static bool findYmmBuild(const std::string& tc, FileList& out) {
    fs::path exe = tc + "/build/release/" + exeName("ymm");
    if (!fs::exists(exe)) exe = tc + "/build/" + exeName("ymm"); // fallback
    for (const char* d : {"/build/release/Release/", "/build/Release/"}) // Visual Studio (multi-config) puts it a level deeper
        if (!fs::exists(exe)) exe = tc + d + exeName("ymm");
    if (!fs::exists(exe)) { utils::error("Could not find compiled ymm binary."); return false; }
    fs::path bin = G() + "/bin";
    out.push_back({exe, bin / exeName("ymm")});
    // ymm loads libylang_core from its own directory; ship it alongside
    for (const auto& e : fs::directory_iterator(exe.parent_path())) {
        std::string f = e.path().filename().string();
        std::string ext = e.path().extension().string();
        bool shared = ext == ".so" || ext == ".dylib" || ext == ".dll" || f.find(".so.") != std::string::npos;
        if (shared && (f.rfind("libylang_core", 0) == 0 || f.rfind("ylang_core", 0) == 0)) out.push_back({e.path(), bin / f});
    }
    // `ymm strictify` looks for strictify.ymm next to ymm (Yenv installs only the binary otherwise)
    fs::path strictify = tc + "/tools/strictify/strictify.ymm";
    if (fs::exists(strictify)) out.push_back({strictify, bin / "strictify.ymm"});
    return true;
}

// What the build of a C++ library in `dir` puts into ~/.yenv/lib, as (from, to); returns the number of modules found.
static int builtFiles(const std::string& dir, FileList& out) {
    // install whatever module the repo builds (repo name and module name can differ, e.g. y-lib-httplib -> liby-http)
#ifdef _WIN32
    const std::string prefix = "y-", altPrefix = "liby-", suffix = ".dll";
#elif defined(__APPLE__)
    const std::string prefix = "liby-", altPrefix = "liby-", suffix = ".dylib";
#else
    const std::string prefix = "liby-", altPrefix = "liby-", suffix = ".so";
#endif
    fs::path outLib = G() + "/lib";
    int found = 0;
    for (const std::string& d : {dir + "/build", dir + "/build/Release"}) {
        std::error_code ec;
        if (!fs::is_directory(d, ec)) continue;
        for (const auto& entry : fs::directory_iterator(d, ec)) {
            std::string fname = entry.path().filename().string();
            const std::string* p = fname.rfind(prefix, 0) == 0 ? &prefix : (fname.rfind(altPrefix, 0) == 0 ? &altPrefix : nullptr);
#ifdef _WIN32
            // a DLL that the build left next to the library (OpenSSL, SDL ...) is one it loads: it goes next to it
            if (!p && entry.path().extension() == ".dll") { out.push_back({entry.path(), outLib / fname}); continue; }
#endif
            if (!p || fname.size() <= p->size() + suffix.size() || fname.compare(fname.size() - suffix.size(), suffix.size(), suffix) != 0) continue;
            std::string module = fname.substr(p->size(), fname.size() - p->size() - suffix.size());
            std::transform(module.begin(), module.end(), module.begin(), [](unsigned char ch) { return std::tolower(ch); });
            out.push_back({entry.path(), outLib / (prefix + module + suffix)});
            found++;
        }
    }
    std::error_code ec;
    if (fs::is_directory(dir + "/docs", ec))
        for (const auto& e : fs::directory_iterator(dir + "/docs", ec))
            if (e.path().extension() == ".json") out.push_back({e.path(), outLib / e.path().filename()});
    return found;
}

// Builds library <name> against the installed toolchain headers and the kit. fetch=false rebuilds the current checkout.
static bool installKit(const std::string& ref);
static bool buildLib(const std::string& name, const std::string& ref, bool fetch, FileList& out, std::string& commit) {
    std::string tc = G() + "/toolchain", dir = srcDir("lib:" + name);
    if (!fs::exists(tc + "/include/ylang/vm.hpp")) {
        utils::error("Ymm toolchain not found. Run 'yenv install ymm' first.");
        return false;
    }
#ifdef _WIN32
    if (!fs::exists(tc + "/include/ylang/library_host.hpp")) { // a DLL gets what it needs from ymm through this table
        utils::error("The installed ymm is too old for C++ libraries on Windows (its headers lack ylang/library_host.hpp). Run 'yenv update ymm' first.");
        return false;
    }
#endif
    std::string b, c;
    if (!installedInfo("kit", b, c) || !fs::exists(srcDir("kit"))) {
        utils::info("Library kit missing, installing it first.");
        if (!installKit("")) return false;
    }
    if (!ensureSystemPackages({"lib:" + name})) return false;
    if (fetch && !syncRepo(dir, repoUrl(repoOf("lib:" + name)), ref)) return false;
    if (!fs::exists(dir + "/CMakeLists.txt")) { utils::error("No library sources in " + dir); return false; }
    Argv cfg = {"-DYLANG_DIR=" + tc, "-DYLIB_KIT_DIR=" + srcDir("kit")};
    if (!ensureHeaderDeps(dir, cfg)) return false;
#ifdef _WIN32
    // _INIT keeps CMake's own defaults such as /EHsc; YLANG_LIBRARY makes the headers take everything from ymm through its table
    cfg.push_back("-DCMAKE_CXX_FLAGS_INIT=/DYLANG_LIBRARY /DNOMINMAX /DWIN32_LEAN_AND_MEAN /utf-8 /bigobj /Zc:__cplusplus");
    std::string ssl = opensslRoot(); // an incomplete OpenSSL folder may come first in CMake's own search
    if (!ssl.empty()) cfg.push_back("-DOPENSSL_ROOT_DIR=" + ssl);
#endif
#ifdef __APPLE__
    std::string ssl; // brew's openssl@3 is keg-only: CMake does not look there by itself
    if (onPath("brew") && utils::captureArgs({"brew", "--prefix", "openssl@3"}, ssl) && fs::exists(ssl)) cfg.push_back("-DOPENSSL_ROOT_DIR=" + ssl);
#endif
    if (!cmakeBuild(dir, cfg)) return false;
    commit = headHash(dir);

    if (!builtFiles(dir, out)) { utils::error("Could not find compiled shared library for " + name); return false; }
    return true;
}

static void installDocs(const std::string& tc) {
    try {
        std::string docsSrc = tc + "/docs";
        if (fs::exists(docsSrc)) {
            fs::path manDest = docsDir();
            fs::create_directories(manDest);
            for (const auto& entry : fs::directory_iterator(docsSrc))
                fs::copy(entry.path(), manDest / entry.path().filename(), fs::copy_options::recursive | fs::copy_options::overwrite_existing);
        }
    } catch (const fs::filesystem_error& e) {
        utils::warn(std::string("Could not install docs: ") + e.what());
    }
}

// Everything is built first (language, then every installed library against its headers);
// installed files are replaced only when all builds succeeded.
bool installYmm(const std::string& refIn) {
    std::string ref = resolveRef("ymm", refIn), tc = G() + "/toolchain";
    utils::header("Installing Ymm" + (ref.empty() ? std::string(" (default branch)") : " from '" + ref + "'") + "...");
    if (!utils::createDir(G() + "/bin")) { utils::error("Cannot create " + G()); return false; }

    if (!ensureSystemPackages({"ymm"})) return false;
    Rollback rb(tc);
    if (!syncRepo(tc, repoUrl(repoOf("ymm")), ref)) return false;
    if (!cmakeBuild(tc)) { utils::error("Build failed; the installed ymm and libraries are unchanged."); return false; }

    FileList files;
    if (!findYmmBuild(tc, files)) return false;

    json s = loadState();
    for (auto& [k, v] : s["components"].items()) {
        if (!isLib(k)) continue;
        std::string name = k.substr(4), commit;
        if (v.value("kind", "cpp") == "ymm") continue; // nothing to rebuild
        utils::info("Rebuilding library " + name + " against the new headers...");
        if (!buildLib(name, "", false, files, commit)) {
            utils::error("Library " + name + " does not build against this ymm; nothing was changed.");
            return false;
        }
    }

    utils::info("Setting up binaries and environment...");
    if (!placeFiles(files)) return false;
    installDocs(tc);
    rb.armed = false;
    record("ymm", ref, headHash(tc));

    utils::success("Ymm installed successfully!");
#ifdef _WIN32
    if (!onPath("ymm")) {
        const std::string bin = fs::path(G() + "/bin").make_preferred().string();
        utils::info("Add " + bin + " to your PATH and open a new terminal:");
        std::cout << utils::YELLOW << "[Environment]::SetEnvironmentVariable(\"Path\", [Environment]::GetEnvironmentVariable(\"Path\", \"User\") + \";" << bin << "\", \"User\")  # PowerShell\n" << utils::RESET;
    }
#else
    utils::info("Make sure to add " + G() + "/bin to your PATH environment variable.");
    std::cout << utils::YELLOW << "export PATH=\"$HOME/.yenv/bin:$PATH\"\n" << utils::RESET;
#endif
    return true;
}

// ---------------------------------------------------------------- library index and manifest
// The index is the git repository y-lib-index (libs/<name>.json: repo URL, kind, versions -> tag, commit, ABI list),
// cloned to ~/.yenv/index. YENV_INDEX_URL replaces its URL. A library manifest is ylib.json in the library's root.
// Parses a JSON file the user wrote (ylib.json, ymm.json). On a syntax error the reason names the file, line, column and what was expected.
static bool parseJsonFile(const fs::path& p, json& out, std::string& why) {
    std::ifstream f(p);
    std::stringstream ss; ss << f.rdbuf();
    try { out = json::parse(ss.str()); return true; }
    catch (const json::parse_error& e) {
        std::string m = e.what();
        size_t br = m.find("] "); // "[json.exception.parse_error.101] parse error at line 1, column 30: ..."
        if (m.rfind("[json.", 0) == 0 && br != std::string::npos) m = m.substr(br + 2);
        if (m.rfind("parse error at ", 0) == 0) m = m.substr(15);
        why = p.string() + ": invalid JSON at " + m;
        return false;
    } catch (const std::exception& e) { why = p.string() + ": " + e.what(); return false; }
}

static json readJsonFile(const fs::path& p) {
    std::error_code ec;
    if (!fs::is_regular_file(p, ec)) return json();
    try { std::ifstream f(p); return json::parse(f); } catch (...) { return json(); }
}

static std::string lowerStr(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char ch) { return (char)std::tolower(ch); });
    return s;
}

static std::string indexDir() { return G() + "/index"; }

static bool syncIndex() {
    static int state = 0; // 0 not tried, 1 ok, 2 failed
    if (!state) {
        const char* u = getenv("YENV_INDEX_URL");
        std::string url = (u && *u) ? u : repoUrl("y-lib-index");
        if (url[0] == '-') { state = 2; return false; }
        utils::info("Reading the library index...");
        state = syncRepo(indexDir(), url, "main") ? 1 : 2;
        if (state == 2) utils::warn("The library index is not reachable; libraries that are not installed yet are looked up as y-lib-<name> repositories.");
    }
    return state == 1;
}

static json indexEntry(const std::string& name) {
    if (!syncIndex()) return json();
    json e = readJsonFile(indexDir() + "/libs/" + name + ".json");
    if (!e.is_object() || !e.contains("repo") || !e["repo"].is_string() || !e.contains("versions") || !e["versions"].is_object()) return json();
    return e;
}

// x.y.z -> comparable triple; anything else sorts first
static std::array<long, 3> semver(const std::string& v) {
    std::array<long, 3> r = {-1, 0, 0};
    long a, b, c;
    if (sscanf(v.c_str(), "%ld.%ld.%ld", &a, &b, &c) == 3) r = {a, b, c};
    return r;
}

static int toolchainAbi();
// the newest version that does not need a newer ymm than the installed one (no abi.hpp: a ymm from before the ABI number); the newest of all when every version does
static std::string newestVersion(const json& versions) {
    const int have = std::max(1, toolchainAbi());
    std::string best, fits;
    for (auto& [v, d] : versions.items()) {
        if (best.empty() || semver(v) > semver(best)) best = v;
        int low = 0;
        if (d.contains("abi") && d["abi"].is_array()) for (auto& a : d["abi"]) if (a.is_number_integer()) low = low ? std::min(low, a.get<int>()) : a.get<int>();
        if (low <= have && (fits.empty() || semver(v) > semver(fits))) fits = v;
    }
    return fits.empty() ? best : fits;
}

// "*", "", "x.y.z", ">=x.y.z", "^x.y.z": other forms are accepted
static bool versionSatisfies(const std::string& have, const std::string& req) {
    if (req.empty() || req == "*") return true;
    auto h = semver(have);
    if (req.rfind(">=", 0) == 0) return h >= semver(req.substr(2));
    if (req[0] == '^') { auto r = semver(req.substr(1)); return h[0] == r[0] && h >= r; }
    if (isdigit((unsigned char)req[0])) return h == semver(req);
    return true;
}

static int toolchainAbi() {
    std::ifstream f(G() + "/toolchain/include/ylang/abi.hpp");
    std::string line;
    static const std::regex re(R"(#define\s+YLANG_ABI_VERSION\s+(\d+))");
    std::smatch m;
    while (std::getline(f, line)) if (std::regex_search(line, m, re)) return std::stoi(m[1]);
    return 0;
}

// What a ylib.json must say. Returns the problems (empty = fine); the same rules as tools/validate.py of y-lib-index.
static std::vector<std::string> manifestProblems(const json& m, const std::string& libName, const std::string& kind, const std::string& version) {
    std::vector<std::string> p;
    if (!m.is_object()) return {"ylib.json is not a JSON object"};
    auto str = [&](const char* k) { return m.contains(k) && m[k].is_string() ? m[k].get<std::string>() : std::string(); };
    if (str("name").empty()) p.push_back("'name' is missing");
    else if (!libName.empty() && lowerStr(str("name")) != lowerStr(libName)) p.push_back("'name' is \"" + str("name") + "\", the library is called \"" + libName + "\"");
    static const std::regex ver(R"(^(0|[1-9]\d*)\.(0|[1-9]\d*)\.(0|[1-9]\d*)(-[0-9A-Za-z.-]+)?$)");
    if (!std::regex_match(str("version"), ver)) p.push_back("'version' must be x.y.z");
    else if (!version.empty() && str("version") != version) p.push_back("'version' is " + str("version") + ", expected " + version);
    if (str("kind") != "cpp" && str("kind") != "ymm") p.push_back("'kind' must be \"cpp\" or \"ymm\"");
    else if (!kind.empty() && str("kind") != kind) p.push_back("'kind' is " + str("kind") + ", expected " + kind);
    bool hasEntry = !str("entry").empty(), hasModules = m.contains("modules") && m["modules"].is_array() && !m["modules"].empty();
    if (!hasEntry && !hasModules) p.push_back("needs 'entry' (the library file) or a 'modules' list");
    if (str("kind") == "cpp" && !(m.contains("abi") && m["abi"].is_number_integer() && m["abi"].get<int>() >= 1)) p.push_back("a cpp library needs 'abi' (YLANG_ABI_VERSION it was built for)");
    if (m.contains("dependencies") && !m["dependencies"].is_object()) p.push_back("'dependencies' must be an object");
    if (str("kind") == "ymm" && hasEntry) {
        std::string e = str("entry");
        if (e.size() < 5 || e.compare(e.size() - 4, 4, ".ymm") != 0 || e.find("..") != std::string::npos || e[0] == '/') p.push_back("'entry' of a ymm library must be a relative .ymm file");
    }
    return p;
}

static bool looksLikeUrl(const std::string& s) {
    return s.find("://") != std::string::npos || s.rfind("git@", 0) == 0 || (s.size() > 4 && s.compare(s.size() - 4, 4, ".git") == 0);
}

// y-lib-json.git, https://host/x/y-lib-json/ -> json
static std::string nameFromUrl(std::string u) {
    while (!u.empty() && u.back() == '/') u.pop_back();
    size_t cut = u.find_last_of("/:");
    std::string n = cut == std::string::npos ? u : u.substr(cut + 1);
    if (n.size() > 4 && n.compare(n.size() - 4, 4, ".git") == 0) n.resize(n.size() - 4);
    if (n.rfind("y-lib-", 0) == 0) n = n.substr(6);
    return n;
}

// Libraries that are not C++ ones: the folder ymm searches for `import "name.ymm"` (see src/installed_ymm.hpp of y---lang)
static fs::path ymmLibDir(const std::string& name) { return fs::path(G()) / "lib" / "ymm" / name; }

static bool placeYmmLibrary(const std::string& name, const std::string& src, const json& man) {
    std::string entry = man.value("entry", "");
    if (entry.empty() || !fs::is_regular_file(fs::path(src) / entry)) {
        utils::error("The entry file '" + entry + "' named in ylib.json is not in the repository.");
        return false;
    }
    fs::path dest = ymmLibDir(name), stage = dest; stage += ".new";
    std::error_code ec;
    fs::remove_all(stage, ec);
    fs::create_directories(stage, ec);
    for (const auto& e : fs::directory_iterator(src, ec)) {
        std::string f = e.path().filename().string();
        if (f == ".git" || f == ".github" || f == "tests" || f == "build") continue;
        fs::copy(e.path(), stage / f, fs::copy_options::recursive | fs::copy_options::overwrite_existing, ec);
        if (ec) { utils::error("Cannot copy " + f + ": " + ec.message()); fs::remove_all(stage, ec); return false; }
    }
    fs::remove_all(dest, ec);
    fs::rename(stage, dest, ec);
    if (ec) { utils::error("Cannot install " + dest.string() + ": " + ec.message()); return false; }
    utils::success("Installed " + dest.string());
    utils::info("Use it with: import \"" + fs::path(entry).filename().string() + "\"  (or import \"" + entry + "\")");
    return true;
}

// Adds the manifest files of a C++ library to `files` (which already holds what builtFiles found).
static void manifestFiles(const std::string& name, const std::string& src, const json& man, FileList& files) {
    // the manifest next to the library: <module>.ylib.json (the strict checker's third candidate), and <Module>.json when
    // the manifest carries the signatures itself and no docs/*.json provides them
    fs::path outLib = G() + "/lib";
    std::vector<std::string> modules;
    if (man.contains("modules") && man["modules"].is_array()) for (auto& m : man["modules"]) modules.push_back(m.value("module", ""));
    else modules.push_back(man.value("module", man.value("name", name)));
    bool carries = man.contains("functions") || man.contains("classes") || man.contains("signatures");
    for (const auto& mod : modules) {
        if (mod.empty() || !utils::isValidName(mod)) continue;
        files.push_back({fs::path(src) / "ylib.json", outLib / (lowerStr(mod) + ".ylib.json")});
        bool provided = false;
        for (const auto& f : files) if (lowerStr(f.second.filename().string()) == lowerStr(mod) + ".json") provided = true;
        if (carries && !provided && modules.size() == 1) files.push_back({fs::path(src) / "ylib.json", outLib / (mod + ".json")});
    }
    if (!fs::exists(fs::path(src) / "ylib.json")) files.erase(std::remove_if(files.begin(), files.end(), [](const std::pair<fs::path, fs::path>& f) { return f.first.filename() == "ylib.json"; }), files.end());
}

static bool libInstalled(const std::string& name);

// name: the library name (or the name derived from a URL); urlIn: a git URL to install from (skips the index).
// refIn: a version of the index, a tag, a branch or a commit. Without one an index library gets its newest version
// and keeps following the index on `yenv update`.
// `yenv install file:///path` takes the last commit of that repository; edits that are not committed are not installed.
static void warnUncommitted(const std::string& url) {
    if (url.rfind("file://", 0) != 0) return;
    std::string path = url.substr(7);
#ifdef _WIN32
    if (path.size() > 2 && path[0] == '/' && path[2] == ':') path = path.substr(1); // file:///C:/x
#endif
    std::string out;
    if (!fs::is_directory(path) || !utils::captureArgs({"git", "-C", path, "status", "--porcelain"}, out) || out.empty()) return;
    std::stringstream ss(out);
    std::string line, names;
    int n = 0;
    while (std::getline(ss, line)) {
        if (line.size() < 4) continue;
        if (++n <= 5) names += (names.empty() ? "" : ", ") + line.substr(3);
    }
    if (n > 0) utils::warn("The working tree " + path + " has uncommitted changes that are NOT installed (" + names + (n > 5 ? ", and " + std::to_string(n - 5) + " more" : "") + "). Commit them first.");
}

// Number of C++ sources of a library, to tell the user that the build takes a while.
static int countSources(const std::string& dir) {
    int n = 0;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
        std::string nm = it->path().filename().string();
        if (it->is_directory(ec) && (nm == "build" || nm == ".git" || nm == "_deps")) { it.disable_recursion_pending(); continue; }
        std::string e = it->path().extension().string();
        if (it->is_regular_file(ec) && (e == ".cpp" || e == ".cc" || e == ".cxx" || e == ".c")) n++;
    }
    return n;
}

bool installLibrary(const std::string& name, const std::string& refIn, const std::string& urlIn = "", int depth = 0) {
    HomeLock lock;
    std::string key = "lib:" + name;
    json st = loadState();
    json old = st["components"].contains(key) ? st["components"][key] : json::object();
    bool tracking = old.value("index", false) && !old.value("pinned", false);
    std::string ref = refIn;
    if (ref.empty() && !tracking) ref = resolveRef(key, "");
    std::string url = urlIn, kind, version;
    json abis; bool fromIndex = false;
    if (url.empty()) {
        json e = indexEntry(name);
        if (e.is_object()) {
            fromIndex = true; url = e["repo"].get<std::string>(); kind = e.value("kind", "");
            const json& vs = e["versions"];
            std::string pick;
            if (ref.empty()) pick = newestVersion(vs);
            else if (vs.contains(ref)) pick = ref;
            else for (auto& [v, d] : vs.items()) if (d.value("tag", "") == ref) pick = v;
            if (!pick.empty()) { ref = vs[pick].value("tag", ""); version = pick; abis = vs[pick].value("abi", json::array()); }
            else if (ref.empty()) { utils::error("The index lists no version of " + name + "."); return false; }
        } else if (old.contains("url") && old["url"].is_string()) url = old["url"].get<std::string>();
        else url = repoUrl(repoOf(key));
    }
    if (url.empty() || url[0] == '-') { utils::error("Invalid repository URL."); return false; }
    utils::header("Installing external library: " + name + (version.empty() ? (ref.empty() ? "" : "@" + ref) : "@" + version) + (fromIndex ? " (from the index)" : "") + "...");

    Rollback rb(srcDir(key));
    if (!syncRepo(srcDir(key), url, ref)) return false;
    std::string src = srcDir(key);
    json man;
    if (fs::is_regular_file(src + "/ylib.json")) {
        std::string why;
        if (!parseJsonFile(src + "/ylib.json", man, why)) { utils::error(why); return false; }
    }
    // the commit that is installed, and for a folder on this machine whether the working tree has more than that commit
    {
        std::string head = headHash(src);
        utils::info("Installing commit " + head.substr(0, 10) + " of " + url);
        warnUncommitted(url);
    }
    if (!man.is_object()) {
        if (!fs::exists(src + "/CMakeLists.txt")) { utils::error("The repository has neither ylib.json nor a CMakeLists.txt: not a y-- library."); return false; }
        utils::warn("No ylib.json in the repository (a library from before manifests): building it as a C++ library.");
        man = json::object();
    } else {
        auto problems = manifestProblems(man, name, kind, version);
        if (!problems.empty()) {
            for (const auto& p : problems) utils::error("ylib.json: " + p);
            return false;
        }
    }
    if (kind.empty()) kind = man.value("kind", "cpp");
    if (version.empty()) version = man.value("version", "");

    if (kind == "cpp") {
        int have = toolchainAbi(), want = man.value("abi", 0);
        std::vector<int> ok;
        if (abis.is_array()) for (auto& a : abis) if (a.is_number_integer()) ok.push_back(a.get<int>());
        if (ok.empty() && want) ok.push_back(want);
        if (have && !ok.empty() && std::find(ok.begin(), ok.end(), have) == ok.end()) {
            std::string list;
            for (int a : ok) list += (list.empty() ? "" : ", ") + std::to_string(a);
            // the library is compiled here, against the installed headers: a list that ends below the installed ABI only says that nobody has tried it yet
            if (*std::max_element(ok.begin(), ok.end()) < have) utils::warn(name + (version.empty() ? "" : " " + version) + " was last tried with ymm ABI " + list + ", the installed ymm is ABI " + std::to_string(have) + ": building it anyway.");
            else {
                utils::error(name + (version.empty() ? "" : " " + version) + " is made for ymm ABI " + list + ", the installed ymm is ABI " + std::to_string(have) + ".");
                utils::info("Update the library (yenv install " + name + ") or the language (yenv update ymm), whichever is behind.");
                return false;
            }
        }
    }
    if (man.contains("dependencies") && man["dependencies"].is_object() && depth < 5)
        for (auto& [dep, req] : man["dependencies"].items()) {
            if (lowerStr(dep) == lowerStr(name) || !utils::isValidName(dep)) continue;
            std::string r = req.is_string() ? req.get<std::string>() : "*";
            if (!libInstalled(lowerStr(dep))) {
                if (!indexEntry(lowerStr(dep)).is_object() && !readJsonFile(indexDir() + "/libs/" + lowerStr(dep) + ".json").is_object()) {
                    utils::error(name + " needs " + dep + ": install " + dep + " first (yenv install file://<path of y-lib-" + lowerStr(dep) + ">, or a git URL), then install " + name + " again.");
                    return false;
                }
                utils::info(name + " needs " + dep + (r == "*" ? "" : " " + r) + ", installing it first.");
                if (!installLibrary(lowerStr(dep), "", "", depth + 1)) return false;
            } else {
                json s2 = loadState();
                std::string have = s2["components"]["lib:" + lowerStr(dep)].value("version", "");
                if (!have.empty() && !versionSatisfies(have, r)) utils::warn(name + " wants " + dep + " " + r + ", installed is " + have + ". Run 'yenv install " + lowerStr(dep) + "'.");
            }
        }

    std::string commit = headHash(src);
    json extra = {{"url", url}, {"kind", kind}, {"version", version}, {"index", fromIndex}, {"pinned", !refIn.empty()}};
    if (kind == "ymm") {
        if (!placeYmmLibrary(name, src, man)) return false;
        rb.armed = false;
        record(key, ref, commit, extra);
        return true;
    }
    FileList files;
    utils::info("Building " + std::to_string(countSources(src)) + " source files of " + name + ", this can take some minutes.");
    if (!buildLib(name, ref, false, files, commit)) return false;
    manifestFiles(name, src, man, files);
    if (!placeFiles(files)) return false;
    rb.armed = false;
    record(key, ref, commit, extra);
    for (const auto& f : files) if (f.second.extension() != ".json") utils::success("Installed module " + f.second.filename().string());
    return true;
}

static bool installKit(const std::string& refIn) {
    std::string ref = resolveRef("kit", refIn);
    utils::header("Installing library kit...");
    if (!ensureSystemPackages({})) return false;
    Rollback rb(srcDir("kit"));
    if (!syncRepo(srcDir("kit"), repoUrl(repoOf("kit")), ref)) return false;
    rb.armed = false;
    record("kit", ref, headHash(srcDir("kit")));
    utils::success("Library kit ready (headers only, nothing to build).");
    return true;
}

// ---------------------------------------------------------------- lsp
bool installLsp(const std::string& refIn) {
    std::string ref = resolveRef("lsp", refIn), dir = srcDir("lsp");
    utils::header("Installing the language server...");
    if (!ensureSystemPackages({})) return false;
    Rollback rb(dir);
    if (!syncRepo(dir, repoUrl(repoOf("lsp")), ref)) return false;
    if (!cmakeBuild(dir)) return false;
    fs::path exe = dir + "/build/" + exeName("ymm-lsp");
    if (!fs::exists(exe)) exe = dir + "/build/Release/" + exeName("ymm-lsp");
    if (!fs::exists(exe)) { utils::error("Could not find compiled ymm-lsp."); return false; }
    // shortcut: only the binary is installed; add data files here if the server grows any
    if (!placeFiles({{exe, fs::path(G()) / "bin" / exeName("ymm-lsp")}})) return false;
    rb.armed = false;
    record("lsp", ref, headHash(dir));
    utils::success("Installed " + G() + "/bin/" + exeName("ymm-lsp"));
    return true;
}

// ---------------------------------------------------------------- editors
static bool onPath(const std::string& prog) {
#ifdef _WIN32
    return utils::findsProgram(prog); // not std::filesystem: winget is an app execution alias, which is no file for it
#else
    const char* p = getenv("PATH");
    if (!p) return false;
    std::stringstream ss(p);
    std::string d;
    while (std::getline(ss, d, ':')) {
        std::error_code ec;
        if (!d.empty() && fs::is_regular_file(fs::path(d) / prog, ec)) return true;
    }
    return false;
#endif
}

static std::string editorVersion(const fs::path& repo) {
    std::string v;
    { std::ifstream f(repo / "VERSION"); f >> v; }
    if (v.empty()) {
        try { std::ifstream f(repo / "package.json"); v = json::parse(f).at("version").get<std::string>(); } catch (...) {}
    }
    for (unsigned char c : v) if (!isalnum(c) && c != '.' && c != '_' && c != '-' && c != '+') return "";
    return v;
}

// Copies src to dst through a temporary sibling so a failed copy leaves dst alone.
static bool replaceTree(const fs::path& src, const fs::path& dst, const std::set<std::string>& skipTop = {}) {
    std::error_code ec;
    fs::path tmp = dst; tmp += ".yenv-new";
    fs::remove_all(tmp, ec);
    fs::create_directories(tmp, ec);
    for (const auto& e : fs::directory_iterator(src, ec)) {
        if (skipTop.count(e.path().filename().string())) continue;
        fs::copy(e.path(), tmp / e.path().filename(), fs::copy_options::recursive | fs::copy_options::copy_symlinks, ec);
        if (ec) break;
    }
    if (!ec) { fs::remove_all(dst, ec); ec.clear(); fs::create_directories(dst.parent_path(), ec); fs::rename(tmp, dst, ec); }
    if (ec) { utils::error("Cannot install into " + dst.string() + ": " + ec.message()); fs::remove_all(tmp, ec); return false; }
    return true;
}

// The folder the nvim or emacs files go to
static fs::path editorDir(const std::string& target) {
    fs::path home = homeDir();
    if (target == "nvim") {
        // Neovim's stdpath('data'): $XDG_DATA_HOME/nvim, ~/.local/share/nvim; on Windows ...\nvim-data under LOCALAPPDATA
        const char* x = getenv("XDG_DATA_HOME");
#ifdef _WIN32
        const char* la = getenv("LOCALAPPDATA");
        fs::path data = ((x && *x) ? fs::path(x) : (la && *la) ? fs::path(la) : home / "AppData/Local") / "nvim-data";
#else
        fs::path data = ((x && *x) ? fs::path(x) : home / ".local/share") / "nvim";
#endif
        return data / "site/pack/ymm/start/ymm";
    }
    fs::path emacsHome = home; // Emacs's ~: HOME, on Windows APPDATA when HOME is not set
#ifdef _WIN32
    const char* eh = getenv("HOME");
    const char* ad = getenv("APPDATA");
    if (eh && *eh) emacsHome = eh;
    else if (ad && *ad) emacsHome = ad;
#endif
    return emacsHome / ".emacs.d/ymm";
}

static void removeVscodeCopies() {
    std::error_code ec;
    std::vector<fs::path> old;
    for (const auto& e : fs::directory_iterator(fs::path(homeDir()) / ".vscode/extensions", ec))
        if (e.path().filename().string().rfind("yazdan.y-minus-minus-", 0) == 0) old.push_back(e.path());
    for (const auto& o : old) fs::remove_all(o, ec);
}

static bool installEditor(const fs::path& repo, const std::string& target) {
    fs::path home = homeDir();
    std::error_code ec;
    if (target == "vscode") {
        std::string version = editorVersion(repo);
        if (version.empty()) { utils::error("No usable VERSION (or package.json version) in the editors repo."); return false; }
        std::string vsix;
        for (const char* d : {"", "build", "dist", "out"})
            for (const auto& e : fs::directory_iterator(repo / d, ec))
                if (vsix.empty() && e.path().extension() == ".vsix") vsix = e.path().string();
        if (!vsix.empty() && onPath("code")) {
            utils::info("Installing " + vsix + " with the code command...");
            return utils::execArgs({"code", "--install-extension", vsix, "--force"});
        }
        fs::path ext = home / ".vscode/extensions";
        removeVscodeCopies(); // older versions
        fs::path dst = ext / ("yazdan.y-minus-minus-" + version);
        if (!replaceTree(repo, dst, {".git", ".github", ".vscode", "examples", "nvim", "emacs", ".gitignore"})) return false;
        utils::success("VS Code extension copied to " + dst.string() + " (restart VS Code).");
        return true;
    }
    if (target == "nvim") {
        if (!fs::is_directory(repo / "nvim")) { utils::error("The editors repo has no nvim/ folder (yet)."); return false; }
        fs::path dst = editorDir(target);
        if (!replaceTree(repo / "nvim", dst)) return false;
        utils::success("Neovim plugin installed to " + dst.string());
        return true;
    }
    if (target == "emacs") {
        if (!fs::is_directory(repo / "emacs")) { utils::error("The editors repo has no emacs/ folder (yet)."); return false; }
        fs::path dst = editorDir(target);
        if (!replaceTree(repo / "emacs", dst)) return false;
        std::string feature = "ymm-mode";
        for (const auto& e : fs::directory_iterator(dst, ec))
            if (e.path().extension() == ".el" && e.path().stem().string().size() > 5 && e.path().stem().string().find("-mode") != std::string::npos) feature = e.path().stem().string();
        utils::success("Emacs mode copied to " + dst.string() + ". Add these two lines to your init.el:");
        std::cout << utils::YELLOW << "(add-to-list 'load-path \"~/.emacs.d/ymm\")\n(require '" << feature << ")\n" << utils::RESET;
        return true;
    }
    utils::error("Unknown editor: " + target + " (vscode, nvim, emacs)");
    return false;
}

bool installEditors(const std::string& refIn, std::vector<std::string> targets) {
    std::string ref = resolveRef("editors", refIn), dir = srcDir("editors");
    utils::header("Installing editor support...");
    if (targets.empty()) {
        std::error_code ec;
        if (onPath("code") || fs::exists(fs::path(homeDir()) / ".vscode", ec)) targets.push_back("vscode");
        if (onPath("nvim")) targets.push_back("nvim");
        if (onPath("emacs")) targets.push_back("emacs");
        if (targets.empty()) { utils::error("No editor detected. Name one: yenv install editors vscode|nvim|emacs"); return false; }
    }
    if (!ensureSystemPackages({})) return false;
    Rollback rb(dir);
    if (!syncRepo(dir, repoUrl(repoOf("editors")), ref)) return false;
    bool ok = true;
    for (const auto& t : targets) if (!installEditor(dir, t)) ok = false;
    if (!ok) return false;
    rb.armed = false;
    // remember the union of targets so update refreshes all of them
    json all = json::array();
    std::set<std::string> seen(targets.begin(), targets.end());
    json s = loadState();
    if (s["components"].contains("editors") && s["components"]["editors"].contains("targets"))
        for (auto& t : s["components"]["editors"]["targets"]) if (t.is_string()) seen.insert(t.get<std::string>());
    for (const auto& t : seen) all.push_back(t);
    record("editors", ref, headHash(dir), json{{"targets", all}});
    return true;
}

// ---------------------------------------------------------------- yenv itself
bool installYenv() {
    std::string ref = resolveRef("yenv", ""), dir = srcDir("yenv");
    utils::header("Updating Yenv...");
    if (!ensureSystemPackages({})) return false;
    Rollback rb(dir);
    if (!syncRepo(dir, repoUrl(repoOf("yenv")), ref) || !cmakeBuild(dir)) return false;
    std::string built;
    for (const char* c : {"/build/yenv", "/build/yenv.exe", "/build/Release/yenv.exe"})
        if (fs::exists(dir + c)) { built = dir + c; break; }
    if (built.empty()) { utils::error("Could not find built yenv binary."); return false; }
    fs::path dest = fs::path(G()) / "bin" / exeName("yenv");
    if (!placeFiles({{built, dest}})) return false;
    rb.armed = false;
    record("yenv", ref, headHash(dir));
    utils::success("Yenv updated successfully! Installed to " + dest.string());
    return true;
}

// Reads ymm.json from cwd. Prints an error and returns false on failure.
bool readProject(json& data, std::string& entry, std::string& name) {
    if (!fs::exists("ymm.json")) {
        utils::error("No ymm.json found in the current directory.");
        return false;
    }
    { std::string why; if (!parseJsonFile("ymm.json", data, why)) { utils::error(why); return false; } }
    try {
        entry = data.at("project").at("entry_point").get<std::string>();
        name = data.at("project").at("name").get<std::string>();
    } catch (const json::exception& e) {
        utils::error(std::string("Invalid ymm.json: ") + e.what());
        return false;
    }
    if (data.contains("compiler_options") && data["compiler_options"].contains("include_paths"))
        utils::warn("ymm.json: compiler_options.include_paths is ignored (ymm has no include path option; imports look in ./, build/ and ~/.yenv/lib).");
    if (entry.empty() || entry[0] == '-') {
        utils::error("Empty or option-like entry_point in ymm.json.");
        return false;
    }
    return true;
}

// One program of a project: what it is called and the file it starts in
struct Target { std::string name, entry; };

// The programs of the project: "targets": {"<program>": "<file>", ...} in "project", or the entry point alone.
// The one that starts in the entry point comes first. Prints an error and returns false when the table is wrong.
static bool readTargets(const json& data, const std::string& entry, const std::string& name, std::vector<Target>& out) {
    const json& project = data.at("project");
    if (!project.contains("targets")) { out = {{name, entry}}; return true; }
    const json& table = project["targets"];
    if (!table.is_object() || table.empty()) { utils::error("ymm.json: project.targets must name the programs: {\"<program>\": \"src/<file>.ymm\", ...}"); return false; }
    for (auto& [prog, file] : table.items()) {
        std::string f = file.is_string() ? file.get<std::string>() : "";
        if (!utils::isValidName(prog) || f.empty() || f[0] == '-') { utils::error("ymm.json: target '" + prog + "' needs a name of letters, digits, '_' and '-', and the .ymm file it starts in."); return false; }
        if (!fs::is_regular_file(f)) { utils::error("ymm.json: target '" + prog + "' starts in " + f + ", which does not exist."); return false; }
        out.insert(f == entry ? out.begin() : out.end(), {prog, f});
    }
    return true;
}

// Takes the "--target <name>" options that stand before anything else out of args and keeps only these targets
static bool pickTargets(std::vector<std::string>& args, size_t from, std::vector<Target>& targets) {
    std::vector<Target> picked;
    while (from < args.size() && (args[from] == "--target" || args[from].rfind("--target=", 0) == 0)) {
        bool joined = args[from] != "--target";
        if (!joined && from + 1 >= args.size()) { utils::error("--target needs the name of a program."); return false; }
        std::string want = joined ? args[from].substr(9) : args[from + 1], names;
        auto it = std::find_if(targets.begin(), targets.end(), [&](const Target& t) { return t.name == want; });
        if (it == targets.end()) {
            for (const auto& t : targets) names += (names.empty() ? "" : ", ") + t.name;
            utils::error("This project has no target '" + want + "'. It has: " + names);
            return false;
        }
        picked.push_back(*it);
        args.erase(args.begin() + from, args.begin() + from + (joined ? 1 : 2));
    }
    if (!picked.empty()) targets = picked;
    return true;
}

static bool wantsHelp(const std::string& cmd, const std::vector<std::string>& args);

// ---------------------------------------------------------------- project dependencies
// Module name used in "import X" -> library name. Used when the index has no answer (not reachable, or the library is
// not in it yet). Stdlib modules and local modules are not listed.
static const std::map<std::string, std::string> kModuleLib = {
    {"Raylib", "raylib"}, {"SDL", "sdl3"}, {"Audio", "audio"}, {"Tui", "tui"}, {"Json", "json"},
    {"Crypto", "crypto"}, {"Http", "httplib"}, {"Socket", "httplib"}, {"OpenNN", "opennn"},
    {"QRgen", "qrgen"}, {"Ncurses", "ncurses"},
};
// Modules the language has built in: never looked up in the index.
static const std::set<std::string> kStdModules = {"Events", "FileStream", "Math", "Os", "Random", "Regex", "Serial", "System", "Time", "Vector"};

// "import X" -> the library that provides module X, through the index: an entry named like the module (any case), or an entry
// whose `modules` list has it (`Http`, `Socket` -> httplib, `SDL` -> sdl3). "" when the index does not know it.
static std::string indexLibOfModule(const std::string& mod) {
    static std::map<std::string, std::string> table;
    static bool built = false;
    if (!built) {
        built = true;
        if (syncIndex()) {
            std::error_code ec;
            for (const auto& e : fs::directory_iterator(indexDir() + "/libs", ec)) {
                if (e.path().extension() != ".json") continue;
                json j = readJsonFile(e.path());
                std::string name = e.path().stem().string();
                if (!j.is_object() || !j.contains("versions")) continue;
                table.emplace(lowerStr(name), name);
                if (j.contains("modules") && j["modules"].is_array())
                    for (auto& m : j["modules"]) if (m.is_string()) table[m.get<std::string>()] = name;
            }
        }
    }
    auto exact = table.find(mod);
    if (exact != table.end()) return exact->second;
    auto lower = table.find(lowerStr(mod));
    return lower == table.end() ? "" : lower->second;
}

static std::string libOfModule(const std::string& mod) {
    if (kStdModules.count(mod)) return "";
    std::string viaIndex = indexLibOfModule(mod);
    if (!viaIndex.empty()) return viaIndex;
    auto m = kModuleLib.find(mod);
    return m == kModuleLib.end() ? "" : m->second;
}

// Source text without comments (~ line, ` block `) and with string contents blanked.
static std::string stripSource(const std::string& t) {
    std::string o;
    for (size_t i = 0; i < t.size();) {
        char c = t[i];
        if (c == '~') { while (i < t.size() && t[i] != '\n') i++; }
        else if (c == '`') { i++; while (i < t.size() && t[i] != '`') i++; i++; o += ' '; }
        else if (c == '"' || c == '\'') {
            o += c; i++;
            while (i < t.size() && t[i] != c && t[i] != '\n') i += (t[i] == '\\' && i + 1 < t.size()) ? 2 : 1;
            o += c; i++;
        } else { o += c; i++; }
    }
    return o;
}

// Libraries imported by the project's .ymm files (entry point and every other .ymm below the cwd except build/).
static std::set<std::string> scanImportedLibs() {
    std::vector<fs::path> files;
    std::set<std::string> localMods;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(".", fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
        std::string n = it->path().filename().string();
        if (it->is_directory(ec) && (n == "build" || (n.size() > 1 && n[0] == '.'))) { it.disable_recursion_pending(); continue; }
        if (it->is_regular_file(ec) && it->path().extension() == ".ymm") { files.push_back(it->path()); localMods.insert(it->path().stem().string()); }
    }
    static const std::regex re(R"((?:^|[^A-Za-z0-9_])import\s+(?:(?:\*|[A-Za-z_]\w*(?:\s*,\s*[A-Za-z_]\w*)*)\s+from\s+)?([A-Za-z_]\w*))");
    std::set<std::string> libs;
    for (const auto& f : files) {
        std::ifstream in(f);
        std::stringstream ss; ss << in.rdbuf();
        std::string src = stripSource(ss.str());
        for (std::sregex_iterator it(src.begin(), src.end(), re), end; it != end; ++it) {
            std::string mod = (*it)[1];
            if (localMods.count(mod)) continue;
            std::string lib = libOfModule(mod);
            if (!lib.empty()) libs.insert(lib);
        }
    }
    return libs;
}

// `import "x.ymm"` and `import A from "x.ymm"` in the project: a file of the project needs nothing; a module that an installed
// ymm library provides (lib/ymm/<x>) is a dependency; anything else cannot be recorded and is reported.
static void scanFileImports(std::set<std::string>& ymmLibs, std::vector<std::string>& unresolved) {
    std::set<std::string> have;
    std::vector<fs::path> files;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(".", fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
        std::string n = it->path().filename().string();
        if (it->is_directory(ec) && (n == "build" || (n.size() > 1 && n[0] == '.'))) { it.disable_recursion_pending(); continue; }
        if (it->is_regular_file(ec) && it->path().extension() == ".ymm") { files.push_back(it->path()); have.insert(it->path().filename().string()); }
    }
    static const std::regex re(R"re((?:^|[^A-Za-z0-9_])import\s+(?:[A-Za-z_*][\w\s,*]*\s+from\s+)?"([^"\n]+\.ymm)")re");
    for (const auto& f : files) {
        std::ifstream in(f);
        std::stringstream ss; ss << in.rdbuf();
        std::string t = ss.str(), src;
        for (size_t i = 0; i < t.size();) { // drop "~" comments; strings stay (the import path is one)
            if (t[i] == '~') { while (i < t.size() && t[i] != '\n') i++; } else src += t[i++];
        }
        for (std::sregex_iterator it(src.begin(), src.end(), re), end; it != end; ++it) {
            std::string path = (*it)[1], base = fs::path(path).filename().string(), stem = fs::path(path).stem().string();
            std::error_code e2;
            if (fs::exists(f.parent_path() / path, e2) || have.count(base)) continue;
            if (utils::isValidName(stem) && fs::is_directory(fs::path(utils::getGlobalDir()) / "lib" / "ymm" / stem, e2)) ymmLibs.insert(stem);
            else unresolved.push_back(f.string() + ": import \"" + path + "\"");
        }
    }
}

static bool libInstalled(const std::string& name) {
    std::string b, c;
    return installedInfo("lib:" + name, b, c) && !c.empty() && fs::exists(srcDir("lib:" + name));
}

// Ref to write into ymm.json for the library at <commit>: the ref itself if it is a tag, else the newest tag reachable
// from the commit, else the short commit sha. 'how' tells which.
static std::string releaseRef(const std::string& name, const std::string& ref, const std::string& commit, std::string& how) {
    std::string dir = srcDir("lib:" + name), out;
    if (!ref.empty() && utils::captureArgs({"git", "-C", dir, "rev-parse", "-q", "--verify", "refs/tags/" + ref}, out)) { how = "tag"; return ref; }
    if (utils::captureArgs({"git", "-C", dir, "describe", "--tags", "--abbrev=0", commit}, out) && !out.empty() && utils::isValidRef(out)) { how = "latest tag"; return out; }
    if (utils::captureArgs({"git", "-C", dir, "rev-parse", "--short=10", commit}, out) && !out.empty()) { how = "no tags in repo, commit sha"; return out; }
    how = "unknown"; return "*";
}

// Does the installed library match the ref recorded in ymm.json?
static bool refMatches(const std::string& name, const std::string& want) {
    if (want.empty() || want == "*") return true;
    std::string b, c, how;
    installedInfo("lib:" + name, b, c);
    if (b == want || (!c.empty() && c.rfind(want, 0) == 0)) return true;
    return !c.empty() && releaseRef(name, "", c, how) == want;
}

static void writeProject(const json& data) {
    std::ofstream out("ymm.json");
    out << data.dump(4) << "\n";
}

// Project dependency step of run, build and install: adds imported libraries to ymm.json, installs missing ones.
// reinstall=true (yenv install): also reinstalls libraries whose installed ref differs from ymm.json.
// Otherwise a differing ref is only reported, because a rebuild is slow and ~/.yenv is shared by all projects.
static bool ensureDeps(json& data, bool reinstall) {
    if (!data.contains("dependencies") || !data["dependencies"].is_object()) data["dependencies"] = json::object();
    json& deps = data["dependencies"];
    bool changed = false, ok = true;

    std::set<std::string> libsToAdd = scanImportedLibs(), ymmLibs;
    std::vector<std::string> unresolved;
    scanFileImports(ymmLibs, unresolved);
    for (const auto& l : ymmLibs) libsToAdd.insert(l);
    if (reinstall) for (const auto& u : unresolved) utils::warn(u + " is neither a file of this project nor an installed ymm library: it cannot be recorded in ymm.json. Install the library first (yenv install <name> or yenv install file://<path>).");
    for (const auto& lib : libsToAdd) {
        if (deps.contains(lib)) continue;
        utils::info("Project imports " + lib + ", adding it to ymm.json dependencies.");
        std::string ref = "*";
        if (!libInstalled(lib)) {
            if (!installLibrary(lib, "")) { utils::warn("Install of " + lib + " failed; the next run tries again."); ok = false; continue; } // not written to ymm.json: the entry would stay after the import is gone, and every later run would fail
        }
        std::string b, c, how;
        installedInfo("lib:" + lib, b, c);
        ref = releaseRef(lib, b, c, how);
        utils::info("Recorded " + lib + "@" + ref + " (" + how + ").");
        deps[lib] = ref;
        changed = true;
    }
    if (changed) try { writeProject(data); } catch (...) { utils::warn("Could not update ymm.json."); }
    if (!ok) return false;

    for (auto& [dep, val] : deps.items()) {
        std::string ref = val.is_string() ? val.get<std::string>() : "";
        if (ref == "*") ref.clear();
        if (!utils::isValidName(dep) || (!ref.empty() && !utils::isValidRef(ref))) { utils::error("Invalid dependency in ymm.json: " + dep); ok = false; continue; }
        if (dep == "ymm") { if (reinstall && !installYmm(ref)) ok = false; continue; }
        if (!libInstalled(dep)) {
            utils::info("Dependency " + dep + (ref.empty() ? "" : "@" + ref) + " is not installed, installing it.");
            if (!installLibrary(dep, ref)) ok = false;
        } else if (!refMatches(dep, ref)) {
            std::string b, c;
            installedInfo("lib:" + dep, b, c);
            std::string have = b.empty() ? (c.empty() ? std::string("unknown") : c.substr(0, 10)) : b;
            if (reinstall) {
                utils::info("Dependency " + dep + " is installed at " + have + " but ymm.json wants " + ref + ", reinstalling.");
                if (!installLibrary(dep, ref)) ok = false;
            } else {
                utils::warn("Dependency " + dep + " is installed at " + have + " but ymm.json wants " + ref + ". Run 'yenv install' to switch.");
            }
        } else if (reinstall) utils::success("Dependency " + dep + " already installed" + (ref.empty() ? "" : " at " + ref) + ".");
    }
    return ok;
}

int handleInit(const std::vector<std::string>& args_in) {
    if (wantsHelp("init", args_in)) return 0;
    bool strict = false;
    std::vector<std::string> args;
    for (const auto& a : args_in) {
        if (a == "--strict") strict = true;
        else if (a.size() > 1 && a[0] == '-') { utils::error("Unknown option: " + a + ". See 'yenv init --help'."); return 1; }
        else args.push_back(a);
    }
    if (args.empty()) {
        utils::error("Missing project name. Try 'yenv init <project_name>'.");
        return 1;
    }
    if (args.size() > 1) { utils::error("Too many arguments. See 'yenv init --help'."); return 1; }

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
    if (strict) {
        mainFile << "#mode=strict\n";
        mainFile << "define function main() -> None: {\n";
        mainFile << "    println(\"Hello, Ymm! Welcome to " << projName << "\")\n";
        mainFile << "}\n";
    } else {
        mainFile << "define function main():{\n";
        mainFile << "    print(\"Hello, Ymm! Welcome to " << projName << "\")\n";
        mainFile << "}\n";
    }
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

static bool isBuildMode(const std::string& s) { return s == "dev" || s == "release" || s == "native"; }

// What a build mode writes: build/<entry>.yb, build/<entry>.ymc, or the executable build/<project name>
static std::string outputOf(const std::string& mode, const std::string& entry, const std::string& name) {
    std::string stem = fs::path(entry).stem().string();
    if (mode == "native") return "build/" + exeName(utils::isValidName(name) ? name : stem);
    return "build/" + stem + (mode == "dev" ? ".yb" : ".ymc");
}

// Is a .ymm file of the project newer than the built file?
static bool outdatedBuild(const std::string& built) {
    std::error_code ec;
    auto t = fs::last_write_time(built, ec);
    if (ec) return true;
    for (auto it = fs::recursive_directory_iterator(".", fs::directory_options::skip_permission_denied, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        std::string f = it->path().filename().string();
        std::error_code e2;
        if (it->is_directory(e2) && (f == "build" || f[0] == '.')) { it.disable_recursion_pending(); continue; }
        if (it->path().extension() == ".ymm" && fs::last_write_time(it->path(), e2) > t && !e2) return true;
    }
    return false;
}

// Bytecode loads its modules when it runs and looks for them next to itself: build/ gets the .ymm files of the entry's folder, in the same subfolders
static void copyModules(const std::string& entry) {
    fs::path root = fs::path(entry).parent_path();
    if (root.empty()) root = ".";
    std::vector<fs::path> modules;
    for (auto it = fs::recursive_directory_iterator(root, fs::directory_options::skip_permission_denied); it != fs::recursive_directory_iterator(); ++it) {
        std::string f = it->path().filename().string();
        if (it->is_directory() && (f == "build" || f[0] == '.')) { it.disable_recursion_pending(); continue; }
        if (it->is_regular_file() && it->path().extension() == ".ymm" && !fs::equivalent(it->path(), entry)) modules.push_back(it->path());
    }
    for (const auto& m : modules) {
        fs::path to = fs::path("build") / m.lexically_relative(root);
        fs::create_directories(to.parent_path());
        fs::copy_file(m, to, fs::copy_options::overwrite_existing);
    }
}

// Builds one program of the project; args are passed to the compiler
static int buildTarget(const Target& target, const std::string& buildMode, const std::vector<std::string>& args) {
    utils::header("Building " + target.name + " in " + buildMode + " mode...");

    std::string built = outputOf(buildMode, target.entry, target.name);
    fs::create_directories("build");
    utils::Argv cmd = {ymmBinary(), "-c"};
    if (buildMode == "dev") cmd.push_back("-h");
    if (buildMode == "native") cmd = {ymmBinary(), "-t"};
    cmd.push_back(target.entry);
    if (buildMode == "native") cmd.insert(cmd.end(), {"-o", built});
    cmd.insert(cmd.end(), args.begin(), args.end());

    int res = utils::runArgs(cmd);
    if (res != 0) {
        utils::error("Build of " + target.name + " failed with code " + codeText(res));
        if (buildMode == "native" && std::find(args.begin(), args.end(), "--static") == args.end()) utils::info("A program the native compiler does not take yet can be built as bytecode: yenv build release");
        return res;
    }
    std::string inCwd = fs::path(built).filename().string(); // `ymm -c` writes next to where it is started
    if (buildMode != "native" && fs::exists(inCwd)) fs::rename(inCwd, built);
    if (buildMode != "native") copyModules(target.entry);
    utils::success("Build completed. Output saved to " + built);
    return 0;
}

int handleBuild(const std::vector<std::string>& args_in) {
    if (!args_in.empty() && wantsHelp("build", {args_in[0]})) return 0;
    std::vector<std::string> args = args_in;
    resolveProjectPath(args);

    json data; std::string entry, name;
    if (!readProject(data, entry, name)) return 1;
    std::vector<Target> targets;
    if (!readTargets(data, entry, name, targets)) return 1;

    std::string buildMode = "dev";
    if (!args.empty() && isBuildMode(args[0])) {
        buildMode = args[0];
        args.erase(args.begin());
    }
    if (!pickTargets(args, 0, targets)) return 1;

    std::map<std::string, std::string> writes; // bytecode is named after the file, so two programs may want the same name
    for (const auto& t : targets) {
        std::string out = outputOf(buildMode, t.entry, t.name);
        if (!writes.emplace(out, t.name).second) { utils::error("The targets '" + writes[out] + "' and '" + t.name + "' would both write " + out + ". Give their files different names, or build one with --target."); return 1; }
    }
    if (!ensureDeps(data, false)) return 1;

    for (const auto& t : targets)
        if (int res = buildTarget(t, buildMode, args)) return res;
    return 0;
}

// One file for other machines: the native build with the language core and the libraries linked in
static int handleExport(const std::vector<std::string>& args_in) {
    if (!args_in.empty() && wantsHelp("export", {args_in[0]})) return 0;
    std::vector<std::string> args = {"native"};
    args.insert(args.end(), args_in.begin(), args_in.end());
    args.push_back("--static");
    return handleBuild(args);
}

int handleRun(const std::vector<std::string>& args_in) {
    if (!args_in.empty() && wantsHelp("run", {args_in[0]})) return 0;
    std::vector<std::string> args = args_in;
    resolveProjectPath(args);

    json data; std::string entry, name;
    if (!readProject(data, entry, name)) return 1;
    std::vector<Target> targets;
    if (!readTargets(data, entry, name, targets)) return 1;

    std::string binPath = ymmBinary();

    std::string runMode = "default";
    size_t argStart = 0;
    if (!args.empty() && isBuildMode(args[0])) {
        runMode = args[0];
        argStart = 1;
    }
    if (!pickTargets(args, argStart, targets)) return 1;
    if (!ensureDeps(data, false)) return 1;
    const Target target = targets[0];

    std::string targetFile = target.entry;
    if (runMode != "default") {
        targetFile = outputOf(runMode, target.entry, target.name);
        if (outdatedBuild(targetFile)) {
            utils::info(targetFile + (fs::exists(targetFile) ? " is older than the sources." : " not found.") + " Building it first...");
            int rc = buildTarget(target, runMode, {});
            if (rc != 0) return rc;
        }
    }

    utils::header("Running " + targetFile);

    utils::Argv cmd = {binPath, targetFile};
    if (runMode == "native") cmd = {fs::absolute(targetFile).string()};
    cmd.insert(cmd.end(), args.begin() + argStart, args.end());

    int res = utils::runArgs(cmd);
    if (res != 0) {
        utils::error("Process exited with code " + codeText(res));
    } else {
        utils::success("Process completed.");
    }
    return res;
}

// ---------------------------------------------------------------- command line
static const char* kHelp[][2] = {
{"install",
"Usage: yenv install <target> [--branch <b>]\n"
"\n"
"Targets:\n"
"  toolchain [--branch b]      ymm + kit + every library + lsp + editors (the branch applies to ymm)\n"
"  ymm [--branch b]            the language; rebuilds every installed library when the code changes\n"
"  kit                         headers the libraries need at build time (installed automatically)\n"
"  lsp [--branch b]            the language server (ymm-lsp)\n"
"  editors [vscode|nvim|emacs]...   editor support (alias: syntax-highlighter); without names,\n"
"                              every editor found on this machine\n"
"  <lib>[@ref]                 a library of the index (y-lib-index; @ref is a version, tag or branch), or a\n"
"                              y-lib-<name> repo when the index does not know it. --branch <b> is the same as @b.\n"
"                              C++ libraries are built (ABI checked against the installed ymm), .ymm libraries are\n"
"                              copied to ~/.yenv/lib/ymm/<name>, which `import \"x.ymm\"` searches. On Windows a C++\n"
"                              library becomes a DLL; that needs a ymm that has include/ylang/library_host.hpp.\n"
"  <git URL> [--branch b]      a library that is not in the index, straight from its repository\n"
"  (no target)                 inside a project: add imported libraries to ymm.json, install the dependencies\n"
"                              and reinstall those whose installed ref differs from ymm.json\n"
"\n"
"In a project the recorded ref is the latest release tag on the branch (short commit sha if the repo has no tags).\n"
"\n"
"The branch (or tag) is remembered per component in ~/.yenv/state.json; 'yenv update' follows it and\n"
"'yenv install ymm' without --branch keeps it. Use --branch main to go back. A build is made first and\n"
"installed files are replaced only when everything built, so a failed build changes nothing.\n"
"Environment: YENV_REPO_BASE (default https://github.com/phdgamer0/), YENV_REPO_MAP (a=b,c=d renames\n"
"repos, e.g. ymm-lsp=ymmLSP), YENV_JOBS (build parallelism)."},
{"submit",
"Usage: yenv submit [<library folder>]   (alias: yenv publish)\n"
"\n"
"Checks a library before it goes into the index (y-lib-index): ylib.json (name, version, kind, entry, ABI,\n"
"dependencies, signatures), the git remote, the release tag (v<version>) and that the tag is pushed. Prints the\n"
"index entry and the steps of the pull request. It changes nothing and does not open the pull request."},
{"update",
"Usage: yenv update [component...]\n"
"\n"
"Updates every installed component (ymm, kit, libraries, lsp, editors, yenv), or only the named ones,\n"
"following each component's stored branch. Components already at the remote commit are skipped.\n"
"On Windows 'yenv update' without a name also updates Visual Studio and CMake (winget or choco), and rebuilds\n"
"ymm when the compiler changed. YENV_NO_SYSTEM_PACKAGES=1 turns that off.\n"
"If ymm changed, installed libraries are rebuilt against it; if the kit changed, libraries are rebuilt."},
{"outdated",
"Usage: yenv outdated   (alias: yenv check)\n"
"\n"
"For every installed component prints the installed commit and the remote head of its branch.\n"
"Changes nothing."},
{"list",
"Usage: yenv list\n"
"\n"
"Prints installed components with their branch and commit."},
{"deps",
"Usage: yenv deps [part...]\n"
"\n"
"Installs what a fresh machine needs to build the parts: git, cmake and a C++ compiler always, and the\n"
"development packages of each named part (ymm, raylib, sdl3, crypto, httplib, ...; 'all' for every one).\n"
"Linux: apt, dnf, pacman or zypper through sudo; macOS: brew (and xcode-select for the compiler); Windows:\n"
"winget or choco (Visual Studio 2026 C++ Build Tools, next to an older Visual Studio, and CMake 4.2 or newer).\n"
"'yenv install' does this by itself before each build; YENV_NO_SYSTEM_PACKAGES=1 turns it off."},
{"init", "Usage: yenv init [--strict] <name>\n\nCreates a new project folder with src/main.ymm and ymm.json.\n  --strict   the program starts with #mode=strict and a typed main (define function main() -> None),\n             so it can be built natively; without it the program is dynamic."},
{"test", "Usage: yenv test [<folder>]\n\nRuns tests/run.sh of the library or project in <folder> (default: the current folder) and exits with its\nexit status. Nothing else is done: the script decides what is tested."},
{"uninstall",
"Usage: yenv uninstall <component>...   (alias: yenv remove)\n"
"\n"
"  <lib>...                    libraries; refused while another installed library needs one of them. Inside a\n"
"                              project they are taken out of ymm.json too\n"
"  ymm | kit | lsp             the language, the library headers, the language server\n"
"  editors [vscode|nvim|emacs]...   editor support; without names, for every editor it was installed for\n"
"  toolchain [--yes]           everything but yenv (asks first)\n"
"  yenv                        yenv itself"},
{"delete",
"Usage: yenv delete <project folder> [--yes]\n"
"\n"
"Deletes a project (a folder with a ymm.json) with everything in it. It cannot be undone, so it asks for the\n"
"folder's name; --yes skips the question."},
{"build",
"Usage: yenv build [dev|release|native] [path] [--target <name>]... [compiler args...]\n"
"\n"
"Compiles the programs of the project into build/ (default: dev).\n"
"  dev       readable bytecode, build/<entry>.yb\n"
"  release   bytecode, build/<entry>.ymc\n"
"  native    an executable, build/<program name>. Needs a C++ compiler. The program\n"
"            loads the language core (and the libraries it imports) from ~/.yenv, so it runs on this machine only.\n"
"            With --static they are linked in, see 'yenv export --help'.\n"
"\n"
"A project has one program, named like the project, unless ymm.json lists more of them in \"project\":\n"
"  \"targets\": {\"game\": \"src/main.ymm\", \"game-server\": \"src/serve.ymm\"}\n"
"Then all of them are built; --target <name> builds only that one (it can be given several times)."},
{"export",
"Usage: yenv export [path] [--target <name>]...   (the same as: yenv build native --static)\n"
"\n"
"Builds build/<program name>, one executable with the language core and the imported libraries linked in, to copy\n"
"to machines without y--. On Linux such a program needs no shared library at all, unless it uses Events, extern\n"
"blocks or a library that opens windows or sound (raylib, sdl3, audio); then the last line names what the other\n"
"machine must have. The first export compiles the core (and OpenSSL, if a library uses it) and takes minutes.\n"
"Not available on Windows yet: a native program there loads the libraries it imports (DLLs) from ~/.yenv/lib."},
{"run",
"Usage: yenv run [dev|release|native] [path] [--target <name>] [program args...]\n"
"\n"
"Runs the project (default: from source). With a mode it runs the file of that build, which is made first when\n"
"it is missing or older than the sources. A project with several targets runs the one that starts in entry_point;\n"
"--target <name>, before the arguments of the program, runs another one."},
};

void printHelp() {
    std::cout << utils::BOLD << utils::CYAN << "Yenv - Ymm Package & Language Manager\n" << utils::RESET;
    std::cout << "Usage: yenv <command> [options]      (yenv <command> --help for details)\n\n";
    std::cout << "Commands:\n";
    std::cout << "  install toolchain [--branch b]   ymm + kit + all libraries + lsp + editors.\n";
    std::cout << "  install ymm [--branch b]         The language (any branch, e.g. feature-transpiler, unified, main).\n";
    std::cout << "  install lsp [--branch b]         The language server.\n";
    std::cout << "  install editors [vscode|nvim|emacs]...   Editor support (alias syntax-highlighter).\n";
    std::cout << "  install <lib>[@ref] | <git URL>  A library from the index (raylib, sdl3, audio, tui, httplib, crypto, json, qrgen, opennn, ...).\n";
    std::cout << "  submit [folder]                  Checks a library's ylib.json and prints the index pull request steps.\n";
    std::cout << "  install                          Inside a project: syncs ymm.json with the imports, installs dependencies.\n";
    std::cout << "  uninstall <component...>         Removes libraries, ymm, lsp, editors, kit, toolchain (all of it) or yenv.\n";
    std::cout << "  update [component...]            Updates everything installed (or the named ones), following stored branches.\n";
    std::cout << "  outdated | check                 Shows installed vs remote commit per component; changes nothing.\n";
    std::cout << "  list                             Installed components, branch and commit.\n";
    std::cout << "  deps [part...]                   Installs the system packages the parts need (done by install too).\n";
    std::cout << "  init [--strict] <name>           Initializes a new Ymm project (--strict: a typed, natively buildable template).\n";
    std::cout << "  test [folder]                    Runs tests/run.sh of a library or project and returns its exit status.\n";
    std::cout << "  delete <folder>                  Deletes a project (asks for its name first).\n";
    std::cout << "  build [mode]                     Builds the project (modes: dev, release, native = an executable).\n";
    std::cout << "  export                           Builds one executable that runs on machines without y--.\n";
    std::cout << "  run [mode]                       Runs the project (modes: default, dev, release, native).\n";
    std::cout << "  help [command]                   Shows help.\n";
}

static bool wantsHelp(const std::string& cmd, const std::vector<std::string>& args) {
    if (std::none_of(args.begin(), args.end(), [](const std::string& a) { return a == "--help" || a == "-h"; })) return false;
    for (const auto& h : kHelp) if (cmd == h[0]) { std::cout << h[1] << "\n"; return true; }
    return false;
}

struct Opts { std::string branch; std::vector<std::string> pos; bool ok = true; };

static Opts parseOpts(const std::vector<std::string>& args) {
    Opts o;
    for (size_t i = 0; i < args.size(); ++i) {
        const std::string& a = args[i];
        if (a == "--branch") {
            if (i + 1 >= args.size()) { utils::error("--branch needs a value"); o.ok = false; return o; }
            o.branch = args[++i];
        } else if (a.rfind("--branch=", 0) == 0) {
            o.branch = a.substr(9);
            if (o.branch.empty()) { utils::error("--branch needs a value"); o.ok = false; return o; }
        } else if (a.size() > 1 && a[0] == '-') {
            utils::error("Unknown option: " + a); o.ok = false; return o;
        } else o.pos.push_back(a);
    }
    if (!o.branch.empty() && !utils::isValidRef(o.branch)) { utils::error("Invalid git ref: " + o.branch); o.ok = false; }
    return o;
}

static bool isEditorsName(const std::string& s) { return s == "editors" || s == "syntax-highlighter"; }

static bool installToolchainAll(const std::string& ref) {
    std::vector<std::pair<std::string, bool>> res;
    res.push_back({"ymm", installYmm(ref)});
    res.push_back({"kit", installKit("")});
    for (const auto& l : kLibs) res.push_back({l, installLibrary(l, "")});
    res.push_back({"lsp", installLsp("")});
    res.push_back({"editors", installEditors("", {})});
    bool all = true;
    utils::header("Toolchain summary");
    for (const auto& [n, ok] : res) {
        std::cout << "  " << (ok ? "ok      " : "FAILED  ") << n << "\n";
        all = all && ok;
    }
    return all;
}

// shortcut: no lockfile or checksums, refs are whatever git resolves at install time
int handleInstall(const std::vector<std::string>& args) {
    if (wantsHelp("install", args)) return 0;
    Opts o = parseOpts(args);
    if (!o.ok) return 1;

    if (o.pos.empty()) {
        json data; std::string entry, name;
        if (!fs::exists("ymm.json")) {
            utils::error("Missing install target. Try 'yenv install ymm' or 'yenv install <libname>'. See 'yenv install --help'.");
            return 1;
        }
        if (!readProject(data, entry, name)) return 1;
        return ensureDeps(data, true) ? 0 : 1;
    }

    std::string target = o.pos[0], libName = target, ref = o.branch, libUrl;
    size_t at = target.find('@');
    if (looksLikeUrl(target)) { // a library that is not in the index: install straight from its git repository
        libUrl = target;
        libName = nameFromUrl(target);
        if (!utils::isValidName(libName)) { utils::error("Cannot derive a library name from " + target); return 1; }
        if (o.pos.size() > 1) { utils::error("Too many arguments. See 'yenv install --help'."); return 1; }
        at = std::string::npos;
    }
    if (at != std::string::npos) {
        libName = target.substr(0, at);
        std::string r = target.substr(at + 1);
        if (!utils::isValidRef(r)) { utils::error("Invalid git ref: " + r); return 1; }
        if (!ref.empty() && ref != r) { utils::error("Two different refs given: " + ref + " and " + r); return 1; }
        ref = r;
    }
    if (!utils::isValidName(libName)) {
        utils::error("Invalid library name: " + libName + " (allowed: letters, digits, '_' and '-').");
        return 1;
    }
    if (o.pos.size() > 1 && !isEditorsName(libName)) { utils::error("Too many arguments. See 'yenv install --help'."); return 1; }

    if (libName == "toolchain") return installToolchainAll(ref) ? 0 : 1;
    if (libName == "ymm") return installYmm(ref) ? 0 : 1;
    if (libName == "kit") return installKit(ref) ? 0 : 1;
    if (libName == "lsp") return installLsp(ref) ? 0 : 1;
    if (isEditorsName(libName)) {
        std::vector<std::string> t(o.pos.begin() + 1, o.pos.end());
        for (const auto& e : t) if (e != "vscode" && e != "nvim" && e != "emacs") { utils::error("Unknown editor: " + e + " (vscode, nvim, emacs)"); return 1; }
        return installEditors(ref, t) ? 0 : 1;
    }
    if (!installLibrary(libName, ref, libUrl)) return 1;

    // Record in ymm.json when inside a project
    if (fs::exists("ymm.json")) {
        try {
            json data;
            { std::ifstream f("ymm.json"); data = json::parse(f); }
            if (!data.contains("dependencies") || !data["dependencies"].is_object()) data["dependencies"] = json::object();
            std::string b, c, how;
            installedInfo("lib:" + libName, b, c);
            std::string rec = releaseRef(libName, ref, c, how);
            data["dependencies"][libName] = rec;
            writeProject(data);
            utils::info("Recorded " + libName + "@" + rec + " in ymm.json dependencies (" + how + ").");
        } catch (const json::exception& e) {
            utils::warn(std::string("Could not update ymm.json: ") + e.what());
        }
    }
    return 0;
}

// ---------------------------------------------------------------- submit
// git@github.com:me/x.git -> https://github.com/me/x ; https URLs lose a trailing .git
static std::string publicUrl(std::string u) {
    if (u.rfind("git@", 0) == 0) {
        size_t c = u.find(':');
        if (c != std::string::npos) u = "https://" + u.substr(4, c - 4) + "/" + u.substr(c + 1);
    }
    if (u.size() > 4 && u.compare(u.size() - 4, 4, ".git") == 0) u.resize(u.size() - 4);
    return u;
}

// yenv submit [<library folder>]: checks a library before it goes into the index and prints the pull request steps.
// Changes nothing and opens nothing: the pull request is made by the author.
int handleSubmit(const std::vector<std::string>& args) {
    if (wantsHelp("submit", args)) return 0;
    std::string dir = ".";
    for (const auto& a : args) {
        if (!a.empty() && a[0] == '-') { utils::error("Unknown option: " + a); return 1; }
        dir = a;
    }
    json man;
    if (fs::is_regular_file(fs::path(dir) / "ylib.json")) {
        std::string why;
        if (!parseJsonFile(fs::path(dir) / "ylib.json", man, why)) { utils::error(why); return 1; }
    }
    if (!man.is_object()) { utils::error("No valid ylib.json in " + dir + ". A C++ library writes it: run a program that imports it with YMM_LIB_DESCRIBE=<folder>."); return 1; }
    int bad = 0;
    auto fail = [&](const std::string& m) { utils::error(m); bad++; };
    auto lib = lowerStr(man.value("name", ""));
    if (lib.empty() || !std::regex_match(lib, std::regex("^[a-z][a-z0-9_-]{0,63}$"))) fail("ylib.json: 'name' must give a library name of lower case letters, digits, '-' and '_' (it is lower-cased for the index)");
    std::string version = man.value("version", ""), kind = man.value("kind", "");
    for (const auto& p : manifestProblems(man, "", kind, "")) fail("ylib.json: " + p);
    if (kind == "cpp") {
        bool sigs = man.contains("functions") || man.contains("classes") || man.contains("signatures");
        std::error_code ec;
        if (!sigs && fs::is_directory(fs::path(dir) / "docs", ec))
            for (const auto& e : fs::directory_iterator(fs::path(dir) / "docs", ec)) if (e.path().extension() == ".json") sigs = true;
        if (!sigs) utils::warn("No signatures: ylib.json has no functions/classes/signatures and docs/ has no <module>.json. Strict programs cannot import the library. Regenerate with YMM_LIB_DESCRIBE.");
        if (!fs::exists(fs::path(dir) / "CMakeLists.txt")) fail("a cpp library needs a CMakeLists.txt that builds liby-<name>");
    } else if (kind == "ymm" && man.contains("entry") && man["entry"].is_string() && !fs::is_regular_file(fs::path(dir) / man["entry"].get<std::string>())) {
        fail("the entry file " + man["entry"].get<std::string>() + " is not in " + dir);
    }
    int abi = man.value("abi", 1);
    if (kind == "cpp" && toolchainAbi() && abi != toolchainAbi()) utils::warn("ylib.json says ABI " + std::to_string(abi) + ", the installed ymm is ABI " + std::to_string(toolchainAbi()) + ": rebuild and describe the library again.");

    // git state: remote, tag, pushed
    std::string out, remote, tag, commit;
    if (!utils::captureArgs({"git", "-C", dir, "rev-parse", "--show-toplevel"}, out)) { fail(dir + " is not a git repository."); }
    else {
        if (!utils::captureArgs({"git", "-C", dir, "remote", "get-url", "origin"}, remote) || remote.empty()) fail("The repository has no 'origin' remote.");
        remote = publicUrl(remote);
        if (!remote.empty() && remote.rfind("https://", 0) != 0) utils::warn("The remote " + remote + " is not an https URL; the index only takes public https repositories.");
        std::string status;
        if (utils::captureArgs({"git", "-C", dir, "status", "--porcelain"}, status) && !status.empty()) utils::warn("The working tree has uncommitted changes; the index uses what is committed and tagged.");
        for (const std::string& t : {"v" + version, version}) {
            std::string c;
            if (utils::captureArgs({"git", "-C", dir, "rev-parse", "-q", "--verify", "refs/tags/" + t + "^{commit}"}, c) && !c.empty()) { tag = t; commit = c; break; }
        }
        if (tag.empty()) fail("No tag v" + version + " (or " + version + ") in the repository. Tag the release: git tag v" + version + " && git push origin v" + version);
        else {
            std::string head;
            utils::captureArgs({"git", "-C", dir, "rev-parse", "HEAD"}, head);
            if (head != commit) utils::warn("Tag " + tag + " is not at HEAD; the index will point at the tagged commit " + commit.substr(0, 10) + ".");
            std::string ls;
            if (!utils::captureArgs({"git", "-C", dir, "ls-remote", "--tags", "origin", "refs/tags/" + tag}, ls) || ls.empty()) fail("Tag " + tag + " is not on the remote yet: git push origin " + tag);
            else {
                std::string cat;
                if (ls.substr(0, 40) != commit) {
                    utils::captureArgs({"git", "-C", dir, "ls-remote", "--tags", "origin", "refs/tags/" + tag + "^{}"}, cat);
                    if (cat.substr(0, 40) != commit) fail("The remote tag " + tag + " is not the commit " + commit.substr(0, 10) + ": push the tag first.");
                }
            }
        }
    }
    json existing = lib.empty() ? json() : indexEntry(lib);
    if (existing.is_object()) {
        if (existing.value("repo", "") != remote) utils::warn("The index lists " + lib + " at " + existing.value("repo", "") + ", not " + remote + ". Only its owner can change that.");
        if (existing["versions"].contains(version)) {
            if (existing["versions"][version].value("commit", "") == commit) utils::success("Version " + version + " is already in the index at this commit.");
            else fail("Version " + version + " is already in the index at another commit. A published version is never changed: bump the version.");
        }
    }
    if (bad) { utils::error(std::to_string(bad) + " problem(s); fix them and run 'yenv submit' again."); return 1; }

    json vers = {{"tag", tag}, {"commit", commit}, {"abi", json::array({abi})}};
    json entry = existing.is_object() ? existing : json{{"name", lib}, {"description", man.value("description", "FILL IN: one line")}, {"repo", remote}, {"kind", kind}, {"versions", json::object()}};
    entry["versions"][version] = vers;
    if (!entry.contains("modules")) { // module names that are not the library name in another case
        json mods = json::array();
        if (man.contains("modules") && man["modules"].is_array()) for (auto& m : man["modules"]) mods.push_back(m.value("module", ""));
        else if (man.contains("module") && man["module"].is_string()) mods.push_back(man["module"].get<std::string>());
        bool plain = mods.size() == 1 && lowerStr(mods[0].get<std::string>()) == lib;
        if (!mods.empty() && !plain) entry["modules"] = mods;
    }
    utils::success("ylib.json is valid: " + lib + " " + version + " (" + kind + ")");
    std::cout << "\nlibs/" << lib << ".json for y-lib-index:\n" << entry.dump(2) << "\n\n";
    std::cout << "To submit (nothing was opened for you):\n"
              << "  1. fork https://github.com/phdgamer0/y-lib-index and clone your fork\n"
              << "  2. write the JSON above to libs/" << lib << ".json" << (existing.is_object() ? " (the new version is added to the existing file)" : "") << "\n"
              << "  3. python3 tools/validate.py --network libs/" << lib << ".json\n"
              << "  4. commit, push, and open a pull request: gh pr create --repo phdgamer0/y-lib-index --title \"" << lib << " " << version << "\"\n"
              << "The same check runs on the pull request.\n";
    return 0;
}

// ---------------------------------------------------------------- update, outdated, list
// Where a component's newest commit is: a library follows the URL it was installed from, and an index library
// (installed without a version) the newest version of the index.
static std::string remoteFor(const std::string& k, const std::string& branch) {
    if (isLib(k)) {
        json s = loadState();
        json c = s["components"].contains(k) ? s["components"][k] : json::object();
        if (c.value("index", false) && !c.value("pinned", false)) {
            json e = indexEntry(k.substr(4));
            if (e.is_object()) {
                std::string v = newestVersion(e["versions"]);
                if (!v.empty()) return e["versions"][v].value("commit", "");
            }
        }
        if (c.contains("url") && c["url"].is_string()) return remoteHead(c["url"].get<std::string>(), branch);
    }
    return remoteHead(repoUrl(repoOf(k)), branch);
}

static std::string shortHash(const std::string& h) { return h.empty() ? "-" : h.substr(0, 10); }
static std::string display(const std::string& key) { return isLib(key) ? key.substr(4) : key; }

static bool reinstall(const std::string& key) {
    std::string b, c;
    installedInfo(key, b, c);
    if (key == "ymm") return installYmm(b);
    if (key == "kit") return installKit(b);
    if (key == "lsp") return installLsp(b);
    if (key == "yenv") return installYenv();
    if (key == "editors") {
        std::vector<std::string> t;
        json s = loadState();
        if (s["components"]["editors"].contains("targets"))
            for (auto& x : s["components"]["editors"]["targets"]) if (x.is_string()) t.push_back(x.get<std::string>());
        return installEditors(b, t);
    }
    json s = loadState();
    bool tracking = s["components"][key].value("index", false) && !s["components"][key].value("pinned", false);
    return installLibrary(key.substr(4), tracking ? std::string() : b);
}

int handleUpdate(const std::vector<std::string>& args) {
    if (wantsHelp("update", args)) return 0;
    std::vector<std::string> want;
    for (const auto& a : args) {
        if (a[0] == '-') { utils::error("Unknown option: " + a); return 1; }
        if (!utils::isValidName(a) && !isEditorsName(a)) { utils::error("Invalid component name: " + a); return 1; }
        want.push_back(isEditorsName(a) ? "editors" : (a == "ymm" || a == "kit" || a == "lsp" || a == "yenv") ? a : "lib:" + a);
    }
    std::vector<std::string> keys = installedKeys(), todo;
    for (const auto& w : want)
        if (std::find(keys.begin(), keys.end(), w) == keys.end()) { utils::error("Not installed: " + display(w)); return 1; }
    for (const auto& k : keys) if (want.empty() || std::find(want.begin(), want.end(), k) != want.end()) todo.push_back(k);
    bool compilerChanged = false;
#ifdef _WIN32
    if (want.empty() && !todo.empty()) { // the compiler and CMake belong to an update, also when nothing else is new
        const std::string before = vsProperty("installationVersion");
        if (!ensureSystemPackages({})) return 1;
        updateTools();
        compilerChanged = vsProperty("installationVersion") != before;
    }
#endif

    utils::header("Checking for updates...");
    bool failed = false, updated = false, kitChanged = false, ymmChanged = false;
    for (const auto& k : todo) {
        std::string b, c;
        installedInfo(k, b, c);
        std::string remote = remoteFor(k, b);
        // libraries were already rebuilt if ymm changed in this run; a new kit needs a rebuild too, and a new compiler one of ymm (with them)
        bool force = (isLib(k) && kitChanged && !ymmChanged) || (k == "ymm" && compilerChanged);
        if (remote.empty()) {
            utils::error("Could not fetch remote commit for " + display(k) + ".");
            failed = true;
        } else if (remote == c && !force) {
            utils::success(display(k) + " is up to date (" + shortHash(c) + ").");
        } else {
            utils::info(display(k) + ": " + shortHash(c) + " -> " + shortHash(remote));
            if (reinstall(k)) {
                updated = true;
                if (k == "ymm") ymmChanged = true;
                if (k == "kit") kitChanged = true;
            } else failed = true;
        }
    }
    if (failed) { utils::error("Update finished with errors."); return 1; }
    if (updated) utils::success("All updates completed successfully.");
    else utils::info("Everything is up to date!");
    return 0;
}

int handleOutdated(const std::vector<std::string>& args) {
    if (wantsHelp("outdated", args)) return 0;
    std::printf("%-12s %-22s %-12s %-12s %s\n", "component", "branch", "installed", "remote", "status");
    for (const auto& k : installedKeys()) {
        std::string b, c;
        installedInfo(k, b, c);
        std::string remote = remoteFor(k, b);
        const char* st = remote.empty() ? "unreachable" : (c.empty() ? "unknown" : (remote == c ? "up to date" : "OUTDATED"));
        std::printf("%-12s %-22s %-12s %-12s %s\n", display(k).c_str(), b.empty() ? "(default)" : b.c_str(),
                    shortHash(c).c_str(), shortHash(remote).c_str(), st);
    }
    return 0;
}

int handleList(const std::vector<std::string>& args) {
    if (wantsHelp("list", args)) return 0;
    json s = loadState();
    std::printf("%-12s %-22s %-12s %s\n", "component", "branch", "commit", "details");
    bool any = false;
    for (const auto& k : installedKeys()) {
        std::string b, c;
        if (!installedInfo(k, b, c)) continue;
        if (k == "yenv" && !s["components"].contains("yenv") && c.empty()) continue; // never recorded
        std::string extra;
        if (isLib(k) && s["components"].contains(k)) {
            const json& lib = s["components"][k];
            extra = lib.value("kind", "") + (lib.value("version", "").empty() ? "" : " " + lib.value("version", ""));
        }
        if (k == "editors" && s["components"][k].contains("targets"))
            for (auto& t : s["components"][k]["targets"]) extra += (extra.empty() ? "" : ",") + t.get<std::string>();
        std::printf("%-12s %-22s %-12s %s\n", display(k).c_str(), b.empty() ? "(default)" : b.c_str(), shortHash(c).c_str(), extra.c_str());
        any = true;
    }
    if (!any) utils::info("Nothing installed yet. Try 'yenv install toolchain'.");
    return 0;
}

// ---------------------------------------------------------------- uninstall and delete
static bool confirmed(const std::string& question, const std::string& expected) {
    std::cout << question << " " << std::flush;
    std::string line;
    std::getline(std::cin, line);
    if (line == expected) return true;
    utils::info("Nothing was removed.");
    return false;
}

// Removes a file or folder of the installation. A running .exe on Windows cannot be deleted: it is moved aside (main.cpp clears .old files).
static bool removePath(const fs::path& p) {
    std::error_code ec;
    if (!fs::exists(fs::symlink_status(p, ec))) return true;
    ec.clear();
    fs::remove_all(p, ec);
#ifdef _WIN32
    if (ec) {
        ec.clear();
        fs::rename(p, asideName(p), ec);
    }
#endif
    if (ec) { utils::error("Cannot remove " + p.string() + ": " + ec.message()); return false; }
    std::cout << "  removed " << p.string() << "\n";
    return true;
}

static void forget(const std::string& key) {
    json s = loadState();
    s["components"].erase(key);
    if (!saveState(s)) utils::warn("Could not write " + statePath());
}

static bool uninstallEditors(std::vector<std::string> targets) {
    json s = loadState();
    std::vector<std::string> have, left;
    if (s["components"].contains("editors") && s["components"]["editors"].contains("targets"))
        for (auto& t : s["components"]["editors"]["targets"]) if (t.is_string()) have.push_back(t.get<std::string>());
    if (targets.empty()) targets = have;
    bool ok = true;
    for (const auto& t : targets) {
        if (std::find(have.begin(), have.end(), t) == have.end()) { utils::error("Editor support for " + t + " is not installed."); return false; }
        if (t == "vscode") {
            std::string out;
            if (onPath("code")) utils::captureArgs({"code", "--uninstall-extension", "yazdan.y-minus-minus"}, out); // fails for a copied folder: that one is removed next
            removeVscodeCopies();
            std::cout << "  removed the VS Code extension\n";
        } else if (!removePath(editorDir(t))) ok = false;
        if (t == "emacs") utils::info("Take the two ymm lines out of your Emacs init.el.");
    }
    if (!ok) return false;
    for (const auto& h : have) if (std::find(targets.begin(), targets.end(), h) == targets.end()) left.push_back(h);
    if (!left.empty()) {
        s["components"]["editors"]["targets"] = left;
        return saveState(s);
    }
    if (!removePath(srcDir("editors"))) return false;
    forget("editors");
    return true;
}

static bool uninstallOne(const std::string& key) {
    utils::header("Removing " + display(key) + "...");
    if (key == "editors") return uninstallEditors({});
    std::vector<fs::path> gone;
    fs::path bin = fs::path(G()) / "bin";
    std::error_code ec;
    if (isLib(key)) {
        std::string name = key.substr(4), src = srcDir(key);
        json st = loadState();
        if (st["components"][key].value("kind", "cpp") == "ymm") gone.push_back(ymmLibDir(name));
        else {
            FileList files;
            json man = readJsonFile(src + "/ylib.json");
            if (!builtFiles(src, files)) utils::warn("The build folder of " + name + " is gone: look in " + G() + "/lib for files it left.");
            manifestFiles(name, src, man.is_object() ? man : json::object(), files);
            for (const auto& f : files) gone.push_back(f.second);
            // a DLL that another installed library brought as well stays
            for (const auto& other : installedKeys()) {
                if (other == key || !isLib(other) || st["components"][other].value("kind", "cpp") == "ymm") continue;
                FileList theirs;
                builtFiles(srcDir(other), theirs);
                for (const auto& f : theirs)
                    if (f.second.extension() == ".dll") gone.erase(std::remove(gone.begin(), gone.end(), f.second), gone.end());
            }
        }
    } else if (key == "ymm") {
        for (const auto& e : fs::directory_iterator(bin, ec)) {
            std::string f = e.path().filename().string();
            if (f == exeName("ymm") || f == "strictify.ymm" || f.rfind("libylang_core", 0) == 0 || f.rfind("ylang_core", 0) == 0) gone.push_back(e.path());
        }
        gone.push_back(G() + "/ymm_commit.txt"); // written by old versions
        utils::info("The language docs in " + docsDir().string() + " are left alone.");
    } else if (key == "lsp") gone.push_back(bin / exeName("ymm-lsp"));
    else if (key == "yenv") {
        gone.push_back(bin / exeName("yenv"));
        gone.push_back(G() + "/yenv_commit.txt");
    }
    gone.push_back(srcDir(key));
    bool ok = true;
    for (const auto& p : gone) if (!removePath(p)) ok = false;
    if (ok) forget(key);
    return ok;
}

int handleUninstall(const std::vector<std::string>& args_in) {
    if (wantsHelp("uninstall", args_in)) return 0;
    std::vector<std::string> args = args_in;
    auto y = std::find_if(args.begin(), args.end(), [](const std::string& a) { return a == "--yes" || a == "-y"; });
    bool yes = y != args.end();
    if (yes) args.erase(y);
    if (args.empty()) { utils::error("Name what to remove. See 'yenv uninstall --help' and 'yenv list'."); return 1; }
    for (const auto& a : args) if (!utils::isValidName(a) || a[0] == '-') { utils::error("Invalid component name: " + a); return 1; }

    if (isEditorsName(args[0]) && args.size() > 1) return uninstallEditors({args.begin() + 1, args.end()}) ? 0 : 1;

    std::vector<std::string> have = installedKeys(), keys;
    if (args[0] == "toolchain") {
        if (args.size() > 1) { utils::error("'toolchain' stands alone: it is everything but yenv."); return 1; }
        for (const auto& k : have) if (k != "yenv") keys.push_back(k);
        if (!yes && !confirmed("Remove the language, every library, the language server and the editor support? Type yes:", "yes")) return 1;
    } else for (const auto& a : args) {
        std::string k = isEditorsName(a) ? "editors" : (a == "ymm" || a == "kit" || a == "lsp" || a == "yenv") ? a : "lib:" + lowerStr(a);
        if (std::find(have.begin(), have.end(), k) == have.end()) { utils::error("Not installed: " + a); return 1; }
        if (std::find(keys.begin(), keys.end(), k) == keys.end()) keys.push_back(k);
    }
    for (const auto& k : have) { // a library that stays may need one that goes
        if (!isLib(k) || std::find(keys.begin(), keys.end(), k) != keys.end()) continue;
        json man = readJsonFile(srcDir(k) + "/ylib.json");
        if (!man.is_object() || !man.contains("dependencies") || !man["dependencies"].is_object()) continue;
        for (auto& [dep, req] : man["dependencies"].items())
            if (std::find(keys.begin(), keys.end(), "lib:" + lowerStr(dep)) != keys.end()) {
                utils::error(display(k) + " needs " + dep + ". Remove both: yenv uninstall " + lowerStr(dep) + " " + display(k));
                return 1;
            }
    }
    bool ok = true;
    for (const auto& k : keys) if (!uninstallOne(k)) ok = false;
    if (!ok) { utils::error("Not everything could be removed."); return 1; }

    if (fs::exists("ymm.json")) try { // the counterpart of `yenv install <lib>` inside a project
        json data;
        { std::ifstream f("ymm.json"); data = json::parse(f); }
        bool changed = false;
        if (data.contains("dependencies") && data["dependencies"].is_object())
            for (const auto& k : keys) if (isLib(k) && data["dependencies"].erase(k.substr(4))) changed = true;
        if (changed) {
            writeProject(data);
            utils::info("Taken out of the dependencies in ymm.json. While the sources still import it, the next 'yenv run' installs it again.");
        }
    } catch (const json::exception& e) { utils::warn(std::string("Could not update ymm.json: ") + e.what()); }
    if (std::find(keys.begin(), keys.end(), "yenv") != keys.end()) utils::info("What is left is in " + G() + ". Take " + G() + "/bin out of your PATH.");
    utils::success("Done.");
    return 0;
}

// Deletes a project folder: only one with a ymm.json, never a folder that holds the home folder or the yenv installation.
int handleTest(const std::vector<std::string>& args) {
    if (wantsHelp("test", args)) return 0;
    std::string dir = ".";
    for (const auto& a : args) {
        if (a.size() > 1 && a[0] == '-') { utils::error("Unknown option: " + a + ". See 'yenv test --help'."); return 1; }
        dir = a;
    }
    if (args.size() > 1) { utils::error("Too many arguments. See 'yenv test --help'."); return 1; }
    if (!fs::is_regular_file(fs::path(dir) / "tests" / "run.sh")) { utils::error("No tests/run.sh in " + dir + "."); return 1; }
    std::error_code ec;
    fs::current_path(dir, ec);
    if (ec) { utils::error("Cannot enter " + dir + ": " + ec.message()); return 1; }
    std::string bash = "bash";
#ifdef _WIN32
    // a plain "bash" is C:\Windows\System32\bash.exe (WSL) there: take the one of Git for Windows, which yenv needs anyway
    std::string core; // C:/Program Files/Git/mingw64/libexec/git-core
    if (utils::captureArgs({"git", "--exec-path"}, core)) {
        fs::path b = fs::path(core).parent_path().parent_path().parent_path() / "bin" / "bash.exe";
        if (fs::is_regular_file(b)) bash = b.string();
    }
#endif
    return utils::runArgs({bash, "tests/run.sh"});
}

int handleDelete(const std::vector<std::string>& args_in) {
    if (wantsHelp("delete", args_in)) return 0;
    std::vector<std::string> args = args_in;
    auto y = std::find_if(args.begin(), args.end(), [](const std::string& a) { return a == "--yes" || a == "-y"; });
    bool yes = y != args.end();
    if (yes) args.erase(y);
    if (args.size() != 1 || args[0].empty() || args[0][0] == '-') { utils::error("Name one project folder: yenv delete <folder>"); return 1; }
    fs::path given = args[0];
    if (!given.has_filename()) given = given.parent_path(); // "app/"
    if (fs::is_symlink(given)) { utils::error(args[0] + " is a link. Name the folder it points to."); return 1; }
    if (!fs::is_regular_file(given / "ymm.json")) { utils::error(args[0] + " is not a project (it has no ymm.json)."); return 1; }
    fs::path dir = fs::canonical(given);
    for (const std::string& keep : {homeDir(), G()}) {
        std::error_code ec;
        fs::path k = fs::weakly_canonical(keep, ec), in = k.lexically_relative(dir), out = dir.lexically_relative(k);
        bool holdsIt = !in.empty() && *in.begin() != "..", insideYenv = keep == G() && !out.empty() && *out.begin() != "..";
        if (holdsIt || insideYenv) { utils::error("Refusing to delete " + dir.string() + "."); return 1; }
    }
#ifdef _WIN32
    if (auto in = fs::current_path().lexically_relative(dir); !in.empty() && *in.begin() != "..") { // Windows would empty the folder and then refuse to remove it
        utils::error("The terminal stands in " + dir.string() + ". Leave the folder first (cd ..).");
        return 1;
    }
#endif
    std::string name = dir.filename().string();
    size_t files = 0;
    for (const auto& e : fs::recursive_directory_iterator(dir, fs::directory_options::skip_permission_denied)) if (!e.is_directory()) files++;
    std::cout << dir.string() << ": " << files << " files. This cannot be undone.\n";
    std::string dirty;
    if (fs::exists(dir / ".git") && utils::captureArgs({"git", "-C", dir.string(), "status", "--porcelain"}, dirty) && !dirty.empty()) utils::warn("It has changes that are not committed.");
    if (!yes && !confirmed("Type the folder's name (" + name + ") to delete it:", name)) return 1;
    fs::current_path(dir.parent_path()); // the shell may stand inside it
    std::error_code ec;
    fs::remove_all(dir, ec);
    if (ec) { utils::error("Cannot delete " + dir.string() + ": " + ec.message()); return 1; }
    utils::success("Deleted " + dir.string());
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
        if (command == "install") { HomeLock lock(false); return handleInstall(args); }
        if (command == "uninstall" || command == "remove") { HomeLock lock(false); return handleUninstall(args); }
        if (command == "delete") return handleDelete(args);
        if (command == "test") return handleTest(args);
        if (command == "init") return handleInit(args);
        if (command == "build") return handleBuild(args);
        if (command == "export") return handleExport(args);
        if (command == "run") return handleRun(args);
        if (command == "submit" || command == "publish") return handleSubmit(args);
        if (command == "update") { HomeLock lock(false); return handleUpdate(args); }
        if (command == "outdated" || command == "check") return handleOutdated(args);
        if (command == "list") return handleList(args);
        if (command == "deps") {
            if (wantsHelp("deps", args)) return 0;
            std::vector<std::string> keys;
            for (const auto& a : args) {
                if (a == "all") { for (const auto& l : kLibs) keys.push_back("lib:" + l); keys.push_back("ymm"); continue; }
                if (!utils::isValidName(a)) { utils::error("Invalid name: " + a); return 1; }
                keys.push_back(a == "ymm" || a == "tools" ? a : "lib:" + a);
            }
            if (!ensureSystemPackages(keys)) return 1;
            utils::success("System packages are in place.");
            return 0;
        }
        if (command == "help" || command == "--help" || command == "-h") {
            if (!args.empty() && wantsHelp(args[0], {"--help"})) return 0;
            printHelp();
            return 0;
        }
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
