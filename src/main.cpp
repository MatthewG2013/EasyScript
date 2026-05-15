#include "CompilerContext.h"
#include "Interpreter.h"
#include "IRCommand.h"
#include "ModuleFile.h"
#ifdef LLVM_AVAILABLE
#include "LLVMCompiler.h"
#endif

#include <iostream>
#include <filesystem>
#include <string>
#include <vector>
#include <cstdlib>
#include <locale>
#ifdef _WIN32
#include <windows.h>
#endif

namespace fs = std::filesystem;

static void printUsage(const char* prog) {
    std::cout << "EasyScript 编译器 v3.0.0\n\n"
              << "用法: " << prog << " <命令> [选项] <文件>\n\n"
              << "命令:\n"
              << "  run <file>           解释执行 .ez 文件\n"
              << "  build <file>         编译 .ez 文件（输出 IR）\n"
#ifdef LLVM_AVAILABLE
              << "  compile <file>       编译 .ez → .o (LLVM AOT)\n"
              << "  compile --exe <file> 编译 .ez → .exe (LLVM AOT + 链接)\n"
#endif
              << "  module <file>        编译 .ez 文件生成 .ezm 模块\n"
              << "  --help               显示此帮助\n"
              << "  --version            显示版本\n\n"
              << "示例:\n"
              << "  " << prog << " run hello.ez\n"
              << "  " << prog << " build app.ez\n"
#ifdef LLVM_AVAILABLE
              << "  " << prog << " compile app.ez\n"
              << "  " << prog << " compile --exe app.ez\n"
#endif
              << "  " << prog << " module lib.ez\n";
}

static int runFile(const fs::path& filePath) {
    es::CompilerContext cc;

    if (!cc.compile(filePath)) {
        std::cerr << "\n= 编译错误 =\n";
        cc.errors().printAll();
        return 1;
    }

    // 收集所有 IR 指令
    std::vector<std::unique_ptr<es::IRCommand>> allIR;
    auto& results = cc.parseResult().results;
    for (auto& mr : results) {
        if (mr.state != es::MatchResult::State::SUCCESS) continue;
        for (auto& ir : mr.irSet) {
            allIR.push_back(std::move(ir));
        }
    }

    std::cout << "\n= IR 指令 =\n";
    for (const auto& ir : allIR) {
        std::cout << "  " << ir->toString() << "\n";
    }

    // 解释执行
    std::cout << "\n= 执行结果 =\n";
    es::Interpreter vm;
    vm.execute(allIR);

    return 0;
}

static int buildFile(const fs::path& filePath) {
    es::CompilerContext cc;

    if (!cc.compile(filePath)) {
        std::cerr << "\n= 编译错误 =\n";
        cc.errors().printAll();
        return 1;
    }

    // 输出最终 IR
    std::cout << "\n= 最终 IR 指令集 =\n";
    size_t count = 0;
    for (auto& mr : cc.parseResult().results) {
        if (mr.state != es::MatchResult::State::SUCCESS) continue;
        for (auto& ir : mr.irSet) {
            std::cout << "  [" << count++ << "] " << ir->toString() << "\n";
        }
    }

    // 输出类型映射表
    std::cout << "\n= 类型映射表 =\n";
    for (const auto& [varName, type] : cc.typeMap()) {
        std::cout << "  " << varName << " : " << type->name() << "\n";
    }

    std::cout << "\n编译完成。\n";
    return 0;
}

static int buildModule(const fs::path& filePath) {
    es::CompilerContext cc;

    if (!cc.compile(filePath)) {
        std::cerr << "\n= 编译错误 =\n";
        cc.errors().printAll();
        return 1;
    }

    // 写入 .ezm
    auto modulePath = filePath;
    modulePath.replace_extension(".ezm");

    if (es::ModuleWriter::write(es::SymbolTable::instance(), modulePath)) {
        std::cout << "模块已生成: " << modulePath.string() << "\n";
        return 0;
    } else {
        std::cerr << "错误: 无法写入模块文件 '" << modulePath.string() << "'\n";
        return 1;
    }
}

static std::string argv0;

#ifdef LLVM_AVAILABLE
static std::vector<std::unique_ptr<es::IRCommand>>
collectIR(es::CompilerContext& cc) {
    std::vector<std::unique_ptr<es::IRCommand>> allIR;
    auto& results = cc.parseResult().results;
    for (auto& mr : results) {
        if (mr.state != es::MatchResult::State::SUCCESS) continue;
        for (auto& ir : mr.irSet) {
            allIR.push_back(std::move(ir));
        }
    }
    return allIR;
}

static int compileFile(const fs::path& filePath, bool linkToExe) {
    es::CompilerContext cc;

    if (!cc.compile(filePath)) {
        std::cerr << "\n= 编译错误 =\n";
        cc.errors().printAll();
        return 1;
    }

    std::cout << "[EasyScript] 编译: " << filePath.filename().string() << "\n";

    auto allIR = collectIR(cc);

    // Print IR summary
    std::cout << "  IR 指令数: " << allIR.size() << "\n";

    // Translate to LLVM
    es::LLVMCompiler llvm;
    // llvm.options.dumpLLVM = true; // DEBUG (uncomment to dump LLVM IR)
    std::string moduleName = filePath.stem().string();
    auto module = llvm.compile(allIR, moduleName);

    if (!module) {
        std::cerr << "[EasyScript] LLVM 编译失败\n";
        return 1;
    }

    // Write .o file
    auto objPath = filePath;
    objPath.replace_extension(".o");
    if (!llvm.emitObjectFile(module.get(), objPath.string())) {
        std::cerr << "[EasyScript] 目标文件写入失败\n";
        return 1;
    }
    std::cout << "  → " << objPath.string() << "\n";

    // Optionally link to .exe
    if (linkToExe) {
        auto exePath = filePath;
        exePath.replace_extension(".exe");

        // Find runtime source: look relative to executable
        auto runtimeSrc = (fs::path(argv0).parent_path().parent_path() / "src" / "LLVMRuntime.cpp").string();
        if (!fs::exists(runtimeSrc)) {
            // Try relative to current working directory
            runtimeSrc = "src/LLVMRuntime.cpp";
        }

        // Link with g++
        std::ostringstream cmd;
        cmd << "g++ -std=c++23 \"" << objPath.string() << "\"";
        if (fs::exists(runtimeSrc)) {
            cmd << " \"" << runtimeSrc << "\"";
        }
        cmd << " -o \"" << exePath.string() << "\" -static 2>&1";

        std::cout << "  链接: " << exePath.string() << "\n";
        int linkResult = std::system(cmd.str().c_str());
        if (linkResult != 0) {
            std::cerr << "[EasyScript] 链接失败 (exit " << linkResult << ")\n";
            return 1;
        }
        std::cout << "  → " << exePath.string() << "\n";
    }

    std::cout << "[EasyScript] 编译完成\n";
    return 0;
}
#endif

int main(int argc, char* argv[]) {
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
#endif
    try {
        std::locale::global(std::locale("en_US.UTF-8"));
    } catch (const std::runtime_error&) {
        // Fallback: en_US.UTF-8 not available on this platform (e.g. MinGW/Windows)
        try { std::locale::global(std::locale("")); } catch (...) {}
    }
    argv0 = argv[0];

    if (argc < 2) {
        printUsage(argv[0]);
        return 1;
    }

    std::string cmd = argv[1];

    if (cmd == "--help" || cmd == "-h") {
        printUsage(argv[0]);
        return 0;
    }

    if (cmd == "--version") {
        std::cout << "EasyScript 3.0.0\n";
        return 0;
    }

#ifdef LLVM_AVAILABLE
    if (cmd == "compile") {
        bool linkExe = false;
        fs::path filePath;
        if (argc >= 4 && std::string(argv[2]) == "--exe") {
            linkExe = true;
            filePath = argv[3];
        } else if (argc >= 3) {
            filePath = argv[2];
        } else {
            std::cerr << "错误: 缺少文件参数\n";
            printUsage(argv[0]);
            return 1;
        }
        if (!fs::exists(filePath)) {
            std::cerr << "错误: 文件不存在 '" << filePath.string() << "'\n";
            return 1;
        }
        return compileFile(filePath, linkExe);
    }
#endif

    if (cmd == "run" || cmd == "build" || cmd == "module") {
        if (argc < 3) {
            std::cerr << "错误: 缺少文件参数\n";
            printUsage(argv[0]);
            return 1;
        }

        fs::path filePath(argv[2]);
        if (!fs::exists(filePath)) {
            std::cerr << "错误: 文件不存在 '" << filePath.string() << "'\n";
            return 1;
        }

        if (cmd == "run") {
            return runFile(filePath);
        } else if (cmd == "module") {
            return buildModule(filePath);
        } else {
            return buildFile(filePath);
        }
    }

    // 如果第一个参数直接是文件，默认 run
    fs::path maybeFile(cmd);
    if (fs::exists(maybeFile)) {
        return runFile(maybeFile);
    }

    std::cerr << "错误: 未知命令 '" << cmd << "'\n";
    printUsage(argv[0]);
    return 1;
}
