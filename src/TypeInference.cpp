#include "TypeInference.h"

#include <algorithm>
#include <sstream>

namespace es {

std::vector<Type*> TypeInference::getCandidatePool() {
    return SymbolTable::instance().allTypes();
}

Type* TypeInference::inferVariable(
    const std::string& varName,
    const std::vector<std::unique_ptr<Filter>>& expectedFilters,
    std::vector<std::string>& warnings,
    std::vector<std::string>& errors)
{
    auto candidates = getCandidatePool();

    if (candidates.empty()) {
        errors.push_back("类型推断错误：符号表中没有任何已注册的类型（变量 '" + varName + "'）");
        return nullptr;
    }

    // 逐个 Filter 筛选
    for (const auto& filter : expectedFilters) {
        if (candidates.size() == 1) break;

        std::vector<Type*> passing;
        for (auto* c : candidates) {
            CacheKey key{c->id(), filter->id()};

            auto it = _cache.find(key);
            bool passes;
            if (it != _cache.end()) {
                passes = it->second;
            } else {
                passes = filter->check(c);
                _cache[key] = passes;
            }

            if (passes) {
                passing.push_back(c);
            }
        }
        candidates = passing;
    }

    if (candidates.empty()) {
        std::ostringstream oss;
        oss << "无法为 '" << varName << "' 找到符合的类型";
        if (!expectedFilters.empty()) {
            oss << "\n  应用的描述符: ";
            for (const auto& f : expectedFilters) {
                oss << f->name() << " ";
            }
        }
        errors.push_back(oss.str());
        return nullptr;
    }

    if (candidates.size() == 1) {
        return candidates[0];
    }

    auto* best = findMostSpecific(candidates, warnings);
    if (!best) {
        std::ostringstream oss;
        oss << "'" << varName << "' 的类型存在歧义，候选类型: ";
        for (auto* c : candidates) {
            oss << c->name() << " ";
        }
        errors.push_back(oss.str());
    }
    return best;
}

Type* TypeInference::findMostSpecific(
    const std::vector<Type*>& candidates,
    std::vector<std::string>& warnings)
{
    if (candidates.size() <= 1) return candidates.empty() ? nullptr : candidates[0];

    // 按继承链找最特化类型
    Type* best = candidates[0];
    for (size_t i = 1; i < candidates.size(); ++i) {
        Type* c = candidates[i];
        if (best->isSubclassOf(c)) {
            // best 更深，保持
        } else if (c->isSubclassOf(best)) {
            best = c;
        } else {
            // 无继承关系，按数值提升链
            auto numericRank = [](Type::Kind k) -> int {
                switch (k) {
                    case Type::Kind::Int:    return 1;
                    case Type::Kind::UInt:   return 1;
                    case Type::Kind::Long:   return 2;
                    case Type::Kind::Float:  return 3;
                    case Type::Kind::Double: return 4;
                    default:                 return 0;
                }
            };

            int rankBest = numericRank(best->kind());
            int rankC = numericRank(c->kind());
            // 选更窄（更具体）的数值类型
            if (rankC < rankBest && rankC > 0) {
                best = c;
            } else if (rankC > 0 && rankBest > 0 && rankC == rankBest) {
                // 同等级数值类型，保留 best
            } else if (rankC == 0 || rankBest == 0) {
                return nullptr; // 无法消歧
            }
        }
    }
    return best;
}

TypeInference::InferenceResult TypeInference::inferAll(
    const std::vector<VariableInferenceRequest>& requests)
{
    clearCache();
    InferenceResult out;

    for (const auto& req : requests) {
        if (!req.expectedFilters || req.expectedFilters->empty()) continue;

        auto* type = inferVariable(
            req.varName,
            *req.expectedFilters,
            out.warnings,
            out.errors);

        if (type) {
            out.typeMap[req.varName] = type;
        }
    }

    return out;
}

} // namespace es
