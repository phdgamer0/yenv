# Yenv

<div align="center">
  <h3>The Official Package & Language Manager for Ymm</h3>
  <p>Lightning-fast, exquisitely colorful, and natively cross-platform.</p>
</div>

---

## Overview

**Yenv** is to Ymm what Cargo is to Rust or NPM is to Node.js. It is a native, ultra-fast C++ toolchain manager designed to elegantly handle everything from globally installing the Ymm compiler, to scaffolding new projects, routing executions, and gracefully updating your environment via GitHub commit hashing. 

With Yenv, you'll never have to worry about manual CMake builds or resolving relative paths again.

## Features

- **Global Toolchain Management:** Install the entire Ymm toolchain and dynamically linked dependencies (`_deps`) globally. The `ymm` compiler and all its documentation become accessible from anywhere on your system.
- **Smart Incremental Updates:** `yenv update` queries GitHub for the latest commit hashes. If a new version is available, it performs an in-place `git pull` and incrementally recompiles your environment, saving you from downloading gigabytes of unchanged CMake dependencies!
- **Project Scaffolding:** Generate a standard directory structure and a flexible `ymm.json` manifest with a single command.
- **Flawless Execution Contexts:** You can run your `.ymm`, `.yb`, or `.ymc` scripts from anywhere. Yenv seamlessly detects project boundaries and anchors the Current Working Directory (CWD) to your project root, ensuring that your relative paths (`../assets/img.png`) **never break**.
- **Dev & Release Builds:** Natively supports compiling human-readable bytecode (`.yb`) via `yenv build dev` or highly optimized bytecode (`.ymc`) via `yenv build release`.
- **Exquisite UX:** Features a stunning UI with ANSI coloring, real-time UTF-8 progress bars, and highly verbose system logs.

---

## Installation

Because Yenv is responsible for installing everything else, you bootstrap it once. It runs on Linux, macOS and
Windows. The installers bring what a fresh machine lacks (git, CMake and a C++17 compiler: the distribution's
packages on Linux, the Xcode command line tools and Homebrew on macOS, the Visual Studio 2026 C++ Build Tools through
winget or choco on Windows), build Yenv from source and put it in `~/.yenv/bin` on your `PATH`:

```bash
curl -fsSL https://raw.githubusercontent.com/phdgamer0/yenv/main/install.sh | sh          # Linux, macOS
```
```powershell
irm https://raw.githubusercontent.com/phdgamer0/yenv/main/install.ps1 | iex              # Windows (PowerShell)
```

After that every `yenv install` also installs the system packages the part needs before it builds (for example
X11 and GL headers for raylib, OpenSSL for crypto and httplib; `sudo` asks for your password on Linux). `yenv deps
<part...>` does only that step; `YENV_NO_SYSTEM_PACKAGES=1` turns it off. `YENV_HOME` moves Yenv's folder (default `~/.yenv`).

On Windows Yenv builds with the newest compiler, Visual Studio 2026, like the project's own checks. When only an older
Visual Studio is there it installs the 2026 C++ Build Tools (a few GB) next to it, and CMake 4.2 or newer, which 2026 needs. If that is
not possible, or with `YENV_NO_SYSTEM_PACKAGES=1`, it builds with the older one (Visual Studio 2022 works). `yenv update` keeps both
up to date and rebuilds ymm when the compiler changed. With `CMAKE_GENERATOR` set the choice of the compiler is yours.
C++ libraries (json, raylib, ...) work on Windows too: they are built here as DLLs (`y-<name>.dll` in `~/.yenv/lib`) and take what they need from the running
ymm or native program, so they are not linked against ymm. A ymm installed before that change lacks `ylang/library_host.hpp`; `yenv install <lib>` then says to run `yenv update ymm`.
On a GitHub runner the first `yenv install ymm` took about 11 minutes, a small library 15 to 40 seconds. A DLL that a running program holds is moved aside (`*.old`) on `yenv update` and removed at the next start of yenv.

By hand, if you prefer:

**Linux and macOS:**

```bash
git clone https://github.com/phdgamer0/yenv.git
cd yenv
make install
```
*`make install` compiles with `-O3 -flto` on all cores and asks for `sudo` to copy `yenv` to `/usr/local/bin`.*

**Windows (PowerShell):**

```powershell
git clone https://github.com/phdgamer0/yenv.git
cd yenv
cmake -S . -B build
cmake --build build --config Release
New-Item -ItemType Directory -Force "$env:USERPROFILE\.yenv\bin" | Out-Null
Copy-Item build\Release\yenv.exe "$env:USERPROFILE\.yenv\bin\"
[Environment]::SetEnvironmentVariable("Path", [Environment]::GetEnvironmentVariable("Path", "User") + ";$env:USERPROFILE\.yenv\bin", "User")
```
*Open a new terminal afterwards. `yenv update yenv` can replace the running `yenv.exe`: the old file is moved aside
and deleted at the next start. Editors go where they look for them: Neovim under `%LOCALAPPDATA%\nvim-data`, Emacs
under `%APPDATA%\.emacs.d` (or `%HOME%` when set), VS Code through `code` or `%USERPROFILE%\.vscode\extensions`.*


---

## Usage Guide

### 1. Installing the Ymm Compiler
To download and install the Ymm compiler globally:
```bash
yenv install ymm
```
This fetches the latest `y---lang` repository, compiles it, caches the commit hash, and places `ymm` in `~/.yenv/bin/`. (Make sure `~/.yenv/bin` is in your system `$PATH`!). It also copies all Doxygen man-pages to `~/Documents/y_lang_docs` for your LSP to read dynamically.

### 2. Initializing a New Project
```bash
yenv init my_awesome_project
yenv init --strict my_strict_project      # the program starts with #mode=strict and a typed main, so it builds natively
```
An option yenv does not know is an error (`yenv init --help` prints the help); it never creates a folder named like an option. This creates a new folder containing:
- `src/main.ymm`: Your entry point.
- `ymm.json`: The project manifest where `dependencies` lists the libraries `yenv install` fetches.

### 3. Building Your Project
Yenv automatically routes outputs to the `build/` folder.
- **`yenv build dev`**: Compiles your project into a human-readable bytecode format (`build/main.yb`). Bytecode loads the modules of the project when it runs, so they are copied to `build/` with it (the same for `release`).
- **`yenv build release`**: Compiles your project into an optimized bytecode format (`build/main.ymc`).
- **`yenv build native`**: Compiles your project into an executable (`build/<project name>`, or one per target, see below). It needs a C++ compiler, and the program loads the language core and the imported libraries from `~/.yenv`, so it runs on this machine only.
- **`yenv export`** (or `yenv build native --static`): The same executable with the core and the libraries linked in, to copy to machines without y--. On Windows it is not available yet (a native program there has the core inside; copy the DLLs of the libraries it imports from `~/.yenv/lib` into the folder of the program, it finds them there). On Linux it needs no shared library at all, unless the project uses `Events`, `extern` blocks or a window/sound library (`raylib`, `sdl3`, `audio`); then Yenv prints what the other machine must have. The first export takes minutes: it compiles the core, and OpenSSL when a library needs it.

A project can have several programs, for example a game and its server. List them in `ymm.json`:
```json
"project": {
    "name": "game",
    "version": "0.1.0",
    "entry_point": "src/main.ymm",
    "targets": { "game": "src/main.ymm", "game-server": "src/serve.ymm" }
}
```
`yenv build` and `yenv export` then build all of them, native programs as `build/<target>`. `--target game-server` takes only that one (repeat it for more). `yenv run` starts the target of `entry_point`, `yenv run native --target game-server --port 80` another one with its arguments.

*You can append any extra flags (e.g., `yenv build dev --my-custom-flag`) and they will be passed straight to the compiler.*

### 4. Running Your Project
- **`yenv run`**: Interprets your `.ymm` source code on the fly.
- **`yenv run dev`**: Executes your `build/main.yb` file. *(Yenv builds it first when it is missing or older than your sources; the same holds for the other two.)*
- **`yenv run release`**: Executes your `build/main.ymc` file.
- **`yenv run native`**: Executes `build/<project name>`.

**Pro Tip:** You don't have to be in the project folder to run it! You can run `yenv run release /path/to/project` from anywhere, and Yenv will internally lock the CWD to the project root, keeping all your file I/O operations perfectly intact.

### Deleting a project, removing components
```bash
yenv delete my_awesome_project   # the whole folder, after you typed its name (--yes skips the question)
yenv uninstall json httplib      # libraries; inside a project they are taken out of ymm.json too
yenv uninstall editors nvim      # also: ymm, lsp, kit, yenv
yenv uninstall toolchain         # everything but yenv, asks first
```

### 5. Toolchain, branches, libraries, editors
```bash
yenv install toolchain [--branch b]   # ymm + kit + all libraries + lsp + editors
yenv install ymm --branch feature-transpiler   # a non-stable language branch; --branch main goes back
yenv install lsp                      # language server -> ~/.yenv/bin/ymm-lsp
yenv install editors [vscode|nvim|emacs]...    # alias: syntax-highlighter; no names = every editor found
yenv install json                     # a library of the index (name@version, name@tag or --branch for a ref)
yenv install https://host/me/y-lib-x  # a library that is not in the index: its git URL
yenv submit path/to/my-library        # checks ylib.json, tag and remote; prints the pull request steps for the index
```
The branch of each component is stored in `~/.yenv/state.json` and followed by `yenv update`. Switching the
language branch rebuilds every installed library against the new headers. Everything is built first; installed
files are replaced only when all builds succeeded, so a failed build leaves the old `ymm` and libraries alone.
`yenv <command> --help` describes each command. Repositories come from one table in `src/cli.cpp`; set
`YENV_REPO_BASE` (default `https://github.com/phdgamer0/`) and `YENV_REPO_MAP` (`ymm-lsp=ymmLSP,...`) to use other
locations, `YENV_JOBS` to limit build parallelism.

#### Libraries and the index

`yenv install <name>` looks the name up in [y-lib-index](https://github.com/phdgamer0/y-lib-index) (cloned to
`~/.yenv/index`; `YENV_INDEX_URL` replaces it) and takes the newest version, which `yenv update` keeps following
(`name@version` pins). A name the index does not know is tried as the `y-lib-<name>` repository, a git URL is used as is.
The library's `ylib.json` (name, version, kind, entry, ABI, dependencies, signatures) says what it is:

- `kind: cpp`: built with the kit against the installed headers; a library made for an
  older ABI (`YLANG_ABI_VERSION`) than the installed ymm's is built with a warning, one that needs a newer ymm is refused. `liby-<name>.so` (`y-<name>.dll` on Windows, with any DLL the build left next to it), `<module>.json` (signatures for the strict checker)
  and `<module>.ylib.json` land in `~/.yenv/lib`.
- `kind: ymm`: a pure y-- library, copied to `~/.yenv/lib/ymm/<name>/`; `import "<entry>"` finds it when the file is
  not next to the program (ymm searches that folder after the working directory and the importing module's folder).
- `dependencies` are installed first when missing.

`yenv submit [folder]` (alias `publish`) validates the folder, needs a pushed release tag `v<version>`, prints the
`libs/<name>.json` entry and the steps of the pull request; it opens nothing. `tests/index.sh <built y---lang>`
checks all of this with a scratch HOME and file:// repositories.

#### Installing from a folder, manifests, dependencies, tests
- `yenv install file:///path/y-lib-x` installs the last **commit** of that repository and prints which one; when the working tree
  has uncommitted changes it names the files (at most five) and says they are not installed. A C++ library announces
  "Building N source files ... this can take some minutes" before the build starts.
- An invalid `ylib.json` or `ymm.json` is reported with the file, line, column and what was expected.
- A library whose `dependencies` names a library that is neither installed nor in the index stops with
  `X needs Y: install Y first (yenv install file://...)`; a dependency that is in the index installs by itself.
- `yenv test [folder]` runs `tests/run.sh` of the library or project and returns its exit status. `tests/fixes.sh [yenv]` tests
  these things (no language build needed).

### 5b. Project dependencies (automatic)
Inside a project, `yenv run`, `yenv build` and `yenv install` (no arguments) first scan the project's `.ymm` files
(the entry point and every other `.ymm` below the project folder, except `build/` and dot folders) for library imports:
`import X`, `import a, b from X`, `import * from X`. Comments (`~ ...`, `` `...` ``) and strings do not count; stdlib modules (Math, Os, Time, ...) and modules that are local `.ymm` files are ignored.

The module name is looked up in the library index (`~/.yenv/index`): a library named like the module in any case
(`import Json` -> json, `import Tui` -> tui), or a library whose index entry lists the module in `modules`
(`Http`, `Socket` -> httplib, `SDL` -> sdl3). Only when the index has no answer (not reachable, or the library is
not in it) the built-in table is used: Raylib, SDL (sdl3), Audio, Tui, Json, Crypto, OpenNN, QRgen, Ncurses,
Http and Socket (httplib).

- `import "x.ymm"` / `import A from "x.ymm"`: a file of the project needs nothing; when `x` is an installed ymm library
  (`~/.yenv/lib/ymm/x`) it is recorded like any other library; any other one is reported by `yenv install` as an import
  that cannot be recorded (install the library first).
- A library that is imported but missing from `ymm.json` `dependencies` is added (a line says so); it is installed first
  if needed.
- A dependency listed in `ymm.json` but not installed in `~/.yenv` is installed before the command continues.
- A dependency installed at another ref than `ymm.json` records: `run`/`build` only warn (a rebuild is slow and
  `~/.yenv` is shared by every project) and point to `yenv install`, which reinstalls it at the recorded ref.
  `"*"` means any ref and always matches.
- The ref yenv writes is the latest release tag reachable from the installed branch head (default branch unless
  `@branch` was given; `git describe --tags --abbrev=0`). An explicit tag is kept. A repo without tags gets the short commit
  sha, and yenv says so. Note: installing without a ref still installs the branch head; the recorded tag is the
  release it descends from, so installing again from `ymm.json` gives that tag. A recorded sha is fetched from the
  repo's branches; `yenv update` cannot follow a sha or tag (it reports it as unreachable/unchanged).
- `yenv install <lib>` inside a project records the ref the same way.

### 6. Keeping Everything Updated
```bash
yenv outdated        # installed vs remote commit per component, changes nothing (alias: check)
yenv list            # installed components, branch, commit
yenv update          # everything installed, or: yenv update ymm json
```

---

## Project Structure (Under the Hood)

Yenv relies on a standard global directory located at `~/.yenv/`:
- `~/.yenv/bin/`: Contains the global executables (`ymm`).
- `~/.yenv/toolchain/`: The active, cloned git repository of the Ymm language, preserving your CMake `_deps` cache.
- `~/.yenv/state.json`: `{"version":1,"components":{"<key>":{"branch":"","commit":"<sha>"}}}`. Keys: `ymm`, `kit`,
  `lsp`, `editors` (also `"targets"`), `yenv`, `lib:<name>`. An empty branch means the remote default branch.
- `~/.yenv/src/<repo>`: clones of libraries, kit, lsp, editors; `~/.yenv/lib`: library `.so` (`.dylib`, `.dll`) and `docs/*.json`.
- `ymm_commit.txt` / `yenv_commit.txt` from older versions are still read when `state.json` has no entry.

---

## License

Copyright (c) 2026 Yazdan Samari. All rights reserved.
