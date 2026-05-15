#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>
#include <unordered_map>
#include <memory>
#include <atomic>
#include <utility>

namespace es {
class Handler;
}

namespace es {

// ==================== 基础类型别名 ====================

using SourceString = std::string;
using TypeID = uint64_t;
using FilterID = uint64_t;

// ==================== 源码位置 ====================

struct SourceLocation {
    std::string filePath;
    size_t line = 0;
    size_t column = 0;
    size_t offset = 0; // 在全量源码中的绝对偏移

    std::string toString() const {
        return filePath + ":" + std::to_string(line) + ":" + std::to_string(column);
    }
};

// ==================== AST 节点基类 ====================

class ASTNode {
public:
    enum class Kind : uint8_t {
        Unknown,
        VariableDecl,
        FunctionDecl,
        ClassDecl,
        InterfaceDecl,
        Expression,
        Statement,
        Block,
        Literal,
        Identifier,
        BinaryOp,
        UnaryOp,
        Call,
        Return,
        IfElse,
        WhileLoop,
        ForLoop,
        Switch,
        Case,
        Unless,
        Package,
        Import,
        Grammar,
        ExternDecl,
        Export,
        TypeBridge,
        TypeAnnotation,
    };

    explicit ASTNode(Kind k) : kind(k) {}
    virtual ~ASTNode() = default;

    Kind kind;
    SourceLocation sourceLoc;

    virtual std::string nodeName() const { return "ASTNode"; }
};

// ==================== 前向声明（供 MatchResult 使用）====================

class Filter;
class IRCommand;

// ==================== MatchResult ====================

struct MatchResult {
    enum class State : uint8_t {
        FAIL = 0,
        SUCCESS = 1
    };

    State state = State::FAIL;

    // 对象树：本次匹配产出的结构化数据
    std::unique_ptr<ASTNode> objectTree;

    // 类型特征集合：这段代码涉及的类型描述符
    std::vector<std::unique_ptr<Filter>> expectedFilters;

    // IR 指令集：不关心操作数具体类型，只记录"谁被操作"
    std::vector<std::unique_ptr<IRCommand>> irSet;

    // 表达式结果操作数名称（extractResultOp 的可靠替代）
    std::string valueOperandName;

    // Handler 树：迁移后逐步替代 irSet
    std::vector<std::unique_ptr<Handler>> handlerTree;

    // 工厂方法
    static MatchResult fail() {
        return MatchResult{};
    }

    static MatchResult success(
        std::unique_ptr<ASTNode> tree,
        std::vector<std::unique_ptr<Filter>> filters,
        std::vector<std::unique_ptr<IRCommand>> ir
    );

    MatchResult();
    ~MatchResult();
    MatchResult(MatchResult&&) noexcept;
    MatchResult& operator=(MatchResult&&) noexcept;
};

// ==================== 错误收集器 ====================

class ErrorCollector {
public:
    struct Error {
        std::string message;
        SourceLocation location;
        std::string suggestion;
    };

    void add(const std::string& msg, const SourceLocation& loc,
             const std::string& suggestion = "") {
        _errors.push_back({msg, loc, suggestion});
    }

    bool hasErrors() const { return !_errors.empty(); }
    const std::vector<Error>& errors() const { return _errors; }
    size_t count() const { return _errors.size(); }

    void printAll() const;

    void clear() { _errors.clear(); }

private:
    std::vector<Error> _errors;
};

// ==================== SourceMap ====================

class SourceMap {
public:
    struct Range {
        size_t startOffset;
        size_t endOffset;
        std::string sourceFile;
        size_t lineOffset; // 此文件在合并后源码中的起始行
    };

    void addRange(size_t start, size_t end, const std::string& file, size_t line) {
        _ranges.push_back({start, end, file, line});
    }

    SourceLocation resolve(size_t offset) const;

    const std::vector<Range>& ranges() const { return _ranges; }

    void clear() { _ranges.clear(); }

private:
    std::vector<Range> _ranges;
};

} // namespace es
