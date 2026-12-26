#!/usr/bin/env bash
# Yenv integration test. Uses a scratch HOME and file:// copies of the local repos; never touches the real ~/.yenv.
#
#   tests/run.sh [--fast] [--clean]
#
# Needs the sibling clones y---lang, y-lib-json, y-lib-kit, vscode-support-for-y--, ymmLSP (override the
# parent folder with YLANG_ROOT) and a built yenv (build/yenv, built here if missing).
# Scratch folder: YENV_TEST_DIR (default $TMPDIR or /tmp + /yenv-test). It is kept between runs so the language
# build cache is reused; --clean removes it first.
#
# What it covers (language builds once, then incrementally):
#   input validation, help, install ymm, install a library (json, with the kit), outdated, update of a library
#   and of ymm following a stored branch, switching the language branch and rebuilding the library, a failing
#   language build that must leave the installed files alone, install lsp, install editors (vscode copy, nvim,
#   emacs, detection), list.
# Full mode: the switch branch changes include/ylang/errors.hpp, so the language and the library really
#   recompile (checked in the log).
# --fast: the switch branch has the same tree (empty commit), so nothing recompiles. It checks the state,
#   the commit and that the library rebuild step runs, but NOT that code was recompiled.
# Faked: the language server (ymmLSP has no commits yet, a stub CMake project with the same layout is used when
#   so) and the nvim/ and emacs/ folders of the editors repo (stub files are added when the repo has none).
#   The script prints which of these stubs it used. Not covered: 'install toolchain' (all libraries, needs
#   raylib/SDL downloads), 'update yenv' (needs the network for the json header), GitHub URLs.
set -u
FAST=0
for a in "$@"; do case $a in --fast) FAST=1;; --clean) CLEAN=1;; *) echo "unknown option $a"; exit 2;; esac; done
HERE=$(cd "$(dirname "$0")/.." && pwd)
ROOT=${YLANG_ROOT:-$(dirname "$HERE")}
T=${YENV_TEST_DIR:-${TMPDIR:-/tmp}/yenv-test}
[ "${CLEAN:-0}" = 1 ] && rm -rf "$T"
mkdir -p "$T"
YENV=$HERE/build/yenv
if [ ! -x "$YENV" ]; then
  cmake -S "$HERE" -B "$HERE/build" -DCMAKE_BUILD_TYPE=Release >/dev/null && nice cmake --build "$HERE/build" -j2 >/dev/null || { echo "cannot build yenv"; exit 2; }
fi

PASS=0; FAIL=0
ok()   { PASS=$((PASS+1)); echo "  PASS  $1"; }
bad()  { FAIL=$((FAIL+1)); echo "  FAIL  $1"; }
check() { local d=$1; shift; if "$@" >/dev/null 2>&1; then ok "$d"; else bad "$d"; fi; }
has()  { grep -q -- "$2" "$1"; }   # has <file> <text>
step() { echo; echo "== $*"; }

export HOME=$T/home
export YENV_REPO_BASE=file://$T/remotes/
export YENV_REPO_MAP="ymm-lsp=ymmLSP,y-lib-cryppto=y-lib-crypto"
export YENV_JOBS=${YENV_JOBS:-2}
unset XDG_DATA_HOME
export GIT_AUTHOR_NAME=t GIT_AUTHOR_EMAIL=t@t GIT_COMMITTER_NAME=t GIT_COMMITTER_EMAIL=t@t
R=$T/remotes
Y=$HOME/.yenv
LOG=$T/log; mkdir -p "$LOG"
y() { nice "$YENV" "$@"; }   # y <args>; callers redirect

# ------------------------------------------------------------------ remotes (bare copies, all local branches)
step "prepare remotes in $R"
mkdir -p "$R"
for r in y---lang y-lib-json y-lib-kit vscode-support-for-y--; do
  [ -d "$R/$r" ] || git clone --bare --quiet "$ROOT/$r" "$R/$r" || { echo "cannot clone $r"; exit 2; }
done
# always refresh the language and library branches from the local clones
git -C "$R/y---lang" fetch --quiet "$ROOT/y---lang" '+refs/heads/*:refs/heads/*' 2>/dev/null
BASE=$(git -C "$R/y---lang" symbolic-ref --short HEAD)
BASE_TIP=$(git -C "$R/y---lang" rev-parse "$BASE")
commit_on() { # commit_on <bare> <new branch> <from branch> <file> <text to append> ; empty file = empty commit
  local bare=$1 br=$2 from=$3 file=$4 text=$5 wt; wt=$(mktemp -d "$T/wt.XXXX")
  git -C "$bare" branch -f "$br" "$from"
  git -C "$bare" worktree add -f --quiet "$wt" "$br" 2>/dev/null
  if [ -n "$file" ]; then printf '%s\n' "$text" >> "$wt/$file"; git -C "$wt" add -A; fi
  git -C "$wt" commit --quiet --allow-empty -m "yenv test: $br" >/dev/null
  git -C "$bare" worktree remove --force "$wt"; git -C "$bare" worktree prune
}
if [ $FAST = 1 ]; then SW_FILE=; else SW_FILE=include/ylang/errors.hpp; fi
commit_on "$R/y---lang" yenv-test "$BASE" "$SW_FILE" "// yenv test marker"
commit_on "$R/y---lang" yenv-broken yenv-test src/lexer.cpp '#error yenv test: this branch must not build'
echo "base branch: $BASE ($BASE_TIP), switch branch: yenv-test, failing branch: yenv-broken"

# language server: real if the local repo has commits and a CMakeLists.txt, else a stub with the same layout
LSP_NOTE=real
if git -C "$ROOT/ymmLSP" rev-parse -q --verify HEAD >/dev/null 2>&1 && git -C "$ROOT/ymmLSP" cat-file -e HEAD:CMakeLists.txt 2>/dev/null; then
  [ -d "$R/ymmLSP" ] || git clone --bare --quiet "$ROOT/ymmLSP" "$R/ymmLSP"
  git -C "$R/ymmLSP" fetch --quiet "$ROOT/ymmLSP" '+refs/heads/*:refs/heads/*' 2>/dev/null
  LSP_BRANCH=$(git -C "$R/ymmLSP" symbolic-ref --short HEAD)
else
  LSP_NOTE="STUB (local ymmLSP has no buildable commit)"
  if [ ! -d "$R/ymmLSP" ]; then
    s=$(mktemp -d "$T/stub.XXXX"); git init -q -b main "$s"
    printf 'cmake_minimum_required(VERSION 3.14)\nproject(ymmlsp CXX)\nadd_executable(ymm-lsp main.cpp)\n' > "$s/CMakeLists.txt"
    printf '#include <cstdio>\nint main(){std::puts("ymm-lsp stub");}\n' > "$s/main.cpp"
    git -C "$s" add -A; git -C "$s" commit -q -m stub; git clone --bare --quiet "$s" "$R/ymmLSP"; rm -rf "$s"
  fi
  LSP_BRANCH=main
fi
echo "lsp: $LSP_NOTE, branch $LSP_BRANCH"

# editors: add stub nvim/ and emacs/ to the bare copy's dev branch when the real repo has none
ED_BRANCH=dev; ED_NOTE=real
git -C "$R/vscode-support-for-y--" rev-parse -q --verify "refs/heads/$ED_BRANCH" >/dev/null || ED_BRANCH=$(git -C "$R/vscode-support-for-y--" symbolic-ref --short HEAD)
if ! git -C "$R/vscode-support-for-y--" cat-file -e "$ED_BRANCH:nvim" 2>/dev/null || ! git -C "$R/vscode-support-for-y--" cat-file -e "$ED_BRANCH:emacs" 2>/dev/null; then
  ED_NOTE="STUB nvim/ and emacs/ (the editors repo has none yet)"
  wt=$(mktemp -d "$T/wt.XXXX"); git -C "$R/vscode-support-for-y--" branch -f yenv-test-editors "$ED_BRANCH"
  git -C "$R/vscode-support-for-y--" worktree add -f --quiet "$wt" yenv-test-editors 2>/dev/null
  mkdir -p "$wt/nvim/syntax" "$wt/emacs"; echo '" stub' > "$wt/nvim/syntax/ymm.vim"; echo ';; stub' > "$wt/emacs/ymm-mode.el"
  git -C "$wt" add -A; git -C "$wt" commit --quiet -m "yenv test: stub nvim emacs"
  git -C "$R/vscode-support-for-y--" worktree remove --force "$wt"; git -C "$R/vscode-support-for-y--" branch -f "$ED_BRANCH" yenv-test-editors
fi
echo "editors: $ED_NOTE, branch $ED_BRANCH"

# ------------------------------------------------------------------ scratch HOME
rm -rf "$HOME"; mkdir -p "$HOME"
case $HOME in "$T"/*) ;; *) echo "refusing: HOME outside scratch"; exit 2;; esac
REAL=$(getent passwd "$(id -un)" | cut -d: -f6)/.yenv
realsum() { find "$REAL" -maxdepth 2 -printf '%p %T@ %s\n' 2>/dev/null | sort | md5sum; }
OLDREAL=$(realsum)

step "help and input validation"
y help > "$LOG/help.txt" 2>&1; cat "$LOG/help.txt"
for w in "install toolchain" "install ymm" "install lsp" "install editors" "uninstall" "delete" "update" "outdated" "list"; do check "help mentions '$w'" has "$LOG/help.txt" "$w"; done
for c in install uninstall delete build run update outdated list; do check "$c --help" bash -c "'$YENV' $c --help | grep -q Usage"; done
y install ymm --branch '../x' >/dev/null 2>&1; [ $? -ne 0 ] && ok "rejects --branch ../x" || bad "rejects --branch ../x"
y install ymm --branch '-x'   >/dev/null 2>&1; [ $? -ne 0 ] && ok "rejects --branch -x" || bad "rejects --branch -x"
y install 'a;b' >/dev/null 2>&1;               [ $? -ne 0 ] && ok "rejects library name a;b" || bad "rejects library name a;b"
y install editors emacs2 >/dev/null 2>&1;      [ $? -ne 0 ] && ok "rejects unknown editor" || bad "rejects unknown editor"
[ ! -e "$Y" ] && ok "nothing created by rejected input" || bad "nothing created by rejected input"
y list 2>&1 | grep -q "Nothing installed" && ok "list on empty home" || bad "list on empty home"

step "install ymm from $BASE (builds the language; slow the first time)"
T0=$(date +%s)
y install ymm --branch "$BASE" > "$LOG/ymm1.txt" 2>&1; rc=$?
echo "  took $(( $(date +%s) - T0 )) s"
[ $rc = 0 ] && ok "install ymm exits 0" || { bad "install ymm exits 0"; tail -30 "$LOG/ymm1.txt"; echo "cannot continue"; exit 1; }
check "bin/ymm exists" test -x "$Y/bin/ymm"
printf 'define function main():{\n    print("hello from yenv test")\n}\n' > "$T/hello.ymm"
"$Y/bin/ymm" "$T/hello.ymm" 2>&1 | grep -q "hello from yenv test" && ok "installed ymm runs a program" || bad "installed ymm runs a program"
check "state: ymm branch is $BASE" grep -q "\"branch\": \"$BASE\"" "$Y/state.json"
[ "$(git -C "$Y/toolchain" rev-parse HEAD)" = "$BASE_TIP" ] && ok "toolchain checkout = branch tip" || bad "toolchain checkout = branch tip"

step "install library json (installs the kit first)"
y install json > "$LOG/json1.txt" 2>&1; rc=$?
[ $rc = 0 ] && ok "install json exits 0" || { bad "install json exits 0"; tail -30 "$LOG/json1.txt"; }
check "lib/liby-json.so" test -f "$Y/lib/liby-json.so"
check "lib/json.json (docs)" bash -c "ls '$Y'/lib/*.json"
check "kit cloned" test -f "$Y/src/y-lib-kit/ymmlib.hpp"
JSON_COMMIT=$(git -C "$Y/src/y-lib-json" rev-parse HEAD)

step "list and outdated"
y list | tee "$LOG/list1.txt"
for k in ymm kit json; do check "list shows $k" grep -q "^$k " "$LOG/list1.txt"; done
y outdated 2>&1 | tee "$LOG/out1.txt"
check "ymm up to date" grep -q "^ymm .*up to date" "$LOG/out1.txt"
check "json up to date" grep -q "^json .*up to date" "$LOG/out1.txt"

step "remote library moves: outdated, then update json"
commit_on "$R/y-lib-json" "$(git -C "$R/y-lib-json" symbolic-ref --short HEAD)" "$(git -C "$R/y-lib-json" symbolic-ref --short HEAD)" "" ""
y outdated 2>&1 | tee "$LOG/out2.txt"
check "json reported OUTDATED" grep -q "^json .*OUTDATED" "$LOG/out2.txt"
check "outdated changed nothing" test "$(git -C "$Y/src/y-lib-json" rev-parse HEAD)" = "$JSON_COMMIT"
y update json > "$LOG/upd1.txt" 2>&1; rc=$?
[ $rc = 0 ] && ok "update json exits 0" || { bad "update json exits 0"; tail "$LOG/upd1.txt"; }
y outdated 2>&1 | grep -q "^json .*up to date" && ok "json up to date after update" || bad "json up to date after update"

step "switch language branch to yenv-test: library must be rebuilt, state follows"
LIB_BEFORE=$(stat -c %Y "$Y/lib/liby-json.so"); sleep 1
T0=$(date +%s)
y install ymm --branch yenv-test > "$LOG/ymm2.txt" 2>&1; rc=$?
echo "  took $(( $(date +%s) - T0 )) s"
[ $rc = 0 ] && ok "switch exits 0" || { bad "switch exits 0"; tail -30 "$LOG/ymm2.txt"; }
check "state: ymm branch yenv-test" grep -q '"branch": "yenv-test"' "$Y/state.json"
SW_TIP=$(git -C "$R/y---lang" rev-parse yenv-test)
[ "$(git -C "$Y/toolchain" rev-parse HEAD)" = "$SW_TIP" ] && ok "toolchain is on the yenv-test commit" || bad "toolchain is on the yenv-test commit"
check "log: library json rebuilt" has "$LOG/ymm2.txt" "Rebuilding library json"
if [ $FAST = 0 ]; then
  check "log: module.cpp recompiled against the new header" has "$LOG/ymm2.txt" "module.cpp.o"
  check "log: language recompiled (errors.hpp)" bash -c "grep -q 'Building CXX object' '$LOG/ymm2.txt'"
else
  echo "  (fast mode: no recompilation expected, not checked)"
fi
[ "$(stat -c %Y "$Y/lib/liby-json.so")" -gt "$LIB_BEFORE" ] && ok "liby-json.so was replaced" || bad "liby-json.so was replaced"
"$Y/bin/ymm" "$T/hello.ymm" 2>&1 | grep -q "hello from yenv test" && ok "ymm still runs after the switch" || bad "ymm still runs after the switch"

step "update follows the stored branch"
commit_on "$R/y---lang" yenv-test yenv-test "" ""
NEW_TIP=$(git -C "$R/y---lang" rev-parse yenv-test)
y outdated 2>&1 | tee "$LOG/out3.txt" | grep "^ymm"
check "ymm OUTDATED on its stored branch" grep -q "^ymm .*yenv-test .*OUTDATED" "$LOG/out3.txt"
y update ymm > "$LOG/upd2.txt" 2>&1; rc=$?
[ $rc = 0 ] && ok "update ymm exits 0" || { bad "update ymm exits 0"; tail "$LOG/upd2.txt"; }
[ "$(git -C "$Y/toolchain" rev-parse HEAD)" = "$NEW_TIP" ] && ok "toolchain moved to the new commit of yenv-test" || bad "toolchain moved to the new commit of yenv-test"
y install ymm > "$LOG/ymm_keep.txt" 2>&1
check "install ymm without --branch keeps the stored branch" grep -q '"branch": "yenv-test"' "$Y/state.json"

step "failing language build leaves the installation alone"
SUM_BEFORE=$(sha256sum "$Y/bin/ymm" "$Y"/lib/* | sha256sum); STATE_BEFORE=$(cat "$Y/state.json")
y install ymm --branch yenv-broken > "$LOG/broken.txt" 2>&1; rc=$?
[ $rc != 0 ] && ok "install of the broken branch fails" || bad "install of the broken branch fails"
check "log shows the compile error" has "$LOG/broken.txt" "yenv test: this branch must not build"
[ "$(sha256sum "$Y/bin/ymm" "$Y"/lib/* | sha256sum)" = "$SUM_BEFORE" ] && ok "bin/ymm and lib/* unchanged" || bad "bin/ymm and lib/* unchanged"
[ "$(cat "$Y/state.json")" = "$STATE_BEFORE" ] && ok "state.json unchanged" || bad "state.json unchanged"
[ "$(git -C "$Y/toolchain" rev-parse HEAD)" = "$NEW_TIP" ] && ok "toolchain checkout restored to the installed commit" || bad "toolchain checkout restored to the installed commit"
"$Y/bin/ymm" "$T/hello.ymm" 2>&1 | grep -q "hello from yenv test" && ok "old ymm still runs" || bad "old ymm still runs"

step "way back to $BASE"
y install ymm --branch "$BASE" > "$LOG/ymm3.txt" 2>&1; rc=$?
[ $rc = 0 ] && ok "back to $BASE exits 0" || { bad "back to $BASE exits 0"; tail "$LOG/ymm3.txt"; }
check "state: branch is $BASE again" grep -q "\"branch\": \"$BASE\"" "$Y/state.json"
[ "$(git -C "$Y/toolchain" rev-parse HEAD)" = "$BASE_TIP" ] && ok "toolchain back on the base tip" || bad "toolchain back on the base tip"

step "install lsp ($LSP_NOTE)"
y install lsp --branch "$LSP_BRANCH" > "$LOG/lsp.txt" 2>&1; rc=$?
[ $rc = 0 ] && ok "install lsp exits 0" || { bad "install lsp exits 0"; tail -20 "$LOG/lsp.txt"; }
check "bin/ymm-lsp exists" test -x "$Y/bin/ymm-lsp"
check "state has lsp" grep -q '"lsp"' "$Y/state.json"

step "install editors ($ED_NOTE)"
y install editors nvim --branch "$ED_BRANCH" > "$LOG/ed1.txt" 2>&1; rc=$?
[ $rc = 0 ] && ok "install editors nvim exits 0" || { bad "install editors nvim exits 0"; tail "$LOG/ed1.txt"; }
check "nvim plugin files in site/pack/ymm/start/ymm" test -d "$HOME/.local/share/nvim/site/pack/ymm/start/ymm/syntax"
check "nothing else written for nvim only" test ! -e "$HOME/.vscode"
y install syntax-highlighter emacs > "$LOG/ed2.txt" 2>&1; rc=$?
[ $rc = 0 ] && ok "install syntax-highlighter emacs exits 0" || { bad "install syntax-highlighter emacs exits 0"; tail "$LOG/ed2.txt"; }
check "emacs files in ~/.emacs.d/ymm" test -f "$HOME/.emacs.d/ymm/ymm-mode.el"
check "emacs: two init.el lines printed" bash -c "grep -q 'add-to-list' '$LOG/ed2.txt' && grep -q \"require 'ymm-mode\" '$LOG/ed2.txt'"
check "init.el not created" test ! -e "$HOME/.emacs.d/init.el"
mkdir -p "$HOME/.vscode" "$T/fakebin"; for p in nvim emacs; do printf '#!/bin/sh\n' > "$T/fakebin/$p"; chmod +x "$T/fakebin/$p"; done
PATH_SAVE=$PATH
PATH="$T/fakebin:$PATH" y install editors > "$LOG/ed3.txt" 2>&1; rc=$?
[ $rc = 0 ] && ok "install editors (detect) exits 0" || { bad "install editors (detect) exits 0"; tail "$LOG/ed3.txt"; }
VER=$(cat "$Y/src/vscode-support-for-y--/VERSION")
check "vscode extension folder yazdan.y-minus-minus-$VER with package.json" test -f "$HOME/.vscode/extensions/yazdan.y-minus-minus-$VER/package.json"
check "vscode copy has no .git" test ! -e "$HOME/.vscode/extensions/yazdan.y-minus-minus-$VER/.git"
check "state: editors targets include vscode, nvim, emacs" bash -c "grep -q vscode '$Y/state.json' && grep -q nvim '$Y/state.json' && grep -q emacs '$Y/state.json'"

step "projects: build native, run, refusals"
P=$(mktemp -d "$T/projects.XXXX"); cd "$P" || exit 2
y init app > /dev/null 2>&1
y build native app > "$LOG/native.txt" 2>&1; rc=$?
[ $rc = 0 ] && ok "build native exits 0" || { bad "build native exits 0"; tail "$LOG/native.txt"; }
./app/build/app 2>&1 | grep -q "Hello, Ymm" && ok "build/app is an executable that runs" || bad "build/app is an executable that runs"
y build release app > /dev/null 2>&1; sleep 1; sed -i 's/Hello, Ymm/Second version/' app/src/main.ymm
y run release app 2>&1 | grep -q "Second version" && ok "run release rebuilds after a change of the source" || bad "run release rebuilds after a change of the source"
mkdir -p app/src/parts; printf 'define function name(): { return "from a module" }\n' > app/src/parts/names.ymm
printf 'import name from "parts/names.ymm"\ndefine function main(): { println(name()) }\n' > app/src/main.ymm
for m in dev release; do y run $m app 2>&1 | grep -q "from a module" && ok "run $m finds the modules of the project" || bad "run $m finds the modules of the project"; done
mkdir plain; y delete plain > "$LOG/del.txt" 2>&1; [ $? -ne 0 ] && grep -q "not a project" "$LOG/del.txt" && ok "delete refuses a folder without ymm.json" || bad "delete refuses a folder without ymm.json"
y uninstall raylib > /dev/null 2>&1; [ $? -ne 0 ] && ok "uninstall of something not installed fails" || bad "uninstall of something not installed fails"
cd "$HERE" || exit 2

step "final list"
y list | tee "$LOG/list2.txt"
y outdated 2>&1 | tee "$LOG/out4.txt"
grep -q "unreachable" "$LOG/out4.txt" && echo "  (note: yenv itself is not mirrored here, so 'unreachable' for yenv is expected)"

step "real installation untouched"
[ "$(realsum)" = "$OLDREAL" ] && ok "real ~/.yenv (names, mtimes, sizes) unchanged" || bad "real ~/.yenv (names, mtimes, sizes) unchanged"

echo; echo "passed $PASS, failed $FAIL   (logs in $LOG, scratch HOME $HOME)"
[ $FAIL = 0 ]
