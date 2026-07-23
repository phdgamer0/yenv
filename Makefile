.PHONY: all clean build run install

# Detect number of cores for fast parallel compilation
NPROC := $(shell nproc 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null || echo 4)

all: build

build:
	@echo "\033[1;35m==> Configuring CMake for Maximum Performance (-O3 -march=native)...\033[0m"
	@cmake -B build -S . -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_FLAGS="-O3 -march=native -flto"
	@echo "\033[1;36m==> Building Yenv with fast fetchings and $(NPROC) threads...\033[0m"
	@cmake --build build --config Release -j $(NPROC)
	@echo "\033[1;32m==> Build successful! Binary is located at build/yenv\033[0m"

clean:
	@echo "\033[1;33m==> Cleaning build directory...\033[0m"
	@rm -rf build

run: build
	@./build/yenv

install: build
	@echo "\033[1;36m==> Installing Yenv globally to system path (requires sudo)...\033[0m"
	@sudo cmake --install build
	@echo "\033[1;32m==> Installed successfully! You can now run 'yenv' from anywhere.\033[0m"
