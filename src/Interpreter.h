#pragma once

#include "Core.h"
#include "IRCommand.h"
#include "Type.h"

#include <string>
#include <vector>
#include <unordered_map>
#include <stack>
#include <any>
#include <functional>

namespace es {

// ==================== Interpreter — IR 解释器 ====================
//
// 遍历 IR 指令集，逐条执行。
// 解释执行模式下的编译器后端。

class Interpreter {
public:
    Interpreter();

    // 执行 IR 指令集
    bool execute(const std::vector<std::unique_ptr<IRCommand>>& irSet);

    // 注册内置函数
    void registerBuiltin(const std::string& name,
                         std::function<void(Interpreter&)> handler);

    // 调用函数（由 CALL 指令触发）
    bool callFunction(const std::string& name,
                      const std::vector<Operand>& args,
                      Operand& retDest);

    // 栈操作
    void push(int64_t value);
    int64_t pop();
    int64_t peek() const;

    // 变量/符号表
    void setVariable(const std::string& name, int64_t value);
    int64_t getVariable(const std::string& name) const;
    bool hasVariable(const std::string& name) const;

    // 寄存器
    int64_t& reg(const std::string& name);
    int64_t reg(const std::string& name) const;

    // double 值支持
    void setDoubleVar(const std::string& name, double value);
    double getDoubleVar(const std::string& name) const;
    void pushDouble(double value);
    double popDouble();

    int64_t getOperandValue(const Operand& op) const;
    void setOperandValue(const Operand& op, int64_t val);
    double getOperandDouble(const Operand& op) const;

    // 字符串字面量支持
    void pushStringLiteral(const std::string& s);
    std::string popStringLiteral();
    const std::stack<std::string>& stringLiterals() const { return _stringLiterals; }

private:
    void executeOne(const IRCommand* cmd);

    // 解释器状态
    std::stack<int64_t> _stack;
    std::unordered_map<std::string, int64_t> _variables;
    std::unordered_map<std::string, int64_t> _registers;
    std::unordered_map<std::string, std::function<void(Interpreter&)>> _builtins;

    // 指令指针
    size_t _ip = 0;

    // 标签 → IP 映射
    std::unordered_map<std::string, size_t> _labels;

    // 对象存储
    int64_t _objCounter = 1;
    std::unordered_map<int64_t, std::unordered_map<std::string, int64_t>> _fieldValues;
    std::unordered_map<std::string, std::vector<std::string>> _classLayouts;

    // 函数调用栈
    std::stack<size_t> _callStack;         // 返回地址
    std::stack<std::string> _retDestStack; // 返回值目标变量名
    int64_t _retValue = 0;                 // 最近一次调用的返回值

    // 变量帧栈：保存/恢复调用者的变量（支持递归）
    std::stack<std::unordered_map<std::string, int64_t>> _variableFrames;

    // 字符串字面量栈
    std::stack<std::string> _stringLiterals;
    // 字符串变量: varName -> stringValue (e.g. "name" -> "\"World\"")
    std::unordered_map<std::string, std::string> _stringVars;
    // 函数引用: varName -> funcName (e.g. "f" -> "_lambda_0")
    std::unordered_map<std::string, std::string> _funcRefs;
    // double 值存储
    std::unordered_map<std::string, double> _doubleVars;
    std::stack<double> _doubleStack;

    // 语法定义存储
    struct GrammarRule {
        std::string name;
        std::string pattern;
    };
    std::unordered_map<std::string, std::vector<GrammarRule>> _grammarDefs;
    std::string _currentGrammar;

public:
    const auto& grammarDefs() const { return _grammarDefs; }
};

} // namespace es
