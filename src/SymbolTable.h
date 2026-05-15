#pragma once

#include "GrammarMatcher.h"
#include "Handler.h"
#include "Language.h"
#include "Type.h"

#include <functional>
#include <string>
#include <vector>

#include <string>
#include <unordered_map>
#include <vector>
#include <stack>
#include <memory>

namespace es {

// ==================== FunctionSignature — 函数签名 ====================

struct FunctionSignature {
    std::string name;
    Type* returnType = nullptr;
    std::vector<std::pair<std::string, Type*>> params;  // (paramName, type)
    std::vector<Type*> typeParams;  // 泛型参数
};

// ==================== SymbolTable — 层级符号表 ====================
//
// 支持命名空间层级。instance() 返回当前活跃的符号表作用域。
// 进入命名空间时 push/pop 作用域栈，类型查找沿 _parent 链向上搜索。

class SymbolTable {
public:
    // --- 作用域管理 ---

    static SymbolTable& instance() { return *_current; }

    static void pushScope(SymbolTable* scope) {
        _scopeStack.push(scope);
        _current = scope;
    }

    static void popScope() {
        if (!_scopeStack.empty()) _scopeStack.pop();
        _current = _scopeStack.empty() ? &_root : _scopeStack.top();
    }

    // 进入命名空间作用域（创建子作用域或复用已有）
    SymbolTable* enterNamespace(const std::string& name);

    // 获取当前作用域的名字（用于调试）
    const std::string& scopeName() const { return _name; }

    SymbolTable* parent() const { return _parent; }

    // --- 类型操作 ---

    void registerType(const std::string& name, Type* type) {
        _types[name] = type;
    }

    // 接管 Type 所有权（用于用户自定义类型）
    Type* registerOwnedType(const std::string& name, std::unique_ptr<Type> type) {
        auto* ptr = type.get();
        _types[name] = ptr;
        _ownedTypes.push_back(std::move(type));
        return ptr;
    }

    // 类型查找：先查当前作用域，再沿 _parent 链向上
    // 支持 :: 限定名，如 "foo::Bar"、"std::io::print"
    Type* lookupType(const std::string& name) const;

    bool hasType(const std::string& name) const {
        return lookupType(name) != nullptr;
    }

    void unregisterType(const std::string& name) {
        _types.erase(name);
    }

    const auto& types() const { return _types; }
    const auto& children() const { return _children; }

    // --- 函数签名 ---

    void registerFunction(const FunctionSignature& sig) {
        _functions.push_back(sig);
    }

    const auto& functions() const { return _functions; }

    // --- Handler 注册（用户扩展） ---

    void registerHandler(const std::string& name, std::unique_ptr<Handler> h) {
        _userHandlers[name] = std::move(h);
    }
    Handler* lookupHandler(const std::string& name) {
        auto it = _userHandlers.find(name);
        return it != _userHandlers.end() ? it->second.get() : nullptr;
    }
    const auto& userHandlers() const { return _userHandlers; }

    // --- Language 注册 ---

    void registerLanguage(const std::string& name, std::unique_ptr<Language> lang) {
        _languages[name] = std::move(lang);
    }
    Language* lookupLanguage(const std::string& name) {
        auto it = _languages.find(name);
        return it != _languages.end() ? it->second.get() : nullptr;
    }
    const auto& languages() const { return _languages; }

    void registerTree(const std::string& name, std::unique_ptr<Tree> tree) {
        _trees[name] = std::move(tree);
    }
    Tree* lookupTree(const std::string& name) {
        auto it = _trees.find(name);
        return it != _trees.end() ? it->second.get() : nullptr;
    }

    // --- 类型桥接 ---

    // bridge "srcLang::srcType" → "dstLang::dstType"
    void addTypeBridge(const std::string& srcLang, const std::string& srcType,
                       const std::string& dstLang, const std::string& dstType) {
        _typeBridges[srcLang + "::" + srcType] = {dstLang, dstType};
    }
    struct BridgeTarget { std::string lang, type; };
    const BridgeTarget* lookupTypeBridge(const std::string& srcLang,
                                         const std::string& srcType) const {
        auto it = _typeBridges.find(srcLang + "::" + srcType);
        return it != _typeBridges.end() ? &it->second : nullptr;
    }

    // --- Comptime 函数注册 ---

    using ComptimeFn = std::function<bool(const std::vector<std::string>&)>;

    void registerComptime(const std::string& name, ComptimeFn fn) {
        _comptimeRegistry[std::move(name)] = std::move(fn);
    }
    ComptimeFn* lookupComptime(const std::string& name) {
        auto it = _comptimeRegistry.find(name);
        return it != _comptimeRegistry.end() ? &it->second : nullptr;
    }

    // --- 所有类型的列表（用于类型推断候选池）---

    std::vector<Type*> allTypes() const {
        std::vector<Type*> result;
        result.reserve(_types.size());
        for (const auto& [name, type] : _types) {
            result.push_back(type);
        }
        return result;
    }

    // --- 获取内置基础类型（始终注册在根作用域）---

    Type* intType()    { return getOrCreatePrimitive("int",    Type::Kind::Int,    4); }
    Type* longType()   { return getOrCreatePrimitive("long",   Type::Kind::Long,   8); }
    Type* uintType()   { return getOrCreatePrimitive("uint",   Type::Kind::UInt,   4); }
    Type* floatType()  { return getOrCreatePrimitive("float",  Type::Kind::Float,  4); }
    Type* doubleType() { return getOrCreatePrimitive("double", Type::Kind::Double, 8); }
    Type* boolType()   { return getOrCreatePrimitive("bool",   Type::Kind::Bool,   1); }
    Type* charType()   { return getOrCreatePrimitive("char",   Type::Kind::Char,   4); }
    Type* stringType() { return getOrCreatePrimitive("str",    Type::Kind::String, 16); }
    Type* voidType()   { return getOrCreatePrimitive("void",   Type::Kind::Void,   0); }
    Type* nullType()   { return getOrCreatePrimitive("null",   Type::Kind::Null,   0); }
    Type* languageType() { return getOrCreatePrimitive("Language", Type::Kind::Language, 8); }

    // --- 清空（测试用）---

    void clear() {
        _types.clear();
        _primitiveStorage.clear();
        _ownedTypes.clear();
        _functions.clear();
        _userHandlers.clear();
        _comptimeRegistry.clear();
        _languages.clear();
        _trees.clear();
        _typeBridges.clear();
        _children.clear();
    }

    static void resetAll() {
        _root.clear();
        while (!_scopeStack.empty()) _scopeStack.pop();
        _current = &_root;
    }

private:
    SymbolTable() = default;
    SymbolTable(const std::string& name, SymbolTable* parent)
        : _name(name), _parent(parent) {}

    Type* getOrCreatePrimitive(const std::string& name, Type::Kind kind, size_t size) {
        // 查找时沿当前作用域链向上（能命中已注册在根的原语）
        auto* existing = lookupType(name);
        if (existing) return existing;

        // 始终在根作用域创建
        auto t = std::make_unique<Type>(kind, name, size);
        auto* ptr = t.get();
        _root._primitiveStorage.push_back(std::move(t));
        _root._types[name] = ptr;
        return ptr;
    }

    std::string _name;
    SymbolTable* _parent = nullptr;
    std::unordered_map<std::string, Type*> _types;
    std::vector<std::unique_ptr<Type>> _primitiveStorage;
    std::vector<std::unique_ptr<Type>> _ownedTypes;
    std::vector<FunctionSignature> _functions;
    std::unordered_map<std::string, std::unique_ptr<Handler>> _userHandlers;
    std::unordered_map<std::string, ComptimeFn> _comptimeRegistry;
    std::unordered_map<std::string, std::unique_ptr<Language>> _languages;
    std::unordered_map<std::string, std::unique_ptr<Tree>> _trees;
    std::unordered_map<std::string, BridgeTarget> _typeBridges;

    // 子命名空间作用域
    std::unordered_map<std::string, std::unique_ptr<SymbolTable>> _children;

    // 全局状态
    static SymbolTable _root;
    static SymbolTable* _current;
    static std::stack<SymbolTable*> _scopeStack;
};

} // namespace es
