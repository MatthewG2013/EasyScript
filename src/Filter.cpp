#include "Filter.h"
#include "Type.h"

namespace es {

// ==================== ConvertibleTo ====================

bool ConvertibleTo::check(Type* candidate) const {
    return canImplicitConvert(candidate, _targetType);
}

// ==================== ConvertibleFrom ====================

bool ConvertibleFrom::check(Type* candidate) const {
    return canImplicitConvert(_sourceType, candidate);
}

// ==================== IsSubclassOf ====================

bool IsSubclassOf::check(Type* candidate) const {
    return candidate->isSubclassOf(_baseType);
}

// ==================== HasInterface ====================

bool HasInterface::check(Type* candidate) const {
    return candidate->implementsInterface(_iface);
}

// ==================== HasMethod ====================

bool HasMethod::check(Type* candidate) const {
    auto* member = candidate->getMember(_methodName);
    if (!member) return false;
    if (member->kind != MemberKind::Method) return false;
    if (!_paramTypes.empty()) {
        return member->signatureMatches(_paramTypes);
    }
    return true;
}

// ==================== IsOneOf ====================

bool IsOneOf::check(Type* candidate) const {
    for (auto* t : _types) {
        if (candidate == t) return true;
    }
    return false;
}

// ==================== Template ====================

bool Template::check(Type* candidate) const {
    for (const auto& f : _constraints) {
        if (!f->check(candidate)) return false;
    }
    return true;
}

} // namespace es
