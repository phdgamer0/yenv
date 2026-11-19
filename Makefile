.PHONY: all clean build run install

# bare --parallel means unlimited jobs with make
NPROC := $(shell nproc 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null || echo 4)

all: build

build:
	@printf "\033[1;35m==> Configuring CMake for Maximum Performance (-O3)...\033[0m\n"
	@cmake -B build -S . -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_FLAGS="-O3 -flto"
	@printf "\033[1;36m==> Building Yenv in parallel...\033[0m\n"
	@cmake --build build --config Release --parallel $(NPROC)
	@printf "\033[1;32m==> Build successful! Binary is located at build/yenv\033[0m\n"

clean:
	@printf "\033[1;33m==> Cleaning build directory...\033[0m\n"
	@rm -rf build

run: build
	@./build/yenv

install: build
	@printf "\033[1;36m==> Installing Yenv globally to system path (requires sudo)...\033[0m\n"
	@sudo cmake --install build
	@printf "\033[1;32m==> Installed successfully! You can now run 'yenv' from anywhere.\033[0m\n"
