#!/bin/sh
# Yenv installer for Linux and macOS. Installs git, cmake and a C++ compiler when they are missing, builds Yenv from
# source and puts it in ~/.yenv/bin (no root needed for that part).
#
#   curl -fsSL https://raw.githubusercontent.com/phdgamer0/yenv/main/install.sh | sh
#
# Environment: YENV_REF (branch or tag, default main), YENV_REPO (clone URL), YENV_SOURCE (a local checkout to build
# instead of cloning).
set -eu

REPO=${YENV_REPO:-https://github.com/phdgamer0/yenv.git}
REF=${YENV_REF:-main}
PREFIX="$HOME/.yenv"

say() { printf '\033[1;35m==> %s\033[0m\n' "$*"; }
die() { printf '\033[1;31mError: %s\033[0m\n' "$*" >&2; exit 1; }
have() { command -v "$1" >/dev/null 2>&1; }
compiler() { have c++ || have g++ || have clang++; }

SUDO=""
if [ "$(id -u)" -ne 0 ]; then
	have sudo && SUDO=sudo
fi
asroot() {
	if [ "$(id -u)" -ne 0 ] && [ -z "$SUDO" ]; then die "not root and no sudo: run as root to install: $*"; fi
	$SUDO "$@"
}

# ---- build tools
if ! have git || ! have cmake || ! compiler; then
	case "$(uname -s)" in
	Darwin)
		if ! xcode-select -p >/dev/null 2>&1; then
			say "Installing the Xcode command line tools (compiler and git)"
			xcode-select --install || true
			die "finish the Xcode command line tools installer, then run this again"
		fi
		if ! have cmake; then
			if ! have brew; then
				say "Installing Homebrew"
				NONINTERACTIVE=1 /bin/bash -c "$(curl -fsSL https://raw.githubusercontent.com/Homebrew/install/HEAD/install.sh)"
				for b in /opt/homebrew/bin/brew /usr/local/bin/brew; do [ -x "$b" ] && eval "$("$b" shellenv)"; done
			fi
			say "Installing cmake"
			brew install cmake
		fi
		;;
	*)
		say "Installing git, cmake and a C++ compiler"
		if have apt-get; then
			asroot apt-get update
			asroot env DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends git cmake g++ make pkg-config ca-certificates
		elif have dnf; then
			asroot dnf install -y git cmake gcc-c++ make pkgconf-pkg-config
		elif have pacman; then
			asroot pacman -Sy --needed --noconfirm git cmake gcc make pkgconf
		elif have zypper; then
			asroot zypper --non-interactive install git cmake gcc-c++ make pkg-config
		elif have apk; then
			asroot apk add git cmake g++ make pkgconf
		else
			die "no known package manager: install git, cmake and a C++17 compiler, then run this again"
		fi
		;;
	esac
fi
have git && have cmake && compiler || die "git, cmake and a C++ compiler are still missing"

# ---- source
SRC=${YENV_SOURCE:-$PREFIX/src/yenv}
if [ -z "${YENV_SOURCE:-}" ]; then
	if [ -d "$SRC/.git" ]; then
		say "Updating the Yenv source in $SRC"
		git -C "$SRC" fetch --quiet origin "$REF"
		git -C "$SRC" checkout --quiet --detach FETCH_HEAD
	else
		say "Cloning Yenv ($REF)"
		mkdir -p "$PREFIX/src"
		git clone --quiet --branch "$REF" "$REPO" "$SRC"
	fi
fi

# ---- build and install
JOBS=$(nproc 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null || echo 2)
say "Building Yenv"
cmake -S "$SRC" -B "$SRC/build" -DCMAKE_BUILD_TYPE=Release
cmake --build "$SRC/build" --parallel "$JOBS"
mkdir -p "$PREFIX/bin"
cp "$SRC/build/yenv" "$PREFIX/bin/yenv.new"
mv "$PREFIX/bin/yenv.new" "$PREFIX/bin/yenv"

# ---- PATH
case ":$PATH:" in
*":$PREFIX/bin:"*) ;;
*)
	LINE='export PATH="$HOME/.yenv/bin:$PATH"'
	case "${SHELL:-}" in
	*zsh) RC="$HOME/.zshrc" ;;
	*fish) RC="" ; mkdir -p "$HOME/.config/fish"; grep -qs '.yenv/bin' "$HOME/.config/fish/config.fish" || echo 'fish_add_path $HOME/.yenv/bin' >> "$HOME/.config/fish/config.fish" ;;
	*bash) if [ "$(uname -s)" = Darwin ]; then RC="$HOME/.bash_profile"; else RC="$HOME/.bashrc"; fi ;;
	*) RC="$HOME/.profile" ;;
	esac
	if [ -n "$RC" ] && ! grep -qs '.yenv/bin' "$RC"; then
		printf '\n# Yenv\n%s\n' "$LINE" >> "$RC"
		say "Added ~/.yenv/bin to PATH in $RC"
	fi
	;;
esac

"$PREFIX/bin/yenv" help >/dev/null
say "Yenv is installed in $PREFIX/bin. Open a new terminal, then: yenv install ymm"
