#include "Type.h"
#include "SymbolTable.h"

#include <sstream>

namespace es {

Type* instantiateGenericType(Type* generic,
                             const std::vector<Type*>& args,
                             SymbolTable& sym) {
    if (!generic || args.empty()) return generic;

    // 构造 mangled 名称: "Box<int>" 或 "Box<int,str>"
    std::ostringstream nameStream;
    nameStream << generic->name() << "<";
    for (size_t i = 0; i < args.size(); ++i) {
        if (i > 0) nameStream << ",";
        nameStream << args[i]->name();
    }
    nameStream << ">";
    std::string mangledName = nameStream.str();

    // 缓存命中
    if (auto* cached = sym.lookupType(mangledName)) {
        return cached;
    }

    // 创建绑定类型
    auto boundType = std::make_unique<Type>(generic->kind(), mangledName, 0);

    // 拷贝继承链
    if (auto* parent = generic->parent()) {
        boundType->setParent(parent);
    }
    for (auto* iface : generic->interfaces()) {
        boundType->addInterface(iface);
    }

    // 设置绑定实参
    boundType->setBoundArgs(args);

    // 拷贝并替换成员类型
    const auto& typeParams = generic->typeParams();
    for (const auto& [mname, minfo] : generic->members()) {
        MemberInfo newInfo = minfo;

        // 替换成员类型中的泛型参数
        for (size_t i = 0; i < typeParams.size(); ++i) {
            if (newInfo.type == typeParams[i]) {
                newInfo.type = args[i];
            }
            for (auto& pt : newInfo.paramTypes) {
                if (pt == typeParams[i]) {
                    pt = args[i];
                }
            }
        }

        boundType->addMember(mname, newInfo);
    }

    return sym.registerOwnedType(mangledName, std::move(boundType));
}

} // namespace es
