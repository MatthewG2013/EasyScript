#pragma once

#include "SymbolTable.h"

#include <filesystem>
#include <string>
#include <vector>
#include <utility>

namespace es {

// ==================== ModuleFile — .ezm 模块文件 ====================
//
// 格式：EasyScript 声明子集（类、接口、函数签名、命名空间，无方法体）。
// 生成：从 SymbolTable 遍历所有类型，输出声明文本。
// 加载：当作普通 .ez 源码，通过 Prepare 阶段注册类型。

class ModuleWriter {
public:
    // 生成模块内容（返回 EasyScript 声明文本）
    static std::string generate(const SymbolTable& root);

    // 生成并写入 .ezm 文件
    static bool write(const SymbolTable& root,
                      const std::filesystem::path& outputPath);

private:
    static void writeScope(std::ostream& out, const SymbolTable& scope,
                           const std::string& indent = "");
    static void writeType(std::ostream& out, const Type* type,
                          const std::string& indent);
};

// 已加载模块的追踪
class ModuleRegistry {
public:
    // 检查模块是否已加载（避免循环依赖重复加载）
    static bool isLoaded(const std::string& moduleName);
    static void markLoaded(const std::string& moduleName);
    static void clear();

private:
    static std::vector<std::string> _loaded;
};

} // namespace es
