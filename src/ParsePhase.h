#pragma once

#include "Core.h"
#include "Language.h"
#include "TypeInference.h"

namespace es {

// ==================== ParsePhase — 阶段 2：完整解析 ====================
//
// 挂载完整的 Tree 集合（内置 + 用户自定义），循环解析全量源码。
// 收集 MatchResult，产出类型推断请求。

class ParsePhase {
public:
    struct Result {
        std::vector<MatchResult> results;
        std::vector<VariableInferenceRequest> inferenceRequests;
        ErrorCollector errors;

        bool success() const { return !errors.hasErrors(); }
    };

    Result execute(const std::string& mergedSource);

    // 设置额外 Tree（用户自定义语法）
    void addCustomTree(std::unique_ptr<Tree> tree);

private:
    std::vector<std::unique_ptr<Tree>> _customTrees;
};

} // namespace es
