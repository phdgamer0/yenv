#!/usr/bin/env bash
# Tests of yenv's command line handling, library manifests and dependency messages. Needs no language build: only ymm-kind
# libraries (copied, not compiled) and file:// repositories. Scratch HOME; the real ~/.yenv is never touched.
#
#   tests/fixes.sh [<yenv binary>]
set -u
HERE=$(cd "$(dirname "$0")/.." && pwd)
YENV=${1:-$HERE/build/yenv}
T=${YENV_TEST_DIR:-${TMPDIR:-/tmp}/yenv-fixes-test}
rm -rf "$T"; mkdir -p "$T/home/.yenv/bin" "$T/work"
command -v cygpath >/dev/null && T=/$(cygpath -m "$T") # Windows: yenv needs C:/..., and file:// wants a slash before it
case $T in /?:/*) D=${T#/};; *) D=$T;; esac
export HOME=$D/home USERPROFILE=$D/home YENV_JOBS=1 YENV_NO_SYSTEM_PACKAGES=1 YENV_INDEX_URL=file://$T/no-such-index
export GIT_AUTHOR_NAME=t GIT_AUTHOR_EMAIL=t@t GIT_COMMITTER_NAME=t GIT_COMMITTER_EMAIL=t@t
unset YENV_HOME YENV_REPO_MAP YENV_REPO_BASE
PASS=0; FAIL=0
ok()  { PASS=$((PASS+1)); echo "  PASS  $1"; }
bad() { FAIL=$((FAIL+1)); echo "  FAIL  $1"; }
# expect <description> <expected exit status> <text the output must contain or ''> <command...>
expect() { local d=$1 want=$2 txt=$3; shift 3; local out; out=$("$@" 2>&1); local rc=$?
  if [ "$rc" = "$want" ] && { [ -z "$txt" ] || grep -qF -- "$txt" <<<"$out"; }; then ok "$d"; else bad "$d (status $rc, wanted $want; text '$txt')"; echo "$out" | head -5 | sed 's/^/        /'; fi; }
mklib() { # mklib <dir> <name> <deps-json>
  local deps=${3:-}; [ -n "$deps" ] || deps='{}' # not ${3:-{\}}: bash 3.2 of macOS keeps the backslash
  mkdir -p "$1"; ( cd "$1" && git init -q && printf '{"name":"%s","version":"0.1.0","kind":"ymm","entry":"%s.ymm","abi":5,"dependencies":%s}\n' "$2" "$2" "$deps" > ylib.json \
    && printf 'define function f() -> int: { return 1 }\n' > "$2.ymm" && git add -A && git commit -qm v1 && git tag v0.1.0 ); }

cd "$D/work"
echo "== help and unknown options create nothing"
expect "init --help prints usage"        0 "Usage: yenv init" "$YENV" init --help
expect "init -h prints usage"            0 "Usage: yenv init" "$YENV" init -h
expect "init --bogus is an error"        1 "Unknown option: --bogus" "$YENV" init --bogus
expect "init a b is an error"            1 "Too many arguments" "$YENV" init a b
if [ -e "./--help" ] || [ -e "./--bogus" ]; then bad "a folder named like an option was created"; else ok "no folder named like an option"; fi
expect "test --help prints usage"        0 "Usage: yenv test" "$YENV" test --help
expect "delete --help prints usage"      0 "Usage: yenv delete" "$YENV" delete --help

echo "== init --strict"
expect "init --strict" 0 "created" "$YENV" init --strict sproj
grep -q '^#mode=strict' sproj/src/main.ymm && grep -q 'main() -> None' sproj/src/main.ymm && ok "strict template" || bad "strict template"
expect "init default" 0 "created" "$YENV" init dproj
grep -q 'mode=strict' dproj/src/main.ymm && bad "default template must stay dynamic" || ok "default template stays dynamic"
expect "init --help mentions --strict" 0 "--strict" "$YENV" init --help

echo "== invalid JSON names file, line and column"
mklib "$D/y-lib-bad" bad
( cd "$D/y-lib-bad" && printf '{\n  "name": "bad",\n  "kind": "ymm",\n}\n' > ylib.json && git commit -qam broken )
expect "install: broken ylib.json" 1 "ylib.json: invalid JSON at line 4, column 1" "$YENV" install file://$T/y-lib-bad
expect "submit: broken ylib.json"  1 "ylib.json: invalid JSON at line 4" "$YENV" submit "$D/y-lib-bad"
mkdir -p proj-bad/src; printf '{"project": {"name": "p",\n "entry_point" "src/main.ymm"}}\n' > proj-bad/ymm.json
( cd proj-bad && expect "ymm.json broken" 1 "ymm.json: invalid JSON at line 2" "$YENV" install )

echo "== install prints the commit and warns about uncommitted files"
mklib "$D/y-lib-alpha" alpha
HEAD10=$(git -C "$D/y-lib-alpha" rev-parse HEAD | cut -c1-10)
expect "commit is printed" 0 "Installing commit $HEAD10" "$YENV" install file://$T/y-lib-alpha
for i in 1 2 3 4 5 6 7; do echo x > "$D/y-lib-alpha/new$i.txt"; done
echo "// edit" >> "$D/y-lib-alpha/alpha.ymm"
out=$("$YENV" install file://$T/y-lib-alpha 2>&1)
grep -q "uncommitted changes that are NOT installed" <<<"$out" && grep -q "alpha.ymm" <<<"$out" && grep -q "and 3 more" <<<"$out" && ok "warning names at most five files" || { bad "uncommitted warning"; echo "$out" | head -8; }
grep -q "edit" "$HOME/.yenv/lib/ymm/alpha/alpha.ymm" && bad "the uncommitted edit was installed" || ok "only the commit is installed"

echo "== dependencies"
mklib "$D/y-lib-needy" needy '{"ghost":"*"}'
expect "missing dependency stops with advice" 1 "needy needs ghost: install ghost first" "$YENV" install file://$T/y-lib-needy
[ -d "$HOME/.yenv/lib/ymm/needy" ] && bad "needy must not be installed" || ok "needy not installed"
# a dependency that is in the index installs by itself
mklib "$D/y-lib-dep" dep
mkdir -p "$D/index/libs"; ( cd "$D/index" && git init -q -b main 2>/dev/null || git init -q; git checkout -q -b main 2>/dev/null; \
  printf '{"name":"dep","repo":"file://%s","kind":"ymm","versions":{"0.1.0":{"tag":"v0.1.0","abi":[5]}}}\n' "$T/y-lib-dep" > libs/dep.json && git add -A && git commit -qm idx )
mklib "$D/y-lib-user" user '{"dep":"*"}'
export YENV_INDEX_URL=file://$T/index
expect "a dependency in the index is installed" 0 "user needs dep" "$YENV" install file://$T/y-lib-user
[ -f "$HOME/.yenv/lib/ymm/dep/dep.ymm" ] && ok "dep installed" || bad "dep installed"
export YENV_INDEX_URL=file://$T/no-such-index

echo "== install without a target inside a project"
mkdir -p proj/src; printf '{"project":{"name":"p","version":"0.1.0","entry_point":"src/main.ymm"},"dependencies":{}}\n' > proj/ymm.json
printf 'import "alpha.ymm"\nimport "mine.ymm"\nimport "stranger.ymm"\ndefine function main(): { }\n' > proj/src/main.ymm
echo 'define function m(): { }' > proj/src/mine.ymm
( cd proj && out=$("$YENV" install 2>&1 )
  grep -q '"alpha"' ymm.json && ok "an installed ymm library is recorded" || { bad "alpha recorded"; echo "$out" | head -5; }
  grep -q 'stranger.ymm' <<<"$out" && grep -q "cannot be recorded" <<<"$out" && ok "an unresolved import is reported" || bad "unresolved import reported"
  grep -q 'mine' ymm.json && bad "a file of the project must not be recorded" || ok "a local file is not a dependency" )

echo "== a C++ library says the build takes a while"
mkdir -p "$D/y-lib-cppy"; ( cd "$D/y-lib-cppy" && git init -q && printf '{"name":"cppy","version":"0.1.0","kind":"cpp","abi":5,"modules":["cppy"]}\n' > ylib.json && printf 'int x;\n' > a.cpp && printf 'int y;\n' > b.cpp && printf 'cmake_minimum_required(VERSION 3.10)\n' > CMakeLists.txt && git add -A && git commit -qm c )
expect "build size is announced" 1 "Building 2 source files of cppy, this can take some minutes" "$YENV" install file://$T/y-lib-cppy

echo "== yenv test"
mkdir -p tproj/tests; printf '#!/bin/sh\necho ran-the-tests\nexit 3\n' > tproj/tests/run.sh
expect "exit status of tests/run.sh" 3 "ran-the-tests" "$YENV" test tproj
( cd tproj && expect "default folder is the current one" 3 "ran-the-tests" "$YENV" test )
expect "no tests/run.sh" 1 "No tests/run.sh" "$YENV" test "$D/work/dproj"

echo "== several programs in one project (targets)"
mkdir -p multi/src; echo 'define function main(): { }' | tee multi/src/main.ymm multi/src/serve.ymm > /dev/null
multi() { printf '{"project":{"name":"game","version":"0.1.0","entry_point":"src/main.ymm"%s},"dependencies":{}}\n' "$1" > multi/ymm.json; }
multi ',"targets":["src/main.ymm"]'
expect "targets must be a table" 1 "project.targets must name the programs" "$YENV" build native multi
multi ',"targets":{"game":"src/gone.ymm"}'
expect "a target without its file" 1 "starts in src/gone.ymm, which does not exist" "$YENV" build native multi
multi ',"targets":{"a-server":"src/serve.ymm","game":"src/main.ymm"}'
expect "an unknown target" 1 "This project has no target 'nope'. It has: game, a-server" "$YENV" build native multi --target nope
expect "--target without a name" 1 "--target needs the name" "$YENV" run multi --target
mkdir -p multi/src/two; cp multi/src/main.ymm multi/src/two/main.ymm
multi ',"targets":{"b":"src/two/main.ymm","game":"src/main.ymm"}'
expect "two programs, one bytecode file" 1 "would both write build/main.yb" "$YENV" build dev multi
multi ',"targets":{"a-server":"src/serve.ymm","game":"src/main.ymm"}'
if ! command -v cygpath > /dev/null; then # a compiler that only notes what it was asked for: a script, so not on Windows
  cat > "$HOME/.yenv/bin/ymm" <<'SH'
#!/bin/sh
echo "ymm $*"
while [ $# -gt 0 ]; do [ "$1" = -o ] && { printf '#!/bin/sh\necho "started %s with $*"\n' "$2" > "$2"; chmod +x "$2"; }; shift; done
SH
  chmod +x "$HOME/.yenv/bin/ymm"
  out=$("$YENV" build native multi 2>&1)
  grep -q "ymm -t src/main.ymm -o build/game" <<<"$out" && grep -q "ymm -t src/serve.ymm -o build/a-server" <<<"$out" && ok "build makes every target" || { bad "build makes every target"; echo "$out" | head -8; }
  out=$("$YENV" build native multi --target a-server --fast 2>&1)
  grep -q "src/serve.ymm -o build/a-server --fast" <<<"$out" && ! grep -q "src/main.ymm" <<<"$out" && ok "--target builds only that one" || { bad "--target builds only that one"; echo "$out" | head -8; }
  expect "run starts the entry point's target" 0 "started build/game with x" "$YENV" run native multi x
  expect "run --target starts another one" 0 "started build/a-server with --port 1" "$YENV" run native multi --target a-server --port 1
  expect "run without a mode takes the target's file" 0 "ymm src/serve.ymm y" "$YENV" run multi --target a-server y
  rm "$HOME/.yenv/bin/ymm"
fi

echo; echo "$PASS passed, $FAIL failed"; [ "$FAIL" = 0 ]
