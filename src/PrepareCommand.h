#pragma once

#include "Tree.h"
#include "Type.h"
#include "SymbolTable.h"

namespace es {

// ==================== PrepareCommand — 阶段 1 语法树 ====================
//
// 职责：提取类型定义原型（类名、继承、接口、抽象成员签名）。
// 不处理方法体、属性访问器、变量初始化表达式。
// 在 Prepare 阶段进行静态契约检查。

class PrepareCommand {
public:
    // 创建用于 Prepare 阶段的 Tree
    static std::unique_ptr<Tree> create();

    // 准备阶段用的类型声明 Item
    class ClassDeclItem;
    class InterfaceDeclItem;
    class FunctionDeclItem;
    class NamespaceDeclItem;
    class GrammarDeclItem;
};

// ==================== ClassDeclItem ====================

class PrepareCommand::ClassDeclItem : public Item {
public:
    ClassDeclItem() : Item("PrepareClassDecl") {}

    std::pair<std::string, MatchResult> match(
        const std::string& source) override;
};

// ==================== InterfaceDeclItem ====================

class PrepareCommand::InterfaceDeclItem : public Item {
public:
    InterfaceDeclItem() : Item("PrepareInterfaceDecl") {}

    std::pair<std::string, MatchResult> match(
        const std::string& source) override;
};

// ==================== FunctionDeclItem ====================

class PrepareCommand::FunctionDeclItem : public Item {
public:
    FunctionDeclItem() : Item("PrepareFunctionDecl") {}

    std::pair<std::string, MatchResult> match(
        const std::string& source) override;
};

// ==================== NamespaceDeclItem ====================

class PrepareCommand::NamespaceDeclItem : public Item {
public:
    NamespaceDeclItem() : Item("PrepareNamespaceDecl") {}

    std::pair<std::string, MatchResult> match(
        const std::string& source) override;
};

// ==================== PrepareASTNodes ====================

// 准备阶段：类声明节点
class PrepareClassNode : public ASTNode {
public:
    PrepareClassNode() : ASTNode(Kind::ClassDecl) {}

    std::string className;
    std::string parentName;     // 父类名（可空）
    std::vector<std::string> interfaceNames;
    bool isAbstract = false;
    std::vector<MemberInfo> abstractMembers;

    std::string nodeName() const override { return "PrepareClass"; }
};

// 准备阶段：接口声明节点
class PrepareInterfaceNode : public ASTNode {
public:
    PrepareInterfaceNode() : ASTNode(Kind::InterfaceDecl) {}

    std::string interfaceName;
    std::vector<std::string> parentInterfaces;
    std::vector<MemberInfo> requiredMethods;

    std::string nodeName() const override { return "PrepareInterface"; }
};

// 准备阶段：函数声明节点
class PrepareFunctionNode : public ASTNode {
public:
    PrepareFunctionNode() : ASTNode(Kind::FunctionDecl) {}

    std::string funcName;
    Type* returnType = nullptr;
    std::vector<std::pair<std::string, Type*>> params;
    bool isOverride = false;

    std::string nodeName() const override { return "PrepareFunction"; }
};

// 准备阶段：命名空间声明节点
class PrepareNamespaceNode : public ASTNode {
public:
    PrepareNamespaceNode() : ASTNode(Kind::Block) {}

    std::string namespaceName;

    std::string nodeName() const override { return "PrepareNamespace"; }
};

// ==================== GrammarDeclItem ====================

class PrepareCommand::GrammarDeclItem : public Item {
public:
    GrammarDeclItem() : Item("PrepareGrammarDecl") {}

    std::pair<std::string, MatchResult> match(
        const std::string& source) override;
};

// 准备阶段：Grammar 声明节点
class PrepareGrammarNode : public ASTNode {
public:
    PrepareGrammarNode() : ASTNode(Kind::Grammar) {}

    std::string grammarName;

    std::string nodeName() const override { return "PrepareGrammar"; }
};

} // namespace es
