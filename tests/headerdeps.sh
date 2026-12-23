#!/usr/bin/env bash
# (the version macro has Boost's form major*100000+minor*100+patch)
# header_deps of a library's ylib.json: a pinned, checksummed archive is downloaded (file:// here), only the member folder is
# unpacked, the cmake variable gets its path; a wrong checksum is refused; a usable copy from the environment is preferred.
# Scratch HOME with a fake toolchain and a file:// library repo; never touches the real ~/.yenv.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
YENV=$HERE/build/yenv; for c in "$HERE/build/yenv.exe" "$HERE/build/Release/yenv.exe"; do [ -x "$c" ] && YENV=$c; done
NICE=$(command -v nice >/dev/null && echo nice || true)
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
mkdir -p "$T/remotes" "$T/home/.yenv/toolchain/include/ylang" "$T/proj/src" "$T/arch/fh-1.2.3/fakehdr"; touch "$T/home/.yenv/toolchain/include/ylang/vm.hpp"
export GIT_AUTHOR_NAME=t GIT_AUTHOR_EMAIL=t@t GIT_COMMITTER_NAME=t GIT_COMMITTER_EMAIL=t@t
printf '#define FAKEHDR_VERSION 100203\n' > "$T/arch/fh-1.2.3/fakehdr/version.hpp"
echo junk > "$T/arch/fh-1.2.3/other.txt"
tar -C "$T/arch" -cjf "$T/fh.tar.bz2" fh-1.2.3
SHA=$( (sha256sum "$T/fh.tar.bz2" 2>/dev/null || shasum -a 256 "$T/fh.tar.bz2") | cut -d' ' -f1)
mk(){ # <sha>
  d=$T/remotes/y-lib-fakehdr; rm -rf "$d"; git init -q -b main "$d"
  printf 'cmake_minimum_required(VERSION 3.10)\nproject(x CXX)\nif(NOT EXISTS "${FAKE_ROOT}/fakehdr/version.hpp")\n message(FATAL_ERROR "FAKE_ROOT missing: ${FAKE_ROOT}")\nendif()\nfile(WRITE ${CMAKE_BINARY_DIR}/root.txt "${FAKE_ROOT}")\nadd_library(y-fakehdr SHARED m.cpp)\n' > "$d/CMakeLists.txt"
  echo 'int f(){return 1;}' > "$d/m.cpp"
  printf '{"name":"Fakehdr","description":"test","version":"0.1.0","kind":"cpp","abi":1,"entry":"liby-fakehdr.so","module":"Fakehdr","header_deps":[{"name":"fakehdr","version_file":"fakehdr/version.hpp","version_macro":"FAKEHDR_VERSION","min":"1.2.0","env":"FAKEHDR_ROOT","url":"file://%s","sha256":"%s","pin":"1.2.3","member":"fh-1.2.3/fakehdr","root":"fh-1.2.3","cmake_var":"FAKE_ROOT"}]}\n' "$T/fh.tar.bz2" "$1" > "$d/ylib.json"
  git -C "$d" add -A; git -C "$d" commit -qm one
}
d=$T/remotes/y-lib-kit; git init -q -b main "$d"; printf 'cmake_minimum_required(VERSION 3.10)\nproject(x CXX)\nadd_library(y-kit SHARED m.cpp)\n' > "$d/CMakeLists.txt"; echo 'int f(){return 1;}' > "$d/m.cpp"; git -C "$d" add -A; git -C "$d" commit -qm one
cd "$T/proj"; printf 'import Fakehdr\n' > src/main.ymm
echo '{"project":{"name":"p","version":"0.1.0","entry_point":"src/main.ymm"},"dependencies":{}}' > ymm.json
export HOME=$T/home YENV_JOBS=2 YENV_NO_SYSTEM_PACKAGES=1 YENV_HOME=$T/home/.yenv YENV_REPO_BASE=file://$T/remotes/
f=0; pass(){ echo "PASS $1"; }; fail(){ echo "FAIL $1"; f=1; }
# 1. wrong checksum: refused, nothing unpacked
mk 0000000000000000000000000000000000000000000000000000000000000000
$NICE "$YENV" install fakehdr > "$T/out1" 2>&1 || true
grep -q "checksum" "$T/out1" && pass "wrong checksum refused" || { fail "wrong checksum refused"; cat "$T/out1"; }
[ ! -e "$T/home/.yenv/deps/fakehdr-1.2.3/fh-1.2.3/fakehdr" ] && pass "nothing unpacked after a bad checksum" || fail "unpacked after a bad checksum"
# 2. right checksum: only the member is unpacked, the library builds with FAKE_ROOT
mk "$SHA"; echo '{"project":{"name":"p","version":"0.1.0","entry_point":"src/main.ymm"},"dependencies":{}}' > ymm.json
rm -rf "$T/home/.yenv/lib" 2>/dev/null || true
$NICE "$YENV" install fakehdr > "$T/out2" 2>&1 || true
[ -f "$T/home/.yenv/deps/fakehdr-1.2.3/fh-1.2.3/fakehdr/version.hpp" ] && pass "headers unpacked" || { fail "headers unpacked"; cat "$T/out2"; }
[ ! -e "$T/home/.yenv/deps/fakehdr-1.2.3/fh-1.2.3/other.txt" ] && pass "only the member folder is unpacked" || fail "everything was unpacked"
grep -rq "fh-1.2.3" "$T"/home/.yenv/libs/*/build/root.txt 2>/dev/null || find "$T/home" -name root.txt -exec grep -l "fh-1.2.3" {} + >/dev/null 2>&1 && pass "FAKE_ROOT reached cmake" || fail "FAKE_ROOT reached cmake"
# 3. a usable copy from the environment wins over the download
mkdir -p "$T/sys/fakehdr"; printf '#define FAKEHDR_VERSION 100300\n' > "$T/sys/fakehdr/version.hpp"
rm -rf "$T/home/.yenv/deps" "$T/home/.yenv/libs" 2>/dev/null || true
FAKEHDR_ROOT=$T/sys $NICE "$YENV" install fakehdr > "$T/out3" 2>&1 || true
grep -q "found in $T/sys" "$T/out3" && [ ! -e "$T/home/.yenv/deps/fakehdr-1.2.3" ] && pass "environment copy preferred" || { fail "environment copy preferred"; cat "$T/out3"; }
# 4. an environment copy that is too old is not used
printf '#define FAKEHDR_VERSION 100100\n' > "$T/sys/fakehdr/version.hpp"
FAKEHDR_ROOT=$T/sys $NICE "$YENV" install fakehdr > "$T/out4" 2>&1 || true
[ -f "$T/home/.yenv/deps/fakehdr-1.2.3/fh-1.2.3/fakehdr/version.hpp" ] && pass "too old copy ignored" || { fail "too old copy ignored"; cat "$T/out4"; }
exit $f
