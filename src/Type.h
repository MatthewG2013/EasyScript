#pragma once

#include "Core.h"
#include "Filter.h"

#include <string>
#include <vector>
#include <unordered_map>
#include <atomic>
#include <memory>

namespace es {

// 前向声明
class Type;

// ==================== Visibility ====================

enum class Visibility : uint8_t {
    Public,
    Private,
    Protected
};

// ==================== MemberKind ====================

enum class MemberKind : uint8_t {
    Field,
    Method,
    Property,
    StaticField
};

// ==================== MemberInfo ====================

struct MemberInfo {
    std::string name;
    Type* type = nullptr;
    MemberKind kind = MemberKind::Field;
    Visibility visibility = Visibility::Public;
    bool isStatic = false;
    bool isAbstract = false;
    bool isOverride = false;
    bool hasDefaultValue = false;

    // 方法参数类型
    std::vector<Type*> paramTypes;

    bool signatureMatches(const std::vector<Type*>& params) const {
        return paramTypes == params;
    }
};

// ==================== Type — 类型对象 ====================

class Type {
public:
    enum class Kind : uint8_t {
        Int,        // 32位有符号整数
        Long,       // 64位有符号整数
        UInt,       // 32位无符号整数
        Float,      // 32位浮点
        Double,     // 64位浮点
        Bool,       // 布尔
        Char,       // Unicode 码点
        String,     // UTF-8 字符串
        Void,       // 无类型
        Null,       // 空类型
        Array,      // 数组
        Enum,       // 枚举
        Function,   // 函数
        Class,      // 类
        Interface,  // 接口
        TypeVar,    // 类型变量（推断用占位符）
        UnsureType, // 未求解的类型变量
        Generic,    // 泛型参数 T
        Language    // Language 对象
    };

    Type(Kind k, std::string name, size_t size = 0)
        : _kind(k), _name(std::move(name)), _size(size),
          _id(generateTypeID()), _parent(nullptr) {}

    // --- 属性访问 ---

    Kind kind() const { return _kind; }
    const std::string& name() const { return _name; }
    size_t size() const { return _size; }
    TypeID id() const { return _id; }

    void setName(const std::string& name) { _name = name; }
    void setSize(size_t s) { _size = s; }

    // --- 继承链 ---

    void setParent(Type* parent) { _parent = parent; }
    Type* parent() const { return _parent; }

    bool isSubclassOf(const Type* base) const {
        for (auto* p = this; p; p = p->_parent) {
            if (p == base) return true;
        }
        return false;
    }

    // --- 接口 ---

    void addInterface(Type* iface) { _interfaces.push_back(iface); }
    const auto& interfaces() const { return _interfaces; }

    bool implementsInterface(const Type* iface) const {
        for (auto* i : _interfaces) {
            if (i == iface || i->isSubclassOf(iface)) return true;
        }
        return false;
    }

    // --- 成员 ---

    void addMember(const std::string& name, const MemberInfo& info) {
        _members[name] = info;
    }

    bool hasMember(const std::string& name) const {
        return _members.contains(name);
    }

    const MemberInfo* getMember(const std::string& name) const {
        auto it = _members.find(name);
        return it != _members.end() ? &it->second : nullptr;
    }

    MemberInfo* getMember(const std::string& name) {
        auto it = _members.find(name);
        return it != _members.end() ? &it->second : nullptr;
    }

    const auto& members() const { return _members; }
    auto& members() { return _members; }

    // --- 泛型 ---

    void addTypeParam(Type* param) { _typeParams.push_back(param); }
    const auto& typeParams() const { return _typeParams; }

    void setBoundArgs(std::vector<Type*> args) { _boundArgs = std::move(args); }
    const auto& boundArgs() const { return _boundArgs; }

    void setConstraint(std::unique_ptr<Filter> f) { _constraint = std::move(f); }
    Filter* constraint() const { return _constraint.get(); }

    // --- 抽象 ---

    bool isAbstract() const { return _isAbstract; }
    void setAbstract(bool a) { _isAbstract = a; }

    // --- 方便的类型判断 ---

    bool isNumeric() const {
        return _kind == Kind::Int || _kind == Kind::Long ||
               _kind == Kind::UInt || _kind == Kind::Float ||
               _kind == Kind::Double;
    }

    bool isIntegral() const {
        return _kind == Kind::Int || _kind == Kind::Long || _kind == Kind::UInt;
    }

    bool isPrimitive() const {
        return _kind <= Kind::Null;
    }

private:
    Kind _kind;
    std::string _name;
    size_t _size;
    TypeID _id;
    Type* _parent;                          // 父类
    std::vector<Type*> _interfaces;         // 实现的接口
    std::unordered_map<std::string, MemberInfo> _members;  // 成员表
    std::vector<Type*> _typeParams;         // 泛型参数
    std::vector<Type*> _boundArgs;          // 绑定的泛型实参
    bool _isAbstract = false;                // 抽象类标记
    std::unique_ptr<Filter> _constraint;    // 泛型参数的约束（仅 Generic 类型使用）

    static TypeID generateTypeID() {
        static std::atomic<TypeID> next{1};
        return next.fetch_add(1, std::memory_order_relaxed);
    }
};

// ==================== 泛型实例化 ====================

class SymbolTable;

// 根据泛型类型 + 实参列表，生成绑定后的具体类型。缓存于 SymbolTable。
Type* instantiateGenericType(Type* generic,
                             const std::vector<Type*>& args,
                             SymbolTable& sym);

// ==================== 隐式转换判断 ====================

inline bool canImplicitConvert(Type* from, Type* to) {
    if (from == to) return true;

    // 数值提升链：int → long → float → double
    if (from->kind() == Type::Kind::Int && to->kind() == Type::Kind::Long) return true;
    if (from->kind() == Type::Kind::Int && to->kind() == Type::Kind::Float) return true;
    if (from->kind() == Type::Kind::Int && to->kind() == Type::Kind::Double) return true;
    if (from->kind() == Type::Kind::Long && to->kind() == Type::Kind::Float) return true;
    if (from->kind() == Type::Kind::Long && to->kind() == Type::Kind::Double) return true;
    if (from->kind() == Type::Kind::Float && to->kind() == Type::Kind::Double) return true;

    // UInt → Long / Float / Double
    if (from->kind() == Type::Kind::UInt && to->kind() == Type::Kind::Long) return true;
    if (from->kind() == Type::Kind::UInt && to->kind() == Type::Kind::Float) return true;
    if (from->kind() == Type::Kind::UInt && to->kind() == Type::Kind::Double) return true;

    // 子类 → 父类
    if (from->isSubclassOf(to)) return true;

    return false;
}

} // namespace es
