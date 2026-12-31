#!/usr/bin/env bash
# Project dependency test: import scan, auto add, auto install, recorded tag/sha, mismatch warning.
# Scratch HOME with fake toolchain and file:// library repos; never touches the real ~/.yenv.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
YENV=$HERE/build/yenv; for c in "$HERE/build/yenv.exe" "$HERE/build/Release/yenv.exe"; do [ -x "$c" ] && YENV=$c; done
NICE=$(command -v nice >/dev/null && echo nice || true)
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
mkdir -p "$T/remotes" "$T/home/.yenv/toolchain/include/ylang" "$T/proj/src"; touch "$T/home/.yenv/toolchain/include/ylang/vm.hpp"
export GIT_AUTHOR_NAME=t GIT_AUTHOR_EMAIL=t@t GIT_COMMITTER_NAME=t GIT_COMMITTER_EMAIL=t@t
mk(){ d=$T/remotes/$1; git init -q -b main "$d"; printf 'cmake_minimum_required(VERSION 3.10)\nproject(x CXX)\nadd_library(y-%s SHARED m.cpp)\n' "$2" > "$d/CMakeLists.txt"; echo 'int f(){return 1;}' > "$d/m.cpp"; git -C "$d" add -A; git -C "$d" commit -qm one; }
mk y-lib-json json; mk y-lib-raylib raylib; mk y-lib-kit kit
git -C "$T/remotes/y-lib-json" tag v0.1.0; echo x > "$T/remotes/y-lib-json/f"; git -C "$T/remotes/y-lib-json" add -A; git -C "$T/remotes/y-lib-json" commit -qm two
cd "$T/proj"
printf '~ import Audio\n`import Tui`\nimport Math\nimport "x.ymm"\nprint("import Crypto")\nimport * from Raylib\nimport a, b from Json\n' > src/main.ymm
echo '{"project":{"name":"p","version":"0.1.0","entry_point":"src/main.ymm"},"dependencies":{}}' > ymm.json
if command -v cygpath >/dev/null; then # Git Bash on Windows: native paths, and git wants file:///D:/...
  export YENV_HOME=$(cygpath -w "$T/home/.yenv") YENV_REPO_BASE=file:///$(cygpath -m "$T/remotes")/
else
  export YENV_HOME=$T/home/.yenv YENV_REPO_BASE=file://$T/remotes/
fi
export HOME=$T/home YENV_JOBS=2 YENV_NO_SYSTEM_PACKAGES=1  # never install system packages from a test
$NICE "$YENV" build > "$T/out1" 2>&1 || true   # ymm itself is absent: only the dependency step matters
f=0; chk(){ if grep -q "$2" ymm.json; then echo "PASS $1"; else echo "FAIL $1"; f=1; fi; }
show(){ [ $f = 0 ] || { echo "--- yenv output:"; cat "$T/out1"; echo "--- ymm.json:"; cat ymm.json; }; }
chk "json recorded as latest tag" '"json": "v0.1.0"'
chk "raylib recorded as sha (no tags)" '"raylib": "[0-9a-f]\{10\}"'
if grep -qE 'audio|tui|crypto' ymm.json; then echo "FAIL comments/strings counted"; f=1; else echo "PASS comments/strings ignored"; fi
sed -i.bak 's/"json": "[^"]*"/"json": "v9"/' ymm.json  # -i.bak: GNU and BSD sed
$NICE "$YENV" build > "$T/out2" 2>&1 || true
grep -q "wants v9" "$T/out2" && echo "PASS mismatch warning" || { echo "FAIL mismatch warning"; f=1; cat "$T/out2"; }
echo 'message(FATAL_ERROR "no build here")' > "$T/remotes/broken.cmake"; mk y-lib-ncurses ncurses; cp "$T/remotes/broken.cmake" "$T/remotes/y-lib-ncurses/CMakeLists.txt"; git -C "$T/remotes/y-lib-ncurses" commit -qam broken
sed -i.bak 's/"v9"/"v0.1.0"/' ymm.json; echo 'import Ncurses' >> src/main.ymm
$NICE "$YENV" build > "$T/out3" 2>&1 || true
if grep -q "tries again" "$T/out3" && ! grep -q ncurses ymm.json; then echo "PASS a failed install is not recorded"; else echo "FAIL a failed install is not recorded"; f=1; cat "$T/out3"; fi
if command -v flock > /dev/null; then # two at once: the second waits, else both write the same build folder
    (flock -x 9; sleep 3; echo first >> "$T/order") 9> "$YENV_HOME/.lock" &
    sleep 1; $NICE "$YENV" uninstall nothing > "$T/out4" 2>&1 || true; echo second >> "$T/order"; wait
    if [ "$(tr '\n' ' ' < "$T/order")" = "first second " ] && grep -q "waiting for it" "$T/out4"; then echo "PASS a second yenv waits for the first"; else echo "FAIL a second yenv waits for the first"; f=1; cat "$T/out4"; fi
fi
show
exit $f
