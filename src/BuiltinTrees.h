#pragma once

#include "Language.h"
#include "Item.h"
#include "Tree.h"
#include "Filter.h"
#include "IRCommand.h"

namespace es {

// ==================== AST Nodes ====================

class VariableDeclNode : public ASTNode {
public:
    VariableDeclNode() : ASTNode(Kind::VariableDecl) {}

    std::string varName;
    std::string typeName;  // 显式声明的类型名（空 = auto）
    bool isConst = false;
    bool isReadonly = false;

    const std::string& name() const { return varName; }
    std::string nodeName() const override { return "VariableDecl(" + varName + ")"; }
};

class FunctionDeclNode : public ASTNode {
public:
    FunctionDeclNode() : ASTNode(Kind::FunctionDecl) {}

    std::string funcName;
    Type* returnType = nullptr;

    std::string nodeName() const override { return "FunctionDecl(" + funcName + ")"; }
};

class CallExprNode : public ASTNode {
public:
    CallExprNode() : ASTNode(Kind::Call) {}

    std::string funcName;
    std::vector<std::string> argNames;

    std::string nodeName() const override { return "Call(" + funcName + ")"; }
};

class BlockNode : public ASTNode {
public:
    BlockNode() : ASTNode(Kind::Block) {}

    std::vector<std::unique_ptr<ASTNode>> statements;

    std::string nodeName() const override { return "Block"; }
};

class BinaryOpNode : public ASTNode {
public:
    BinaryOpNode() : ASTNode(Kind::BinaryOp) {}

    std::string op;
    std::string leftName;
    std::string rightName;

    std::string nodeName() const override { return "BinaryOp(" + op + ")"; }
};

class LiteralNode : public ASTNode {
public:
    LiteralNode() : ASTNode(Kind::Literal) {}

    std::string value;
    Type* literalType = nullptr; // 字面量类型已知

    std::string nodeName() const override { return "Literal(" + value + ")"; }
};

class ReturnNode : public ASTNode {
public:
    ReturnNode() : ASTNode(Kind::Return) {}

    std::string valueName; // 返回值引用的变量名

    std::string nodeName() const override { return "Return"; }
};

// ==================== BuiltinTrees — 内置语法树工厂 ====================
//
// 提供编译器内置的所有语法 Tree 和 Item。

class BuiltinTrees {
public:
    // 注册所有内置 Tree 到 Language
    static void registerAll(Language& lang);

    // 注释树
    static std::unique_ptr<Tree> createCommentTree();
    static std::unique_ptr<Tree> createVariableDeclTree();
    static std::unique_ptr<Tree> createExpressionTree();
    static std::unique_ptr<Tree> createSingleStatementTree();
    static std::unique_ptr<Tree> createMultiStatementTree();
    static std::unique_ptr<Tree> createTopLevelTree();
};

// ==================== 内置 Item 子类声明 ====================

class CommentItem : public Item {
public:
    CommentItem() : Item("Comment") {}
    std::pair<std::string, MatchResult> match(const std::string& source) override;
};

class VariableDeclItem : public Item {
public:
    VariableDeclItem() : Item("VariableDecl") {}
    std::pair<std::string, MatchResult> match(const std::string& source) override;
};

class FunctionDeclItem : public Item {
public:
    FunctionDeclItem() : Item("FunctionDecl") {}
    std::pair<std::string, MatchResult> match(const std::string& source) override;
};

class ClassDeclItem : public Item {
public:
    ClassDeclItem() : Item("ClassDecl") {}
    std::pair<std::string, MatchResult> match(const std::string& source) override;
};

class CallExprItem : public Item {
public:
    CallExprItem() : Item("CallExpr") {}
    std::pair<std::string, MatchResult> match(const std::string& source) override;
};

class ExpressionItem : public Item {
public:
    ExpressionItem() : Item("Expression") {}
    std::pair<std::string, MatchResult> match(const std::string& source) override;
};

class MultiStatementItem : public Item {
public:
    MultiStatementItem() : Item("MultiStatement") {}
    std::pair<std::string, MatchResult> match(const std::string& source) override;
};

class SingleStatementItem : public Item {
public:
    SingleStatementItem() : Item("SingleStatement") {}
    std::pair<std::string, MatchResult> match(const std::string& source) override;
};

class TopLevelItem : public Item {
public:
    TopLevelItem() : Item("TopLevel") {}
    std::pair<std::string, MatchResult> match(const std::string& source) override;
};

class GrammarDeclItem : public Item {
public:
    GrammarDeclItem() : Item("GrammarDecl") {}
    std::pair<std::string, MatchResult> match(const std::string& source) override;
};

class ExternDeclItem : public Item {
public:
    ExternDeclItem() : Item("ExternDecl") {}
    std::pair<std::string, MatchResult> match(const std::string& source) override;
};

class BlockItem : public Item {
public:
    BlockItem() : Item("Block") {}
    std::pair<std::string, MatchResult> match(const std::string& source) override;
};

} // namespace es
