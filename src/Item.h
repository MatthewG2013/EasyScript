#pragma once

#include "Core.h"

#include <string>
#include <utility>
#include <vector>

namespace es {

// ==================== ItemParsingData ====================
// Item 内部暂存解析状态

struct ItemParsingData {
    ItemParsingData() = default;
    virtual ~ItemParsingData() = default;

    // 返回此解析数据的 master 名称
    virtual std::string masterName() const = 0;
};

// ==================== Item — 语法匹配基本单元 ====================
//
// 解析即匹配。Item 只有一个对外接口：match()。
// 传入源码字符串，返回 (剩余字符串, 匹配结果)。

class Item {
public:
    explicit Item(std::string name) : _name(std::move(name)) {}
    virtual ~Item() = default;

    // 核心方法：从字符串匹配
    // 返回 (剩余字符串, 匹配结果)
    // 匹配失败时返回 (原始字符串, MatchResult::fail())
    virtual std::pair<std::string, MatchResult> match(
        const std::string& source) = 0;

    const std::string& name() const { return _name; }

    // 在此环境是否启用？挂载到不适用的节点上时返回 false
    virtual bool enableIn(const Item& /*context*/) const {
        return true;
    }

protected:
    std::string _name;
};

// ==================== 工具函数 ====================
// 供 Item 子类使用的字符串操作

namespace item_util {

// 跳过空白字符
inline std::string skipWhitespace(const std::string& s) {
    size_t i = 0;
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r')) {
        ++i;
    }
    return s.substr(i);
}

// 提取标识符（字母/下划线开头，字母数字下划线，支持 :: 限定名）
inline std::pair<std::string, std::string> extractIdentifier(const std::string& s) {
    if (s.empty() || !(std::isalpha(static_cast<unsigned char>(s[0])) || s[0] == '_')) {
        return {"", s};
    }
    size_t i = 1;
    while (i < s.size() && (std::isalnum(static_cast<unsigned char>(s[i])) || s[i] == '_')) {
        ++i;
    }
    // 处理 :: 段: foo::Bar::baz
    while (i + 1 < s.size() && s[i] == ':' && s[i + 1] == ':') {
        i += 2;
        if (i >= s.size() || !(std::isalpha(static_cast<unsigned char>(s[i])) || s[i] == '_')) {
            i -= 2; // :: 后不是标识符，回退
            break;
        }
        ++i;
        while (i < s.size() && (std::isalnum(static_cast<unsigned char>(s[i])) || s[i] == '_')) {
            ++i;
        }
    }
    return {s.substr(0, i), s.substr(i)};
}

// 检查字符串是否以 prefix 开头
inline bool startsWith(const std::string& s, const std::string& prefix) {
    return s.size() >= prefix.size() && s.compare(0, prefix.size(), prefix) == 0;
}

// 提取数字字面量
inline std::pair<std::string, std::string> extractNumber(const std::string& s) {
    if (s.empty() || !std::isdigit(static_cast<unsigned char>(s[0]))) {
        return {"", s};
    }
    size_t i = 1;
    bool hasDot = false;
    while (i < s.size()) {
        char c = s[i];
        if (c == '.' && !hasDot) {
            hasDot = true;
            ++i;
        } else if (std::isdigit(static_cast<unsigned char>(c))) {
            ++i;
        } else {
            break;
        }
    }
    return {s.substr(0, i), s.substr(i)};
}

// 提取字符串字面量（双引号）
inline std::pair<std::string, std::string> extractStringLiteral(const std::string& s) {
    if (s.empty() || s[0] != '"') {
        return {"", s};
    }
    size_t i = 1;
    while (i < s.size()) {
        if (s[i] == '\\') {
            i += 2; // 跳过转义字符
        } else if (s[i] == '"') {
            ++i;
            break;
        } else {
            ++i;
        }
    }
    return {s.substr(0, i), s.substr(i)};
}

// 检查字符串字面量是否包含插值表达式 ${...}
inline bool hasInterpolation(const std::string& s) {
    if (s.size() < 4) return false;
    // s looks like "..." with quotes
    std::string inner = s.substr(1, s.size() - 2);
    for (size_t i = 0; i + 1 < inner.size(); ++i) {
        if (inner[i] == '$' && inner[i + 1] == '{') return true;
    }
    return false;
}

// 将插值字符串拆分为段：[{text, isLiteral}, ...]
// "Hello, ${name}!" → [{"Hello, ", true}, {"name", false}, {"!", true}]
struct InterpSegment {
    std::string text;
    bool isLiteral; // true=字符串字面量, false=表达式
};
inline std::vector<InterpSegment> expandInterpolation(const std::string& s) {
    std::vector<InterpSegment> result;
    if (s.size() < 3 || s[0] != '"') return result;
    std::string inner = s.substr(1, s.size() - 2); // 去掉外引号
    size_t i = 0;
    std::string current;
    while (i < inner.size()) {
        if (inner[i] == '$' && i + 1 < inner.size() && inner[i + 1] == '{') {
            if (!current.empty()) {
                result.push_back({current, true});
                current.clear();
            }
            i += 2; // 跳过 ${
            int braceDepth = 1;
            std::string expr;
            while (i < inner.size() && braceDepth > 0) {
                if (inner[i] == '{') braceDepth++;
                else if (inner[i] == '}') braceDepth--;
                if (braceDepth > 0) expr += inner[i];
                i++;
            }
            result.push_back({expr, false});
        } else {
            current += inner[i];
            i++;
        }
    }
    if (!current.empty()) {
        result.push_back({current, true});
    }
    return result;
}

// 匹配指定字符串（可选空白跳过）
inline std::pair<bool, std::string> matchToken(const std::string& s, const std::string& token) {
    auto rest = skipWhitespace(s);
    if (startsWith(rest, token)) {
        return {true, rest.substr(token.size())};
    }
    return {false, s};
}

} // namespace item_util

} // namespace es
