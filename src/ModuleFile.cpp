#include "ModuleFile.h"

#include <fstream>
#include <sstream>

namespace es {

// ==================== ModuleWriter ====================

std::string ModuleWriter::generate(const SymbolTable& root) {
    std::ostringstream out;
    out << "// EasyScript Module\n";

    // 遍历根作用域的命名空间子作用域
    writeScope(out, root);

    return out.str();
}

bool ModuleWriter::write(const SymbolTable& root,
                         const std::filesystem::path& outputPath) {
    auto content = generate(root);
    std::ofstream file(outputPath);
    if (!file.is_open()) return false;
    file << content;
    return true;
}

void ModuleWriter::writeScope(std::ostream& out, const SymbolTable& scope,
                              const std::string& indent) {
    // 输出当前作用域中的类型
    for (const auto& [name, type] : scope.types()) {
        if (type->kind() <= Type::Kind::Null) continue;
        if (type->kind() == Type::Kind::Generic) continue;
        if (type->kind() == Type::Kind::TypeVar) continue;
        if (type->kind() == Type::Kind::UnsureType) continue;

        writeType(out, type, indent);
    }

    // 输出当前作用域中的函数签名
    for (const auto& func : scope.functions()) {
        out << indent << "function ";
        if (!func.typeParams.empty()) {
            out << "<";
            for (size_t i = 0; i < func.typeParams.size(); ++i) {
                if (i > 0) out << ", ";
                out << func.typeParams[i]->name();
            }
            out << ">";
        }
        out << func.name << "(";
        for (size_t i = 0; i < func.params.size(); ++i) {
            if (i > 0) out << ", ";
            if (func.params[i].second) {
                out << func.params[i].second->name() << " ";
            }
            out << func.params[i].first;
        }
        out << ")";
        if (func.returnType) {
            out << " -> " << func.returnType->name();
        }
        out << ";\n";
    }

    // 递归处理子命名空间
    for (const auto& [nsName, childScope] : scope.children()) {
        out << "\n" << indent << "namespace " << nsName << " {\n";
        writeScope(out, *childScope, indent + "    ");
        out << indent << "}\n";
    }
}

void ModuleWriter::writeType(std::ostream& out, const Type* type,
                              const std::string& indent) {
    switch (type->kind()) {
    case Type::Kind::Class: {
        out << indent;
        if (type->parent()) {
            out << "class " << type->name();
        } else {
            out << "class " << type->name();
        }

        // 泛型参数
        const auto& tparams = type->typeParams();
        if (!tparams.empty()) {
            out << "<";
            for (size_t i = 0; i < tparams.size(); ++i) {
                if (i > 0) out << ", ";
                out << tparams[i]->name();
                if (auto* c = tparams[i]->constraint()) {
                    auto cname = c->name();
                    if (cname != "Any") out << " : " << cname;
                }
            }
            out << ">";
        }

        // 继承
        if (auto* p = type->parent()) {
            out << " extends " << p->name();
        }

        // 接口
        const auto& ifaces = type->interfaces();
        if (!ifaces.empty()) {
            out << " implements ";
            for (size_t i = 0; i < ifaces.size(); ++i) {
                if (i > 0) out << ", ";
                out << ifaces[i]->name();
            }
        }

        // 成员
        out << " {\n";
        for (const auto& [memberName, info] : type->members()) {
            out << indent << "    ";
            if (info.kind == MemberKind::StaticField) out << "static ";
            if (info.type) {
                out << info.type->name() << " " << memberName;
            } else {
                out << "auto " << memberName;
            }
            out << ";\n";
        }
        out << indent << "}\n";
        break;
    }
    case Type::Kind::Interface: {
        out << indent << "interface " << type->name() << " {\n";
        for (const auto& [memberName, info] : type->members()) {
            out << indent << "    ";
            if (info.type) {
                out << info.type->name() << " " << memberName;
            } else {
                out << "auto " << memberName;
            }
            out << ";\n";
        }
        out << indent << "}\n";
        break;
    }
    default:
        break;
    }
}

// ==================== ModuleRegistry ====================

std::vector<std::string> ModuleRegistry::_loaded;

bool ModuleRegistry::isLoaded(const std::string& moduleName) {
    for (const auto& m : _loaded) {
        if (m == moduleName) return true;
    }
    return false;
}

void ModuleRegistry::markLoaded(const std::string& moduleName) {
    if (!isLoaded(moduleName)) {
        _loaded.push_back(moduleName);
    }
}

void ModuleRegistry::clear() {
    _loaded.clear();
}

} // namespace es
