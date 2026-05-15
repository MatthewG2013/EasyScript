#include "SymbolTable.h"

namespace es {

// 静态成员
SymbolTable SymbolTable::_root;
SymbolTable* SymbolTable::_current = &SymbolTable::_root;
std::stack<SymbolTable*> SymbolTable::_scopeStack;

Type* SymbolTable::lookupType(const std::string& name) const {
    // 处理 :: 限定名
    auto pos = name.find("::");
    if (pos != std::string::npos) {
        auto nsName = name.substr(0, pos);
        auto rest = name.substr(pos + 2);

        // 在当前作用域链中找命名空间
        for (auto* scope = this; scope; scope = scope->_parent) {
            auto it = scope->_children.find(nsName);
            if (it != scope->_children.end()) {
                return it->second->lookupType(rest);
            }
        }
        return nullptr;
    }

    // 直接查找（沿 _parent 链向上）
    for (auto* scope = this; scope; scope = scope->_parent) {
        auto it = scope->_types.find(name);
        if (it != scope->_types.end()) return it->second;
    }
    return nullptr;
}

SymbolTable* SymbolTable::enterNamespace(const std::string& name) {
    // 检查是否已有子作用域
    auto it = _children.find(name);
    if (it != _children.end()) {
        pushScope(it->second.get());
        return it->second.get();
    }

    auto child = std::unique_ptr<SymbolTable>(new SymbolTable(name, this));
    auto* ptr = child.get();
    _children[name] = std::move(child);
    pushScope(ptr);
    return ptr;
}

} // namespace es
