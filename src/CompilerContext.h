#pragma once

#include "Core.h"
#include "Filter.h"
#include "Handler.h"
#include "IRCommand.h"
#include "Language.h"
#include "SymbolTable.h"
#include "TypeInference.h"
#include "SourceMerger.h"
#include "PreparePhase.h"
#include "ParsePhase.h"

#include <string>
#include <unordered_map>
#include <vector>
#include <filesystem>

namespace es {

// ==================== CompilerContext — 编译器上下文 ====================
//
// 协调所有编译阶段（0→1→2→3→4）的中心控制器。

class CompilerContext {
public:
    CompilerContext();

    // 完整编译流水线
    bool compile(const std::filesystem::path& entryFile);

    // 各阶段结果
    const SourceMerger::MergeResult& mergeResult() const { return _mergeResult; }
    const PreparePhase::Result& prepareResult() const { return _prepareResult; }
    ParsePhase::Result& parseResult() { return _parseResult; }
    const ParsePhase::Result& parseResult() const { return _parseResult; }
    const TypeInference::InferenceResult& inferenceResult() const { return _inferenceResult; }

    // 获取最终类型映射表
    const std::unordered_map<std::string, Type*>& typeMap() const {
        return _inferenceResult.typeMap;
    }

    // 访问默认 Language（等同于 currentLanguage()）
    Language& language() { return *currentLanguage(); }

    SymbolTable& symbols() { return SymbolTable::instance(); }

    ErrorCollector& errors() { return _errors; }
    const ErrorCollector& errors() const { return _errors; }

    // --- 用户扩展 API ---

    void addCustomTree(std::unique_ptr<Tree> tree);

    void registerHandler(const std::string& name, std::unique_ptr<Handler> h) {
        _handlerRegistry[name] = std::move(h);
    }
    Handler* getHandler(const std::string& name) {
        auto it = _handlerRegistry.find(name);
        return it != _handlerRegistry.end() ? it->second.get() : nullptr;
    }
    const auto& handlers() const { return _handlerRegistry; }

    void registerItem(const std::string& treeName, std::unique_ptr<Item> item);

    LabelGen& labels() { return _labels; }

    // --- Language 注册表（委托给 SymbolTable） ---

    void registerLanguage(std::string name, std::unique_ptr<Language> lang) {
        SymbolTable::instance().registerLanguage(std::move(name), std::move(lang));
    }
    Language* lookupLanguage(const std::string& name) {
        return SymbolTable::instance().lookupLanguage(name);
    }

    // Language 作用域栈（export 块用）
    void pushLanguageScope(const std::string& name) {
        auto* lang = lookupLanguage(name);
        if (lang) _languageStack.push_back(lang);
    }
    void popLanguageScope() {
        if (!_languageStack.empty()) _languageStack.pop_back();
    }
    Language* currentLanguage() {
        if (!_languageStack.empty()) return _languageStack.back();
        return lookupLanguage("EasyScript");
    }

private:
    // 阶段 0：依赖合并
    bool phase0(const std::filesystem::path& entryFile);

    // 阶段 1：Prepare
    bool phase1();

    // 阶段 2：完整解析
    bool phase2();

    // 阶段 3：类型推断
    bool phase3();

    // 阶段 4：IR 实例化
    bool phase4();

    bool error(const char* msg);
    bool error(const std::string& msg);

    ErrorCollector _errors;
    LabelGen _labels;

    // 用户扩展注册表
    std::unordered_map<std::string, std::unique_ptr<Handler>> _handlerRegistry;
    std::vector<Language*> _languageStack;

    SourceMerger::MergeResult _mergeResult;
    PreparePhase::Result _prepareResult;
    ParsePhase::Result _parseResult;
    TypeInference::InferenceResult _inferenceResult;
};

} // namespace es
