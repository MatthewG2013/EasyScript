#pragma once

#include "Core.h"

#include <atomic>

namespace es {

// 前向声明
class Type;

// ==================== Filter 基类 ====================
//
// Filter 是纯粹的类型描述符。不绑定持有者，不关心变量名。
// 只表达一种类型特征，拿着它去候选类型池里挨个问"你符不符合"。

class Filter {
public:
    explicit Filter(std::string name)
        : _name(std::move(name)), _id(generateFilterID()) {}
    virtual ~Filter() = default;

    // 核心方法：拿着这个 Filter 去问一个候选类型"你符不符合这个特征？"
    virtual bool check(Type* candidate) const = 0;

    const std::string& name() const { return _name; }
    FilterID id() const { return _id; }

protected:
    std::string _name;
    FilterID _id;

private:
    static FilterID generateFilterID() {
        static std::atomic<FilterID> next{1};
        return next.fetch_add(1, std::memory_order_relaxed);
    }
};

// ==================== ConvertibleTo — 可隐式转换为 T 的类型 ====================

class ConvertibleTo : public Filter {
public:
    explicit ConvertibleTo(Type* t)
        : Filter("ConvertibleTo"), _targetType(t) {}

    bool check(Type* candidate) const override;

private:
    Type* _targetType;
};

// ==================== ConvertibleFrom — 可从 T 隐式转换而来的类型 ====================

class ConvertibleFrom : public Filter {
public:
    explicit ConvertibleFrom(Type* t)
        : Filter("ConvertibleFrom"), _sourceType(t) {}

    bool check(Type* candidate) const override;

private:
    Type* _sourceType;
};

// ==================== IsSubclassOf — 是 Base 的子类 ====================

class IsSubclassOf : public Filter {
public:
    explicit IsSubclassOf(Type* base)
        : Filter("IsSubclassOf"), _baseType(base) {}

    bool check(Type* candidate) const override;

private:
    Type* _baseType;
};

// ==================== HasInterface — 实现了接口 Iface ====================

class HasInterface : public Filter {
public:
    explicit HasInterface(Type* iface)
        : Filter("HasInterface"), _iface(iface) {}

    bool check(Type* candidate) const override;

private:
    Type* _iface;
};

// ==================== HasMethod — 拥有指定方法的类型 ====================

class HasMethod : public Filter {
public:
    explicit HasMethod(std::string name, std::vector<Type*> paramTypes = {})
        : Filter("HasMethod"), _methodName(std::move(name)), _paramTypes(std::move(paramTypes)) {}

    bool check(Type* candidate) const override;

private:
    std::string _methodName;
    std::vector<Type*> _paramTypes;
};

// ==================== IsOneOf — 是指定类型之一 ====================

class IsOneOf : public Filter {
public:
    explicit IsOneOf(std::vector<Type*> types)
        : Filter("IsOneOf"), _types(std::move(types)) {}

    bool check(Type* candidate) const override;

private:
    std::vector<Type*> _types;
};

// ==================== Template — 泛型约束集合 ====================
// 内部包含多个子 Filter，候选类型必须全部通过

class Template : public Filter {
public:
    Template() : Filter("Template") {}

    void addConstraint(std::unique_ptr<Filter> f) {
        _constraints.push_back(std::move(f));
    }

    bool check(Type* candidate) const override;

    const auto& constraints() const { return _constraints; }

private:
    std::vector<std::unique_ptr<Filter>> _constraints;
};

// ==================== Any — 通配符 ====================
// 任意类型都通过

class Any : public Filter {
public:
    Any() : Filter("Any") {}

    bool check(Type* /*candidate*/) const override {
        return true;
    }
};

} // namespace es
