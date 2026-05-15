#pragma once

#include "Core.h"

#include <string>
#include <vector>
#include <unordered_map>
#include <memory>

namespace es {

class Type;

// ==================== IROpcode ====================

enum class IROpcode : uint16_t {
    // 数据移动
    MOV,          // dst = src（所有权转移）
    LOAD,         // dst = *addr（引用访问）
    STORE,        // *addr = value

    // 栈管理
    ALLOCA,       // 栈分配（大小待整定）
    PUSH,         // 压栈
    POP,          // 弹栈

    // 算术
    ADD, SUB, MUL, DIV, MOD,

    // 比较
    CMP_EQ, CMP_NE, CMP_LT, CMP_LE, CMP_GT, CMP_GE,

    // 逻辑
    AND, OR, NOT,

    // 控制流
    BR,           // 无条件跳转
    BR_COND,      // 条件跳转（条件为真时跳转）
    BR_COND_NOT,  // 条件跳转（条件为假时跳转）
    CALL,         // 函数调用
    RET,          // 返回

    // 类型转换
    TRUNC,        // 截断
    ZEXT,         // 零扩展
    FTOI,         // 浮点 → 整型
    ITOF,         // 整型 → 浮点

    // 类/对象
    CLASS_BEGIN,    // 开始类定义
    CLASS_END,      // 结束类定义
    FIELD,          // 字段声明
    NEW_OBJ,        // 创建新对象: dst = new ClassName
    FIELD_LOAD,     // 读取字段: dst = obj.field
    FIELD_STORE,    // 写入字段: obj.field = src

    // 数组
    ARRAY_NEW,      // 创建数组: dst = [elem0, elem1, ...]
    ARRAY_LOAD,     // 读取元素: dst = arr[idx]
    ARRAY_STORE,    // 写入元素: arr[idx] = src
    ARRAY_LEN,      // 获取长度: dst = len(arr)

    // 异常
    THROW,        // 抛出异常
    CATCH,        // 捕获异常
    CATCH_END,    // 异常处理结束

    // 元编程
    GRAMMAR_BEGIN,    // 语法块开始
    GRAMMAR_RULE,     // 语法规则定义
    GRAMMAR_END,      // 语法块结束
    EXTERN_FUNC,      // 外部 C 函数声明

    // 标签
    LABEL,         // 跳转目标标签
    NOP,           // 空操作
};

// ==================== Operand ====================

struct Operand {
    enum class Type { REGISTER, IMMEDIATE, LABEL, SYMBOL };

    Type type;
    std::string name;      // 符号名 / 寄存器名
    uint64_t value = 0;    // 立即数 (int)
    double doubleValue = 0.0; // 立即数 (double)
    bool isDouble = false; // 是否为 double 立即数

    static Operand reg(const std::string& name) {
        return {Type::REGISTER, name, 0};
    }
    static Operand imm(uint64_t v) {
        return {Type::IMMEDIATE, "", v};
    }
    static Operand immDouble(double v) {
        Operand op{Type::IMMEDIATE, "", 0};
        op.doubleValue = v;
        op.isDouble = true;
        return op;
    }
    static Operand sym(const std::string& name) {
        return {Type::SYMBOL, name, 0};
    }
    static Operand label(const std::string& name) {
        return {Type::LABEL, name, 0};
    }
    static Operand empty() {
        return {Type::REGISTER, "", 0};
    }

    std::string toString() const;
};

// ==================== IRCommand 基类 ====================

class IRCommand {
public:
    explicit IRCommand(IROpcode op) : _opcode(op) {}
    virtual ~IRCommand() = default;

    IROpcode opcode() const { return _opcode; }

    // 当类型确定后，指令的具体化（如 ALLOCA 知道分配多大）
    virtual void concretize(const std::unordered_map<std::string, Type*>& /*typeMap*/) {}

    // 操作数访问
    virtual std::vector<Operand*> operands() { return {}; }
    virtual std::vector<const Operand*> operands() const { return {}; }

    // 源位置（用于错误报告）
    SourceLocation sourceLoc;

    virtual std::string toString() const;

protected:
    IROpcode _opcode;
};

// ==================== 单操作数指令 ====================

class OneAddrInst : public IRCommand {
public:
    OneAddrInst(IROpcode op, Operand a)
        : IRCommand(op), _a(std::move(a)) {}

    std::vector<Operand*> operands() override { return {&_a}; }
    std::vector<const Operand*> operands() const override { return {&_a}; }

    std::string toString() const override;

    Operand& a() { return _a; }
    const Operand& a() const { return _a; }

private:
    Operand _a;
};

// ==================== 两地址指令 ====================

class TwoAddrInst : public IRCommand {
public:
    TwoAddrInst(IROpcode op, Operand dst, Operand src)
        : IRCommand(op), _dst(std::move(dst)), _src(std::move(src)) {}

    std::vector<Operand*> operands() override { return {&_dst, &_src}; }
    std::vector<const Operand*> operands() const override { return {&_dst, &_src}; }

    std::string toString() const override;

    Operand& dst() { return _dst; }
    const Operand& dst() const { return _dst; }
    Operand& src() { return _src; }
    const Operand& src() const { return _src; }

private:
    Operand _dst;
    Operand _src;
};

// ==================== 三地址指令 ====================

class ThreeAddrInst : public IRCommand {
public:
    ThreeAddrInst(IROpcode op, Operand dst, Operand src1, Operand src2)
        : IRCommand(op), _dst(std::move(dst)), _src1(std::move(src1)), _src2(std::move(src2)) {}

    std::vector<Operand*> operands() override { return {&_dst, &_src1, &_src2}; }
    std::vector<const Operand*> operands() const override { return {&_dst, &_src1, &_src2}; }

    std::string toString() const override;

    Operand& dst() { return _dst; }
    const Operand& dst() const { return _dst; }
    Operand& src1() { return _src1; }
    const Operand& src1() const { return _src1; }
    Operand& src2() { return _src2; }
    const Operand& src2() const { return _src2; }

private:
    Operand _dst;
    Operand _src1;
    Operand _src2;
};

// ==================== ALLOCA 指令 ====================

class AllocaInst : public IRCommand {
public:
    explicit AllocaInst(std::string varName, size_t size = 0)
        : IRCommand(IROpcode::ALLOCA), _varName(std::move(varName)), _size(size) {}

    void concretize(const std::unordered_map<std::string, Type*>& typeMap) override;

    std::string toString() const override;

    const std::string& varName() const { return _varName; }
    size_t size() const { return _size; }
    void setSize(size_t s) { _size = s; }

private:
    std::string _varName;
    size_t _size;
};

// ==================== CALL 指令 ====================

class CallInst : public IRCommand {
public:
    CallInst(std::string funcName, std::vector<Operand> args, Operand retDest = Operand::empty())
        : IRCommand(IROpcode::CALL), _funcName(std::move(funcName)),
          _args(std::move(args)), _retDest(std::move(retDest)) {}

    std::string toString() const override;

    const std::string& funcName() const { return _funcName; }
    const std::vector<Operand>& args() const { return _args; }
    const Operand& retDest() const { return _retDest; }

    void setRetDest(Operand r) { _retDest = std::move(r); }

private:
    std::string _funcName;
    std::vector<Operand> _args;
    Operand _retDest;
};

// ==================== BR_COND_NOT 指令 ====================

class BrCondNotInst : public IRCommand {
public:
    BrCondNotInst(Operand condition, Operand label)
        : IRCommand(IROpcode::BR_COND_NOT), _condition(std::move(condition)), _label(std::move(label)) {}

    std::vector<Operand*> operands() override { return {&_condition, &_label}; }
    std::vector<const Operand*> operands() const override { return {&_condition, &_label}; }

    std::string toString() const override;

    Operand& condition() { return _condition; }
    const Operand& condition() const { return _condition; }
    Operand& label() { return _label; }
    const Operand& label() const { return _label; }

private:
    Operand _condition;
    Operand _label;
};

// ==================== LABEL 指令 ====================

class LabelInst : public IRCommand {
public:
    explicit LabelInst(std::string label)
        : IRCommand(IROpcode::LABEL), _name(std::move(label)) {}

    std::string toString() const override;

    const std::string& name() const { return _name; }

private:
    std::string _name;
};

// ==================== NEW_OBJ 指令 ====================

class NewInst : public IRCommand {
public:
    NewInst(Operand dst, std::string className)
        : IRCommand(IROpcode::NEW_OBJ), _dst(std::move(dst)), _className(std::move(className)) {}

    std::string toString() const override;

    Operand& dst() { return _dst; }
    const Operand& dst() const { return _dst; }
    const std::string& className() const { return _className; }

private:
    Operand _dst;
    std::string _className;
};

// ==================== FIELD_LOAD / FIELD_STORE 指令 ====================

class FieldInst : public IRCommand {
public:
    // LOAD:  dst = obj.field   →  op = FIELD_LOAD, _base = obj, _field = field, _other = dst
    // STORE: obj.field = src   →  op = FIELD_STORE, _base = obj, _field = field, _other = src
    FieldInst(IROpcode op, Operand base, std::string field, Operand other)
        : IRCommand(op), _base(std::move(base)), _field(std::move(field)), _other(std::move(other)) {}

    std::vector<Operand*> operands() override { return {&_base, &_other}; }
    std::vector<const Operand*> operands() const override { return {&_base, &_other}; }

    std::string toString() const override;

    Operand& base() { return _base; }
    const Operand& base() const { return _base; }
    const std::string& field() const { return _field; }
    Operand& other() { return _other; }
    const Operand& other() const { return _other; }

private:
    Operand _base;
    std::string _field;
    Operand _other;
};

// ==================== ARRAY_NEW / ARRAY_LOAD / ARRAY_STORE / ARRAY_LEN 指令 ====================

class ArrayInst : public IRCommand {
public:
    // ARRAY_NEW:  _dst = new array, _args = [elem0, elem1, ...]
    // ARRAY_LOAD: _dst = _base[_index]
    // ARRAY_STORE:_base[_index] = _src
    // ARRAY_LEN:  _dst = len(_base)
    ArrayInst(IROpcode op, Operand dst, Operand base, Operand src)
        : IRCommand(op), _dst(std::move(dst)), _base(std::move(base)), _src(std::move(src)) {}

    std::vector<Operand*> operands() override { return {&_dst, &_base, &_src}; }
    std::vector<const Operand*> operands() const override { return {&_dst, &_base, &_src}; }

    std::string toString() const override;

    Operand& dst() { return _dst; }
    const Operand& dst() const { return _dst; }
    Operand& base() { return _base; }
    const Operand& base() const { return _base; }
    Operand& src() { return _src; }
    const Operand& src() const { return _src; }

    // For ARRAY_NEW: element operands
    std::vector<Operand>& elements() { return _elements; }
    const std::vector<Operand>& elements() const { return _elements; }

private:
    Operand _dst;
    Operand _base;
    Operand _src;
    std::vector<Operand> _elements; // for ARRAY_NEW
};

// ==================== EXTERN_FUNC 指令 ====================

class ExternInst : public IRCommand {
public:
    // sig: param types + ":" + return type, e.g. "d:d", "dd:d", "s:i"
    ExternInst(std::string funcName, std::string sig)
        : IRCommand(IROpcode::EXTERN_FUNC), _funcName(std::move(funcName)),
          _sig(std::move(sig)) {}

    std::string toString() const override;

    const std::string& funcName() const { return _funcName; }
    const std::string& sig() const { return _sig; }
    const std::string& retType() const { return _retType; }
    const std::string& paramTypes() const { return _paramTypes; }

    // 解析 sig "dd:d" → paramTypes="dd", retType="d"
    void parseSig();

private:
    std::string _funcName;
    std::string _sig;        // 原始签名: "dd:d"
    std::string _paramTypes; // 解析后: "dd"
    std::string _retType;    // 解析后: "d"
};

// ==================== GRAMMAR_BEGIN / GRAMMAR_RULE / GRAMMAR_END 指令 ====================

class GrammarInst : public IRCommand {
public:
    GrammarInst(IROpcode op, std::string grammarName,
                std::string ruleName = "", std::string patternStr = "")
        : IRCommand(op), _grammarName(std::move(grammarName)),
          _ruleName(std::move(ruleName)), _patternStr(std::move(patternStr)) {}

    std::string toString() const override;

    const std::string& grammarName() const { return _grammarName; }
    const std::string& ruleName() const { return _ruleName; }
    const std::string& patternStr() const { return _patternStr; }

private:
    std::string _grammarName;
    std::string _ruleName;
    std::string _patternStr;
};

} // namespace es
