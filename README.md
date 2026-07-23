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

- **Global Toolchain Management:** Install the entire Ymm toolchain and dynamically linked dependencies (`_deps`) globally. The `y_lang_new` compiler and all its documentation become accessible from anywhere on your system.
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
This fetches the latest `y---lang` repository, compiles it, caches the commit hash, and places `y_lang_new` in `~/.yenv/bin/`. (Make sure `~/.yenv/bin` is in your system `$PATH`!). It also copies all Doxygen man-pages to `~/Documents/y_lang_docs` for your LSP to read dynamically.

### 2. Initializing a New Project
```bash
yenv init my_awesome_project
```
This creates a new folder containing:
- `src/main.ymm`: Your entry point.
- `ymm.json`: The project manifest where you can define `include_paths` and external `dependencies`.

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

### 5. Keeping Everything Updated
```bash
yenv update
```
Yenv will independently query GitHub for the latest commit hashes of both `y---lang` and `yenv`. 
If a newer version exists, it will intelligently perform an incremental update—pulling the latest code without destroying your cached CMake `_deps` folder, compiling the delta, and swapping the binaries. If your hashes match, it will cleanly exit and let you know you're at the bleeding edge!

---

## Project Structure (Under the Hood)

Yenv relies on a standard global directory located at `~/.yenv/`:
- `~/.yenv/bin/`: Contains the global executables (`y_lang_new`).
- `~/.yenv/toolchain/`: The active, cloned git repository of the Ymm language, preserving your CMake `_deps` cache.
- `~/.yenv/ymm_commit.txt`: The cached hash of your current Ymm installation.
- `~/.yenv/yenv_commit.txt`: The cached hash of your current Yenv installation.

---

## License

Copyright (c) 2026 Yazdan Samari. All rights reserved.
