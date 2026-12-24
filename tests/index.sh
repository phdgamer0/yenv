#!/usr/bin/env bash
# Library index test: `yenv install <lib>` through y-lib-index for a C++ library and a pure y-- library, the ABI check,
# a raw git URL, `yenv update` following the index, `yenv submit`. Scratch HOME, file:// repositories; the real ~/.yenv is never touched.
#
#   tests/index.sh <built y---lang folder> [<yenv binary>]
#
# Needs the sibling clones y-lib-kit, y-lib-json, y-lib-qrgen, y-lib-index (override the parent folder with YLANG_ROOT)
# and a built y---lang (build/release/ymm); it stands in for `yenv install ymm`, which builds the whole language.
set -u
R=$(cd "${1:?built y---lang folder}" && pwd)
HERE=$(cd "$(dirname "$0")/.." && pwd)
YENV=${2:-$HERE/build/yenv}
ROOT=${YLANG_ROOT:-$(dirname "$HERE")}
T=${YENV_TEST_DIR:-/tmp/yenv-index-test}
rm -rf "$T"; mkdir -p "$T/remotes" "$T/home/.yenv/bin" "$T/proj"
export HOME=$T/home YENV_REPO_BASE=file://$T/remotes/ YENV_JOBS=2 YENV_NO_SYSTEM_PACKAGES=1
export GIT_AUTHOR_NAME=t GIT_AUTHOR_EMAIL=t@t GIT_COMMITTER_NAME=t GIT_COMMITTER_EMAIL=t@t
unset YENV_HOME YENV_REPO_MAP YENV_INDEX_URL
PASS=0; FAIL=0
ok()  { PASS=$((PASS+1)); echo "  PASS  $1"; }
bad() { FAIL=$((FAIL+1)); echo "  FAIL  $1"; }
check() { local d=$1; shift; if "$@" >/dev/null 2>&1; then ok "$d"; else bad "$d"; fi; }
has() { grep -q -- "$2" "$1"; }
Y=$R/build/release/ymm
[ -x "$Y" ] || { echo "no $Y"; exit 2; }

# stand-in for `yenv install ymm`: the toolchain headers and the binary
ln -s "$R" "$HOME/.yenv/toolchain"; ln -s "$Y" "$HOME/.yenv/bin/ymm"
for r in y-lib-kit y-lib-json y-lib-qrgen; do git clone -q --no-hardlinks "$ROOT/$r" "$T/remotes/$r"; done

# a pure y-- library, with its own remote
M=$T/remotes/y-lib-mathx; mkdir -p "$M"; cd "$M"; git init -q -b main
cat > mathx.ymm <<'YEOF'
#mode=strict
define function triple(const x: int) -> int: { return x * 3 }
YEOF
cat > ylib.json <<'JEOF'
{ "name": "mathx", "description": "Small math helpers.", "version": "0.1.0", "kind": "ymm", "entry": "mathx.ymm", "dependencies": {} }
JEOF
git add -A; git commit -qm mathx; git tag v0.1.0
git clone -q --bare "$M" "$T/mathx-origin.git"; git remote add origin "file://$T/mathx-origin.git"; git fetch -q origin

# the index: the real one, with the repositories of this test
git clone -q --no-hardlinks -b main "$ROOT/y-lib-index" "$T/remotes/y-lib-index"; cd "$T/remotes/y-lib-index"
python3 - "$T" <<'PYEOF'
import json, sys, os
t = sys.argv[1]
for n in ("json", "qrgen"):
    f = f"libs/{n}.json"; e = json.load(open(f)); e["repo"] = f"file://{t}/remotes/y-lib-{n}"; json.dump(e, open(f, "w"), indent=2)
json.dump({"name": "mathx", "description": "Small math helpers.", "repo": f"file://{t}/remotes/y-lib-mathx", "kind": "ymm",
           "versions": {"0.1.0": {"tag": "v0.1.0", "commit": os.popen(f"git -C {t}/remotes/y-lib-mathx rev-parse v0.1.0").read().strip(), "abi": [1]}}},
          open("libs/mathx.json", "w"), indent=2)
PYEOF
git add -A; git commit -qm "test index"
cd "$T/proj"

echo "== validate the index entries of this test (schema)"
check "validate.py accepts the test entries" python3 "$T/remotes/y-lib-index/tools/validate.py" --allow-local

echo "== install a C++ library from the index"
"$YENV" install kit > "$T/kit.log" 2>&1
"$YENV" install json > "$T/json.log" 2>&1 && ok "yenv install json" || { bad "yenv install json"; tail -15 "$T/json.log"; }
has "$T/json.log" "from the index" && ok "resolved through the index"
check "liby-json.so installed" test -f "$HOME/.yenv/lib/liby-json.so"
check "json.json (signatures) installed" test -f "$HOME/.yenv/lib/json.json"
check "json.ylib.json (manifest) installed" test -f "$HOME/.yenv/lib/json.ylib.json"
"$YENV" list 2>&1 | grep -qE "json .*cpp [0-9]+\.[0-9]+\.[0-9]+" && ok "list shows kind and version" || bad "list shows kind and version"

echo "== install a pure y-- library from the index"
"$YENV" install mathx > "$T/mathx.log" 2>&1 && ok "yenv install mathx" || { bad "yenv install mathx"; tail -10 "$T/mathx.log"; }
check "mathx.ymm in ~/.yenv/lib/ymm/mathx" test -f "$HOME/.yenv/lib/ymm/mathx/mathx.ymm"

echo "== strict check, run and native run of a program that imports both"
cat > app.ymm <<'YEOF'
#mode=strict
import Json
import triple from "mathx.ymm"

define function main() -> None: {
   println(Json.is_valid("[1, 2]"), triple(14), Json.stringify([1, 2]))
}
YEOF
"$Y" -c app.ymm > "$T/c.log" 2>&1; grep -q "error\[" "$T/c.log" && { bad "strict check"; cat "$T/c.log"; } || ok "strict check (ymm -c)"
"$Y" app.ymm 2>&1 | grep -a -v "Program finished" > "$T/vm.out"
has "$T/vm.out" "true 42 \[1,2\]" && ok "VM run: $(cat "$T/vm.out" | tr '\n' ' ')" || { bad "VM run"; cat "$T/vm.out"; }
"$Y" -t app.ymm > "$T/t.log" 2>&1; [ -x ./app ] && ./app 2>&1 | grep -a -v "Program finished" > "$T/native.out"
cmp -s "$T/vm.out" "$T/native.out" && ok "native run (ymm -t) matches the VM" || { bad "native run"; tail -5 "$T/t.log"; cat "$T/native.out" 2>/dev/null; }
cat > nosig.ymm <<'YEOF'
#mode=strict
import triple from "mathx.ymm"
define function main() -> None: { println(triple("x")) }
YEOF
"$Y" -c nosig.ymm 2>&1 | grep -q "S0" && ok "strict checker types the installed .ymm library (wrong call refused)" || bad "strict checker types the installed .ymm library"

echo "== ABI check"
cd "$T/remotes/y-lib-index"; python3 -c "import json; f='libs/qrgen.json'; e=json.load(open(f)); [v.update(abi=[99]) for v in e['versions'].values()]; json.dump(e, open(f,'w'), indent=2)"; git commit -qam "qrgen abi 99"; cd "$T/proj"
"$YENV" install qrgen > "$T/abi.log" 2>&1 && bad "ABI mismatch is refused" || { has "$T/abi.log" "ABI 99" && ok "ABI mismatch is refused with a message" || { bad "ABI message"; cat "$T/abi.log"; }; }
check "nothing installed after the refusal" test ! -f "$HOME/.yenv/lib/liby-qrgen.so"
cd "$T/remotes/y-lib-index"; python3 -c "import json; f='libs/qrgen.json'; e=json.load(open(f)); [v.update(abi=[1]) for v in e['versions'].values()]; json.dump(e, open(f,'w'), indent=2)"; git commit -qam "qrgen abi 1"; cd "$T/proj"
"$YENV" install qrgen > "$T/abi1.log" 2>&1 && test -f "$HOME/.yenv/lib/liby-qrgen.so" && has "$T/abi1.log" "building it anyway" && ok "a library made for an older ABI is built, with a warning" || { bad "older ABI"; tail -5 "$T/abi1.log"; }

cd "$T/remotes/y-lib-index"; python3 -c "import json; f='libs/qrgen.json'; e=json.load(open(f)); e['versions']['9.0.0']=dict(e['versions']['0.1.0'], tag='v9.0.0', abi=[99]); json.dump(e, open(f,'w'), indent=2)"; git commit -qam "qrgen 9.0.0 for abi 99"; cd "$T/proj"
"$YENV" install qrgen > "$T/abi9.log" 2>&1; has "$T/abi9.log" "qrgen@0." && ok "a version that needs a newer ymm is passed over" || { bad "version for a newer ymm"; tail -5 "$T/abi9.log"; }
echo "== a library that is not in the index: raw git URL"
"$YENV" install "file://$T/remotes/y-lib-qrgen" > "$T/url.log" 2>&1 && ok "yenv install <git URL>" || { bad "yenv install <git URL>"; tail -8 "$T/url.log"; }
check "liby-qrgen.so installed" test -f "$HOME/.yenv/lib/liby-qrgen.so"

echo "== update follows the index"
cd "$T/remotes/y-lib-mathx"
echo 'define function quad(const x: int) -> int: { return x * 4 }' >> mathx.ymm
sed -i 's/0.1.0/0.2.0/' ylib.json; git commit -qam v2; git tag v0.2.0; git push -q origin main v0.2.0 2>&1 | tail -1
cd "$T/remotes/y-lib-index"
python3 - "$T" <<'PYEOF'
import json, os, sys
f = "libs/mathx.json"; e = json.load(open(f)); t = sys.argv[1]
e["versions"]["0.2.0"] = {"tag": "v0.2.0", "commit": os.popen(f"git -C {t}/remotes/y-lib-mathx rev-parse v0.2.0").read().strip(), "abi": [1]}
json.dump(e, open(f, "w"), indent=2)
PYEOF
git commit -qam "mathx 0.2.0"; cd "$T/proj"
"$YENV" outdated 2>&1 | grep -q "mathx.*OUTDATED" && ok "outdated sees the new version" || bad "outdated sees the new version"
"$YENV" update mathx > "$T/up.log" 2>&1; has "$HOME/.yenv/lib/ymm/mathx/mathx.ymm" quad && ok "update installed mathx 0.2.0" || { bad "update"; cat "$T/up.log" | tail; }
"$YENV" install mathx@0.1.0 > /dev/null 2>&1; has "$HOME/.yenv/lib/ymm/mathx/mathx.ymm" quad && bad "pinned older version" || ok "install mathx@0.1.0 pins the old version"

echo "== import scan resolves modules through the index"
cd "$T/remotes/y-lib-index"; python3 -c "import json; f='libs/mathx.json'; e=json.load(open(f)); e['modules']=['Tripler']; json.dump(e, open(f,'w'), indent=2)"; git commit -qam "mathx modules"; cd "$T/proj"
rm -rf scan && mkdir -p scan/src && cd scan
printf '{"project": {"name": "scan", "version": "0.1.0", "entry_point": "src/main.ymm"}, "dependencies": {}}\n' > ymm.json
printf 'import Math\nimport Tripler\ndefine function main() -> None: { println(1) }\n' > src/main.ymm
"$YENV" install > "$T/scan.log" 2>&1
python3 -c "import json; d=json.load(open('ymm.json'))['dependencies']; assert 'mathx' in d and 'math' not in d, d" && ok "import Tripler -> mathx (from the index's modules list), Math is not a library" || { bad "import scan through the index"; cat "$T/scan.log" | tail; }
cd "$T/proj"

echo "== submit"
"$YENV" submit "$T/remotes/y-lib-mathx" > "$T/sub.log" 2>&1; has "$T/sub.log" "already in the index" && ok "submit: version already in the index" || { bad "submit known version"; cat "$T/sub.log"; }
cd "$T/remotes/y-lib-mathx"; sed -i 's/0.2.0/0.3.0/' ylib.json; git commit -qam v3; cd "$T/proj"
"$YENV" submit "$T/remotes/y-lib-mathx" > "$T/sub.log" 2>&1 && bad "submit without a tag is refused" || { has "$T/sub.log" "No tag v0.3.0" && ok "submit refuses an untagged version" || { bad "submit tag message"; cat "$T/sub.log"; }; }
cd "$T/remotes/y-lib-mathx"; git tag v0.3.0; git push -q origin main v0.3.0 2>&1 | tail -1; cd "$T/proj"
"$YENV" submit "$T/remotes/y-lib-mathx" > "$T/sub.log" 2>&1 && has "$T/sub.log" '"0.3.0"' && has "$T/sub.log" "pull request" && ok "submit prints the entry and the pull request steps" || { bad "submit"; cat "$T/sub.log"; }
echo; echo "passed $PASS, failed $FAIL"
[ $FAIL = 0 ]
