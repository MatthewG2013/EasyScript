#include "ParsePhase.h"
#include "BuiltinTrees.h"
#include "Filter.h"
#include "SymbolTable.h"
#include "IRCommand.h"

namespace es {

ParsePhase::Result ParsePhase::execute(const std::string& mergedSource) {
    Result result;

    // 每次编译创建全新 Language（避免状态残留）
    Language lang("EasyScript-Parse");
    BuiltinTrees::registerAll(lang);
    Language* defaultLang = &lang;
    (void)defaultLang;  // silence unused warning if needed

    // 挂载用户自定义 Tree
    for (auto& tree : _customTrees) {
        defaultLang->addTree(std::move(tree));
    }
    _customTrees.clear();

    // 循环解析
    std::string remaining = mergedSource;
    size_t passCount = 0;

    while (!remaining.empty() && passCount < 50000) {
        auto prevSize = remaining.size();

        auto [rest, matchResult] = defaultLang->parseNext(remaining);

        if (matchResult.state == MatchResult::State::FAIL) {
            // 无法识别的语法：尝试跳过空白或单个字符
            // 先尝试跳过空白
            size_t wsCount = 0;
            while (wsCount < remaining.size() &&
                   (remaining[wsCount] == ' ' || remaining[wsCount] == '\t' ||
                    remaining[wsCount] == '\n' || remaining[wsCount] == '\r')) {
                ++wsCount;
            }
            if (wsCount > 0) {
                remaining = remaining.substr(wsCount);
                continue;
            }

            // 报告错误，跳过1个字符
            result.errors.add(
                "无法识别的语法: '" + remaining.substr(0, 1) + "...'",
                SourceLocation{}, "检查语法或添加分号");
            remaining = remaining.substr(1);

            if (remaining.size() >= prevSize) break;
            continue;
        }

        remaining = rest;
        ++passCount;

        auto& mr = result.results.emplace_back(std::move(matchResult));
    }

    // 在循环结束后构建类型推断请求（避免 vector 重分配导致指针失效）
    for (auto& mr : result.results) {
        if (mr.objectTree) {
            if (auto* varNode = dynamic_cast<VariableDeclNode*>(mr.objectTree.get())) {
                VariableInferenceRequest req;
                req.varName = varNode->varName;
                req.expectedFilters = &mr.expectedFilters;
                req.sourceLoc = mr.objectTree->sourceLoc;
                result.inferenceRequests.push_back(req);
            }
        }
    }

    return result;
}

void ParsePhase::addCustomTree(std::unique_ptr<Tree> tree) {
    _customTrees.push_back(std::move(tree));
}

} // namespace es
