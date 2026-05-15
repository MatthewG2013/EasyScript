#pragma once

#include "Core.h"
#include "Language.h"
#include "PrepareCommand.h"
#include "SymbolTable.h"

namespace es {

// ==================== PreparePhase — 阶段 1：原型提取 ====================
//
// 职责：
//   1. 用 PrepareCommand Tree 解析全量源码
//   2. 提取类型名、继承链、接口、抽象契约
//   3. 将所有类型原型注册到全局符号表
//   4. 执行静态契约检查

class PreparePhase {
public:
    struct Result {
        ErrorCollector errors;
        size_t typesRegistered = 0;
        bool success() const { return !errors.hasErrors(); }
    };

    Result execute(const std::string& mergedSource, SymbolTable& sym);

private:
    // 静态契约检查
    void checkAbstractContracts(const std::vector<MatchResult*>& results,
                                ErrorCollector& errors);
};

} // namespace es
