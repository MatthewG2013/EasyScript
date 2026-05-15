#include "PrepareCommand.h"
#include "Filter.h"
#include "IRCommand.h"

#include <cctype>

namespace es {

// ==================== 工具函数 ====================

namespace {

// 跳过空白
std::string skipWS(const std::string& s) {
    size_t i = 0;
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r'))
        ++i;
    return s.substr(i);
}

// 提取标识符（支持 :: 限定名）
std::pair<std::string, std::string> extractId(const std::string& s) {
    if (s.empty() || !(std::isalpha(static_cast<unsigned char>(s[0])) || s[0] == '_'))
        return {"", s};
    size_t i = 1;
    while (i < s.size() && (std::isalnum(static_cast<unsigned char>(s[i])) || s[i] == '_'))
        ++i;
    // 处理 :: 段
    while (i + 1 < s.size() && s[i] == ':' && s[i + 1] == ':') {
        i += 2;
        if (i >= s.size() || !(std::isalpha(static_cast<unsigned char>(s[i])) || s[i] == '_')) {
            i -= 2;
            break;
        }
        ++i;
        while (i < s.size() && (std::isalnum(static_cast<unsigned char>(s[i])) || s[i] == '_'))
            ++i;
    }
    return {s.substr(0, i), s.substr(i)};
}

// 匹配 token
bool matchToken(const std::string& s, const std::string& token, std::string& rest) {
    auto r = skipWS(s);
    if (r.size() >= token.size() && r.compare(0, token.size(), token) == 0) {
        rest = r.substr(token.size());
        return true;
    }
    return false;
}

// 提取到行尾
std::string extractToNewline(const std::string& s) {
    size_t i = 0;
    while (i < s.size() && s[i] != '\n' && s[i] != '\r') ++i;
    return s.substr(0, i);
}

// 找到匹配的 { }
std::pair<std::string, std::string> extractBracedBlock(const std::string& s) {
    auto rest = skipWS(s);
    if (rest.empty() || rest[0] != '{') return {"", s};

    size_t i = 1;
    int depth = 1;
    while (i < rest.size() && depth > 0) {
        if (rest[i] == '{') ++depth;
        else if (rest[i] == '}') --depth;
        ++i;
    }
    return {rest.substr(1, i - 2), rest.substr(i)}; // 去掉花括号
}

// 解析类型实参列表: <Type1, Type2>
// 用于 Parse 阶段的 new Box<int>() 等
std::pair<std::vector<std::string>, std::string> parseTypeArgs(const std::string& s) {
    auto rest = skipWS(s);
    std::vector<std::string> args;
    if (rest.empty() || rest[0] != '<') return {args, s};
    rest = rest.substr(1); // 跳过 '<'
    while (true) {
        rest = skipWS(rest);
        if (rest.empty()) break;
        if (rest[0] == '>') { rest = rest.substr(1); break; }
        if (rest[0] == ',') { rest = rest.substr(1); continue; }
        // 允许嵌套泛型: Box<Pair<int, str>>
        if (rest[0] == '<') {
            auto [inner, after] = parseTypeArgs(rest);
            rest = after;
            continue;
        }
        auto [id, after] = extractId(rest);
        if (id.empty()) { rest = rest.substr(1); continue; }
        args.push_back(id);
        rest = after;
    }
    return {args, rest};
}

// 解析泛型参数声明: <T : Constraint, U, ...>
// 返回: (参数名, Filter约束) 列表 + 剩余字符串
std::pair<std::vector<std::pair<std::string, std::unique_ptr<Filter>>>, std::string>
parseTypeParams(const std::string& s) {
    std::vector<std::pair<std::string, std::unique_ptr<Filter>>> params;
    auto rest = skipWS(s);
    if (rest.empty() || rest[0] != '<') return {std::move(params), s};
    rest = rest.substr(1); // 跳过 '<'

    while (true) {
        rest = skipWS(rest);
        if (rest.empty()) break;
        if (rest[0] == '>') { rest = rest.substr(1); break; }
        if (rest[0] == ',') { rest = rest.substr(1); continue; }

        // 提取参数名
        auto [paramName, after] = extractId(rest);
        if (paramName.empty()) break;
        rest = after;
        rest = skipWS(rest);

        // 解析约束 (可多个，用 Template 组合)
        std::vector<std::unique_ptr<Filter>> constraintFilters;
        auto& sym = SymbolTable::instance();

        while (true) {
            if (rest.starts_with("extends ")) {
                rest = rest.substr(8);
                rest = skipWS(rest);
                auto [typeName, afterType] = extractId(rest);
                if (!typeName.empty()) {
                    auto* t = sym.lookupType(typeName);
                    if (t) constraintFilters.push_back(std::make_unique<IsSubclassOf>(t));
                    rest = afterType;
                    rest = skipWS(rest);
                }
            } else if (rest.starts_with("implements ")) {
                rest = rest.substr(11);
                rest = skipWS(rest);
                auto [typeName, afterType] = extractId(rest);
                if (!typeName.empty()) {
                    auto* t = sym.lookupType(typeName);
                    if (t) constraintFilters.push_back(std::make_unique<HasInterface>(t));
                    rest = afterType;
                    rest = skipWS(rest);
                }
            } else {
                break;
            }
        }

        std::unique_ptr<Filter> constraint;
        if (constraintFilters.empty()) {
            constraint = std::make_unique<Any>();
        } else if (constraintFilters.size() == 1) {
            constraint = std::move(constraintFilters[0]);
        } else {
            auto t = std::make_unique<Template>();
            for (auto& f : constraintFilters) t->addConstraint(std::move(f));
            constraint = std::move(t);
        }

        params.push_back({paramName, std::move(constraint)});
    }

    return {std::move(params), rest};
}

} // anonymous namespace

// ==================== create ====================

std::unique_ptr<Tree> PrepareCommand::create() {
    auto t = std::make_unique<Tree>("PrepareCommand");

    t->addRootEdge(std::make_unique<ClassDeclItem>());
    t->addRootEdge(std::make_unique<InterfaceDeclItem>());
    t->addRootEdge(std::make_unique<FunctionDeclItem>());
    t->addRootEdge(std::make_unique<NamespaceDeclItem>());
    t->addRootEdge(std::make_unique<GrammarDeclItem>());

    return t;
}

// ==================== ClassDeclItem ====================

std::pair<std::string, MatchResult> PrepareCommand::ClassDeclItem::match(
    const std::string& source) {
    auto rest = skipWS(source);

    // 检查 abstract class
    bool isAbstract = false;
    if (rest.starts_with("abstract ")) {
        isAbstract = true;
        rest = rest.substr(9);
        rest = skipWS(rest);
    }

    // 检查 class 关键字
    if (!rest.starts_with("class ")) {
        return {source, MatchResult::fail()};
    }
    rest = rest.substr(6);
    rest = skipWS(rest);

    // 提取类名
    auto [className, afterName] = extractId(rest);
    if (className.empty()) return {source, MatchResult::fail()};
    rest = afterName;
    rest = skipWS(rest);

    // 创建 AST 节点
    auto node = std::make_unique<PrepareClassNode>();
    node->className = className;
    node->isAbstract = isAbstract;

    auto& sym = SymbolTable::instance();

    // 泛型参数: <T : Constraint, U>
    std::vector<Type*> genericParams;
    if (rest.starts_with("<")) {
        auto [params, afterParams] = parseTypeParams(rest);
        rest = afterParams;
        rest = skipWS(rest);
        for (auto& [pname, pfilter] : params) {
            auto* gp = sym.lookupType(pname);
            if (!gp) {
                auto gt = std::make_unique<Type>(Type::Kind::Generic, pname, 0);
                gt->setConstraint(std::move(pfilter));
                gp = sym.registerOwnedType(pname, std::move(gt));
            }
            genericParams.push_back(gp);
        }
    }

    // 继承: extends BaseClass
    std::string parentName;
    if (rest.starts_with("extends ")) {
        rest = rest.substr(8);
        rest = skipWS(rest);
        auto [parent, after] = extractId(rest);
        if (!parent.empty()) {
            parentName = parent;
            node->parentName = parent;
            rest = after;
            rest = skipWS(rest);
        }
    }

    // 接口: implements Iface1, Iface2
    if (rest.starts_with("implements ")) {
        rest = rest.substr(11);
        rest = skipWS(rest);
        while (true) {
            auto [iface, after] = extractId(rest);
            if (iface.empty()) break;
            node->interfaceNames.push_back(iface);
            rest = skipWS(after);
            if (rest.starts_with(",")) {
                rest = rest.substr(1);
                rest = skipWS(rest);
            } else {
                break;
            }
        }
    }

    // 跳过 { ... } 方法体（Prepare 阶段不处理）
    if (rest.starts_with("{")) {
        auto [body, after] = extractBracedBlock(rest);
        rest = after;
    } else {
        // 没有方法体（前向声明），匹配到 ; 为止
        rest = skipWS(rest);
        if (rest.starts_with(";")) rest = rest.substr(1);
    }

    // 查找或创建父类类型
    Type* parentType = nullptr;
    if (!parentName.empty()) {
        parentType = sym.lookupType(parentName);
    }

    // 创建类型对象（由符号表接管所有权）
    auto classType = std::make_unique<Type>(
        Type::Kind::Class, className, 0 /* 大小待定 */);
    if (isAbstract) {
        classType->setAbstract(true);
    }
    if (parentType) {
        classType->setParent(parentType);
    }
    for (auto* gp : genericParams) {
        classType->addTypeParam(gp);
    }
    sym.registerOwnedType(className, std::move(classType));

    // 构造 MatchResult（Prepare 阶段无 IR、无 Filters）
    return {rest, MatchResult::success(std::move(node), {}, {})};
}

// ==================== InterfaceDeclItem ====================

std::pair<std::string, MatchResult> PrepareCommand::InterfaceDeclItem::match(
    const std::string& source) {
    auto rest = skipWS(source);

    if (!rest.starts_with("interface ")) {
        return {source, MatchResult::fail()};
    }
    rest = rest.substr(10);
    rest = skipWS(rest);

    auto [name, after] = extractId(rest);
    if (name.empty()) return {source, MatchResult::fail()};
    rest = after;
    rest = skipWS(rest);

    auto node = std::make_unique<PrepareInterfaceNode>();
    node->interfaceName = name;

    // 跳过 { ... }
    if (rest.starts_with("{")) {
        auto [body, after] = extractBracedBlock(rest);
        rest = after;
    }

    // 注册接口类型到符号表（接管所有权）
    auto& sym = SymbolTable::instance();
    auto ifaceType = std::make_unique<Type>(
        Type::Kind::Interface, name, 0);
    sym.registerOwnedType(name, std::move(ifaceType));

    return {rest, MatchResult::success(std::move(node), {}, {})};
}

// ==================== FunctionDeclItem ====================

std::pair<std::string, MatchResult> PrepareCommand::FunctionDeclItem::match(
    const std::string& source) {
    auto rest = skipWS(source);

    if (!rest.starts_with("function ")) {
        return {source, MatchResult::fail()};
    }
    rest = rest.substr(9);
    rest = skipWS(rest);

    // 匹配可能存在的返回类型
    std::string returnTypeStr;
    auto [word1, after1] = extractId(rest);
    if (word1.empty()) return {source, MatchResult::fail()};
    rest = after1;
    rest = skipWS(rest);

    // 解析泛型参数 <T, U : Constraint>
    std::vector<std::pair<std::string, std::unique_ptr<Filter>>> genericParams;
    if (rest.starts_with("<")) {
        auto [params, afterParams] = parseTypeParams(rest);
        genericParams = std::move(params);
        rest = afterParams;
        rest = skipWS(rest);
    }

    std::string funcName;
    auto [word2, after2] = extractId(rest);
    rest = after2;

    if (!word2.empty()) {
        if (!std::isupper(static_cast<unsigned char>(word2[0])) ||
            std::islower(static_cast<unsigned char>(word2[0]))) {
            // word1 可能是返回类型，word2 是函数名
            returnTypeStr = word1;
            funcName = word2;
        } else {
            // word1 可能是函数名（泛型返回类型如 T）
            funcName = word1;
            returnTypeStr = "";
        }
    } else {
        funcName = word1;
    }

    // 跳过 FunctionDeclItem 后面的泛型参数（如 function T id<T>(...)）
    if (rest.starts_with("<")) {
        rest = rest.substr(1);
        int depth = 1;
        while (depth > 0 && !rest.empty()) {
            if (rest[0] == '<') ++depth;
            else if (rest[0] == '>') --depth;
            rest = rest.substr(1);
        }
        rest = skipWS(rest);
    }

    // 解析参数列表 (type1 name1, type2 name2)
    std::vector<std::pair<std::string, std::string>> paramDecls; // [(typeStr, name), ...]
    rest = skipWS(rest);
    if (rest.starts_with("(")) {
        rest = rest.substr(1);
        while (true) {
            rest = skipWS(rest);
            if (rest.empty()) break;
            if (rest.starts_with(")")) { rest = rest.substr(1); break; }
            if (rest.starts_with(",")) { rest = rest.substr(1); continue; }

            auto [pType, afterPType] = extractId(rest);
            if (pType.empty()) break;
            auto afterPTypeWS = skipWS(afterPType);
            auto [pName, afterPName] = extractId(afterPTypeWS);
            if (!pName.empty()) {
                paramDecls.push_back({pType, pName});
                rest = afterPName;
            } else {
                // 无类型参数: 只有名字
                paramDecls.push_back({"", pType});
                rest = afterPType;
            }
        }
    }

    // 解析 -> ReturnType
    rest = skipWS(rest);
    if (rest.starts_with("->")) {
        rest = rest.substr(2);
        rest = skipWS(rest);
        auto [rType, afterRType] = extractId(rest);
        if (!rType.empty()) {
            returnTypeStr = rType;
            rest = afterRType;
        }
    }

    // 跳过 { body } 或 ;
    rest = skipWS(rest);
    if (rest.starts_with("{")) {
        auto [_, afterBody] = extractBracedBlock(rest);
        rest = afterBody;
    } else if (rest.starts_with(";")) {
        rest = rest.substr(1);
    }

    // 注册函数签名到 SymbolTable
    auto& sym = SymbolTable::instance();
    FunctionSignature sig;
    sig.name = funcName;

    if (!returnTypeStr.empty()) {
        sig.returnType = sym.lookupType(returnTypeStr);
        if (!sig.returnType) {
            if (returnTypeStr == "int")    sig.returnType = sym.intType();
            if (returnTypeStr == "long")   sig.returnType = sym.longType();
            if (returnTypeStr == "float")  sig.returnType = sym.floatType();
            if (returnTypeStr == "double") sig.returnType = sym.doubleType();
            if (returnTypeStr == "bool")   sig.returnType = sym.boolType();
            if (returnTypeStr == "char")   sig.returnType = sym.charType();
            if (returnTypeStr == "str")    sig.returnType = sym.stringType();
            if (returnTypeStr == "void")   sig.returnType = sym.voidType();
        }
    }

    for (auto& [typeStr, paramName] : paramDecls) {
        Type* pType = nullptr;
        if (!typeStr.empty()) {
            pType = sym.lookupType(typeStr);
            if (!pType) {
                // 基础类型 lazy-create
                if (typeStr == "int")    pType = sym.intType();
                if (typeStr == "long")   pType = sym.longType();
                if (typeStr == "float")  pType = sym.floatType();
                if (typeStr == "double") pType = sym.doubleType();
                if (typeStr == "bool")   pType = sym.boolType();
                if (typeStr == "char")   pType = sym.charType();
                if (typeStr == "str")    pType = sym.stringType();
            }
        }
        sig.params.push_back({paramName, pType});
    }

    sym.registerFunction(sig);

    auto node = std::make_unique<PrepareFunctionNode>();
    node->funcName = funcName;
    node->returnType = sig.returnType;
    for (auto& [name, type] : sig.params) {
        node->params.push_back({name, type});
    }

    return {rest, MatchResult::success(std::move(node), {}, {})};
}

// ==================== NamespaceDeclItem ====================

std::pair<std::string, MatchResult> PrepareCommand::NamespaceDeclItem::match(
    const std::string& source) {
    auto rest = skipWS(source);

    if (!rest.starts_with("namespace ")) {
        return {source, MatchResult::fail()};
    }
    rest = rest.substr(10);
    rest = skipWS(rest);

    auto [nsName, afterName] = extractId(rest);
    if (nsName.empty()) return {source, MatchResult::fail()};
    rest = skipWS(afterName);

    if (!rest.starts_with("{")) return {source, MatchResult::fail()};
    auto [body, afterBody] = extractBracedBlock(rest);
    rest = afterBody;

    // 支持嵌套命名空间：拆分 :: 并逐层进入
    auto scopesToLeave = 0;

    // 拆分 foo::bar 为 ["foo", "bar"] 并逐层进入
    std::string scopeName = nsName;
    while (!scopeName.empty()) {
        auto pos = scopeName.find("::");
        std::string part = scopeName.substr(0, pos);
        SymbolTable::instance().enterNamespace(part);
        ++scopesToLeave;
        if (pos == std::string::npos) break;
        scopeName = scopeName.substr(pos + 2);
    }

    // 递归解析 body 中的类型声明
    std::string inner = skipWS(body);
    ClassDeclItem classItem;
    InterfaceDeclItem ifaceItem;
    FunctionDeclItem funcItem;
    NamespaceDeclItem nsItem;
    GrammarDeclItem grammarItem;

    while (!inner.empty()) {
        inner = skipWS(inner);
        if (inner.empty()) break;

        auto [r1, m1] = classItem.match(inner);
        if (m1.state == MatchResult::State::SUCCESS) { inner = r1; continue; }

        auto [r2, m2] = ifaceItem.match(inner);
        if (m2.state == MatchResult::State::SUCCESS) { inner = r2; continue; }

        auto [r3, m3] = funcItem.match(inner);
        if (m3.state == MatchResult::State::SUCCESS) { inner = r3; continue; }

        auto [r4, m4] = nsItem.match(inner);
        if (m4.state == MatchResult::State::SUCCESS) { inner = r4; continue; }

        auto [r5, m5] = grammarItem.match(inner);
        if (m5.state == MatchResult::State::SUCCESS) { inner = r5; continue; }

        // 无法识别，跳过
        size_t skip = 1;
        inner = inner.substr(skip);
    }

    // 弹出所有进入的作用域
    while (scopesToLeave-- > 0) {
        SymbolTable::popScope();
    }

    auto node = std::make_unique<PrepareNamespaceNode>();
    node->namespaceName = nsName;

    return {rest, MatchResult::success(std::move(node), {}, {})};
}

// ==================== GrammarDeclItem ====================

std::pair<std::string, MatchResult> PrepareCommand::GrammarDeclItem::match(
    const std::string& source) {
    auto rest = skipWS(source);

    if (!rest.starts_with("grammar ")) {
        return {source, MatchResult::fail()};
    }
    rest = rest.substr(8);
    rest = skipWS(rest);

    auto [name, after] = extractId(rest);
    if (name.empty()) return {source, MatchResult::fail()};
    rest = after;

    // 跳过 { ... } body（Prepare 阶段不解析规则）
    auto bodyAndRest = skipWS(rest);
    if (bodyAndRest.starts_with("{")) {
        auto [body, afterBody] = extractBracedBlock(bodyAndRest);
        rest = afterBody;
    }

    // 注册空 Language 到 SymbolTable（Phase 2 会填充 Trees）
    auto& sym = SymbolTable::instance();
    sym.registerLanguage(name, std::make_unique<Language>(name));

    auto node = std::make_unique<PrepareGrammarNode>();
    node->grammarName = name;

    return {rest, MatchResult::success(std::move(node), {}, {})};
}

} // namespace es
