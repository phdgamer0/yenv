#!/usr/bin/env bash
# Project dependency test: import scan, auto add, auto install, recorded tag/sha, mismatch warning.
# Scratch HOME with fake toolchain and file:// library repos; never touches the real ~/.yenv.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd); YENV=$HERE/build/yenv
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
mkdir -p "$T/remotes" "$T/home/.yenv/toolchain/include/ylang" "$T/proj/src"; touch "$T/home/.yenv/toolchain/include/ylang/vm.hpp"
export GIT_AUTHOR_NAME=t GIT_AUTHOR_EMAIL=t@t GIT_COMMITTER_NAME=t GIT_COMMITTER_EMAIL=t@t
mk(){ d=$T/remotes/$1; git init -q -b main "$d"; printf 'cmake_minimum_required(VERSION 3.10)\nproject(x CXX)\nadd_library(y-%s SHARED m.cpp)\n' "$2" > "$d/CMakeLists.txt"; echo 'int f(){return 1;}' > "$d/m.cpp"; git -C "$d" add -A; git -C "$d" commit -qm one; }
mk y-lib-json json; mk y-lib-raylib raylib; mk y-lib-kit kit
git -C "$T/remotes/y-lib-json" tag v0.1.0; echo x > "$T/remotes/y-lib-json/f"; git -C "$T/remotes/y-lib-json" add -A; git -C "$T/remotes/y-lib-json" commit -qm two
cd "$T/proj"
printf '~ import Audio\n`import Tui`\nimport Math\nimport "x.ymm"\nprint("import Crypto")\nimport * from Raylib\nimport a, b from Json\n' > src/main.ymm
echo '{"project":{"name":"p","version":"0.1.0","entry_point":"src/main.ymm"},"dependencies":{}}' > ymm.json
export HOME=$T/home YENV_REPO_BASE=file://$T/remotes/ YENV_JOBS=2
nice "$YENV" build >/dev/null 2>&1 || true   # ymm itself is absent: only the dependency step matters
f=0; chk(){ if grep -q "$2" ymm.json; then echo "PASS $1"; else echo "FAIL $1"; f=1; fi; }
chk "json recorded as latest tag" '"json": "v0.1.0"'
chk "raylib recorded as sha (no tags)" '"raylib": "[0-9a-f]\{10\}"'
if grep -qE 'audio|tui|crypto' ymm.json; then echo "FAIL comments/strings counted"; f=1; else echo "PASS comments/strings ignored"; fi
sed -i 's/"json": "[^"]*"/"json": "v9"/' ymm.json
nice "$YENV" build 2>&1 | grep -q "wants v9" && echo "PASS mismatch warning" || { echo "FAIL mismatch warning"; f=1; }
exit $f
