#include "PreparePhase.h"
#include "Tree.h"
#include "Filter.h"
#include "IRCommand.h"

#include <string>
#include <vector>

namespace es {

PreparePhase::Result PreparePhase::execute(
    const std::string& mergedSource, SymbolTable& sym) {
    Result result;

    // 创建 Prepare 语言环境（只挂 PrepareCommand Tree）
    Language lang("EasyScript-Prepare");
    lang.addTree(PrepareCommand::create());

    // 循环解析
    std::string remaining = mergedSource;
    size_t passCount = 0;

    while (!remaining.empty() && passCount < 10000) { // 安全上限
        auto prevSize = remaining.size();

        auto [rest, matchResult] = lang.parseNext(remaining);

        if (matchResult.state == MatchResult::State::FAIL) {
            // 跳过无法识别的字符，尝试恢复
            size_t skipLen = 1;
            remaining = remaining.substr(skipLen);

            if (prevSize == remaining.size()) break; // 无法前进
            continue;
        }

        remaining = rest;
        ++passCount;

        if (matchResult.objectTree) {
            // 静态契约检查
            checkAbstractContracts({&matchResult}, result.errors);
            ++result.typesRegistered;
        }
    }

    return result;
}

void PreparePhase::checkAbstractContracts(
    const std::vector<MatchResult*>& results,
    ErrorCollector& errors) {
    auto& sym = SymbolTable::instance();

    for (auto* result : results) {
        if (!result || result->state != MatchResult::State::SUCCESS) continue;
        if (!result->objectTree) continue;

        // 只有具体类（非 abstract）才需要覆写所有抽象方法
        if (auto* classNode = dynamic_cast<PrepareClassNode*>(result->objectTree.get())) {
            auto* classType = sym.lookupType(classNode->className);
            if (!classType || classNode->isAbstract) continue;

            // 收集父类链上所有抽象成员
            std::unordered_map<std::string, const MemberInfo*> allAbstractMethods;
            for (auto* ancestor = classType->parent(); ancestor;
                 ancestor = ancestor->parent()) {
                for (const auto& [name, info] : ancestor->members()) {
                    if (info.isAbstract && !allAbstractMethods.contains(name)) {
                        allAbstractMethods[name] = &info;
                    }
                }
            }

            // 也检查接口
            for (auto* iface : classType->interfaces()) {
                for (const auto& [name, info] : iface->members()) {
                    if (!allAbstractMethods.contains(name)) {
                        allAbstractMethods[name] = &info;
                    }
                }
            }

            // 检查每个抽象方法是否被覆写
            for (const auto& [name, info] : allAbstractMethods) {
                if (!classType->hasMember(name)) {
                    errors.add(
                        "具体类 '" + classNode->className + "' 未覆写抽象成员 '" + name + "'",
                        classNode->sourceLoc,
                        "添加 override 成员或声明此类型为 abstract"
                    );
                }
            }
        }
    }
}

} // namespace es
