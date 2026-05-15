#include "CompilerContext.h"

#include <iostream>

namespace es {

CompilerContext::CompilerContext() {
    SymbolTable::instance().registerLanguage("EasyScript",
        std::make_unique<Language>("EasyScript"));

    // --- 注册 comptime 函数（委托给 SymbolTable） ---

    auto& sym = SymbolTable::instance();
    sym.registerComptime("language_register", [](const std::vector<std::string>& args) {
        if (args.empty()) return false;
        auto lang = std::make_unique<Language>(args[0]);
        SymbolTable::instance().registerLanguage(args[0], std::move(lang));
        return true;
    });

    sym.registerComptime("language_add_tree", [](const std::vector<std::string>& args) {
        if (args.size() < 2) return false;
        auto* lang = SymbolTable::instance().lookupLanguage(args[0]);
        if (!lang) return false;
        lang->addTree(std::make_unique<Tree>(args[1]));
        return true;
    });

    sym.registerComptime("tree_new", [](const std::vector<std::string>& args) {
        if (args.empty()) return false;
        auto tree = std::make_unique<Tree>(args[0]);
        SymbolTable::instance().registerTree(args[0], std::move(tree));
        return true;
    });

    sym.registerComptime("handler_register", [](const std::vector<std::string>& args) {
        if (args.empty()) return false;
        auto placeholder = std::make_unique<CodeBlockHandler>(
            std::vector<std::unique_ptr<Handler>>());
        SymbolTable::instance().registerHandler(args[0], std::move(placeholder));
        return true;
    });
}

bool CompilerContext::compile(const std::filesystem::path& entryFile) {
    std::cout << "[EasyScript] 开始编译: " << entryFile.string() << "\n";

    if (!phase0(entryFile)) return error("阶段 0 失败");
    if (!phase1()) return error("阶段 1 失败");
    if (!phase2()) return error("阶段 2 失败");
    if (!phase3()) return error("阶段 3 失败");
    if (!phase4()) return error("阶段 4 失败");

    std::cout << "[EasyScript] 编译成功\n";
    return true;
}

bool CompilerContext::phase0(const std::filesystem::path& entryFile) {
    SourceMerger merger;
    _mergeResult = merger.merge(entryFile);

    if (!_mergeResult.success()) {
        _errors.add("源文件合并失败: " + entryFile.string(),
                    SourceLocation{});
        return false;
    }

    std::cout << "  阶段 0: 合并 " << _mergeResult.importedFiles.size()
              << " 个文件, " << _mergeResult.mergedSource.size()
              << " 字节源码\n";
    return true;
}

bool CompilerContext::phase1() {
    PreparePhase prepare;
    _prepareResult = prepare.execute(_mergeResult.mergedSource,
                                     SymbolTable::instance());

    if (!_prepareResult.success()) {
        for (const auto& e : _prepareResult.errors.errors()) {
            _errors.add(e.message, e.location, e.suggestion);
        }
        return false;
    }

    std::cout << "  阶段 1: 注册 " << _prepareResult.typesRegistered
              << " 个类型原型\n";
    return true;
}

bool CompilerContext::phase2() {
    ParsePhase parse;
    _parseResult = parse.execute(_mergeResult.mergedSource);

    if (!_parseResult.success()) {
        for (const auto& e : _parseResult.errors.errors()) {
            _errors.add(e.message, e.location, e.suggestion);
        }
        return false;
    }

    std::cout << "  阶段 2: 收集 " << _parseResult.results.size()
              << " 个 MatchResult, " << _parseResult.inferenceRequests.size()
              << " 个类型推断请求\n";
    return true;
}

bool CompilerContext::phase3() {
    TypeInference inference;
    _inferenceResult = inference.inferAll(_parseResult.inferenceRequests);

    if (!_inferenceResult.success()) {
        for (const auto& e : _inferenceResult.errors) {
            _errors.add(e, SourceLocation{});
        }
    }

    for (const auto& w : _inferenceResult.warnings) {
        std::cout << "  警告: " << w << "\n";
    }

    std::cout << "  阶段 3: 推断 " << _inferenceResult.typeMap.size()
              << " 个变量类型";
    if (!_inferenceResult.success()) {
        std::cout << " (有 " << _inferenceResult.errors.size() << " 个错误)";
    }
    std::cout << "\n";

    return _inferenceResult.success();
}

bool CompilerContext::phase4() {
    for (auto& mr : _parseResult.results) {
        if (mr.state != MatchResult::State::SUCCESS) continue;
        for (auto& ir : mr.irSet) {
            ir->concretize(_inferenceResult.typeMap);
        }
    }
    std::cout << "  阶段 4: IR 实例化完成\n";
    return true;
}

void CompilerContext::addCustomTree(std::unique_ptr<Tree> tree) {
    auto* lang = lookupLanguage("EasyScript");
    if (lang) lang->addTree(std::move(tree));
}

bool CompilerContext::error(const char* msg) {
    std::cerr << "[EasyScript] 错误: " << msg << "\n";
    return false;
}

bool CompilerContext::error(const std::string& msg) {
    return error(msg.c_str());
}

} // namespace es
