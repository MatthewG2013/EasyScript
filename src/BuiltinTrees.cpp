#include "BuiltinTrees.h"
#include "GrammarItem.h"
#include "Handler.h"
#include "SymbolTable.h"

#include <cctype>
#include <fstream>
#include <functional>
#include <iostream>
#include <sstream>
#include <unordered_set>

namespace es {

// ==================== 局部工具函数 ====================

namespace {

std::string skipWS(const std::string& s) {
    size_t i = 0;
    while (i < s.size() &&
           (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r'))
        ++i;
    return s.substr(i);
}

std::pair<std::string, std::string> extractId(const std::string& s) {
    return item_util::extractIdentifier(s);
}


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
    return {rest.substr(1, i - 2), rest.substr(i)};
}

// 二元运算符优先级
int precedenceOf(const std::string& op) {
    if (op == "*" || op == "/" || op == "%") return 3;
    if (op == "+" || op == "-") return 2;
    if (op == "==" || op == "!=" || op == "<" || op == ">" ||
        op == "<=" || op == ">=") return 1;
    if (op == "=") return 0;
    return -1;
}

// 解析类型实参列表: <Type1, Type2>
std::pair<std::vector<std::string>, std::string> parseTypeArgs(const std::string& s) {
    auto rest = skipWS(s);
    std::vector<std::string> args;
    if (rest.empty() || rest[0] != '<') return {args, s};
    rest = rest.substr(1);
    while (true) {
        rest = skipWS(rest);
        if (rest.empty()) break;
        if (rest[0] == '>') { rest = rest.substr(1); break; }
        if (rest[0] == ',') { rest = rest.substr(1); continue; }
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
std::pair<std::vector<std::pair<std::string, std::unique_ptr<Filter>>>, std::string>
parseTypeParams(const std::string& s) {
    std::vector<std::pair<std::string, std::unique_ptr<Filter>>> params;
    auto rest = skipWS(s);
    if (rest.empty() || rest[0] != '<') return {std::move(params), s};
    rest = rest.substr(1);

    while (true) {
        rest = skipWS(rest);
        if (rest.empty()) break;
        if (rest[0] == '>') { rest = rest.substr(1); break; }
        if (rest[0] == ',') { rest = rest.substr(1); continue; }

        auto [paramName, after] = extractId(rest);
        if (paramName.empty()) break;
        rest = after;
        rest = skipWS(rest);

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

// 从 MatchResult 的 IR 中提取结果操作数（最后 ALLOCA → FIELD_LOAD dest → AST 字面量）
Operand extractResultOp(const MatchResult& result) {
    // 从最后 ALLOCA 获取（表示最近的临时结果）
    for (auto it = result.irSet.rbegin(); it != result.irSet.rend(); ++it) {
        if (auto* alloca = dynamic_cast<AllocaInst*>(it->get())) {
            return Operand::sym(alloca->varName());
        }
    }
    // 其次从 FIELD_LOAD 获取
    for (auto it = result.irSet.rbegin(); it != result.irSet.rend(); ++it) {
        if (auto* fi = dynamic_cast<FieldInst*>(it->get())) {
            if (fi->opcode() == IROpcode::FIELD_LOAD) {
                return fi->other();
            }
        }
    }
    // 最后从 AST 字面量获取
    if (result.objectTree) {
        if (auto* lit = dynamic_cast<LiteralNode*>(result.objectTree.get())) {
            if (lit->literalType == SymbolTable::instance().doubleType()) {
                return Operand::immDouble(std::stod(lit->value));
            } else if (lit->literalType == SymbolTable::instance().intType()) {
                return Operand::imm(static_cast<uint64_t>(std::stoll(lit->value)));
            } else {
                return Operand::sym(lit->value);
            }
        }
    }
    return Operand::empty();
}

int nextTempId = 0;
const Type* g_currentClass = nullptr;  // 方法体内的当前类上下文

// 基本表达式解析结果
struct PrimaryResult {
    std::string rest;
    std::vector<std::unique_ptr<IRCommand>> ir;
    Operand valueOperand;
    std::unique_ptr<ASTNode> ast;
    bool matched = false;

    // Field lvalue tracking (for obj.field = value)
    bool isFieldLvalue = false;
    std::string fieldBaseObj;
    std::string fieldName;

    // Array lvalue tracking (for arr[idx] = value)
    bool isArrayLvalue = false;
    std::string arrayBaseObj;
    Operand arrayIndex;

    // Property lvalue tracking (for obj.prop = value)
    bool isPropertyLvalue = false;
    std::string propertyBaseObj;
    std::string propertyClassName;
    std::string propertyName;
};

IROpcode opcodeForBinaryOp(const std::string& op) {
    if (op == "+") return IROpcode::ADD;
    if (op == "-") return IROpcode::SUB;
    if (op == "*") return IROpcode::MUL;
    if (op == "/") return IROpcode::DIV;
    if (op == "%") return IROpcode::MOD;
    if (op == "==") return IROpcode::CMP_EQ;
    if (op == "!=") return IROpcode::CMP_NE;
    if (op == "<")  return IROpcode::CMP_LT;
    if (op == "<=") return IROpcode::CMP_LE;
    if (op == ">")  return IROpcode::CMP_GT;
    if (op == ">=") return IROpcode::CMP_GE;
    return IROpcode::NOP;
}

int nextLabelId = 0;

// Parse statements from source string, collecting IR and AST nodes
struct StatementsResult {
    std::string rest;
    std::vector<std::unique_ptr<IRCommand>> ir;
    std::vector<std::unique_ptr<ASTNode>> nodes;
};

StatementsResult parseStatements(const std::string& source) {
    StatementsResult out;
    std::string inner = source;
    SingleStatementItem stmtItem;
    MultiStatementItem multiItem;

    while (true) {
        inner = skipWS(inner);
        if (inner.empty()) break;

        // return 语句
        if (inner.starts_with("return")) {
            inner = inner.substr(6);
            inner = skipWS(inner);

            // Parse optional return value expression
            std::vector<std::unique_ptr<IRCommand>> retIR;
            if (!inner.starts_with(";")) {
                ExpressionItem exprItem;
                auto [exprRest, exprResult] = exprItem.match(inner);
                if (exprResult.state == MatchResult::State::SUCCESS) {
                    Operand retOp = extractResultOp(exprResult);
                    for (auto& ir : exprResult.irSet) retIR.push_back(std::move(ir));
                    if (retOp.type == Operand::Type::REGISTER && retOp.name.empty()) {
                        retOp = Operand::imm(0);
                    }
                    retIR.push_back(std::make_unique<OneAddrInst>(IROpcode::PUSH, retOp));
                    inner = exprRest;
                }
            } else {
                // Void return: push 0 as placeholder
                retIR.push_back(std::make_unique<OneAddrInst>(IROpcode::PUSH, Operand::imm(0)));
            }
            retIR.push_back(std::make_unique<OneAddrInst>(IROpcode::RET, Operand::empty()));

            for (auto& ir : retIR) out.ir.push_back(std::move(ir));

            inner = skipWS(inner);
            if (inner.starts_with(";")) inner = inner.substr(1);
            continue;
        }

        auto [rest1, result1] = multiItem.match(inner);
        if (result1.state == MatchResult::State::SUCCESS) {
            for (auto& ir : result1.irSet) out.ir.push_back(std::move(ir));
            if (result1.objectTree) out.nodes.push_back(std::move(result1.objectTree));
            inner = rest1;
            continue;
        }

        auto [rest2, result2] = stmtItem.match(inner);
        if (result2.state == MatchResult::State::SUCCESS) {
            for (auto& ir : result2.irSet) out.ir.push_back(std::move(ir));
            if (result2.objectTree) out.nodes.push_back(std::move(result2.objectTree));
            inner = rest2;
            continue;
        }

        break;
    }

    out.rest = inner;
    return out;
}

// 匹配基本表达式（字面量 / 标识符引用 / 函数调用）
std::pair<std::string, MatchResult> matchBinaryExpr(
    const std::string& source, int minPrec = 0);

PrimaryResult matchPrimaryExpr(const std::string& source) {
    auto rest = skipWS(source);
    PrimaryResult out;
    auto& sym = SymbolTable::instance();

    // Lambda: (params) => expr  或  (params) => { body }
    if (rest.starts_with("(")) {
        std::string lambdaRest = rest.substr(1);
        lambdaRest = skipWS(lambdaRest);
        // Try to parse as parameter list: identifiers separated by commas
        std::vector<std::string> params;
        std::string afterParams = lambdaRest;
        if (!lambdaRest.starts_with(")")) {
            while (true) {
                afterParams = skipWS(afterParams);
                auto [pid, afterPid] = extractId(afterParams);
                if (pid.empty()) break;
                params.push_back(pid);
                afterParams = skipWS(afterPid);
                if (afterParams.starts_with(",")) {
                    afterParams = afterParams.substr(1);
                    continue;
                }
                break;
            }
        }
        afterParams = skipWS(afterParams);
        if (afterParams.starts_with(")")) {
            afterParams = afterParams.substr(1);
            afterParams = skipWS(afterParams);
            if (afterParams.starts_with("=>")) {
                afterParams = afterParams.substr(2);
                afterParams = skipWS(afterParams);

                // Generate lambda IR
                std::string lambdaName = "_lambda_" + std::to_string(nextLabelId++);
                std::string endLabel = "_fend_" + lambdaName;
                std::string entryLabel = "_func_" + lambdaName;

                // BR skip
                out.ir.push_back(std::make_unique<OneAddrInst>(
                    IROpcode::BR, Operand::label(endLabel)));
                // Entry label
                out.ir.push_back(std::make_unique<LabelInst>(entryLabel));

                // POP params in order
                for (auto& p : params) {
                    out.ir.push_back(std::make_unique<OneAddrInst>(
                        IROpcode::POP, Operand::sym(p)));
                }

                // Parse body
                if (afterParams.starts_with("{")) {
                    auto [blockBody, afterBlock] = extractBracedBlock(afterParams);
                    afterParams = afterBlock;
                    auto savedClass = g_currentClass;
                    g_currentClass = nullptr;
                    auto bodyStmts = parseStatements(blockBody);
                    g_currentClass = savedClass;
                    for (auto& ir : bodyStmts.ir) out.ir.push_back(std::move(ir));
                    bool hasRet = !out.ir.empty() && out.ir.back()->opcode() == IROpcode::RET;
                    if (!hasRet) {
                        out.ir.push_back(std::make_unique<OneAddrInst>(
                            IROpcode::PUSH, Operand::imm(0)));
                        out.ir.push_back(std::make_unique<OneAddrInst>(
                            IROpcode::RET, Operand::empty()));
                    }
                } else {
                    // Expression body: parse expr, push result, return
                    auto [bExprRest, bResult] = matchBinaryExpr(afterParams);
                    afterParams = bExprRest;
                    if (bResult.state == MatchResult::State::SUCCESS) {
                        Operand bodyOp = extractResultOp(bResult);
                        for (auto& ir : bResult.irSet) out.ir.push_back(std::move(ir));
                        out.ir.push_back(std::make_unique<OneAddrInst>(
                            IROpcode::PUSH, bodyOp));
                        out.ir.push_back(std::make_unique<OneAddrInst>(
                            IROpcode::RET, Operand::empty()));
                    } else {
                        out.ir.push_back(std::make_unique<OneAddrInst>(
                            IROpcode::PUSH, Operand::imm(0)));
                        out.ir.push_back(std::make_unique<OneAddrInst>(
                            IROpcode::RET, Operand::empty()));
                    }
                }

                out.ir.push_back(std::make_unique<LabelInst>(endLabel));
                auto lit = std::make_unique<LiteralNode>();
                lit->value = lambdaName;
                out.ast = std::move(lit);
                out.rest = afterParams;
                out.valueOperand = Operand::sym(lambdaName);
                out.matched = true;
                return out;
            }
        }
    }

    // Lambda: function(params) { body }
    if (rest.starts_with("function(")) {
        std::string funcRest = rest.substr(9); // skip "function("
        funcRest = skipWS(funcRest);
        std::vector<std::string> params;
        if (!funcRest.starts_with(")")) {
            while (true) {
                funcRest = skipWS(funcRest);
                // Skip type annotation if present
                auto [tname, afterT] = extractId(funcRest);
                if (tname.empty()) break;
                auto afterTWS = skipWS(afterT);
                auto [pname, afterP] = extractId(afterTWS);
                std::string paramName;
                if (!pname.empty()) {
                    paramName = pname;
                    funcRest = afterP;
                } else {
                    paramName = tname;
                    funcRest = afterT;
                }
                params.push_back(paramName);
                funcRest = skipWS(funcRest);
                if (funcRest.starts_with(",")) {
                    funcRest = funcRest.substr(1);
                    continue;
                }
                break;
            }
        }
        funcRest = skipWS(funcRest);
        if (funcRest.starts_with(")")) {
            funcRest = funcRest.substr(1);
            funcRest = skipWS(funcRest);
            if (funcRest.starts_with("{")) {
                auto [funcBody, afterFuncBody] = extractBracedBlock(funcRest);
                funcRest = afterFuncBody;

                std::string lambdaName = "_lambda_" + std::to_string(nextLabelId++);
                std::string endLabel = "_fend_" + lambdaName;
                std::string entryLabel = "_func_" + lambdaName;

                out.ir.push_back(std::make_unique<OneAddrInst>(
                    IROpcode::BR, Operand::label(endLabel)));
                out.ir.push_back(std::make_unique<LabelInst>(entryLabel));

                for (auto& p : params) {
                    out.ir.push_back(std::make_unique<OneAddrInst>(
                        IROpcode::POP, Operand::sym(p)));
                }

                auto savedClass = g_currentClass;
                g_currentClass = nullptr;
                auto bodyStmts = parseStatements(funcBody);
                g_currentClass = savedClass;

                for (auto& ir : bodyStmts.ir) out.ir.push_back(std::move(ir));

                bool hasRet = !out.ir.empty() && out.ir.back()->opcode() == IROpcode::RET;
                if (!hasRet) {
                    out.ir.push_back(std::make_unique<OneAddrInst>(
                        IROpcode::PUSH, Operand::imm(0)));
                    out.ir.push_back(std::make_unique<OneAddrInst>(
                        IROpcode::RET, Operand::empty()));
                }
                out.ir.push_back(std::make_unique<LabelInst>(endLabel));

                auto lit = std::make_unique<LiteralNode>();
                lit->value = lambdaName;
                out.ast = std::move(lit);
                out.rest = funcRest;
                out.valueOperand = Operand::sym(lambdaName);
                out.matched = true;
                return out;
            }
        }
    }

    // 函数调用: identifier(...)
    auto [name, afterName] = extractId(rest);
    if (!name.empty()) {
        auto afterNameWS = skipWS(afterName);
        if (afterNameWS.starts_with("(")) {
            CallExprItem callItem;
            auto [callRest, callResult] = callItem.match(source);
            if (callResult.state == MatchResult::State::SUCCESS) {
                std::string tempName = "_t" + std::to_string(nextTempId++);
                out.valueOperand = Operand::sym(tempName);
                out.ast = std::move(callResult.objectTree);
                out.ir.push_back(std::make_unique<AllocaInst>(tempName));
                for (auto& ir : callResult.irSet) {
                    if (auto* ci = dynamic_cast<CallInst*>(ir.get())) {
                        if (ci->retDest().name.empty()) {
                            ci->setRetDest(Operand::sym(tempName));
                        }
                    }
                    out.ir.push_back(std::move(ir));
                }
                out.matched = true;
                out.rest = callRest;
                return out;
            }
        }
    }

    // new 表达式: new ClassName() 或 new ClassName<TypeArgs>()
    if (rest.starts_with("new ")) {
        rest = rest.substr(4);
        rest = skipWS(rest);
        auto [newClassName, afterNew] = extractId(rest);
        if (!newClassName.empty()) {
            rest = skipWS(afterNew);

            // 解析类型实参 <Type1, Type2>
            std::string effectiveClassName = newClassName;
            if (rest.starts_with("<")) {
                auto [typeArgNames, afterArgs] = parseTypeArgs(rest);
                rest = afterArgs;
                rest = skipWS(rest);

                auto* genericType = sym.lookupType(newClassName);
                if (genericType && !genericType->typeParams().empty()) {
                    const auto& tparams = genericType->typeParams();

                    // 验证实参数量
                    if (typeArgNames.size() != tparams.size()) {
                        std::cerr << "类型实参数量不匹配: " << newClassName
                                  << " 期望 " << tparams.size()
                                  << " 个, 收到 " << typeArgNames.size() << "\n";
                        return out; // fail
                    }

                    // 查找实参类型并验证约束
                    // 辅助：解析类型名（包括基础类型）
                    auto resolveType = [&sym](const std::string& name) -> Type* {
                        if (auto* t = sym.lookupType(name)) return t;
                        // 基础类型
                        if (name == "int") return sym.intType();
                        if (name == "long") return sym.longType();
                        if (name == "uint") return sym.uintType();
                        if (name == "float") return sym.floatType();
                        if (name == "double") return sym.doubleType();
                        if (name == "bool") return sym.boolType();
                        if (name == "char") return sym.charType();
                        if (name == "str") return sym.stringType();
                        if (name == "void") return sym.voidType();
                        return nullptr;
                    };
                    std::vector<Type*> typeArgs;
                    bool argsValid = true;
                    for (size_t i = 0; i < typeArgNames.size() && i < tparams.size(); ++i) {
                        auto* argType = resolveType(typeArgNames[i]);
                        if (!argType) {
                            std::cerr << "未定义的类型: " << typeArgNames[i] << "\n";
                            argsValid = false;
                            break;
                        }
                        if (auto* constraint = tparams[i]->constraint()) {
                            if (!constraint->check(argType)) {
                                std::cerr << "类型 '" << typeArgNames[i]
                                          << "' 不满足泛型约束 '" << tparams[i]->name() << "'\n";
                                argsValid = false;
                                break;
                            }
                        }
                        typeArgs.push_back(argType);
                    }
                    if (!argsValid) return out;

                    // 实例化泛型类型
                    auto* boundType = instantiateGenericType(genericType, typeArgs, sym);
                    if (boundType) {
                        effectiveClassName = boundType->name();

                        // 为绑定类型生成 CLASS_BEGIN/FIELD/CLASS_END 布局 IR
                        out.ir.push_back(std::make_unique<OneAddrInst>(
                            IROpcode::CLASS_BEGIN, Operand::sym(effectiveClassName)));
                        for (const auto& [fname, finfo] : boundType->members()) {
                            out.ir.push_back(std::make_unique<TwoAddrInst>(
                                IROpcode::FIELD,
                                Operand::sym(effectiveClassName),
                                Operand::sym(fname)));
                        }
                        out.ir.push_back(std::make_unique<OneAddrInst>(
                            IROpcode::CLASS_END, Operand::sym(effectiveClassName)));
                    }
                }
            }

            if (rest.starts_with("(")) {
                rest = rest.substr(1);
                rest = skipWS(rest);
                if (rest.starts_with(")")) {
                    rest = rest.substr(1);

                    // 阻止实例化抽象类
                    auto* classType = sym.lookupType(effectiveClassName);
                    if (classType && classType->isAbstract()) {
                        std::cerr << "错误: 无法实例化抽象类 '" << effectiveClassName << "'\n";
                        return out;
                    }

                    std::string tempName = "_t" + std::to_string(nextTempId++);
                    out.valueOperand = Operand::sym(tempName);
                    out.ir.push_back(std::make_unique<AllocaInst>(tempName));
                    out.ir.push_back(std::make_unique<NewInst>(
                        Operand::sym(tempName), effectiveClassName));
                    auto node = std::make_unique<ASTNode>(ASTNode::Kind::Call);
                    out.ast = std::move(node);
                    out.rest = rest;
                    out.matched = true;
                    return out;
                }
            }
        }
    }

    // 数组字面量: [elem1, elem2, ...]
    if (rest.starts_with("[")) {
        rest = rest.substr(1);
        rest = skipWS(rest);

        std::vector<Operand> elements;
        std::vector<std::unique_ptr<IRCommand>> arrIR;
        if (!rest.starts_with("]")) {
            while (true) {
                rest = skipWS(rest);
                if (rest.empty() || rest.starts_with("]")) break;
                if (rest.starts_with(",")) { rest = rest.substr(1); continue; }

                ExpressionItem exprItem;
                auto [exprRest, exprResult] = exprItem.match(rest);
                if (exprResult.state == MatchResult::State::SUCCESS) {
                    for (auto& ir : exprResult.irSet) arrIR.push_back(std::move(ir));
                    Operand elemOp = extractResultOp(exprResult);
                    elements.push_back(elemOp);
                    rest = exprRest;
                } else {
                    auto [numVal, afterNum] = item_util::extractNumber(rest);
                    if (!numVal.empty()) {
                        elements.push_back(Operand::imm(
                            static_cast<uint64_t>(std::stoll(numVal))));
                        rest = afterNum;
                        continue;
                    }
                    auto [idVal, afterId] = extractId(rest);
                    if (!idVal.empty()) {
                        elements.push_back(Operand::sym(idVal));
                        rest = afterId;
                        continue;
                    }
                    rest = rest.substr(1);
                }
            }
        }
        if (rest.starts_with("]")) {
            rest = rest.substr(1);
            std::string tempName = "_t" + std::to_string(nextTempId++);
            out.valueOperand = Operand::sym(tempName);
            out.ir.push_back(std::make_unique<AllocaInst>(tempName));
            auto arrInst = std::make_unique<ArrayInst>(
                IROpcode::ARRAY_NEW,
                Operand::sym(tempName),
                Operand::empty(), Operand::empty());
            arrInst->elements() = std::move(elements);
            out.ir.push_back(std::move(arrInst));
            for (auto& ir : arrIR) out.ir.push_back(std::move(ir));
            auto node = std::make_unique<ASTNode>(ASTNode::Kind::Call);
            out.ast = std::move(node);
            out.rest = rest;
            out.matched = true;
            return out;
        }
    }

    // 数字字面量
    auto [numVal, afterNum] = item_util::extractNumber(rest);
    if (!numVal.empty()) {
        auto lit = std::make_unique<LiteralNode>();
        lit->value = numVal;
        if (numVal.find('.') != std::string::npos) {
            lit->literalType = SymbolTable::instance().doubleType();
        } else {
            lit->literalType = SymbolTable::instance().intType();
        }
        out.rest = afterNum;
        if (numVal.find('.') != std::string::npos) {
            out.valueOperand = Operand::immDouble(std::stod(numVal));
        } else {
            out.valueOperand = Operand::imm(static_cast<uint64_t>(std::stoll(numVal)));
        }
        out.ast = std::move(lit);
        out.matched = true;
        return out;
    }

    // 字符串字面量
    auto [strVal, afterStr] = item_util::extractStringLiteral(rest);
    if (!strVal.empty()) {
        auto lit = std::make_unique<LiteralNode>();
        lit->value = strVal;
        lit->literalType = SymbolTable::instance().stringType();
        out.rest = afterStr;
        out.valueOperand = Operand::sym(strVal);
        out.ast = std::move(lit);
        out.matched = true;
        return out;
    }

    // 布尔字面量
    if (rest.starts_with("true") || rest.starts_with("false")) {
        bool isTrue = rest.starts_with("true");
        auto lit = std::make_unique<LiteralNode>();
        lit->value = isTrue ? "true" : "false";
        lit->literalType = SymbolTable::instance().boolType();
        out.rest = rest.substr(isTrue ? 4 : 5);
        out.valueOperand = Operand::imm(isTrue ? 1 : 0);
        out.ast = std::move(lit);
        out.matched = true;
        return out;
    }

    // 标识符引用（变量名）
    if (!name.empty()) {
        auto lit = std::make_unique<LiteralNode>();
        lit->value = name;
        lit->literalType = nullptr;
        out.rest = afterName;

        // 在方法体内，字段名自动解析为 this.field
        if (g_currentClass && g_currentClass->hasMember(name) && name != "this") {
            std::string tempName = "_t" + std::to_string(nextTempId++);
            out.valueOperand = Operand::sym(tempName);
            out.ir.push_back(std::make_unique<AllocaInst>(tempName));
            out.ir.push_back(std::make_unique<FieldInst>(
                IROpcode::FIELD_LOAD,
                Operand::sym("this"),
                name,
                Operand::sym(tempName)));
            // Keep field lvalue tracking for assignment
            out.isFieldLvalue = true;
            out.fieldBaseObj = "this";
            out.fieldName = name;
        } else {
            out.valueOperand = Operand::sym(name);
        }

        out.ast = std::move(lit);
        out.matched = true;
        return out;
    }

    return out; // not matched
}

// 从字符串开头匹配一个运算符，返回运算符字符串
std::string matchOperator(const std::string& s) {
    if (s.empty()) return "";
    // 双字符运算符
    if (s.size() >= 2) {
        std::string two = s.substr(0, 2);
        if (two == "==" || two == "!=" || two == "<=" || two == ">=") return two;
    }
    char c = s[0];
    if (c == '+' || c == '-' || c == '*' || c == '/' || c == '%' ||
        c == '<' || c == '>' || c == '=') return std::string(1, c);
    return "";
}

// 带优先级的二元表达式匹配
std::pair<std::string, MatchResult> matchBinaryExpr(
    const std::string& source, int minPrec)
{
    // 匹配左侧基本表达式
    auto lhs = matchPrimaryExpr(source);
    if (!lhs.matched) return {source, MatchResult::fail()};

    auto rest = lhs.rest;

    // 处理点号访问（obj.field 链）— 后置操作
    while (true) {
        rest = skipWS(rest);
        if (!rest.starts_with(".")) break;
        rest = rest.substr(1); // 跳过 '.'
        auto [fname, afterField] = extractId(rest);
        if (fname.empty()) break;
        rest = afterField;

        // 静态成员访问 (enum 值): EnumType.Member
        auto& sym = SymbolTable::instance();
        auto* staticType = sym.lookupType(lhs.valueOperand.name);
        if (staticType && staticType->kind() == Type::Kind::Enum) {
            auto* mi = staticType->getMember(fname);
            if (mi && mi->kind == MemberKind::StaticField) {
                std::string varName = staticType->name() + "_" + fname;
                std::string temp = "_t" + std::to_string(nextTempId++);
                lhs.ir.push_back(std::make_unique<AllocaInst>(temp));
                lhs.ir.push_back(std::make_unique<TwoAddrInst>(
                    IROpcode::MOV, Operand::sym(temp), Operand::sym(varName)));
                lhs.valueOperand = Operand::sym(temp);
                lhs.isFieldLvalue = false;
                continue;
            }
        }

        // 方法调用: obj.method(args)
        rest = skipWS(rest);
        if (rest.starts_with("(")) {
            rest = rest.substr(1);

            // 解析参数列表
            std::vector<Operand> callArgs;
            // 第一个参数是对象本身 (this)
            callArgs.push_back(lhs.valueOperand);

            while (true) {
                rest = skipWS(rest);
                if (rest.empty()) break;
                if (rest.starts_with(")")) { rest = rest.substr(1); break; }
                if (rest.starts_with(",")) { rest = rest.substr(1); continue; }

                // 解析表达式作为参数
                ExpressionItem exprItem;
                auto [exprRest, exprResult] = exprItem.match(rest);
                if (exprResult.state == MatchResult::State::SUCCESS) {
                    for (auto& ir : exprResult.irSet) lhs.ir.push_back(std::move(ir));

                    // 提取参数操作数
                    Operand argOp = extractResultOp(exprResult);
                    callArgs.push_back(argOp);
                    rest = exprRest;
                } else {
                    auto [numVal, afterNum] = item_util::extractNumber(rest);
                    if (!numVal.empty()) {
                        callArgs.push_back(Operand::imm(
                            static_cast<uint64_t>(std::stoll(numVal))));
                        rest = afterNum;
                        continue;
                    }
                    auto [idArg, afterId] = extractId(rest);
                    if (!idArg.empty()) {
                        callArgs.push_back(Operand::sym(idArg));
                        rest = afterId;
                        continue;
                    }
                    rest = rest.substr(1);
                }
            }

            // 从 SymbolTable 查找哪个类拥有此方法，确定全名 ClassName.methodName
            auto& sym = SymbolTable::instance();
            std::string fullMethodName = fname; // fallback
            auto allTypes = sym.allTypes();
            for (auto* t : allTypes) {
                if (t->kind() == Type::Kind::Class && t->hasMember(fname)) {
                    const auto& mi = t->members().at(fname);
                    if (mi.kind == MemberKind::Method) {
                        fullMethodName = t->name() + "." + fname;
                        break;
                    }
                }
            }

            // 生成方法调用
            std::string retTemp = "_t" + std::to_string(nextTempId++);
            lhs.ir.push_back(std::make_unique<AllocaInst>(retTemp));
            lhs.ir.push_back(std::make_unique<CallInst>(fullMethodName, std::move(callArgs)));
            // 设置返回目标
            if (auto* ci = dynamic_cast<CallInst*>(lhs.ir.back().get())) {
                ci->setRetDest(Operand::sym(retTemp));
            }
            lhs.valueOperand = Operand::sym(retTemp);

            // 清理 lvalue 状态
            lhs.isFieldLvalue = false;
            continue;
        }

        // Property access: generate getter call instead of FIELD_LOAD
        {
            bool isProp = false;
            auto& sym = SymbolTable::instance();
            auto allTypes = sym.allTypes();
            for (auto* t : allTypes) {
                if (t->kind() == Type::Kind::Class && t->hasMember(fname)) {
                    const auto& mi = t->members().at(fname);
                    if (mi.kind == MemberKind::Property) {
                        std::string baseObjName = lhs.valueOperand.name;
                        std::string getterName = t->name() + ".get_" + fname;
                        std::string retTemp = "_t" + std::to_string(nextTempId++);
                        lhs.ir.push_back(std::make_unique<AllocaInst>(retTemp));
                        std::vector<Operand> getterArgs;
                        getterArgs.push_back(lhs.valueOperand); // this
                        lhs.ir.push_back(std::make_unique<CallInst>(getterName, std::move(getterArgs)));
                        if (auto* ci = dynamic_cast<CallInst*>(lhs.ir.back().get())) {
                            ci->setRetDest(Operand::sym(retTemp));
                        }
                        lhs.valueOperand = Operand::sym(retTemp);
                        lhs.isFieldLvalue = false;
                        lhs.isPropertyLvalue = true;
                        lhs.propertyBaseObj = baseObjName;
                        lhs.propertyClassName = t->name();
                        lhs.propertyName = fname;
                        isProp = true;
                        break;
                    }
                }
            }
            if (isProp) continue;
        }

        if (!lhs.isFieldLvalue) {
            lhs.fieldBaseObj = lhs.valueOperand.name;
        }
        lhs.fieldName = fname;
        lhs.isFieldLvalue = true;

        // 生成 FIELD_LOAD（如果是赋值左值，= 处理中会被替换为 FIELD_STORE）
        std::string temp = "_t" + std::to_string(nextTempId++);
        lhs.ir.push_back(std::make_unique<AllocaInst>(temp));
        lhs.ir.push_back(std::make_unique<FieldInst>(
            IROpcode::FIELD_LOAD,
            Operand::sym(lhs.fieldBaseObj),
            lhs.fieldName,
            Operand::sym(temp)));
        lhs.valueOperand = Operand::sym(temp);
    }

    // 处理数组索引访问（arr[idx] 链）— 后置操作
    while (true) {
        rest = skipWS(rest);
        if (!rest.starts_with("[")) break;
        rest = rest.substr(1); // 跳过 '['

        // 解析索引表达式
        ExpressionItem exprItem;
        auto [idxRest, idxResult] = exprItem.match(rest);
        if (idxResult.state != MatchResult::State::SUCCESS) {
            auto [numVal, afterNum] = item_util::extractNumber(rest);
            if (numVal.empty()) break;
            // 简单数字索引
            std::string temp = "_t" + std::to_string(nextTempId++);
            lhs.ir.push_back(std::make_unique<AllocaInst>(temp));
            auto arrLoad = std::make_unique<ArrayInst>(
                IROpcode::ARRAY_LOAD,
                Operand::sym(temp),
                lhs.valueOperand,
                Operand::imm(static_cast<uint64_t>(std::stoll(numVal))));
            lhs.ir.push_back(std::move(arrLoad));

            // 记录 lvalue 状态
            lhs.isArrayLvalue = true;
            lhs.arrayBaseObj = lhs.valueOperand.name;
            lhs.arrayIndex = Operand::imm(static_cast<uint64_t>(std::stoll(numVal)));
            lhs.valueOperand = Operand::sym(temp);
            rest = afterNum;
        } else {
            for (auto& ir : idxResult.irSet) lhs.ir.push_back(std::move(ir));
            Operand idxOp = extractResultOp(idxResult);

            std::string temp = "_t" + std::to_string(nextTempId++);
            lhs.ir.push_back(std::make_unique<AllocaInst>(temp));
            auto arrLoad = std::make_unique<ArrayInst>(
                IROpcode::ARRAY_LOAD,
                Operand::sym(temp),
                lhs.valueOperand,
                idxOp);
            lhs.ir.push_back(std::move(arrLoad));

            // 记录 lvalue 状态
            lhs.isArrayLvalue = true;
            lhs.arrayBaseObj = lhs.valueOperand.name;
            lhs.arrayIndex = idxOp;
            lhs.valueOperand = Operand::sym(temp);
            rest = idxRest;
        }

        // Expect ']'
        rest = skipWS(rest);
        if (rest.starts_with("]")) rest = rest.substr(1);
    }

    // 优先爬升循环
    while (true) {
        rest = skipWS(rest);
        auto op = matchOperator(rest);
        if (op.empty()) break;
        int prec = precedenceOf(op);
        if (prec < minPrec) break;

        rest = rest.substr(op.size()); // 消费运算符

        // 赋值运算符 =（右结合）
        if (op == "=") {
            // Field store: obj.field = value
            if (lhs.isFieldLvalue) {
                auto [rhsRest, rhsResult] = matchBinaryExpr(rest, prec);
                if (rhsResult.state != MatchResult::State::SUCCESS)
                    return {source, MatchResult::fail()};

                Operand rhsOp = !rhsResult.valueOperandName.empty()
                            ? Operand::sym(rhsResult.valueOperandName)
                            : extractResultOp(rhsResult);

                std::vector<std::unique_ptr<IRCommand>> irSet;
                // Skip the FIELD_LOAD that was generated in dot handler
                for (auto& ir : lhs.ir) {
                    if (ir->opcode() != IROpcode::FIELD_LOAD)
                        irSet.push_back(std::move(ir));
                }
                for (auto& ir : rhsResult.irSet) irSet.push_back(std::move(ir));
                irSet.push_back(std::make_unique<FieldInst>(
                    IROpcode::FIELD_STORE,
                    Operand::sym(lhs.fieldBaseObj),
                    lhs.fieldName,
                    rhsOp));

                lhs.valueOperand = rhsOp;
                lhs.isFieldLvalue = false;
                lhs.ir = std::move(irSet);
                rest = rhsRest;
                continue;
            }

            // Array store: arr[idx] = value
            if (lhs.isArrayLvalue) {
                auto [rhsRest, rhsResult] = matchBinaryExpr(rest, prec);
                if (rhsResult.state != MatchResult::State::SUCCESS)
                    return {source, MatchResult::fail()};
                Operand rhsOp = !rhsResult.valueOperandName.empty()
                            ? Operand::sym(rhsResult.valueOperandName)
                            : extractResultOp(rhsResult);
                std::vector<std::unique_ptr<IRCommand>> irSet;
                for (auto& ir : lhs.ir) {
                    if (ir->opcode() != IROpcode::ARRAY_LOAD)
                        irSet.push_back(std::move(ir));
                }
                for (auto& ir : rhsResult.irSet) irSet.push_back(std::move(ir));
                irSet.push_back(std::make_unique<ArrayInst>(
                    IROpcode::ARRAY_STORE,
                    rhsOp,
                    Operand::sym(lhs.arrayBaseObj),
                    lhs.arrayIndex));
                lhs.valueOperand = rhsOp;
                lhs.isArrayLvalue = false;
                lhs.ir = std::move(irSet);
                rest = rhsRest;
                continue;
            }

            // Property store: obj.prop = value → CALL setter
            if (lhs.isPropertyLvalue) {
                auto [rhsRest, rhsResult] = matchBinaryExpr(rest, prec);
                if (rhsResult.state != MatchResult::State::SUCCESS)
                    return {source, MatchResult::fail()};
                Operand rhsOp = !rhsResult.valueOperandName.empty()
                            ? Operand::sym(rhsResult.valueOperandName)
                            : extractResultOp(rhsResult);
                std::string setterName = lhs.propertyClassName + ".set_" + lhs.propertyName;
                std::string retTemp = "_t" + std::to_string(nextTempId++);
                std::vector<std::unique_ptr<IRCommand>> irSet;
                // Skip the getter ALLOCA + CALL (last 2 IRs) added by dot handler
                size_t keepCount = lhs.ir.size() > 2 ? lhs.ir.size() - 2 : 0;
                for (size_t i = 0; i < keepCount; ++i)
                    irSet.push_back(std::move(lhs.ir[i]));
                for (auto& ir : rhsResult.irSet) irSet.push_back(std::move(ir));
                irSet.push_back(std::make_unique<AllocaInst>(retTemp));
                std::vector<Operand> setterArgs;
                setterArgs.push_back(Operand::sym(lhs.propertyBaseObj)); // this (object)
                setterArgs.push_back(rhsOp); // value
                irSet.push_back(std::make_unique<CallInst>(setterName, std::move(setterArgs)));
                if (auto* ci = dynamic_cast<CallInst*>(irSet.back().get())) {
                    ci->setRetDest(Operand::sym(retTemp));
                }
                lhs.valueOperand = rhsOp;
                lhs.isPropertyLvalue = false;
                lhs.ir = std::move(irSet);
                rest = rhsRest;
                continue;
            }

            // Regular variable assignment
            if (lhs.valueOperand.type != Operand::Type::SYMBOL) {
                return {source, MatchResult::fail()};
            }
            auto [rhsRest, rhsResult] = matchBinaryExpr(rest, prec);
            if (rhsResult.state != MatchResult::State::SUCCESS) {
                return {source, MatchResult::fail()};
            }

            Operand rhsOp = !rhsResult.valueOperandName.empty()
                            ? Operand::sym(rhsResult.valueOperandName)
                            : extractResultOp(rhsResult);

            std::vector<std::unique_ptr<IRCommand>> irSet;
            for (auto& ir : lhs.ir) irSet.push_back(std::move(ir));
            for (auto& ir : rhsResult.irSet) irSet.push_back(std::move(ir));
            irSet.push_back(std::make_unique<TwoAddrInst>(
                IROpcode::MOV, lhs.valueOperand, rhsOp));

            lhs.valueOperand = rhsOp;
            lhs.ir = std::move(irSet);
            rest = rhsRest;
            continue;
        }

        // 递归解析右侧（更高优先级，左结合）
        auto [rhsRest, rhsResult] = matchBinaryExpr(rest, prec + 1);
        if (rhsResult.state != MatchResult::State::SUCCESS) {
            return {source, MatchResult::fail()};
        }

        // 创建临时变量保存结果
        std::string tempName = "_t" + std::to_string(nextTempId++);
        auto lhsOp = lhs.valueOperand;

        // 提取 RHS 操作数（优先用 valueOperand，避免 extractResultOp 的 ALLOCA 歧义）
        Operand rhsOp = !rhsResult.valueOperandName.empty()
                        ? Operand::sym(rhsResult.valueOperandName)
                        : extractResultOp(rhsResult);

        // 构造 AST
        auto binNode = std::make_unique<BinaryOpNode>();
        binNode->op = op;
        if (lhs.ast) {
            if (auto* lhsLit = dynamic_cast<LiteralNode*>(lhs.ast.get())) {
                binNode->leftName = lhsLit->value;
            }
        }
        if (rhsResult.objectTree) {
            if (auto* rhsLit = dynamic_cast<LiteralNode*>(rhsResult.objectTree.get())) {
                binNode->rightName = rhsLit->value;
            } else {
                binNode->rightName = tempName;
            }
        }

        // 构造 IR：先合并左右已有 IR，再加本层操作
        std::vector<std::unique_ptr<IRCommand>> irSet;
        for (auto& ir : lhs.ir) irSet.push_back(std::move(ir));
        for (auto& ir : rhsResult.irSet) irSet.push_back(std::move(ir));

        irSet.push_back(std::make_unique<AllocaInst>(tempName));
        irSet.push_back(std::make_unique<ThreeAddrInst>(
            opcodeForBinaryOp(op),
            Operand::sym(tempName), lhsOp, rhsOp));

        // 更新 lhs 为当前临时结果
        lhs.valueOperand = Operand::sym(tempName);
        lhs.ast = std::move(binNode);
        lhs.ir = std::move(irSet);

        rest = rhsRest;
    }

    // 构造最终 MatchResult，同时传递 valueOperand
    auto mr = MatchResult::success(std::move(lhs.ast), {}, std::move(lhs.ir));
    mr.valueOperandName = lhs.valueOperand.name;
    return {rest, std::move(mr)};
}

} // anonymous namespace

// ==================== BuiltinTrees ====================

void BuiltinTrees::registerAll(Language& lang) {
    // 顺序很重要：关键字/精确前缀匹配优先，通用表达式最后
    lang.addTree(createCommentTree());
    lang.addTree(createTopLevelTree());        // package / import 关键字
    lang.addTree(createMultiStatementTree());  // if / while / class / function 关键字
    lang.addTree(createVariableDeclTree());    // auto / var / 类型前缀
    lang.addTree(createSingleStatementTree()); // 组合：变量声明 → 函数调用 → 表达式
    lang.addTree(createExpressionTree());      // 通用表达式（最后兜底）
}

std::unique_ptr<Tree> BuiltinTrees::createCommentTree() {
    auto t = std::make_unique<Tree>("Comment");
    t->addRootEdge(std::make_unique<CommentItem>());
    return t;
}

std::unique_ptr<Tree> BuiltinTrees::createVariableDeclTree() {
    auto t = std::make_unique<Tree>("VariableDecl");
    t->addRootEdge(std::make_unique<VariableDeclItem>());
    return t;
}

std::unique_ptr<Tree> BuiltinTrees::createExpressionTree() {
    auto t = std::make_unique<Tree>("Expression");
    t->addRootEdge(std::make_unique<ExpressionItem>());
    return t;
}

std::unique_ptr<Tree> BuiltinTrees::createSingleStatementTree() {
    auto t = std::make_unique<Tree>("SingleStatement");
    t->addRootEdge(std::make_unique<SingleStatementItem>());
    return t;
}

std::unique_ptr<Tree> BuiltinTrees::createMultiStatementTree() {
    auto t = std::make_unique<Tree>("MultiStatement");
    t->addRootEdge(std::make_unique<MultiStatementItem>());
    return t;
}

std::unique_ptr<Tree> BuiltinTrees::createTopLevelTree() {
    auto t = std::make_unique<Tree>("TopLevel");
    t->addRootEdge(std::make_unique<TopLevelItem>());
    return t;
}

// ==================== CommentItem ====================

std::pair<std::string, MatchResult> CommentItem::match(const std::string& source) {
    auto rest = skipWS(source);

    // 单行注释 //
    if (rest.starts_with("//")) {
        size_t end = rest.find('\n');
        if (end == std::string::npos) end = rest.size();
        return {rest.substr(end), MatchResult::success(nullptr, {}, {})};
    }

    // 多行注释 /* ... */
    if (rest.starts_with("/*")) {
        size_t end = rest.find("*/", 2);
        if (end == std::string::npos) {
            return {source, MatchResult::fail()};
        }
        return {rest.substr(end + 2), MatchResult::success(nullptr, {}, {})};
    }

    // 文档块 ### ... ###
    if (rest.starts_with("###")) {
        size_t end = rest.find("###", 3);
        if (end == std::string::npos) {
            return {source, MatchResult::fail()};
        }
        std::string after = rest.substr(end + 3);
        after = skipWS(after);
        return {after, MatchResult::success(nullptr, {}, {})};
    }

    return {source, MatchResult::fail()};
}

// ==================== VariableDeclItem ====================

std::pair<std::string, MatchResult> VariableDeclItem::match(const std::string& source) {
    auto rest = skipWS(source);
    bool isConst = false;
    bool isReadonly = false;

    // 可选修饰符
    if (rest.starts_with("const ")) {
        isConst = true;
        rest = rest.substr(6);
        rest = skipWS(rest);
    }
    if (rest.starts_with("readonly ")) {
        isReadonly = true;
        rest = rest.substr(9);
        rest = skipWS(rest);
    }

    // var type name = value  或  auto name = value
    std::string typeName;

    if (rest.starts_with("auto ")) {
        rest = rest.substr(5);
    } else if (rest.starts_with("var ")) {
        rest = rest.substr(4);
    } else {
        // 检查是否以类型开头 (int, float, str, bool, etc.)
        auto [word, after] = extractId(rest);
        if (!word.empty()) {
            auto afterWS = skipWS(after);
            auto [varName, afterVar] = extractId(afterWS);
            if (!varName.empty()) {
                auto afterVarWS = skipWS(afterVar);
                if (afterVarWS.starts_with("=") || afterVarWS.starts_with(";")) {
                    typeName = word;
                    rest = afterWS;
                } else {
                    return {source, MatchResult::fail()};
                }
            } else {
                return {source, MatchResult::fail()};
            }
        }
    }
    rest = skipWS(rest);

    // 提取变量名
    auto [varName, afterName] = extractId(rest);
    if (varName.empty()) return {source, MatchResult::fail()};
    rest = afterName;
    rest = skipWS(rest);

    // 可选初始值 =
    std::string initValue;
    std::unique_ptr<ASTNode> exprNode;
    std::vector<std::unique_ptr<IRCommand>> irSet;

    if (rest.starts_with("=")) {
        rest = rest.substr(1);
        rest = skipWS(rest);

        // 优先用 ExpressionItem 匹配（支持二元运算等复杂表达式）
        ExpressionItem exprItem;
        auto [exprRest, exprResult] = exprItem.match(rest);

        if (exprResult.state == MatchResult::State::SUCCESS) {
            rest = exprRest;
            exprNode = std::move(exprResult.objectTree);
            // 从 ExpressionItem 复制 IR（二元运算会生成临时 ALLOCA 等）
            for (auto& ir : exprResult.irSet) {
                irSet.push_back(std::move(ir));
            }
            // 捕获字面量值供 expectedFilter
            if (auto* lit = dynamic_cast<LiteralNode*>(exprNode.get())) {
                initValue = lit->value;
            }
        } else {
            // 回退：尝试简单字面量
            auto [numVal, afterNum] = item_util::extractNumber(rest);
            auto [strVal, afterStr] = item_util::extractStringLiteral(rest);

            if (!numVal.empty()) {
                auto lit = std::make_unique<LiteralNode>();
                lit->value = numVal;
                initValue = numVal;
                auto& sym = SymbolTable::instance();
                if (numVal.find('.') != std::string::npos) {
                    lit->literalType = sym.doubleType();
                } else {
                    lit->literalType = sym.intType();
                }
                exprNode = std::move(lit);
                rest = afterNum;
            } else if (!strVal.empty()) {
                auto lit = std::make_unique<LiteralNode>();
                lit->value = strVal;
                lit->literalType = SymbolTable::instance().stringType();
                exprNode = std::move(lit);
                rest = afterStr;
            } else {
                auto [idVal, afterId] = extractId(rest);
                if (!idVal.empty()) {
                    auto lit = std::make_unique<LiteralNode>();
                    lit->value = idVal;
                    lit->literalType = nullptr;
                    exprNode = std::move(lit);
                    rest = afterId;
                }
            }
        }
    }

    // 可选分号
    rest = skipWS(rest);
    if (rest.starts_with(";")) rest = rest.substr(1);

    // 构造 AST
    auto node = std::make_unique<VariableDeclNode>();
    node->varName = varName;
    node->typeName = typeName;
    node->isConst = isConst;
    node->isReadonly = isReadonly;

    // 构造 expectedFilters
    std::vector<std::unique_ptr<Filter>> filters;

    if (exprNode) {
        // 如果有显式类型声明，变量必须是该类型
        if (!typeName.empty()) {
            auto* declaredType = SymbolTable::instance().lookupType(typeName);
            if (declaredType) {
                filters.push_back(std::make_unique<IsOneOf>(
                    std::vector<Type*>{declaredType}));
            }
        }

        // 如果初始值是字面量，可以从字面量类型推断
        if (auto* literal = dynamic_cast<LiteralNode*>(exprNode.get())) {
            if (literal->literalType) {
                filters.push_back(
                    std::make_unique<ConvertibleFrom>(literal->literalType));
            }
        }
    }

    // 构造 Handler 树：ALLOCA + MOV (if init)
    // 确定初始值操作数
    Operand initOp;
    bool hasInit = false;
    if (exprNode) {
        hasInit = true;
        if (auto* lit = dynamic_cast<LiteralNode*>(exprNode.get())) {
            if (lit->literalType) {
                if (lit->literalType == SymbolTable::instance().intType() ||
                    lit->literalType == SymbolTable::instance().doubleType()) {
                    initOp = Operand::imm(static_cast<uint64_t>(std::stoll(lit->value)));
                } else if (lit->literalType == SymbolTable::instance().stringType()) {
                    initOp = Operand::sym(lit->value);
                }
            } else {
                std::string refName = lit->value;
                if (refName.find("_lambda_") != 0) {
                    for (auto it = irSet.rbegin(); it != irSet.rend(); ++it) {
                        if (auto* alloca = dynamic_cast<AllocaInst*>(it->get())) {
                            if (alloca->varName() != varName) {
                                refName = alloca->varName();
                                break;
                            }
                        }
                    }
                }
                initOp = Operand::sym(refName);
            }
        } else {
            for (auto it = irSet.rbegin(); it != irSet.rend(); ++it) {
                if (auto* alloca = dynamic_cast<AllocaInst*>(it->get())) {
                    if (alloca->varName() != varName) {
                        initOp = Operand::sym(alloca->varName());
                        break;
                    }
                }
            }
        }
    }

    VarDeclHandler vh(varName, initOp, hasInit);
    collectIRTree(vh, irSet);

    return {rest, MatchResult::success(std::move(node), std::move(filters), std::move(irSet))};
}

// ==================== ExpressionItem ====================

std::pair<std::string, MatchResult> ExpressionItem::match(const std::string& source) {
    return matchBinaryExpr(source);
}

// ==================== SingleStatementItem ====================

std::pair<std::string, MatchResult> SingleStatementItem::match(const std::string& source) {
    auto rest = skipWS(source);

    // 变量声明
    auto [varRest, varResult] = VariableDeclItem().match(rest);
    if (varResult.state == MatchResult::State::SUCCESS) {
        return {varRest, std::move(varResult)};
    }

    // 函数调用
    auto [callRest, callResult] = CallExprItem().match(rest);
    if (callResult.state == MatchResult::State::SUCCESS) {
        return {callRest, std::move(callResult)};
    }

    // 表达式语句
    auto [exprRest, exprResult] = ExpressionItem().match(rest);
    if (exprResult.state == MatchResult::State::SUCCESS) {
        exprRest = skipWS(exprRest);
        if (exprRest.starts_with(";")) exprRest = exprRest.substr(1);
        return {exprRest, std::move(exprResult)};
    }

    return {source, MatchResult::fail()};
}

// ==================== CallExprItem ====================

std::pair<std::string, MatchResult> CallExprItem::match(const std::string& source) {
    auto rest = skipWS(source);
    auto [funcName, afterName] = extractId(rest);
    if (funcName.empty()) return {source, MatchResult::fail()};
    rest = skipWS(afterName);

    if (!rest.starts_with("(")) return {source, MatchResult::fail()};
    rest = rest.substr(1);

    // 解析参数列表（每个参数都是表达式）
    std::vector<std::string> argNames;
    std::vector<Operand> argOperands;
    std::vector<std::unique_ptr<IRCommand>> irSet;

    while (true) {
        rest = skipWS(rest);
        if (rest.empty()) break;
        if (rest.starts_with(")")) {
            rest = rest.substr(1);
            break;
        }
        if (rest.starts_with(",")) {
            rest = rest.substr(1);
            continue;
        }

        // 尝试用 ExpressionItem 解析参数（支持 p.x, a+b 等复杂表达式）
        ExpressionItem exprItem;
        auto [exprRest, exprResult] = exprItem.match(rest);
        if (exprResult.state == MatchResult::State::SUCCESS) {
            // 从 IR 中找到最后的临时变量（优先于 AST 字面量值）
            std::string argName;
            for (auto it = exprResult.irSet.rbegin(); it != exprResult.irSet.rend(); ++it) {
                if (auto* alloca = dynamic_cast<AllocaInst*>(it->get())) {
                    argName = alloca->varName();
                    break;
                }
            }
            // Fallback: use literal value from AST
            if (argName.empty() && exprResult.objectTree) {
                if (auto* lit = dynamic_cast<LiteralNode*>(exprResult.objectTree.get())) {
                    argName = lit->value;
                    // 数字字面量用立即数操作数
                    if (lit->literalType != nullptr &&
                        (lit->literalType == SymbolTable::instance().intType() ||
                         lit->literalType == SymbolTable::instance().doubleType() ||
                         lit->literalType == SymbolTable::instance().boolType())) {
                        argNames.push_back(argName);
                        if (lit->literalType == SymbolTable::instance().doubleType()) {
                            argOperands.push_back(Operand::immDouble(std::stod(lit->value)));
                        } else {
                            argOperands.push_back(Operand::imm(
                                static_cast<uint64_t>(std::stoll(lit->value))));
                        }
                        for (auto& ir : exprResult.irSet) irSet.push_back(std::move(ir));
                        rest = exprRest;
                        continue;
                    }
                }
            }
            if (!argName.empty()) {
                argNames.push_back(argName);
                argOperands.push_back(Operand::sym(argName));
            }
            for (auto& ir : exprResult.irSet) irSet.push_back(std::move(ir));
            rest = exprRest;
        } else {
            // Fallback: try simple literal/number/id extraction
            auto [numVal, afterNum] = item_util::extractNumber(rest);
            if (!numVal.empty()) {
                argNames.push_back(numVal);
                if (numVal.find('.') != std::string::npos) {
                    argOperands.push_back(Operand::immDouble(std::stod(numVal)));
                } else {
                    argOperands.push_back(Operand::imm(
                        static_cast<uint64_t>(std::stoll(numVal))));
                }
                rest = afterNum;
                continue;
            }
            auto [strArg, afterStr] = item_util::extractStringLiteral(rest);
            if (!strArg.empty()) {
                argNames.push_back(strArg);
                argOperands.push_back(Operand::sym(strArg));
                rest = afterStr;
                continue;
            }
            auto [idArg, afterId] = extractId(rest);
            if (!idArg.empty()) {
                argNames.push_back(idArg);
                argOperands.push_back(Operand::sym(idArg));
                rest = afterId;
                continue;
            }
            rest = rest.substr(1);
        }
    }

    // 跳过尾部分号
    rest = skipWS(rest);
    if (rest.starts_with(";")) rest = rest.substr(1);

    // --- comptime 检查：查表并立即执行 ---
    auto* comptimeFn = SymbolTable::instance().lookupComptime(funcName);
    if (comptimeFn) {
        std::vector<std::string> strArgs;
        for (auto& op : argOperands) {
            std::string val;
            if (op.type == Operand::Type::SYMBOL && !op.name.empty()) {
                val = (op.name.front() == '"')
                    ? op.name.substr(1, op.name.size() - 2) : op.name;
            } else if (op.type == Operand::Type::IMMEDIATE) {
                val = std::to_string(op.value);
            }
            strArgs.push_back(val);
        }
        (*comptimeFn)(strArgs);
        // comptime 函数不产生运行时 IR
        auto ast = std::make_unique<CallExprNode>();
        ast->funcName = funcName;
        return {rest, MatchResult::success(std::move(ast), {}, {})};
    }

    // 构造 AST
    auto node = std::make_unique<CallExprNode>();
    node->funcName = funcName;
    node->argNames = std::move(argNames);

    // 辅助：生成 CALL IR 到指定向量
    auto emitCallTo = [](const std::string& fn, std::vector<Operand> args,
                         std::vector<std::unique_ptr<IRCommand>>& dst) {
        CallHandler ch(fn, std::move(args));
        collectIRTree(ch, dst);
    };

    // 字符串插值展开（仅 Print/PrintLine）
    if ((funcName == "Print" || funcName == "PrintLine") && !argOperands.empty()) {
        bool hasInterp = false;
        for (auto& aop : argOperands) {
            if (aop.type == Operand::Type::SYMBOL && item_util::hasInterpolation(aop.name)) {
                hasInterp = true; break;
            }
        }
        if (hasInterp) {
            std::vector<std::unique_ptr<IRCommand>> expandedIR;
            for (auto& ir : irSet) {
                if (ir->opcode() != IROpcode::CALL)
                    expandedIR.push_back(std::move(ir));
            }
            for (size_t ai = 0; ai < argOperands.size(); ++ai) {
                auto& aop = argOperands[ai];
                bool isLastArg = (ai == argOperands.size() - 1);
                if (aop.type == Operand::Type::SYMBOL && item_util::hasInterpolation(aop.name)) {
                    auto segs = item_util::expandInterpolation(aop.name);
                    for (size_t si = 0; si < segs.size(); ++si) {
                        bool lastSeg = isLastArg && (si == segs.size() - 1);
                        std::string fn = (lastSeg && funcName == "PrintLine") ? "PrintLine" : "Print";
                        if (segs[si].isLiteral) {
                            std::string ls = "\"" + segs[si].text + "\"";
                            emitCallTo(fn, {Operand::sym(ls)}, expandedIR);
                        } else {
                            ExpressionItem ei;
                            auto [er, eres] = ei.match(segs[si].text);
                            if (eres.state == MatchResult::State::SUCCESS) {
                                for (auto& ir : eres.irSet) expandedIR.push_back(std::move(ir));
                                Operand eop = extractResultOp(eres);
                                emitCallTo(fn, {eop}, expandedIR);
                            } else {
                                emitCallTo(fn, {Operand::sym(segs[si].text)}, expandedIR);
                            }
                        }
                    }
                } else {
                    std::string fn = (isLastArg && funcName == "PrintLine") ? "PrintLine" : "Print";
                    emitCallTo(fn, {aop}, expandedIR);
                }
            }
            irSet = std::move(expandedIR);
        } else {
            emitCallTo(funcName, std::move(argOperands), irSet);
        }
    } else {
        emitCallTo(funcName, std::move(argOperands), irSet);
    }

    return {rest, MatchResult::success(std::move(node), {}, std::move(irSet))};
}

// ==================== MultiStatementItem ====================

std::pair<std::string, MatchResult> MultiStatementItem::match(const std::string& source) {
    auto rest = skipWS(source);

    // if 语句: if (condition) { body } [else { body }]
    if (rest.starts_with("if ")) {
        rest = rest.substr(3);
        rest = skipWS(rest);

        // Expect '('
        if (!rest.starts_with("(")) return {source, MatchResult::fail()};
        rest = rest.substr(1);

        // Parse condition expression
        ExpressionItem exprItem;
        auto [condRest, condResult] = exprItem.match(rest);
        if (condResult.state != MatchResult::State::SUCCESS)
            return {source, MatchResult::fail()};
        rest = condRest;

        // Expect ')'
        rest = skipWS(rest);
        if (!rest.starts_with(")")) return {source, MatchResult::fail()};
        rest = rest.substr(1);

        // Expect '{'
        rest = skipWS(rest);
        if (!rest.starts_with("{")) return {source, MatchResult::fail()};
        auto [thenBody, afterThen] = extractBracedBlock(rest);
        rest = afterThen;

        // Parse then-body statements
        auto thenStmts = parseStatements(thenBody);

        // Check for else
        rest = skipWS(rest);
        bool hasElse = rest.starts_with("else ");
        std::string elseBody;
        std::string afterElse;
        StatementsResult elseStmts;

        if (hasElse) {
            rest = rest.substr(5);
            rest = skipWS(rest);
            // else if chain: delegate to MultiStatementItem recursively
            if (rest.starts_with("if ")) {
                // Replace source with the "if ..." after "else " for recursive match
                // But we need to keep the original rest for continuing after
                auto [recurRest, recurResult] = MultiStatementItem().match(rest);
                if (recurResult.state == MatchResult::State::SUCCESS) {
                    for (auto& ir : recurResult.irSet) elseStmts.ir.push_back(std::move(ir));
                    if (recurResult.objectTree) elseStmts.nodes.push_back(std::move(recurResult.objectTree));
                    rest = recurRest;
                }
            } else if (rest.starts_with("{")) {
                auto [eb, ae] = extractBracedBlock(rest);
                elseStmts = parseStatements(eb);
                rest = ae;
            }
        }

        // Consume optional semicolon
        rest = skipWS(rest);
        if (rest.starts_with(";")) rest = rest.substr(1);

        // Generate IR via Handler tree
        std::vector<std::unique_ptr<IRCommand>> irSet;

        // Condition IR (from expression parsing)
        for (auto& ir : condResult.irSet) irSet.push_back(std::move(ir));

        Operand condOp = Operand::empty();
        if (condResult.objectTree) {
            if (auto* lit = dynamic_cast<LiteralNode*>(condResult.objectTree.get())) {
                if (lit->literalType == SymbolTable::instance().intType() ||
                    lit->literalType == SymbolTable::instance().doubleType()) {
                    condOp = Operand::imm(static_cast<uint64_t>(std::stoll(lit->value)));
                } else {
                    condOp = Operand::sym(lit->value);
                }
            }
        }
        if (condOp.type == Operand::Type::REGISTER && condOp.name.empty()) {
            for (auto it = irSet.rbegin(); it != irSet.rend(); ++it) {
                if (auto* alloca = dynamic_cast<AllocaInst*>(it->get())) {
                    condOp = Operand::sym(alloca->varName());
                    break;
                }
            }
        }

        auto thenHandlers = wrapIR(thenStmts.ir);
        auto elseHandlers = wrapIR(elseStmts.ir);
        LabelGen labels;
        IfElseHandler ifh(condOp, std::move(thenHandlers),
                          std::move(elseHandlers), labels);
        collectIRTree(ifh, irSet);

        auto node = std::make_unique<ASTNode>(ASTNode::Kind::IfElse);
        return {rest, MatchResult::success(std::move(node), {}, std::move(irSet))};
    }

    // while 语句: while (condition) { body }
    if (rest.starts_with("while ")) {
        rest = rest.substr(6);
        rest = skipWS(rest);

        // Expect '('
        if (!rest.starts_with("(")) return {source, MatchResult::fail()};
        rest = rest.substr(1);

        // Parse condition expression
        ExpressionItem exprItem;
        auto [condRest, condResult] = exprItem.match(rest);
        if (condResult.state != MatchResult::State::SUCCESS)
            return {source, MatchResult::fail()};
        rest = condRest;

        // Expect ')'
        rest = skipWS(rest);
        if (!rest.starts_with(")")) return {source, MatchResult::fail()};
        rest = rest.substr(1);

        // Expect '{'
        rest = skipWS(rest);
        if (!rest.starts_with("{")) return {source, MatchResult::fail()};
        auto [loopBody, afterBody] = extractBracedBlock(rest);
        rest = afterBody;

        // Parse body statements
        auto bodyStmts = parseStatements(loopBody);

        // Consume optional semicolon
        rest = skipWS(rest);
        if (rest.starts_with(";")) rest = rest.substr(1);

        // Generate IR via WhileHandler
        std::vector<std::unique_ptr<IRCommand>> irSet;

        // Extract condOp BEFORE wrapIR consumes condResult.irSet
        Operand condOp = Operand::empty();
        if (condResult.objectTree) {
            if (auto* lit = dynamic_cast<LiteralNode*>(condResult.objectTree.get())) {
                if (lit->literalType == SymbolTable::instance().intType() ||
                    lit->literalType == SymbolTable::instance().doubleType()) {
                    condOp = Operand::imm(static_cast<uint64_t>(std::stoll(lit->value)));
                } else { condOp = Operand::sym(lit->value); }
            }
        }
        if (condOp.type == Operand::Type::REGISTER && condOp.name.empty()) {
            for (auto it = condResult.irSet.rbegin(); it != condResult.irSet.rend(); ++it) {
                if (auto* alloca = dynamic_cast<AllocaInst*>(it->get())) {
                    condOp = Operand::sym(alloca->varName()); break;
                }
            }
        }

        auto condHandlers = wrapIR(condResult.irSet);
        auto bodyHandlers = wrapIR(bodyStmts.ir);
        LabelGen labels;
        WhileHandler wh(std::move(condHandlers), condOp,
                        std::move(bodyHandlers), labels);
        collectIRTree(wh, irSet);

        auto node = std::make_unique<ASTNode>(ASTNode::Kind::WhileLoop);
        return {rest, MatchResult::success(std::move(node), {}, std::move(irSet))};
    }

    // for 语句: for (init; condition; update) { body }
    if (rest.starts_with("for ")) {
        rest = rest.substr(4);
        rest = skipWS(rest);

        // Expect '('
        if (!rest.starts_with("(")) return {source, MatchResult::fail()};
        rest = rest.substr(1);

        // --- Parse init clause ---
        rest = skipWS(rest);
        std::vector<std::unique_ptr<IRCommand>> initIR;
        VariableDeclItem varDeclItem;
        auto [initRest, initResult] = varDeclItem.match(rest);
        if (initResult.state == MatchResult::State::SUCCESS) {
            for (auto& ir : initResult.irSet) initIR.push_back(std::move(ir));
            rest = initRest;
        } else {
            // Expression init (e.g., i = 0 with pre-declared variable)
            ExpressionItem exprItem;
            auto [exprRest, exprResult] = exprItem.match(rest);
            if (exprResult.state == MatchResult::State::SUCCESS) {
                for (auto& ir : exprResult.irSet) initIR.push_back(std::move(ir));
                rest = exprRest;
            }
        }

        // VariableDeclItem may have already consumed the ';', so it's optional here
        rest = skipWS(rest);
        if (rest.starts_with(";")) rest = rest.substr(1);

        // --- Parse condition clause ---
        rest = skipWS(rest);
        ExpressionItem condExprItem;
        auto [condRest, condResult] = condExprItem.match(rest);
        bool hasCondition = condResult.state == MatchResult::State::SUCCESS;
        if (hasCondition) rest = condRest;

        // Consume optional separator ';'
        rest = skipWS(rest);
        if (rest.starts_with(";")) rest = rest.substr(1);

        // --- Parse update clause ---
        rest = skipWS(rest);
        ExpressionItem updateExprItem;
        auto [updateRest, updateResult] = updateExprItem.match(rest);
        bool hasUpdate = updateResult.state == MatchResult::State::SUCCESS;
        if (hasUpdate) rest = updateRest;

        // Expect ')'
        rest = skipWS(rest);
        if (!rest.starts_with(")")) return {source, MatchResult::fail()};
        rest = rest.substr(1);

        // Expect '{'
        rest = skipWS(rest);
        if (!rest.starts_with("{")) return {source, MatchResult::fail()};
        auto [loopBody, afterBody] = extractBracedBlock(rest);
        rest = afterBody;

        // Parse body statements
        auto bodyStmts = parseStatements(loopBody);

        // Consume optional semicolon
        rest = skipWS(rest);
        if (rest.starts_with(";")) rest = rest.substr(1);

        // Generate IR
        std::vector<std::unique_ptr<IRCommand>> irSet;

        std::string loopLabel = "_for_" + std::to_string(nextLabelId);
        std::string contLabel = "_fcont_" + std::to_string(nextLabelId);
        std::string endLabel = "_fend_" + std::to_string(nextLabelId++);

        for (auto& ir : initIR) irSet.push_back(std::move(ir));
        irSet.push_back(std::make_unique<LabelInst>(loopLabel));

        if (hasCondition) {
            for (auto& ir : condResult.irSet) irSet.push_back(std::move(ir));
            Operand condOp = Operand::empty();
            if (condResult.objectTree) {
                if (auto* lit = dynamic_cast<LiteralNode*>(condResult.objectTree.get())) {
                    if (lit->literalType == SymbolTable::instance().intType() ||
                        lit->literalType == SymbolTable::instance().doubleType())
                        condOp = Operand::imm(static_cast<uint64_t>(std::stoll(lit->value)));
                    else condOp = Operand::sym(lit->value);
                }
            }
            if (condOp.type == Operand::Type::REGISTER && condOp.name.empty())
                for (auto it = irSet.rbegin(); it != irSet.rend(); ++it)
                    if (auto* a = dynamic_cast<AllocaInst*>(it->get()))
                        { condOp = Operand::sym(a->varName()); break; }
            irSet.push_back(std::make_unique<BrCondNotInst>(condOp, Operand::label(endLabel)));
        }
        for (auto& ir : bodyStmts.ir) irSet.push_back(std::move(ir));
        irSet.push_back(std::make_unique<LabelInst>(contLabel));
        if (hasUpdate)
            for (auto& ir : updateResult.irSet) irSet.push_back(std::move(ir));
        irSet.push_back(std::make_unique<OneAddrInst>(IROpcode::BR, Operand::label(loopLabel)));
        irSet.push_back(std::make_unique<LabelInst>(endLabel));

        auto node = std::make_unique<ASTNode>(ASTNode::Kind::ForLoop);
        return {rest, MatchResult::success(std::move(node), {}, std::move(irSet))};
    }

    // enum 声明: enum Name { A, B, C } 或 enum Name { A = 0, B = 5 }
    if (rest.starts_with("enum ")) {
        rest = rest.substr(5);
        rest = skipWS(rest);

        auto [enumName, afterName] = extractId(rest);
        if (enumName.empty()) return {source, MatchResult::fail()};
        rest = skipWS(afterName);

        if (!rest.starts_with("{")) return {source, MatchResult::fail()};
        auto [body, afterBody] = extractBracedBlock(rest);
        rest = afterBody;

        // 注册枚举类型
        auto& sym = SymbolTable::instance();
        auto enumType = std::make_unique<Type>(Type::Kind::Enum, enumName, 4);
        auto* enumTypePtr = sym.registerOwnedType(enumName, std::move(enumType));

        // 解析枚举成员
        std::vector<std::unique_ptr<IRCommand>> irSet;
        std::string inner = skipWS(body);
        int64_t currentValue = 0;

        while (!inner.empty()) {
            inner = skipWS(inner);
            if (inner.empty()) break;

            auto [memberName, afterMember] = extractId(inner);
            if (memberName.empty()) break;
            inner = afterMember;
            inner = skipWS(inner);

            // 可选显式值
            if (inner.starts_with("=")) {
                inner = inner.substr(1);
                inner = skipWS(inner);
                auto [numVal, afterNum] = item_util::extractNumber(inner);
                if (!numVal.empty()) {
                    currentValue = std::stoll(numVal);
                    inner = afterNum;
                    inner = skipWS(inner);
                }
            }

            // 注册为前缀变量: EnumName_MemberName
            std::string varName = enumName + "_" + memberName;
            irSet.push_back(std::make_unique<AllocaInst>(varName));
            irSet.push_back(std::make_unique<TwoAddrInst>(
                IROpcode::MOV, Operand::sym(varName),
                Operand::imm(static_cast<uint64_t>(currentValue))));

            // 也注册为枚举类型的 StaticField
            MemberInfo mi;
            mi.name = memberName;
            mi.kind = MemberKind::StaticField;
            mi.hasDefaultValue = true;
            mi.type = sym.intType();
            enumTypePtr->addMember(memberName, mi);

            // 跳过逗号
            if (inner.starts_with(",")) {
                inner = inner.substr(1);
            }

            ++currentValue;
        }

        // 跳过可选分号
        rest = skipWS(rest);
        if (rest.starts_with(";")) rest = rest.substr(1);

        auto node = std::make_unique<ASTNode>(ASTNode::Kind::Block);
        return {rest, MatchResult::success(std::move(node), {}, std::move(irSet))};
    }

    // class 声明 — 委托给 ClassDeclItem
    if (rest.starts_with("class ") || rest.starts_with("abstract class ")) {
        ClassDeclItem classItem;
        return classItem.match(source);
    }

    // function 声明 — 委托给 FunctionDeclItem
    if (rest.starts_with("function ")) {
        FunctionDeclItem funcItem;
        return funcItem.match(source);
    }

    // grammar 声明 — 委托给 GrammarDeclItem
    if (rest.starts_with("grammar ")) {
        GrammarDeclItem grammarItem;
        return grammarItem.match(source);
    }

    // extern 声明 — 委托给 ExternDeclItem
    if (rest.starts_with("extern ")) {
        ExternDeclItem extItem;
        return extItem.match(source);
    }

    // export 块：切换到指定 Language 解析 body
    if (rest.starts_with("export ")) {
        rest = rest.substr(7);
        rest = skipWS(rest);

        auto [langName, afterName] = extractId(rest);
        if (langName.empty()) return {source, MatchResult::fail()};
        rest = skipWS(afterName);

        if (!rest.starts_with("{")) return {source, MatchResult::fail()};
        auto [body, afterBody] = extractBracedBlock(rest);
        rest = afterBody;

        // 在编译器上下文中切换 Language 作用域
        auto& sym = SymbolTable::instance();
        auto* targetLang = sym.lookupLanguage(langName);
        if (targetLang) {
            // 用目标 Language::parseNext() 循环解析 body
            std::vector<std::unique_ptr<IRCommand>> targetIR;
            std::string remaining = body;
            size_t loopGuard = 0;
            while (!remaining.empty() && loopGuard++ < 50000) {
                auto [nextRest, mr] = targetLang->parseNext(remaining);
                if (mr.state == MatchResult::State::SUCCESS) {
                    for (auto& ir : mr.irSet) targetIR.push_back(std::move(ir));
                    for (auto& ir : mr.handlerTree) {
                        collectIRTree(*ir, targetIR);
                    }
                    remaining = nextRest;
                } else {
                    remaining = skipWS(remaining);
                    if (!remaining.empty()) remaining = remaining.substr(1);
                }
            }

            rest = skipWS(rest);
            if (rest.starts_with(";")) rest = rest.substr(1);

            auto node = std::make_unique<ASTNode>(ASTNode::Kind::Export);
            return {rest, MatchResult::success(std::move(node), {}, std::move(targetIR))};
        } else {
            std::cerr << "[export] Language '" << langName << "' not found\n";
            return {source, MatchResult::fail()};
        }
    }

    // namespace 声明
    if (rest.starts_with("namespace ")) {
        rest = rest.substr(10);
        rest = skipWS(rest);

        auto [nsName, afterName] = extractId(rest);
        if (nsName.empty()) return {source, MatchResult::fail()};
        rest = skipWS(afterName);

        if (!rest.starts_with("{")) return {source, MatchResult::fail()};
        auto [body, afterBody] = extractBracedBlock(rest);
        rest = afterBody;

        // 支持嵌套命名空间：拆分 :: 并逐层进入
        int scopesToLeave = 0;

        std::string scopeName = nsName;
        while (!scopeName.empty()) {
            auto pos = scopeName.find("::");
            std::string part = scopeName.substr(0, pos);
            SymbolTable::instance().enterNamespace(part);
            ++scopesToLeave;
            if (pos == std::string::npos) break;
            scopeName = scopeName.substr(pos + 2);
        }

        // 解析 body
        auto bodyStmts = parseStatements(body);

        // 弹出作用域
        while (scopesToLeave-- > 0) {
            SymbolTable::popScope();
        }

        // 跳过可选分号
        rest = skipWS(rest);
        if (rest.starts_with(";")) rest = rest.substr(1);

        auto node = std::make_unique<ASTNode>(ASTNode::Kind::Block);
        return {rest, MatchResult::success(std::move(node), {}, std::move(bodyStmts.ir))};
    }

    return {source, MatchResult::fail()};
}

// ==================== ClassDeclItem ====================

std::pair<std::string, MatchResult> ClassDeclItem::match(const std::string& source) {
    // 暂时委托给 PrepareCommand 的 ClassDeclItem
    auto rest = skipWS(source);

    if (rest.starts_with("abstract class ")) {
        rest = rest.substr(15);
    } else if (rest.starts_with("class ")) {
        rest = rest.substr(6);
    } else {
        return {source, MatchResult::fail()};
    }
    rest = skipWS(rest);

    // Extract class name
    auto [className, afterName] = extractId(rest);
    if (className.empty()) return {source, MatchResult::fail()};
    rest = afterName;
    rest = skipWS(rest);

    // 泛型参数: <T : Constraint, U> — Phase1 已注册，此阶段跳过并临时注册到符号表
    std::vector<std::string> tempRegisteredParams;
    auto& sym = SymbolTable::instance();
    if (rest.starts_with("<")) {
        auto [params, afterParams] = parseTypeParams(rest);
        rest = afterParams;
        rest = skipWS(rest);
        for (auto& [pname, pfilter] : params) {
            if (!sym.hasType(pname)) {
                auto gt = std::make_unique<Type>(Type::Kind::Generic, pname, 0);
                gt->setConstraint(std::move(pfilter));
                sym.registerOwnedType(pname, std::move(gt));
                tempRegisteredParams.push_back(pname);
            }
        }
    }

    // Skip extends / implements (type info already registered in Phase 1)
    if (rest.starts_with("extends ")) {
        rest = rest.substr(8);
        rest = skipWS(rest);
        auto [parent, after] = extractId(rest);
        if (!parent.empty()) { rest = after; rest = skipWS(rest); }
    }
    if (rest.starts_with("implements ")) {
        rest = rest.substr(11);
        rest = skipWS(rest);
        while (true) {
            auto [iface, after] = extractId(rest);
            if (iface.empty()) break;
            rest = skipWS(after);
            if (rest.starts_with(",")) rest = rest.substr(1);
            else break;
            rest = skipWS(rest);
        }
    }

    // Expect '{'
    rest = skipWS(rest);
    if (!rest.starts_with("{")) return {source, MatchResult::fail()};

    auto [body, afterBody] = extractBracedBlock(rest);
    rest = afterBody;
    rest = skipWS(rest);
    if (rest.starts_with(";")) rest = rest.substr(1);

    // Parse field declarations from body
    std::vector<std::unique_ptr<IRCommand>> irSet;
    auto* classType = sym.lookupType(className);

    irSet.push_back(std::make_unique<OneAddrInst>(
        IROpcode::CLASS_BEGIN, Operand::sym(className)));

    // Parse field declarations and method definitions
    std::string inner = skipWS(body);
    VariableDeclItem varDeclItem;
    Visibility currentVis = Visibility::Public;
    while (!inner.empty()) {
        inner = skipWS(inner);
        if (inner.empty()) break;

        // 可见性标记
        if (inner.starts_with("public:")) {
            currentVis = Visibility::Public;
            inner = inner.substr(7);
            continue;
        }
        if (inner.starts_with("private:")) {
            currentVis = Visibility::Private;
            inner = inner.substr(8);
            continue;
        }
        if (inner.starts_with("protected:")) {
            currentVis = Visibility::Protected;
            inner = inner.substr(10);
            continue;
        }

        // 属性定义: property Type name { get {...} set {...} }
        if (inner.starts_with("property ")) {
            std::string propRest = inner.substr(9);
            propRest = skipWS(propRest);
            auto [propTypeName, afterPropType] = extractId(propRest);
            propRest = skipWS(afterPropType);
            auto [propName, afterPropName] = extractId(propRest);
            if (!propTypeName.empty() && !propName.empty()) {
                propRest = skipWS(afterPropName);
                if (propRest.starts_with("{")) {
                    auto [propBody, afterPropBlock] = extractBracedBlock(propRest);
                    propRest = skipWS(afterPropBlock);
                    if (propRest.starts_with(";")) propRest = propRest.substr(1);

                    // Register property member
                    if (classType) {
                        MemberInfo mi;
                        mi.name = propName;
                        mi.kind = MemberKind::Property;
                        mi.visibility = currentVis;
                        mi.type = sym.lookupType(propTypeName);
                        classType->addMember(propName, mi);
                    }

                    // Parse get/set blocks
                    std::string getBody, setBody;
                    std::string pb = skipWS(propBody);
                    while (!pb.empty()) {
                        pb = skipWS(pb);
                        if (pb.starts_with("get")) {
                            pb = pb.substr(3);
                            pb = skipWS(pb);
                            if (pb.starts_with("{")) {
                                auto [gb, afterGb] = extractBracedBlock(pb);
                                getBody = gb;
                                pb = afterGb;
                            }
                        } else if (pb.starts_with("set")) {
                            pb = pb.substr(3);
                            pb = skipWS(pb);
                            if (pb.starts_with("{")) {
                                auto [sb, afterSb] = extractBracedBlock(pb);
                                setBody = sb;
                                pb = afterSb;
                            }
                        } else {
                            break;
                        }
                    }

                    // Generate getter: ClassName.get_propName(this) -> retval
                    if (!getBody.empty()) {
                        std::string fullGetterName = className + ".get_" + propName;
                        std::string endLabel = "_fend_" + fullGetterName;
                        std::string entryLabel = "_func_" + fullGetterName;
                        irSet.push_back(std::make_unique<OneAddrInst>(
                            IROpcode::BR, Operand::label(endLabel)));
                        irSet.push_back(std::make_unique<LabelInst>(entryLabel));
                        auto savedClass = g_currentClass;
                        g_currentClass = classType;
                        auto getterStmts = parseStatements(getBody);
                        g_currentClass = savedClass;
                        irSet.push_back(std::make_unique<OneAddrInst>(
                            IROpcode::POP, Operand::sym("this")));
                        for (auto& ir : getterStmts.ir) irSet.push_back(std::move(ir));
                        bool hasRet = !irSet.empty() && irSet.back()->opcode() == IROpcode::RET;
                        if (!hasRet) {
                            irSet.push_back(std::make_unique<OneAddrInst>(
                                IROpcode::PUSH, Operand::imm(0)));
                            irSet.push_back(std::make_unique<OneAddrInst>(
                                IROpcode::RET, Operand::empty()));
                        }
                        irSet.push_back(std::make_unique<LabelInst>(endLabel));
                    }

                    // Generate setter: ClassName.set_propName(this, value)
                    if (!setBody.empty()) {
                        std::string fullSetterName = className + ".set_" + propName;
                        std::string endLabel = "_fend_" + fullSetterName;
                        std::string entryLabel = "_func_" + fullSetterName;
                        irSet.push_back(std::make_unique<OneAddrInst>(
                            IROpcode::BR, Operand::label(endLabel)));
                        irSet.push_back(std::make_unique<LabelInst>(entryLabel));
                        auto savedClass = g_currentClass;
                        g_currentClass = classType;
                        auto setterStmts = parseStatements(setBody);
                        g_currentClass = savedClass;
                        irSet.push_back(std::make_unique<OneAddrInst>(
                            IROpcode::POP, Operand::sym("this")));
                        irSet.push_back(std::make_unique<OneAddrInst>(
                            IROpcode::POP, Operand::sym("value")));
                        for (auto& ir : setterStmts.ir) irSet.push_back(std::move(ir));
                        bool hasRet = !irSet.empty() && irSet.back()->opcode() == IROpcode::RET;
                        if (!hasRet) {
                            irSet.push_back(std::make_unique<OneAddrInst>(
                                IROpcode::PUSH, Operand::imm(0)));
                            irSet.push_back(std::make_unique<OneAddrInst>(
                                IROpcode::RET, Operand::empty()));
                        }
                        irSet.push_back(std::make_unique<LabelInst>(endLabel));
                    }
                    inner = propRest;
                    continue;
                }
            }
        }

        // 方法定义: function [returnType] name(params) { body }
        if (inner.starts_with("function ")) {
            std::string funcRest = inner.substr(9);
            funcRest = skipWS(funcRest);

            // 提取可能存在的返回类型和函数名（同 FunctionDeclItem 逻辑）
            auto [word1, after1] = extractId(funcRest);
            if (word1.empty()) break;
            funcRest = skipWS(after1);

            // 跳过泛型参数 <T>（可能在函数名和括号之间）
            if (funcRest.starts_with("<")) {
                auto [_, afterGen] = parseTypeParams(funcRest);
                funcRest = afterGen;
                funcRest = skipWS(funcRest);
            }

            std::string methodName;
            auto [word2, after2] = extractId(funcRest);
            if (!word2.empty()) {
                // word1 是返回类型，word2 是方法名
                methodName = word2;
                funcRest = skipWS(after2);
            } else {
                // word1 是方法名（无返回类型）
                methodName = word1;
            }

            if (methodName.empty()) break;

            if (!funcRest.starts_with("(")) break;
            funcRest = funcRest.substr(1);

            // 解析参数
            std::vector<std::string> methodParams;
            while (true) {
                funcRest = skipWS(funcRest);
                if (funcRest.empty()) break;
                if (funcRest.starts_with(")")) { funcRest = funcRest.substr(1); break; }
                if (funcRest.starts_with(",")) { funcRest = funcRest.substr(1); continue; }

                auto [pType, afterPType] = extractId(funcRest);
                if (pType.empty()) break;
                auto afterPTypeWS = skipWS(afterPType);
                auto [pName, afterPName] = extractId(afterPTypeWS);
                if (!pName.empty()) {
                    methodParams.push_back(pName);
                    funcRest = afterPName;
                } else {
                    methodParams.push_back(pType);
                    funcRest = afterPType;
                }
            }

            // 跳过 -> ReturnType
            funcRest = skipWS(funcRest);
            if (funcRest.starts_with("->")) {
                funcRest = funcRest.substr(2);
                funcRest = skipWS(funcRest);
                auto [_, afterRet] = extractId(funcRest);
                funcRest = afterRet;
            }

            // 解析方法体 或 抽象方法声明
            funcRest = skipWS(funcRest);
            if (funcRest.starts_with(";")) {
                // 抽象方法声明（无方法体）
                funcRest = funcRest.substr(1);
                if (classType) {
                    MemberInfo mi;
                    mi.name = methodName;
                    mi.kind = MemberKind::Method;
                    mi.visibility = currentVis;
                    mi.isAbstract = true;
                    for (size_t pi = 0; pi < methodParams.size(); ++pi) {
                        mi.paramTypes.push_back(nullptr);
                    }
                    classType->addMember(methodName, mi);
                }
                inner = funcRest;
                continue;
            }
            if (!funcRest.starts_with("{")) break;
            auto [methodBody, afterMethodBlock] = extractBracedBlock(funcRest);
            funcRest = afterMethodBlock;
            funcRest = skipWS(funcRest);
            if (funcRest.starts_with(";")) funcRest = funcRest.substr(1);

            // 注册方法成员
            if (classType) {
                MemberInfo mi;
                mi.name = methodName;
                mi.kind = MemberKind::Method;
                mi.visibility = currentVis;
                for (size_t pi = 0; pi < methodParams.size(); ++pi) {
                    mi.paramTypes.push_back(nullptr); // 类型稍后推断
                }
                classType->addMember(methodName, mi);
            }

            // 生成方法 IR
            std::string fullMethodName = className + "." + methodName;
            std::string endLabel = "_fend_" + fullMethodName;
            std::string entryLabel = "_func_" + fullMethodName;

            // BR 跳过方法体
            irSet.push_back(std::make_unique<OneAddrInst>(
                IROpcode::BR, Operand::label(endLabel)));

            // 方法入口
            irSet.push_back(std::make_unique<LabelInst>(entryLabel));

            // 设置类上下文
            auto savedClass = g_currentClass;
            g_currentClass = classType;

            // 解析方法体
            auto bodyStmts = parseStatements(methodBody);

            // 恢复类上下文
            g_currentClass = savedClass;

            // POP 参数（第一个是 this）
            irSet.push_back(std::make_unique<OneAddrInst>(
                IROpcode::POP, Operand::sym("this")));
            for (const auto& pname : methodParams) {
                irSet.push_back(std::make_unique<OneAddrInst>(
                    IROpcode::POP, Operand::sym(pname)));
            }

            // 方法体 IR
            for (auto& ir : bodyStmts.ir) irSet.push_back(std::move(ir));

            // 隐式 return
            bool hasRet = false;
            if (!irSet.empty() && irSet.back()->opcode() == IROpcode::RET) hasRet = true;
            if (!hasRet) {
                irSet.push_back(std::make_unique<OneAddrInst>(
                    IROpcode::PUSH, Operand::imm(0)));
                irSet.push_back(std::make_unique<OneAddrInst>(
                    IROpcode::RET, Operand::empty()));
            }

            irSet.push_back(std::make_unique<LabelInst>(endLabel));

            inner = funcRest;
            continue;
        }

        // 字段声明
        auto [innerRest, varResult] = varDeclItem.match(inner);
        if (varResult.state == MatchResult::State::SUCCESS && varResult.objectTree) {
            if (auto* varNode = dynamic_cast<VariableDeclNode*>(varResult.objectTree.get())) {
                if (classType) {
                    MemberInfo mi;
                    mi.name = varNode->varName;
                    mi.kind = MemberKind::Field;
                    mi.visibility = currentVis;
                    if (!varNode->typeName.empty()) {
                        mi.type = sym.lookupType(varNode->typeName);
                        if (!mi.type) {
                            if (varNode->typeName == "int")    mi.type = sym.intType();
                            if (varNode->typeName == "long")   mi.type = sym.longType();
                            if (varNode->typeName == "uint")   mi.type = sym.uintType();
                            if (varNode->typeName == "float")  mi.type = sym.floatType();
                            if (varNode->typeName == "double") mi.type = sym.doubleType();
                            if (varNode->typeName == "bool")   mi.type = sym.boolType();
                            if (varNode->typeName == "char")   mi.type = sym.charType();
                            if (varNode->typeName == "str")    mi.type = sym.stringType();
                        }
                    }
                    classType->addMember(varNode->varName, mi);
                }
                irSet.push_back(std::make_unique<TwoAddrInst>(
                    IROpcode::FIELD,
                    Operand::sym(className),
                    Operand::sym(varNode->varName)));
                for (auto& ir : varResult.irSet) {
                    if (ir->opcode() == IROpcode::ALLOCA || ir->opcode() == IROpcode::MOV) {
                        irSet.push_back(std::move(ir));
                    }
                }
            }
            inner = innerRest;
            inner = skipWS(inner);
        } else {
            break;
        }
    }

    irSet.push_back(std::make_unique<OneAddrInst>(
        IROpcode::CLASS_END, Operand::sym(className)));

    // 具体类必须覆写父类/接口链上所有抽象方法
    if (classType && !classType->isAbstract()) {
        std::unordered_map<std::string, const MemberInfo*> allAbstract;
        for (auto* ancestor = classType->parent(); ancestor;
             ancestor = ancestor->parent()) {
            for (const auto& [mname, minfo] : ancestor->members()) {
                if (minfo.isAbstract && !allAbstract.contains(mname)) {
                    allAbstract[mname] = &minfo;
                }
            }
        }
        for (auto* iface : classType->interfaces()) {
            for (const auto& [mname, minfo] : iface->members()) {
                if (!allAbstract.contains(mname)) {
                    allAbstract[mname] = &minfo;
                }
            }
        }
        for (const auto& [mname, minfo] : allAbstract) {
            if (!classType->hasMember(mname)) {
                std::cerr << "错误: 具体类 '" << className
                          << "' 未覆写抽象成员 '" << mname << "'\n";
            }
        }
    }

    // 取消临时注册的泛型参数
    for (const auto& pname : tempRegisteredParams) {
        sym.unregisterType(pname);
    }

    auto node = std::make_unique<ASTNode>(ASTNode::Kind::ClassDecl);
    return {rest, MatchResult::success(std::move(node), {}, std::move(irSet))};
}

// ==================== GrammarDeclItem ====================

// --- Recursive-descent pattern parser ---
//
// Grammar:
//   choice   → sequence ('|' sequence)*
//   sequence → postfix*
//   postfix  → primary ('*' | '+' | '?')?
//   primary  → '(' choice ')' | '<' type '>' | '"' literal '"' | identifier

static GrammarPattern parseChoice(const std::string& s, size_t& pos);

// Forward: all helpers take (string, mutable pos) and return a GrammarPattern.

static GrammarPattern parsePrimary(const std::string& s, size_t& pos) {
    GrammarPattern pat;
    while (pos < s.size() && (s[pos] == ' ' || s[pos] == '\t' || s[pos] == '\n' || s[pos] == '\r'))
        ++pos;
    if (pos >= s.size()) return pat;

    // Group: '(' choice ')'
    if (s[pos] == '(') {
        ++pos;
        pat = parseChoice(s, pos);
        while (pos < s.size() && (s[pos] == ' ' || s[pos] == '\t')) ++pos;
        if (pos < s.size() && s[pos] == ')') ++pos;
        return pat;
    }

    // Token: <type>
    if (s[pos] == '<') {
        ++pos;
        size_t start = pos;
        while (pos < s.size() && s[pos] != '>') ++pos;
        pat.kind = GrammarPatternKind::Token;
        pat.value = s.substr(start, pos - start);
        if (pos < s.size() && s[pos] == '>') ++pos;
        return pat;
    }

    // Literal: "text"
    if (s[pos] == '"') {
        ++pos;
        size_t start = pos;
        while (pos < s.size() && s[pos] != '"') {
            if (s[pos] == '\\' && pos + 1 < s.size()) ++pos; // skip escaped
            ++pos;
        }
        pat.kind = GrammarPatternKind::Literal;
        pat.value = s.substr(start, pos - start);
        if (pos < s.size() && s[pos] == '"') ++pos;
        return pat;
    }

    // Identifier (rule reference)
    if (std::isalpha(static_cast<unsigned char>(s[pos])) || s[pos] == '_') {
        size_t start = pos;
        while (pos < s.size() &&
               (std::isalnum(static_cast<unsigned char>(s[pos])) || s[pos] == '_'))
            ++pos;
        pat.kind = GrammarPatternKind::Ref;
        pat.value = s.substr(start, pos - start);
        return pat;
    }

    ++pos; // skip unrecognized char
    return pat;
}

static GrammarPattern parsePostfix(const std::string& s, size_t& pos) {
    GrammarPattern pat = parsePrimary(s, pos);
    while (pos < s.size() && (s[pos] == ' ' || s[pos] == '\t')) ++pos;
    if (pos < s.size() && (s[pos] == '*' || s[pos] == '+' || s[pos] == '?')) {
        char quant = s[pos];
        ++pos;
        GrammarPattern rep;
        rep.kind = GrammarPatternKind::Repeat;
        rep.minRepeat = (quant == '+') ? 1 : 0;
        rep.maxRepeat = (quant == '?') ? 1 : -1;
        rep.subPatterns.push_back(std::move(pat));
        return rep;
    }
    return pat;
}

static GrammarPattern parseSequence(const std::string& s, size_t& pos) {
    std::vector<GrammarPattern> items;
    while (true) {
        while (pos < s.size() && (s[pos] == ' ' || s[pos] == '\t')) ++pos;
        if (pos >= s.size()) break;
        char c = s[pos];
        if (c == ')' || c == '|') break;
        items.push_back(parsePostfix(s, pos));
    }
    if (items.empty()) { GrammarPattern p; return p; }
    if (items.size() == 1) return std::move(items[0]);
    GrammarPattern p;
    p.kind = GrammarPatternKind::Group;
    p.subPatterns = std::move(items);
    return p;
}

static GrammarPattern parseChoice(const std::string& s, size_t& pos) {
    GrammarPattern left = parseSequence(s, pos);
    while (pos < s.size() && (s[pos] == ' ' || s[pos] == '\t')) ++pos;
    if (pos < s.size() && s[pos] == '|') {
        ++pos;
        GrammarPattern right = parseChoice(s, pos);
        GrammarPattern p;
        p.kind = GrammarPatternKind::Choice;
        p.subPatterns.push_back(std::move(left));
        p.subPatterns.push_back(std::move(right));
        return p;
    }
    return left;
}

// 解析 pattern 字符串为 GrammarPattern 列表
static std::vector<GrammarPattern> parsePattern(const std::string& pattern) {
    size_t pos = 0;
    auto root = parseChoice(pattern, pos);
    if (root.value.empty() && root.subPatterns.empty()) return {};
    return {std::move(root)};
}

std::pair<std::string, MatchResult> GrammarDeclItem::match(const std::string& source) {
    auto rest = skipWS(source);
    if (!rest.starts_with("grammar ")) return {source, MatchResult::fail()};
    rest = rest.substr(8);
    rest = skipWS(rest);

    auto [grammarName, afterName] = extractId(rest);
    if (grammarName.empty()) return {source, MatchResult::fail()};
    rest = afterName;
    rest = skipWS(rest);

    if (!rest.starts_with("{")) return {source, MatchResult::fail()};
    auto [body, afterBody] = extractBracedBlock(rest);
    rest = afterBody;
    rest = skipWS(rest);
    if (rest.starts_with(";")) rest = rest.substr(1);

    std::vector<std::unique_ptr<IRCommand>> irSet;

    // --- 第一遍：收集所有 item 名称和 pattern ---
    struct ItemDef { std::string treeName; std::string name; std::string pattern; };
    std::vector<ItemDef> itemDefs;

    std::string inner = skipWS(body);
    while (!inner.empty()) {
        inner = skipWS(inner);
        if (inner.empty()) break;
        if (!inner.starts_with("tree ")) break;
        inner = inner.substr(5); inner = skipWS(inner);
        auto [treeName, afterTree] = extractId(inner);
        if (treeName.empty()) break;
        inner = skipWS(afterTree);
        if (!inner.starts_with("{")) break;
        auto [treeBody, afterTreeBody] = extractBracedBlock(inner);
        inner = afterTreeBody;
        std::string treeInner = skipWS(treeBody);
        while (!treeInner.empty()) {
            treeInner = skipWS(treeInner);
            if (treeInner.empty()) break;
            if (!treeInner.starts_with("item ")) break;
            treeInner = treeInner.substr(5); treeInner = skipWS(treeInner);
            auto [itemName, afterItem] = extractId(treeInner);
            if (itemName.empty()) break;
            treeInner = skipWS(afterItem);
            if (!treeInner.starts_with("matches ")) break;
            treeInner = treeInner.substr(8); treeInner = skipWS(treeInner);
            // 提取 pattern
            std::string pattern;
            auto bracePos = treeInner.find('{');
            if (bracePos != std::string::npos) {
                pattern = treeInner.substr(0, bracePos);
                treeInner = treeInner.substr(bracePos);
            } else { pattern = treeInner; treeInner.clear(); }
            while (!pattern.empty() && (pattern.back() == ' ' || pattern.back() == '\t'))
                pattern.pop_back();
            itemDefs.push_back({treeName, itemName, pattern});
            // 跳过 { handler }
            treeInner = skipWS(treeInner);
            if (treeInner.starts_with("{")) {
                auto [_, ah] = extractBracedBlock(treeInner); treeInner = ah;
            }
        }
    }

    // --- 构建共享 GrammarDef（跨 item 交叉引用） ---
    GrammarDef sharedDef;
    sharedDef.name = grammarName;
    for (auto& id : itemDefs) {
        auto patterns = parsePattern(id.pattern);
        if (!patterns.empty()) {
            GrammarRule rule;
            rule.name = id.name;
            rule.patterns = std::move(patterns);
            sharedDef.rules.push_back(std::move(rule));
        }
    }

    // --- 第二遍：创建 Language/Tree/GrammarItem，共享 GrammarDef ---
    auto lang = std::make_unique<Language>(grammarName);
    auto tree = std::make_unique<Tree>("_grammar_");
    for (auto& id : itemDefs) {
        auto pat = parsePattern(id.pattern);
        if (!pat.empty()) {
            auto item = std::make_unique<GrammarItem>(id.name, std::move(pat[0]));
            item->shareDef(&sharedDef);
            tree->addRootEdge(std::move(item));
        }
    }
    lang->addTree(std::move(tree));

    // 注册 Language 到 SymbolTable
    SymbolTable::instance().registerLanguage(grammarName, std::move(lang));

    auto node = std::make_unique<ASTNode>(ASTNode::Kind::Grammar);
    return {rest, MatchResult::success(std::move(node), {}, std::move(irSet))};
}

// ==================== ExternDeclItem ====================

// 解析类型名 → IR 签名字符: int→i, double→d, string→s, void→v
static std::string typeToSig(const std::string& typeName) {
    if (typeName == "int") return "i";
    if (typeName == "double") return "d";
    if (typeName == "string") return "s";
    if (typeName == "void") return "v";
    return "i";
}

std::pair<std::string, MatchResult> ExternDeclItem::match(const std::string& source) {
    auto rest = skipWS(source);
    if (!rest.starts_with("extern ")) return {source, MatchResult::fail()};
    rest = rest.substr(7);
    rest = skipWS(rest);

    if (!rest.starts_with("{")) return {source, MatchResult::fail()};
    auto [body, afterBody] = extractBracedBlock(rest);
    rest = afterBody;
    rest = skipWS(rest);
    if (rest.starts_with(";")) rest = rest.substr(1);

    std::vector<std::unique_ptr<IRCommand>> irSet;
    std::string inner = skipWS(body);

    while (!inner.empty()) {
        inner = skipWS(inner);
        if (inner.empty()) break;

        // 跳过注释行
        if (inner.starts_with("//")) {
            auto nl = inner.find('\n');
            inner = (nl != std::string::npos) ? inner.substr(nl + 1) : "";
            continue;
        }

        // 解析: name(params): rettype ;
        auto [funcName, afterName] = extractId(inner);
        if (funcName.empty()) { inner = inner.substr(1); continue; }
        inner = skipWS(afterName);

        // 期望 (
        if (!inner.starts_with("(")) { inner = inner.substr(1); continue; }
        inner = inner.substr(1);

        // 解析参数类型列表
        std::string paramSigs;
        while (!inner.empty()) {
            inner = skipWS(inner);
            if (inner.starts_with(")")) break;
            if (inner.starts_with(",")) { inner = inner.substr(1); continue; }

            auto [paramName, afterParam] = extractId(inner);
            if (paramName.empty()) break;
            inner = skipWS(afterParam);

            if (inner.starts_with(":")) {
                inner = inner.substr(1);
                inner = skipWS(inner);
                auto [typeName, afterType] = extractId(inner);
                if (!typeName.empty()) {
                    paramSigs += typeToSig(typeName);
                    inner = skipWS(afterType);
                }
            }
        }
        if (inner.starts_with(")")) inner = inner.substr(1);
        inner = skipWS(inner);

        // 返回类型
        std::string retSig = "v";
        if (inner.starts_with(":")) {
            inner = inner.substr(1);
            inner = skipWS(inner);
            auto [retTypeName, afterRet] = extractId(inner);
            if (!retTypeName.empty()) {
                retSig = typeToSig(retTypeName);
                inner = skipWS(afterRet);
            }
        }

        // 期望 ; 结束
        inner = skipWS(inner);
        if (inner.starts_with(";")) inner = inner.substr(1);

        std::string sig = paramSigs + ":" + retSig;
        auto ext = std::make_unique<ExternInst>(funcName, sig);
        ext->parseSig();
        irSet.push_back(std::move(ext));
    }

    auto node = std::make_unique<ASTNode>(ASTNode::Kind::ExternDecl);
    return {rest, MatchResult::success(std::move(node), {}, std::move(irSet))};
}

// ==================== FunctionDeclItem ====================

std::pair<std::string, MatchResult> FunctionDeclItem::match(const std::string& source) {
    auto rest = skipWS(source);
    if (!rest.starts_with("function ")) return {source, MatchResult::fail()};
    rest = rest.substr(9);
    rest = skipWS(rest);

    // Parse return type (optional) and function name
    // function identity<T>(T value) -> T { body }
    // function int add(int a, int b) { body }
    auto [word1, after1] = extractId(rest);
    if (word1.empty()) return {source, MatchResult::fail()};
    rest = skipWS(after1);

    // 跳过泛型参数 <T, U : Constraint>（在函数名和左括号之间）
    if (rest.starts_with("<")) {
        auto [_, afterParams] = parseTypeParams(rest);
        rest = afterParams;
        rest = skipWS(rest);
    }

    std::string funcName;
    auto [word2, after2] = extractId(rest);
    if (!word2.empty()) {
        // word1 is return type, word2 is function name
        funcName = word2;
        rest = skipWS(after2);
        // 泛型参数也可能在返回类型+函数名之后: function T id<T>(...)
        if (rest.starts_with("<")) {
            auto [_, afterParams] = parseTypeParams(rest);
            rest = afterParams;
            rest = skipWS(rest);
        }
    } else {
        // word1 is function name (no explicit return type, or return type is T)
        funcName = word1;
    }

    // Parse (params)
    if (!rest.starts_with("(")) return {source, MatchResult::fail()};
    rest = rest.substr(1);

    std::vector<std::string> paramNames;
    while (true) {
        rest = skipWS(rest);
        if (rest.empty()) break;
        if (rest.starts_with(")")) { rest = rest.substr(1); break; }
        if (rest.starts_with(",")) { rest = rest.substr(1); continue; }

        auto [first, afterFirst] = extractId(rest);
        if (first.empty()) break;

        auto afterFirstWS = skipWS(afterFirst);
        auto [second, afterSecond] = extractId(afterFirstWS);

        if (!second.empty()) {
            // Typed param: "type name"
            paramNames.push_back(second);
            rest = afterSecond;
        } else {
            // Untyped param: just the name
            paramNames.push_back(first);
            rest = afterFirst;
        }
    }

    // 跳过 -> ReturnType（如果有）
    rest = skipWS(rest);
    if (rest.starts_with("->")) {
        rest = rest.substr(2);
        rest = skipWS(rest);
        auto [retType, afterRet] = extractId(rest);
        rest = afterRet;
        rest = skipWS(rest);
        // 可能还有泛型参数: function T id<T>(...) -> T
        if (rest.starts_with("<")) {
            auto [_, afterParams] = parseTypeParams(rest);
            rest = afterParams;
            rest = skipWS(rest);
        }
    }

    // Parse { body }
    if (!rest.starts_with("{")) {
        // Forward declaration without body, skip ;
        if (rest.starts_with(";")) rest = rest.substr(1);
        auto node = std::make_unique<FunctionDeclNode>();
        node->funcName = funcName;
        return {rest, MatchResult::success(std::move(node), {}, {})};
    }

    auto [body, afterBody] = extractBracedBlock(rest);
    rest = afterBody;
    rest = skipWS(rest);
    if (rest.starts_with(";")) rest = rest.substr(1);

    // Parse body statements
    auto bodyStmts = parseStatements(body);

    // Generate IR via Handler tree
    std::vector<std::unique_ptr<IRCommand>> irSet;

    std::string endLabel = "_fend_" + funcName;
    std::string entryLabel = "_func_" + funcName;

    BrHandler brEnd(endLabel);
    LabelHandler labEntry(entryLabel);
    collectIRTree(brEnd, irSet);
    collectIRTree(labEntry, irSet);

    for (const auto& pname : paramNames) {
        PopHandler ph(Operand::sym(pname));
        collectIRTree(ph, irSet);
    }

    // Body IR
    for (auto& ir : bodyStmts.ir) irSet.push_back(std::move(ir));

    // Implicit return (only if body doesn't already end with RET)
    bool hasRet = false;
    if (!irSet.empty()) {
        hasRet = irSet.back()->opcode() == IROpcode::RET;
    }
    if (!hasRet) {
        PushHandler push0(Operand::imm(0));
        RetHandler retH;
        collectIRTree(push0, irSet);
        collectIRTree(retH, irSet);
    }

    LabelHandler labEnd(endLabel);
    collectIRTree(labEnd, irSet);

    auto node = std::make_unique<FunctionDeclNode>();
    node->funcName = funcName;

    return {rest, MatchResult::success(std::move(node), {}, std::move(irSet))};
}

// ==================== TopLevelItem ====================

std::pair<std::string, MatchResult> TopLevelItem::match(const std::string& source) {
    auto rest = skipWS(source);

    // package 声明
    if (rest.starts_with("package ")) {
        size_t end = rest.find(';');
        if (end == std::string::npos) end = rest.find('\n');
        if (end != std::string::npos) {
            rest = rest.substr(end + 1);
        }
        return {rest, MatchResult::success(
            std::make_unique<ASTNode>(ASTNode::Kind::Package), {}, {})};
    }

    // import lang from "path" — 编译期导入 grammar 文件（必须在通用 import 之前）
    if (rest.starts_with("import lang from ")) {
        rest = rest.substr(17);
        rest = skipWS(rest);
        if (!rest.starts_with("\"")) return {source, MatchResult::fail()};
        rest = rest.substr(1);
        auto endQuote = rest.find('"');
        if (endQuote == std::string::npos) return {source, MatchResult::fail()};
        std::string filePath = rest.substr(0, endQuote);
        rest = rest.substr(endQuote + 1);
        rest = skipWS(rest);
        if (rest.starts_with(";")) rest = rest.substr(1);

        // 读取文件并解析其中的 grammar 定义
        std::ifstream ifs(filePath);
        if (ifs.is_open()) {
            std::string content((std::istreambuf_iterator<char>(ifs)),
                                std::istreambuf_iterator<char>());
            std::string remaining = content;
            GrammarDeclItem grammarItem;
            int grammarCount = 0;
            while (!remaining.empty()) {
                remaining = skipWS(remaining);
                if (remaining.empty()) break;
                auto [afterG, mr] = grammarItem.match(remaining);
                if (mr.state == MatchResult::State::SUCCESS) {
                    ++grammarCount;
                    remaining = afterG;
                } else {
                    break;
                }
            }
            std::cout << "[import lang] Loaded " << grammarCount
                      << " grammar(s) from " << filePath << "\n";
        } else {
            std::cerr << "[import lang] Cannot open: " << filePath << "\n";
        }

        return {rest, MatchResult::success(
            std::make_unique<ASTNode>(ASTNode::Kind::Import), {}, {})};
    }

    // import 声明
    if (rest.starts_with("import ")) {
        size_t end = rest.find(';');
        if (end == std::string::npos) end = rest.find('\n');
        if (end != std::string::npos) {
            rest = rest.substr(end + 1);
        }
        return {rest, MatchResult::success(
            std::make_unique<ASTNode>(ASTNode::Kind::Import), {}, {})};
    }

    // type_bridge 声明: type_bridge srcLang::srcType = dstLang::dstType;
    if (rest.starts_with("type_bridge ")) {
        rest = rest.substr(12);
        rest = skipWS(rest);
        auto [srcLang, afterSrc] = extractId(rest);
        rest = skipWS(afterSrc);
        if (!rest.starts_with("::")) return {source, MatchResult::fail()};
        rest = rest.substr(2);
        auto [srcType, afterSrcType] = extractId(rest);
        rest = skipWS(afterSrcType);
        if (!rest.starts_with("=")) return {source, MatchResult::fail()};
        rest = rest.substr(1);
        rest = skipWS(rest);
        auto [dstLang, afterDst] = extractId(rest);
        rest = skipWS(afterDst);
        if (!rest.starts_with("::")) return {source, MatchResult::fail()};
        rest = rest.substr(2);
        auto [dstType, afterDstType] = extractId(rest);
        rest = skipWS(afterDstType);
        if (rest.starts_with(";")) rest = rest.substr(1);

        SymbolTable::instance().addTypeBridge(srcLang, srcType, dstLang, dstType);

        return {rest, MatchResult::success(
            std::make_unique<ASTNode>(ASTNode::Kind::TypeBridge), {}, {})};
    }

    return {source, MatchResult::fail()};
}

// ==================== BlockItem ====================

std::pair<std::string, MatchResult> BlockItem::match(const std::string& source) {
    auto rest = skipWS(source);
    if (rest.empty() || rest[0] != '{') return {source, MatchResult::fail()};

    auto [body, after] = extractBracedBlock(rest);

    auto node = std::make_unique<BlockNode>();
    auto stmts = parseStatements(body);

    for (auto& n : stmts.nodes) node->statements.push_back(std::move(n));

    return {after, MatchResult::success(std::move(node), {}, std::move(stmts.ir))};
}

} // namespace es
