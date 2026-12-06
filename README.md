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

Because Yenv is responsible for installing everything else, you just need to bootstrap it once using `make`. 

```bash
git clone https://github.com/phdgamer0/yenv.git
cd yenv
make install
```
*Note: `make install` will automatically detect your core count, compile with `-O3 -march=native -flto` for maximum performance, and request `sudo` to move the `yenv` binary into your system's global `/usr/local/bin` path.*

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
```
This creates a new folder containing:
- `src/main.ymm`: Your entry point.
- `ymm.json`: The project manifest where `dependencies` lists the libraries `yenv install` fetches.

### 3. Building Your Project
Yenv automatically routes outputs to the `build/` folder.
- **`yenv build dev`**: Compiles your project into a human-readable bytecode format (`build/main.yb`).
- **`yenv build release`**: Compiles your project into an optimized bytecode format (`build/main.ymc`).

*You can append any extra flags (e.g., `yenv build dev --my-custom-flag`) and they will be passed straight to the compiler.*

### 4. Running Your Project
- **`yenv run`**: Interprets your `.ymm` source code on the fly.
- **`yenv run dev`**: Executes your `build/main.yb` file. *(If it hasn't been built yet, Yenv will automatically build it for you first!)*
- **`yenv run release`**: Executes your `build/main.ymc` file.

**Pro Tip:** You don't have to be in the project folder to run it! You can run `yenv run release /path/to/project` from anywhere, and Yenv will internally lock the CWD to the project root, keeping all your file I/O operations perfectly intact.

### 5. Toolchain, branches, libraries, editors
```bash
yenv install toolchain [--branch b]   # ymm + kit + all libraries + lsp + editors
yenv install ymm --branch feature-transpiler   # a non-stable language branch; --branch main goes back
yenv install lsp                      # language server -> ~/.yenv/bin/ymm-lsp
yenv install editors [vscode|nvim|emacs]...    # alias: syntax-highlighter; no names = every editor found
yenv install json                     # a library (name@ref or --branch for a ref)
```
The branch of each component is stored in `~/.yenv/state.json` and followed by `yenv update`. Switching the
language branch rebuilds every installed library against the new headers. Everything is built first; installed
files are replaced only when all builds succeeded, so a failed build leaves the old `ymm` and libraries alone.
`yenv <command> --help` describes each command. Repositories come from one table in `src/cli.cpp`; set
`YENV_REPO_BASE` (default `https://github.com/phdgamer0/`) and `YENV_REPO_MAP` (`ymm-lsp=ymmLSP,...`) to use other
locations, `YENV_JOBS` to limit build parallelism.

### 5b. Project dependencies (automatic)
Inside a project, `yenv run`, `yenv build` and `yenv install` (no arguments) first scan the project's `.ymm` files
(the entry point and every other `.ymm` below the project folder, except `build/` and dot folders) for library imports:
`import X`, `import a, b from X`, `import * from X`. Comments (`~ ...`, `` `...` ``) and strings do not count; `import "file.ymm"`,
stdlib modules (Math, Os, Time, ...) and modules that are local `.ymm` files are ignored.

| import | library |
|---|---|
| `Raylib` | raylib |
| `SDL` | sdl3 |
| `Audio` / `Tui` / `Json` / `Crypto` / `OpenNN` / `QRgen` / `Ncurses` | audio / tui / json / crypto / opennn / qrgen / ncurses |
| `Http`, `Socket` | httplib |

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
- `~/.yenv/src/<repo>`: clones of libraries, kit, lsp, editors; `~/.yenv/lib`: library `.so` and `docs/*.json`.
- `ymm_commit.txt` / `yenv_commit.txt` from older versions are still read when `state.json` has no entry.

---

## License

Copyright (c) 2026 Yazdan Samari. All rights reserved.
