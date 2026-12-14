#include "CommandCompiler.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>

#if defined(_WIN32)
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace fs = std::filesystem;

// Get home directory
std::string getHomeDir() {
#if defined(_WIN32)
    const char* home = std::getenv("USERPROFILE");
#else
    const char* home = std::getenv("HOME");
#endif
    return home ? home : "";
}

// Get compiler cache directory
std::string getCompilerCacheDir() {
    std::string home = getHomeDir();
    if (home.empty()) return "";
    fs::path cache = fs::path(home) / ".polyshell" / "compilers";
    try {
        fs::create_directories(cache);
    } catch (...) {}
    return cache.string();
}

// Check if file exists
bool fileExists(const std::string& path) {
    return fs::exists(path);
}

// Auto-setup: install compiler via system package manager
int setupCompiler() {
    std::cout << "\n⚙️  Setting up C++ compiler...\n" << std::endl;

#if defined(_WIN32)
    std::cout << "Checking for scoop...\n";
    int result = std::system("scoop -v >nul 2>&1");
    if (result == 0) {
        std::cout << "📥 Installing LLVM via scoop...\n";
        result = std::system("scoop install llvm");
        if (result == 0) {
            std::cout << "\n✅ LLVM installed successfully!\n";
            return 0;
        }
    }

    std::cout << "\nscoop not found. Trying winget...\n";
    result = std::system("winget install LLVM.LLVM");
    if (result == 0) {
        std::cout << "\n✅ LLVM installed successfully!\n";
        return 0;
    }

    std::cout << "\n❌ Could not auto-install. Please install manually:\n";
    std::cout << "  • Visit: https://github.com/llvm/llvm-project/releases\n";
    std::cout << "  • Download: LLVM-X.X.X-win64.exe\n";
    std::cout << "  • Run installer\n\n";
    return 1;
#else
#ifdef __APPLE__
    std::cout << "📥 Installing GCC via brew...\n";
    int result = std::system("brew install gcc");
    if (result == 0) {
        std::cout << "\n✅ GCC installed successfully!\n";
        return 0;
    }
#else
    std::cout << "📥 Installing build-essential...\n";
    int result = std::system("sudo apt-get update && sudo apt-get install -y build-essential");
    if (result == 0) {
        std::cout << "\n✅ build-essential installed successfully!\n";
        return 0;
    }
#endif
    std::cout << "\n❌ Installation failed. Please install manually.\n";
    return 1;
#endif
}

// Download compiler package (placeholder - returns true if already exists)
bool downloadCompilerIfNeeded() {
    std::string cache = getCompilerCacheDir();
    if (cache.empty()) return false;

    fs::path compiler;
#if defined(_WIN32)
    compiler = fs::path(cache) / "clang" / "clang++.exe";
    if (fileExists(compiler.string())) return true;

    std::cout << "\n📦 No compiler found. Options:\n" << std::endl;
    std::cout << "  1. Quick install: compile --setup\n";
    std::cout << "  2. Manual install:\n";
    std::cout << "     • scoop install llvm\n";
    std::cout << "     • winget install LLVM.LLVM\n";
    std::cout << "     • choco install llvm\n\n";
#else
    compiler = fs::path(cache) / "gcc" / "g++";
    if (fileExists(compiler.string())) return true;

    std::cout << "\n📦 No compiler found. Install via:\n" << std::endl;
#ifdef __APPLE__
    std::cout << "  brew install gcc\n\n";
#else
    std::cout << "  Ubuntu/Debian: sudo apt-get install build-essential\n";
    std::cout << "  Fedora/RHEL: sudo dnf install gcc g++\n";
    std::cout << "  Arch: sudo pacman -S gcc\n\n";
#endif
#endif
    return false;
}

std::string getCompilerPath() {
#if defined(_WIN32)
    // Try system clang/gcc
    for (const auto& exe : {"clang++.exe", "g++.exe", "cl.exe"}) {
        std::string cmd = std::string("where ") + exe + " >nul 2>&1";
        if (std::system(cmd.c_str()) == 0) return exe;
    }
#else
    // Try system g++/clang++
    for (const auto& exe : {"g++", "clang++"}) {
        std::string cmd = std::string("which ") + exe + " >/dev/null 2>&1";
        if (std::system(cmd.c_str()) == 0) return exe;
    }
#endif
    return "";
}

bool ensureCompilerAvailable() {
    std::string compiler = getCompilerPath();
    if (!compiler.empty()) return true;
    return downloadCompilerIfNeeded();
}

CompileOptions parseCompileCommand(const std::vector<std::string>& args) {
    CompileOptions opts;

    for (size_t i = 0; i < args.size(); ++i) {
        const auto& arg = args[i];

        if (arg == "-o" && i + 1 < args.size()) {
            opts.output = args[++i];
        } else if (arg == "-std" && i + 1 < args.size()) {
            opts.standard = args[++i];
        } else if (arg == "-v" || arg == "--verbose") {
            opts.verbose = true;
        } else if (arg[0] == '-') {
            opts.flags.push_back(arg);
        } else if (opts.source.empty()) {
            opts.source = arg;
        }
    }

    // Auto-generate output if not specified
    if (opts.output.empty() && !opts.source.empty()) {
        fs::path src(opts.source);
#if defined(_WIN32)
        opts.output = src.stem().string() + ".exe";
#else
        opts.output = src.stem().string();
#endif
    }

    return opts;
}

int executeCompile(const CompileOptions& opts) {
    if (opts.source.empty()) {
        std::cerr << "❌ No source file specified" << std::endl;
        return 1;
    }

    if (!fileExists(opts.source)) {
        std::cerr << "❌ Source file not found: " << opts.source << std::endl;
        return 1;
    }

    std::string compiler = getCompilerPath();
    if (compiler.empty()) {
        std::cerr << "❌ No C++ compiler found on system" << std::endl;
        ensureCompilerAvailable();
        return 1;
    }

    // Build compile command
    std::ostringstream cmd;
    cmd << compiler << " -std=" << opts.standard;

    for (const auto& flag : opts.flags) {
        cmd << " " << flag;
    }

    cmd << " -o " << opts.output << " " << opts.source;

    if (opts.verbose) {
        std::cout << "🔨 Compiling: " << cmd.str() << std::endl;
    }

    int result = std::system(cmd.str().c_str());

    if (result == 0) {
        std::cout << "✅ Compiled: " << opts.output << std::endl;
    } else {
        std::cerr << "❌ Compilation failed" << std::endl;
    }

    return result;
}

std::string getMakePath() {
#if defined(_WIN32)
    for (const auto& exe : {"make.exe", "mingw32-make.exe"}) {
        std::string cmd = std::string("where ") + exe + " >nul 2>&1";
        if (std::system(cmd.c_str()) == 0) return exe;
    }
#else
    std::string cmd = "which make >/dev/null 2>&1";
    if (std::system(cmd.c_str()) == 0) return "make";
#endif
    return "";
}

int runMake(const std::vector<std::string>& args, const std::string& dir) {
    std::string makePath = getMakePath();

    if (makePath.empty()) {
        std::cout << "\n📦 GNU make not found. Setting up...\n" << std::endl;
#if defined(_WIN32)
        std::cout << "Installing make via scoop...\n";
        int result = std::system("scoop install make");
        if (result == 0) {
            std::cout << "\n✅ make installed successfully!\n";
            makePath = getMakePath();
        } else {
            std::cout << "\nTrying winget...\n";
            result = std::system("winget install GnuWin32.Make");
            if (result == 0) {
                std::cout << "\n✅ make installed successfully!\n";
                makePath = getMakePath();
            }
        }
#else
        std::cout << "Installing make...\n";
        int result = std::system("sudo apt-get install -y make");
        if (result == 0) {
            std::cout << "\n✅ make installed successfully!\n";
            makePath = getMakePath();
        }
#endif
    }

    if (makePath.empty()) {
        std::cerr << "❌ Could not find or install make\n";
        return 1;
    }

    std::ostringstream cmd;
    cmd << makePath;
    for (const auto& arg : args) {
        cmd << " " << arg;
    }

    std::cout << "🔨 Running: " << cmd.str() << "\n" << std::endl;

    std::error_code ec;
    std::filesystem::path before = std::filesystem::current_path(ec);
    if (!dir.empty()) std::filesystem::current_path(dir, ec);
    int rc = std::system(cmd.str().c_str());
    if (!before.empty()) std::filesystem::current_path(before, ec);
    return rc;
}
