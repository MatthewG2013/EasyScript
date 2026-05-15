#include "SourceMerger.h"

#include <fstream>
#include <sstream>
#include <regex>
#include <algorithm>
#include <iostream>

namespace fs = std::filesystem;

namespace es {

SourceMerger::MergeResult SourceMerger::merge(const fs::path& entryFile) {
    MergeResult result;
    std::unordered_set<std::string> visited;

    _rootDir = fs::absolute(entryFile).parent_path();

    embed(entryFile, result, visited);

    return result;
}

void SourceMerger::embed(const fs::path& filePath,
                          MergeResult& result,
                          std::unordered_set<std::string>& visited) {
    auto absPath = fs::absolute(filePath).string();

    // 统一路径分隔符
    std::replace(absPath.begin(), absPath.end(), '\\', '/');

    if (visited.contains(absPath)) return;
    visited.insert(absPath);

    // 读取文件
    std::ifstream file(absPath);
    if (!file.is_open()) {
        // 文件不存在，跳过（后续由 ErrorCollector 报错）
        std::cerr << "[SourceMerger] 警告：无法打开文件 " << absPath << "\n";
        return;
    }

    std::ostringstream oss;
    oss << file.rdbuf();
    std::string source = oss.str();

    // 记录源映射范围
    size_t startOffset = result.mergedSource.size();
    result.importedFiles.push_back(absPath);

    // 先嵌入该文件的 import（递归）
    auto imports = parseImports(source, fs::absolute(filePath).parent_path());
    for (const auto& imp : imports) {
        embed(imp, result, visited);
    }

    // 再追加此文件的源码
    result.mergedSource += source;
    result.mergedSource += "\n"; // 文件间分隔

    size_t endOffset = result.mergedSource.size();
    result.sourceMap.addRange(startOffset, endOffset, absPath, 1);
}

std::vector<fs::path> SourceMerger::parseImports(
    const std::string& source,
    const fs::path& currentDir) {
    std::vector<fs::path> imports;

    // 匹配 import ... from "..." 或 import "..."
    // EasyScript 语法：
    //   import * from std.io;
    //   import std.io;
    //   import "relative/path.ez";

    std::regex importRe(R"(import\s+.*?\s*from\s*[\"']?([\w./]+)[\"']?\s*;?)");
    std::smatch match;
    std::string::const_iterator searchStart = source.begin();

    while (std::regex_search(searchStart, source.end(), match, importRe)) {
        std::string importPath = match[1].str();

        // 跳过标准库（std.xxx）—— 不需要文件合并
        if (importPath.starts_with("std.")) {
            searchStart = match.suffix().first;
            continue;
        }

        // 解析文件路径
        auto resolved = resolveImportPath(importPath, currentDir);
        if (!resolved.empty()) {
            imports.push_back(resolved);
        }

        searchStart = match.suffix().first;
    }

    // 同时匹配简单的 import "path" 语法
    std::regex simpleImportRe(R"(import\s+[\"']([^\"']+)[\"']\s*;?)");
    searchStart = source.begin();
    while (std::regex_search(searchStart, source.end(), match, simpleImportRe)) {
        std::string importPath = match[1].str();
        auto resolved = resolveImportPath(importPath, currentDir);
        if (!resolved.empty()) {
            imports.push_back(resolved);
        }
        searchStart = match.suffix().first;
    }

    // 匹配无引号的 import module_name 语法
    std::regex bareImportRe(R"(import\s+([a-zA-Z_]\w*)\s*;?)");
    searchStart = source.begin();
    while (std::regex_search(searchStart, source.end(), match, bareImportRe)) {
        std::string importPath = match[1].str();
        if (!importPath.starts_with("std.")) {
            auto resolved = resolveImportPath(importPath, currentDir);
            if (!resolved.empty()) {
                imports.push_back(resolved);
            }
        }
        searchStart = match.suffix().first;
    }

    return imports;
}

fs::path SourceMerger::resolveImportPath(
    const std::string& importExpr,
    const fs::path& currentDir) {
    fs::path p(importExpr);

    // 相对路径 → 以当前文件目录为基础
    if (p.is_relative()) {
        p = currentDir / p;
    }

    // 确保 .ez 或 .ezm 扩展名
    if (!p.has_extension()) {
        // 优先 .ezm（预编译模块），其次 .ez（源码）
        auto ezmPath = p;
        ezmPath += ".ezm";
        if (fs::exists(ezmPath)) {
            return fs::absolute(ezmPath);
        }
        p += ".ez";
    }

    return fs::absolute(p);
}

} // namespace es
