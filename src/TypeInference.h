#pragma once

#include "Core.h"
#include "Filter.h"
#include "Type.h"
#include "SymbolTable.h"

#include <string>
#include <vector>
#include <unordered_map>

namespace es {

// ==================== TypeInference — 类型推断引擎 ====================
//
// 核心算法：
//   对每个变量的 expectedFilters，去候选类型池里挨个问"你符不符合"。
//   配合 (TypeID, FilterID) 记忆化缓存。

// 变量类型推断请求：Item 产出这个，TypeInference 处理它
struct VariableInferenceRequest {
    std::string varName;
    const std::vector<std::unique_ptr<Filter>>* expectedFilters = nullptr;
    SourceLocation sourceLoc;
};

class TypeInference {
public:
    struct InferenceResult {
        // 变量名 → 具体类型
        std::unordered_map<std::string, Type*> typeMap;

        // 推断过程中的警告（如隐式转换）
        std::vector<std::string> warnings;

        // 推断过程中的错误
        std::vector<std::string> errors;

        bool success() const { return errors.empty(); }
    };

    // 从推断请求列表中推断所有变量类型
    InferenceResult inferAll(const std::vector<VariableInferenceRequest>& requests);

    // 为单个变量推断类型
    Type* inferVariable(
        const std::string& varName,
        const std::vector<std::unique_ptr<Filter>>& expectedFilters,
        std::vector<std::string>& warnings,
        std::vector<std::string>& errors);

private:
    // (TypeID, FilterID) → bool 记忆化缓存
    struct CacheKey {
        TypeID typeId;
        FilterID filterId;

        bool operator==(const CacheKey& other) const {
            return typeId == other.typeId && filterId == other.filterId;
        }
    };

    struct CacheKeyHash {
        size_t operator()(const CacheKey& k) const {
            return static_cast<size_t>(k.typeId) ^
                   (static_cast<size_t>(k.filterId) << 32);
        }
    };

    std::unordered_map<CacheKey, bool, CacheKeyHash> _cache;

    // 从候选集中选择最特化类型（偏序消歧）
    Type* findMostSpecific(const std::vector<Type*>& candidates,
                           std::vector<std::string>& warnings);

    // 获取初始候选类型池
    std::vector<Type*> getCandidatePool();

    // 检查并清空缓存
    void clearCache() { _cache.clear(); }
};

} // namespace es
