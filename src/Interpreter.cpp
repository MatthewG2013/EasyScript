#include "Interpreter.h"
#include "GrammarMatcher.h"
#include "SymbolTable.h"

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <sstream>
#include <stdexcept>

#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace es {

Interpreter::Interpreter() {
    // 注册内置函数
    registerBuiltin("PrintLine", [](Interpreter& vm) {
        if (!vm.stringLiterals().empty()) {
            std::string s = vm.popStringLiteral();
            if (s.size() >= 2 && s.front() == '"' && s.back() == '"') {
                s = s.substr(1, s.size() - 2);
            }
            std::cout << s << "\n";
        } else if (!vm._doubleStack.empty()) {
            double val = vm.popDouble();
            std::cout << val << "\n";
        } else {
            int64_t val = vm.pop();
            std::cout << val << "\n";
        }
    });

    registerBuiltin("Print", [](Interpreter& vm) {
        if (!vm.stringLiterals().empty()) {
            std::string s = vm.popStringLiteral();
            if (s.size() >= 2 && s.front() == '"' && s.back() == '"') {
                s = s.substr(1, s.size() - 2);
            }
            std::cout << s;
        } else if (!vm._doubleStack.empty()) {
            double val = vm.popDouble();
            std::cout << val;
        } else {
            int64_t val = vm.pop();
            std::cout << val;
        }
    });

    // 注册用户 Handler
    registerBuiltin("register_handler", [](Interpreter& vm) {
        auto handlerName = vm.popStringLiteral();
        if (handlerName.size() >= 2 && handlerName.front() == '"' && handlerName.back() == '"')
            handlerName = handlerName.substr(1, handlerName.size() - 2);
        // 注册一个占位 CodeBlockHandler（用户后续可通过 C++ 替换）
        auto placeholder = std::make_unique<CodeBlockHandler>(
            std::vector<std::unique_ptr<Handler>>());
        SymbolTable::instance().registerHandler(handlerName, std::move(placeholder));
        std::cout << "[Handler] Registered: " << handlerName << "\n";
        vm.push(1);
    });

    // 列出已注册 Handler
    registerBuiltin("list_handlers", [](Interpreter& vm) {
        auto& handlers = SymbolTable::instance().userHandlers();
        std::cout << "Registered handlers: " << handlers.size() << "\n";
        for (const auto& [name, h] : handlers) {
            std::cout << "  " << name << "\n";
        }
        vm.push(static_cast<int64_t>(handlers.size()));
    });

    // 注册 Language（用户 grammar / export 用）
    registerBuiltin("language_register", [](Interpreter& vm) {
        auto langName = vm.popStringLiteral();
        if (langName.size() >= 2 && langName.front() == '"' && langName.back() == '"')
            langName = langName.substr(1, langName.size() - 2);
        // 创建空 Language 并注册
        auto lang = std::make_unique<Language>(langName);
        SymbolTable::instance().registerLanguage(langName, std::move(lang));
        std::cout << "[Language] Registered: " << langName << "\n";
        vm.push(1);
    });

    // 列出已注册 Language
    registerBuiltin("language_list", [](Interpreter& vm) {
        auto& langs = SymbolTable::instance().languages();
        std::cout << "Registered languages: " << langs.size() << "\n";
        for (const auto& [name, lang] : langs) {
            std::cout << "  " << name << " (trees: "
                      << (lang ? std::to_string(lang->treeCount()) : "0") << ")\n";
        }
        vm.push(static_cast<int64_t>(langs.size()));
    });
}

void Interpreter::registerBuiltin(const std::string& name,
                                   std::function<void(Interpreter&)> handler) {
    _builtins[name] = std::move(handler);
}

bool Interpreter::execute(const std::vector<std::unique_ptr<IRCommand>>& irSet) {
    // Build label → IP mapping
    _labels.clear();
    for (size_t i = 0; i < irSet.size(); ++i) {
        if (irSet[i]->opcode() == IROpcode::LABEL) {
            auto* lab = dynamic_cast<const LabelInst*>(irSet[i].get());
            if (lab) {
                _labels[lab->name()] = i;
            }
        }
    }

    _ip = 0;
    while (_ip < irSet.size()) {
        executeOne(irSet[_ip].get());
        ++_ip;
    }
    return true;
}

void Interpreter::executeOne(const IRCommand* cmd) {
    switch (cmd->opcode()) {
        case IROpcode::MOV:
        case IROpcode::LOAD: {
            auto* inst = dynamic_cast<const TwoAddrInst*>(cmd);
            if (inst) {
                int64_t srcVal = 0;
                if (inst->src().isDouble) {
                    // double 立即数赋值
                    if (inst->dst().type == Operand::Type::SYMBOL) {
                        _doubleVars[inst->dst().name] = inst->src().doubleValue;
                    }
                    break;
                } else if (inst->src().type == Operand::Type::IMMEDIATE) {
                    srcVal = static_cast<int64_t>(inst->src().value);
                } else if (inst->src().type == Operand::Type::SYMBOL) {
                    if (!inst->src().name.empty() && inst->src().name.front() == '"') {
                        // 字符串字面量赋值给变量
                        if (inst->dst().type == Operand::Type::SYMBOL) {
                            _stringVars[inst->dst().name] = inst->src().name;
                        }
                    } else if (!inst->src().name.empty() &&
                               inst->src().name.find("_lambda_") == 0) {
                        // Lambda 函数引用赋值给变量
                        if (inst->dst().type == Operand::Type::SYMBOL) {
                            _funcRefs[inst->dst().name] = inst->src().name;
                        }
                    } else {
                        srcVal = getVariable(inst->src().name);
                    }
                }
                if (inst->dst().type == Operand::Type::SYMBOL) {
                    setVariable(inst->dst().name, srcVal);
                } else {
                    reg(inst->dst().name) = srcVal;
                }
            }
            break;
        }

        case IROpcode::ADD: {
            auto* inst = dynamic_cast<const ThreeAddrInst*>(cmd);
            if (inst) {
                int64_t a = getOperandValue(inst->src1());
                int64_t b = getOperandValue(inst->src2());
                setOperandValue(inst->dst(), a + b);
            }
            break;
        }

        case IROpcode::SUB: {
            auto* inst = dynamic_cast<const ThreeAddrInst*>(cmd);
            if (inst) {
                int64_t a = getOperandValue(inst->src1());
                int64_t b = getOperandValue(inst->src2());
                setOperandValue(inst->dst(), a - b);
            }
            break;
        }

        case IROpcode::MUL: {
            auto* inst = dynamic_cast<const ThreeAddrInst*>(cmd);
            if (inst) {
                int64_t a = getOperandValue(inst->src1());
                int64_t b = getOperandValue(inst->src2());
                setOperandValue(inst->dst(), a * b);
            }
            break;
        }

        case IROpcode::DIV: {
            auto* inst = dynamic_cast<const ThreeAddrInst*>(cmd);
            if (inst) {
                int64_t b = getOperandValue(inst->src2());
                if (b == 0) {
                    std::cerr << "运行时错误：除零\n";
                    return;
                }
                int64_t a = getOperandValue(inst->src1());
                setOperandValue(inst->dst(), a / b);
            }
            break;
        }

        case IROpcode::MOD: {
            auto* inst = dynamic_cast<const ThreeAddrInst*>(cmd);
            if (inst) {
                int64_t b = getOperandValue(inst->src2());
                if (b == 0) {
                    std::cerr << "运行时错误：模零\n";
                    return;
                }
                int64_t a = getOperandValue(inst->src1());
                setOperandValue(inst->dst(), a % b);
            }
            break;
        }

        case IROpcode::CMP_EQ: {
            auto* inst = dynamic_cast<const ThreeAddrInst*>(cmd);
            if (inst) {
                setOperandValue(inst->dst(),
                    getOperandValue(inst->src1()) == getOperandValue(inst->src2()));
            }
            break;
        }

        case IROpcode::CMP_NE: {
            auto* inst = dynamic_cast<const ThreeAddrInst*>(cmd);
            if (inst) {
                setOperandValue(inst->dst(),
                    getOperandValue(inst->src1()) != getOperandValue(inst->src2()));
            }
            break;
        }

        case IROpcode::CMP_LT: {
            auto* inst = dynamic_cast<const ThreeAddrInst*>(cmd);
            if (inst) {
                setOperandValue(inst->dst(),
                    getOperandValue(inst->src1()) < getOperandValue(inst->src2()));
            }
            break;
        }

        case IROpcode::CMP_LE: {
            auto* inst = dynamic_cast<const ThreeAddrInst*>(cmd);
            if (inst) {
                setOperandValue(inst->dst(),
                    getOperandValue(inst->src1()) <= getOperandValue(inst->src2()));
            }
            break;
        }

        case IROpcode::CMP_GT: {
            auto* inst = dynamic_cast<const ThreeAddrInst*>(cmd);
            if (inst) {
                setOperandValue(inst->dst(),
                    getOperandValue(inst->src1()) > getOperandValue(inst->src2()));
            }
            break;
        }

        case IROpcode::CMP_GE: {
            auto* inst = dynamic_cast<const ThreeAddrInst*>(cmd);
            if (inst) {
                setOperandValue(inst->dst(),
                    getOperandValue(inst->src1()) >= getOperandValue(inst->src2()));
            }
            break;
        }

        case IROpcode::BR: {
            auto* inst = dynamic_cast<const OneAddrInst*>(cmd);
            if (inst && inst->a().type == Operand::Type::LABEL) {
                auto it = _labels.find(inst->a().name);
                if (it != _labels.end()) {
                    _ip = it->second - 1; // ++_ip will land on target
                }
            }
            break;
        }

        case IROpcode::BR_COND_NOT: {
            auto* inst = dynamic_cast<const BrCondNotInst*>(cmd);
            if (inst) {
                int64_t cond = getOperandValue(inst->condition());
                if (cond == 0) {
                    auto it = _labels.find(inst->label().name);
                    if (it != _labels.end()) {
                        _ip = it->second - 1;
                    }
                }
            }
            break;
        }

        case IROpcode::BR_COND: {
            auto* inst = dynamic_cast<const BrCondNotInst*>(cmd);
            if (inst) {
                int64_t cond = getOperandValue(inst->condition());
                if (cond != 0) {
                    auto it = _labels.find(inst->label().name);
                    if (it != _labels.end()) {
                        _ip = it->second - 1;
                    }
                }
            }
            break;
        }

        case IROpcode::ALLOCA: {
            auto* inst = dynamic_cast<const AllocaInst*>(cmd);
            if (inst) {
                setVariable(inst->varName(), 0);
            }
            break;
        }

        case IROpcode::PUSH: {
            auto* inst = dynamic_cast<const OneAddrInst*>(cmd);
            if (inst) {
                push(getOperandValue(inst->a()));
            }
            break;
        }

        case IROpcode::POP: {
            auto* inst = dynamic_cast<const OneAddrInst*>(cmd);
            int64_t val = pop();
            if (inst && inst->a().type == Operand::Type::SYMBOL && !inst->a().name.empty()) {
                setVariable(inst->a().name, val);
            }
            break;
        }

        case IROpcode::CALL: {
            auto* inst = dynamic_cast<const CallInst*>(cmd);
            if (inst) {
                // Resolve lambda function references
                std::string effectiveFuncName = inst->funcName();
                auto refIt = _funcRefs.find(effectiveFuncName);
                if (refIt != _funcRefs.end()) {
                    effectiveFuncName = refIt->second;
                }
                // Check for user-defined function first
                std::string userLabel = "_func_" + effectiveFuncName;
                auto labelIt = _labels.find(userLabel);
                if (labelIt != _labels.end()) {
                    // User-defined function
                    // Push args to value stack in reverse order
                    for (size_t i = inst->args().size(); i > 0; --i) {
                        push(getOperandValue(inst->args()[i - 1]));
                    }
                    // Push double args
                    for (const auto& arg : inst->args()) {
                        if (arg.isDouble) {
                            pushDouble(arg.doubleValue);
                        } else if (arg.type == Operand::Type::SYMBOL && !arg.name.empty()) {
                            auto dvIt = _doubleVars.find(arg.name);
                            if (dvIt != _doubleVars.end()) {
                                pushDouble(dvIt->second);
                            }
                        }
                    }
                    // Detect string literal args (direct or via variable)
                    for (const auto& arg : inst->args()) {
                        if (arg.type == Operand::Type::SYMBOL && !arg.name.empty()) {
                            if (arg.name.front() == '"') {
                                pushStringLiteral(arg.name);
                            } else {
                                auto svIt = _stringVars.find(arg.name);
                                if (svIt != _stringVars.end()) {
                                    pushStringLiteral(svIt->second);
                                }
                            }
                        }
                    }
                    // Save return info
                    _callStack.push(_ip);
                    if (!inst->retDest().name.empty()) {
                        _retDestStack.push(inst->retDest().name);
                    } else {
                        _retDestStack.push("");
                    }
                    // Save caller's variable values (recursion support)
                    _variableFrames.push(_variables);
                    // Jump to function
                    _ip = labelIt->second - 1; // ++ before next iteration
                } else {
                    // Builtin function
                    // Push args in order for builtins (reverse for stack semantics)
                    for (size_t i = inst->args().size(); i > 0; --i) {
                        const auto& arg = inst->args()[i - 1];
                        if (arg.isDouble) {
                            pushDouble(arg.doubleValue);
                        } else if (arg.type == Operand::Type::SYMBOL && !arg.name.empty()) {
                            auto dvIt = _doubleVars.find(arg.name);
                            if (dvIt != _doubleVars.end()) {
                                pushDouble(dvIt->second);
                                continue;
                            }
                            if (arg.name.front() == '"') {
                                pushStringLiteral(arg.name);
                            } else {
                                auto svIt = _stringVars.find(arg.name);
                                if (svIt != _stringVars.end()) {
                                    pushStringLiteral(svIt->second);
                                } else {
                                    push(getOperandValue(arg));
                                }
                            }
                        } else {
                            push(getOperandValue(arg));
                        }
                    }
                    // Call builtin directly (skip callFunction's arg pushing)
                    auto it = _builtins.find(inst->funcName());
                    if (it != _builtins.end()) {
                        it->second(*this);
                    } else {
                        std::cerr << "运行时错误：未定义的函数 '" << inst->funcName() << "'\n";
                    }
                    // 捕获返回值到 retDest
                    if (!inst->retDest().name.empty()) {
                        if (!_doubleStack.empty()) {
                            setDoubleVar(inst->retDest().name, popDouble());
                        } else if (!_stringLiterals.empty()) {
                            _stringVars[inst->retDest().name] = popStringLiteral();
                        } else if (!_stack.empty()) {
                            setVariable(inst->retDest().name, pop());
                        }
                    }
                }
            }
            break;
        }

        case IROpcode::RET: {
            // Pop return value from stack
            _retValue = pop();
            // Restore caller's variable values（递归支持）
            if (!_variableFrames.empty()) {
                _variables = std::move(_variableFrames.top());
                _variableFrames.pop();
            }
            // Store return value in retDest（必须在 restore 之后）
            if (!_retDestStack.empty()) {
                std::string dest = _retDestStack.top();
                _retDestStack.pop();
                if (!dest.empty()) {
                    setVariable(dest, _retValue);
                }
            }
            // Pop return address and jump back
            if (!_callStack.empty()) {
                size_t retAddr = _callStack.top();
                _callStack.pop();
                _ip = retAddr;
            }
            break;
        }

        case IROpcode::NEW_OBJ: {
            auto* inst = dynamic_cast<const NewInst*>(cmd);
            if (inst) {
                int64_t objId = _objCounter++;
                setVariable(inst->dst().name, objId);
                // Initialize all fields to 0 based on class layout
                auto layoutIt = _classLayouts.find(inst->className());
                if (layoutIt != _classLayouts.end()) {
                    for (const auto& fname : layoutIt->second) {
                        _fieldValues[objId][fname] = 0;
                    }
                }
            }
            break;
        }

        case IROpcode::FIELD_LOAD: {
            auto* inst = dynamic_cast<const FieldInst*>(cmd);
            if (inst) {
                int64_t objId = getVariable(inst->base().name);
                int64_t val = _fieldValues[objId][inst->field()];
                setVariable(inst->other().name, val);
            }
            break;
        }

        case IROpcode::FIELD_STORE: {
            auto* inst = dynamic_cast<const FieldInst*>(cmd);
            if (inst) {
                int64_t objId = getVariable(inst->base().name);
                int64_t val = getOperandValue(inst->other());
                _fieldValues[objId][inst->field()] = val;
            }
            break;
        }

        // --- 数组操作 ---

        case IROpcode::ARRAY_NEW: {
            auto* inst = dynamic_cast<ArrayInst*>(const_cast<IRCommand*>(cmd));
            if (inst) {
                int64_t arrId = _objCounter++;
                // 存储长度
                _fieldValues[arrId]["_len"] = static_cast<int64_t>(inst->elements().size());
                // 存储元素
                for (size_t i = 0; i < inst->elements().size(); ++i) {
                    int64_t elemVal = getOperandValue(inst->elements()[i]);
                    _fieldValues[arrId][std::to_string(i)] = elemVal;
                }
                setVariable(inst->dst().name, arrId);
            }
            break;
        }

        case IROpcode::ARRAY_LOAD: {
            auto* inst = dynamic_cast<const ArrayInst*>(cmd);
            if (inst) {
                int64_t arrId = getVariable(inst->base().name);
                int64_t idx = getOperandValue(inst->src());
                int64_t val = _fieldValues[arrId][std::to_string(idx)];
                setVariable(inst->dst().name, val);
            }
            break;
        }

        case IROpcode::ARRAY_STORE: {
            auto* inst = dynamic_cast<const ArrayInst*>(cmd);
            if (inst) {
                int64_t arrId = getVariable(inst->base().name);
                int64_t idx = getOperandValue(inst->src());
                int64_t val = getOperandValue(inst->dst());
                _fieldValues[arrId][std::to_string(idx)] = val;
            }
            break;
        }

        case IROpcode::ARRAY_LEN: {
            auto* inst = dynamic_cast<const ArrayInst*>(cmd);
            if (inst) {
                int64_t arrId = getVariable(inst->base().name);
                int64_t len = _fieldValues[arrId]["_len"];
                setVariable(inst->dst().name, len);
            }
            break;
        }

        case IROpcode::CLASS_BEGIN: {
            auto* inst = dynamic_cast<const OneAddrInst*>(cmd);
            if (inst) {
                _classLayouts[inst->a().name] = {};
            }
            break;
        }

        case IROpcode::FIELD: {
            auto* inst = dynamic_cast<const TwoAddrInst*>(cmd);
            if (inst) {
                _classLayouts[inst->dst().name].push_back(inst->src().name);
            }
            break;
        }

        case IROpcode::CLASS_END:
            break;

        case IROpcode::GRAMMAR_BEGIN: {
            auto* inst = dynamic_cast<const GrammarInst*>(cmd);
            if (inst) {
                _currentGrammar = inst->grammarName();
                _grammarDefs[_currentGrammar] = {};
            }
            break;
        }

        case IROpcode::GRAMMAR_RULE: {
            auto* inst = dynamic_cast<const GrammarInst*>(cmd);
            if (inst && !_currentGrammar.empty()) {
                _grammarDefs[_currentGrammar].push_back(
                    {inst->ruleName(), inst->patternStr()});
            }
            break;
        }

        case IROpcode::EXTERN_FUNC: {
            auto* inst = dynamic_cast<const ExternInst*>(cmd);
            if (!inst) break;

            // 解析签名
            std::string sig = inst->sig();
            auto colon = sig.find(':');
            std::string paramTypes = (colon != std::string::npos) ? sig.substr(0, colon) : sig;
            std::string retType = (colon != std::string::npos) ? sig.substr(colon + 1) : "v";

            // 解析 C 符号 — 搜索进程自身及 CRT
#ifdef _WIN32
            auto* fnPtr = reinterpret_cast<void*>(
                GetProcAddress(GetModuleHandleA(nullptr), inst->funcName().c_str()));
            if (!fnPtr) {
                // 尝试 CRT DLL
                for (auto* dll : {"msvcrt.dll", "ucrtbase.dll", "msvcrt40.dll"}) {
                    auto* hMod = GetModuleHandleA(dll);
                    if (!hMod) hMod = LoadLibraryA(dll);
                    if (hMod) {
                        fnPtr = reinterpret_cast<void*>(
                            GetProcAddress(hMod, inst->funcName().c_str()));
                        if (fnPtr) break;
                    }
                }
            }
#else
            auto* fnPtr = dlsym(RTLD_DEFAULT, inst->funcName().c_str());
#endif
            if (!fnPtr) {
                // 尝试通过 C 库函数取址（无重载版本，避免 C++ overload 歧义）
                std::string name = inst->funcName();
                if (name == "sin") fnPtr = reinterpret_cast<void*>(static_cast<double(*)(double)>(::sin));
                else if (name == "cos") fnPtr = reinterpret_cast<void*>(static_cast<double(*)(double)>(::cos));
                else if (name == "tan") fnPtr = reinterpret_cast<void*>(static_cast<double(*)(double)>(::tan));
                else if (name == "asin") fnPtr = reinterpret_cast<void*>(static_cast<double(*)(double)>(::asin));
                else if (name == "acos") fnPtr = reinterpret_cast<void*>(static_cast<double(*)(double)>(::acos));
                else if (name == "atan") fnPtr = reinterpret_cast<void*>(static_cast<double(*)(double)>(::atan));
                else if (name == "atan2") fnPtr = reinterpret_cast<void*>(static_cast<double(*)(double,double)>(::atan2));
                else if (name == "sqrt") fnPtr = reinterpret_cast<void*>(static_cast<double(*)(double)>(::sqrt));
                else if (name == "pow") fnPtr = reinterpret_cast<void*>(static_cast<double(*)(double,double)>(::pow));
                else if (name == "exp") fnPtr = reinterpret_cast<void*>(static_cast<double(*)(double)>(::exp));
                else if (name == "log") fnPtr = reinterpret_cast<void*>(static_cast<double(*)(double)>(::log));
                else if (name == "log10") fnPtr = reinterpret_cast<void*>(static_cast<double(*)(double)>(::log10));
                else if (name == "fabs") fnPtr = reinterpret_cast<void*>(static_cast<double(*)(double)>(::fabs));
                else if (name == "ceil") fnPtr = reinterpret_cast<void*>(static_cast<double(*)(double)>(::ceil));
                else if (name == "floor") fnPtr = reinterpret_cast<void*>(static_cast<double(*)(double)>(::floor));
                else if (name == "round") fnPtr = reinterpret_cast<void*>(static_cast<double(*)(double)>(::round));
                else if (name == "abs") {
                    static auto absFn = +[](int64_t x) -> int64_t { return x < 0 ? -x : x; };
                    fnPtr = reinterpret_cast<void*>(absFn);
                }
                else if (name == "fmod") fnPtr = reinterpret_cast<void*>(static_cast<double(*)(double,double)>(::fmod));
                else if (name == "strlen") fnPtr = reinterpret_cast<void*>(static_cast<size_t(*)(const char*)>(::strlen));
            }
            if (!fnPtr) break;

            std::string funcName = inst->funcName();

            // 根据签名生成包装器
            // d:d → double fn(double)
            if (paramTypes == "d" && retType == "d") {
                using Fn = double(*)(double);
                auto* fn = reinterpret_cast<Fn>(fnPtr);
                registerBuiltin(funcName, [fn](Interpreter& v) {
                    double x = v.popDouble();
                    v.pushDouble(fn(x));
                });
            }
            // dd:d → double fn(double, double)
            else if (paramTypes == "dd" && retType == "d") {
                using Fn = double(*)(double, double);
                auto* fn = reinterpret_cast<Fn>(fnPtr);
                registerBuiltin(funcName, [fn](Interpreter& v) {
                    double b = v.popDouble();
                    double a = v.popDouble();
                    v.pushDouble(fn(b, a));
                });
            }
            // i:i → int64_t fn(int64_t)
            else if (paramTypes == "i" && retType == "i") {
                using Fn = int64_t(*)(int64_t);
                auto* fn = reinterpret_cast<Fn>(fnPtr);
                registerBuiltin(funcName, [fn](Interpreter& v) {
                    auto x = static_cast<int64_t>(v.pop());
                    v.push(static_cast<int64_t>(fn(x)));
                });
            }
            // s:i → int64_t fn(const char*)
            else if (paramTypes == "s" && retType == "i") {
                using Fn = int(*)(const char*);
                auto* fn = reinterpret_cast<Fn>(fnPtr);
                registerBuiltin(funcName, [fn](Interpreter& v) {
                    std::string s;
                    if (!v.stringLiterals().empty()) {
                        s = v.popStringLiteral();
                        if (s.size() >= 2 && s.front() == '"' && s.back() == '"')
                            s = s.substr(1, s.size() - 2);
                    }
                    v.push(static_cast<int64_t>(fn(s.c_str())));
                });
            }
            // s:s → string fn(const char*) — return is C string
            else if (paramTypes == "s" && retType == "s") {
                using Fn = const char*(*)(const char*);
                auto* fn = reinterpret_cast<Fn>(fnPtr);
                registerBuiltin(funcName, [fn](Interpreter& v) {
                    std::string s;
                    if (!v.stringLiterals().empty()) {
                        s = v.popStringLiteral();
                        if (s.size() >= 2 && s.front() == '"' && s.back() == '"')
                            s = s.substr(1, s.size() - 2);
                    }
                    const char* result = fn(s.c_str());
                    if (result)
                        v.pushStringLiteral("\"" + std::string(result) + "\"");
                    else
                        v.pushStringLiteral("\"\"");
                });
            }
            // v:v → void fn() — no-arg void return
            else if (paramTypes.empty() && retType == "v") {
                using Fn = void(*)();
                auto* fn = reinterpret_cast<Fn>(fnPtr);
                registerBuiltin(funcName, [fn](Interpreter&) { fn(); });
            }
            break;
        }

        case IROpcode::GRAMMAR_END:
            _currentGrammar.clear();
            break;

        case IROpcode::FTOI: {
            auto* inst = dynamic_cast<const OneAddrInst*>(cmd);
            if (inst) {
                double d = popDouble();
                setOperandValue(inst->a(), static_cast<int64_t>(d));
            }
            break;
        }

        case IROpcode::ITOF: {
            auto* inst = dynamic_cast<const OneAddrInst*>(cmd);
            if (inst) {
                int64_t i = pop();
                pushDouble(static_cast<double>(i));
                if (!inst->a().name.empty()) {
                    setDoubleVar(inst->a().name, static_cast<double>(i));
                }
            }
            break;
        }

        case IROpcode::NOP:
        case IROpcode::LABEL:
            break;

        default:
            // 未实现的指令，静默跳过
            break;
    }
}

// === 辅助方法 ===

int64_t Interpreter::getOperandValue(const Operand& op) const {
    switch (op.type) {
        case Operand::Type::IMMEDIATE: return static_cast<int64_t>(op.value);
        case Operand::Type::SYMBOL:    return getVariable(op.name);
        case Operand::Type::REGISTER:  return reg(op.name);
        case Operand::Type::LABEL:     return 0;
    }
    return 0;
}

void Interpreter::setOperandValue(const Operand& op, int64_t val) {
    switch (op.type) {
        case Operand::Type::SYMBOL:   setVariable(op.name, val); break;
        case Operand::Type::REGISTER: reg(op.name) = val; break;
        default: break;
    }
}

double Interpreter::getOperandDouble(const Operand& op) const {
    if (op.isDouble) return op.doubleValue;
    if (op.type == Operand::Type::SYMBOL) return getDoubleVar(op.name);
    if (op.type == Operand::Type::REGISTER) {
        auto it = _registers.find(op.name);
        if (it != _registers.end()) {
            // 寄存器存的是 int64_t，但可能是 double 的位表示
            double d;
            int64_t raw = it->second;
            std::memcpy(&d, &raw, sizeof(d));
            return d;
        }
    }
    if (op.type == Operand::Type::IMMEDIATE) return static_cast<double>(static_cast<int64_t>(op.value));
    return 0.0;
}

void Interpreter::setDoubleVar(const std::string& name, double value) {
    _doubleVars[name] = value;
}

double Interpreter::getDoubleVar(const std::string& name) const {
    auto it = _doubleVars.find(name);
    return it != _doubleVars.end() ? it->second : 0.0;
}

void Interpreter::pushDouble(double value) {
    _doubleStack.push(value);
}

double Interpreter::popDouble() {
    if (_doubleStack.empty()) return 0.0;
    double val = _doubleStack.top();
    _doubleStack.pop();
    return val;
}

bool Interpreter::callFunction(const std::string& name,
                                const std::vector<Operand>& args,
                                Operand& retDest) {
    // 检查内置函数
    auto it = _builtins.find(name);
    if (it != _builtins.end()) {
        // 压入参数（逆序），调用处理函数
        for (size_t i = args.size(); i > 0; --i) {
            push(getOperandValue(args[i - 1]));
        }
        it->second(*this);
        return true;
    }

    // 用户定义函数 — 暂不支持
    std::cerr << "运行时错误：未定义的函数 '" << name << "'\n";
    return false;
}

void Interpreter::push(int64_t value) {
    _stack.push(value);
}

int64_t Interpreter::pop() {
    if (_stack.empty()) return 0;
    int64_t val = _stack.top();
    _stack.pop();
    return val;
}

int64_t Interpreter::peek() const {
    return _stack.empty() ? 0 : _stack.top();
}

void Interpreter::setVariable(const std::string& name, int64_t value) {
    _variables[name] = value;
}

int64_t Interpreter::getVariable(const std::string& name) const {
    auto it = _variables.find(name);
    return it != _variables.end() ? it->second : 0;
}

bool Interpreter::hasVariable(const std::string& name) const {
    return _variables.contains(name);
}

int64_t& Interpreter::reg(const std::string& name) {
    return _registers[name];
}

int64_t Interpreter::reg(const std::string& name) const {
    auto it = _registers.find(name);
    return it != _registers.end() ? it->second : 0;
}

void Interpreter::pushStringLiteral(const std::string& s) {
    _stringLiterals.push(s);
}

std::string Interpreter::popStringLiteral() {
    if (_stringLiterals.empty()) return "";
    std::string s = _stringLiterals.top();
    _stringLiterals.pop();
    return s;
}

} // namespace es
