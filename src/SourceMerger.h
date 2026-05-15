#pragma once

#include "Core.h"

#include <string>
#include <string_view>
#include <vector>
#include <unordered_set>
#include <filesystem>

namespace es {

// ==================== SourceMerger — 阶段 0：依赖合并 ====================
//
// 收集所有 import → 递归嵌入 → 产出全量源码 + SourceMap
// 所有依赖源文件嵌入为一个编译单元，消除循环依赖和外部符号问题。

class SourceMerger {
public:
    struct MergeResult {
        std::string mergedSource; // 全量合并后的源码
        SourceMap sourceMap;      // 偏移 → 源文件映射
        std::vector<std::string> importedFiles; // 所有已嵌入的文件列表

        bool success() const { return !mergedSource.empty(); }
    };

    // 合并源文件（从入口文件开始）
    MergeResult merge(const std::filesystem::path& entryFile);

private:
    // 递归嵌入
    void embed(const std::filesystem::path& filePath,
               MergeResult& result,
               std::unordered_set<std::string>& visited);

    // 解析 import 语句，返回依赖文件路径列表
    std::vector<std::filesystem::path> parseImports(
        const std::string& source,
        const std::filesystem::path& currentDir);

    // 解析 import 路径
    std::filesystem::path resolveImportPath(
        const std::string& importExpr,
        const std::filesystem::path& currentDir);

    // 当前处理的根目录
    std::filesystem::path _rootDir;
};

} // namespace es
