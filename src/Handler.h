#pragma once

#include "IRCommand.h"

#include <memory>
#include <string>
#include <vector>

namespace es {

// ==================== Result ====================

struct Result {
    enum class Kind { None, IR, Op, Str };

    Kind kind = Kind::None;
    IRCommand* irCmd = nullptr;
    Operand op;
    std::string str;

    static Result none() { Result r; r.kind = Kind::None; return r; }
    static Result ir(IRCommand* cmd) { Result r; r.kind = Kind::IR; r.irCmd = cmd; return r; }
    static Result resultOp(const Operand& o) { Result r; r.kind = Kind::Op; r.op = o; return r; }
    static Result resultStr(const std::string& s) { Result r; r.kind = Kind::Str; r.str = s; return r; }
};

// ==================== Handler 基类 ====================

class Handler {
public:
    virtual ~Handler() = default;

    virtual std::vector<std::unique_ptr<Handler>> expand() = 0;
    virtual Result get() const = 0;
};

// ==================== Layer 0: ASMHandler（原子） ====================

class ASMHandler : public Handler {
    std::unique_ptr<IRCommand> _cmd;
public:
    explicit ASMHandler(std::unique_ptr<IRCommand> cmd) : _cmd(std::move(cmd)) {}

    std::vector<std::unique_ptr<Handler>> expand() override { return {}; }
    Result get() const override { return Result::ir(_cmd.get()); }

    // IRCommand 所有权转移（用于 walker 收集时真正挪走）
    std::unique_ptr<IRCommand> extract() { return std::move(_cmd); }
};

// ==================== Layer 1: 工厂函数（消除魔法字符串） ====================

// --- 数据移动 ---

inline std::unique_ptr<ASMHandler> MakeMOV(const Operand& dst, const Operand& src) {
    return std::make_unique<ASMHandler>(
        std::make_unique<TwoAddrInst>(IROpcode::MOV, dst, src));
}
inline std::unique_ptr<ASMHandler> MakeLOAD(const Operand& dst, const Operand& addr) {
    return std::make_unique<ASMHandler>(
        std::make_unique<TwoAddrInst>(IROpcode::LOAD, dst, addr));
}
inline std::unique_ptr<ASMHandler> MakeSTORE(const Operand& addr, const Operand& val) {
    return std::make_unique<ASMHandler>(
        std::make_unique<TwoAddrInst>(IROpcode::STORE, addr, val));
}

// --- 栈管理 ---

inline std::unique_ptr<ASMHandler> MakeALLOCA(const std::string& varName) {
    return std::make_unique<ASMHandler>(std::make_unique<AllocaInst>(varName));
}
inline std::unique_ptr<ASMHandler> MakePUSH(const Operand& val) {
    return std::make_unique<ASMHandler>(std::make_unique<OneAddrInst>(IROpcode::PUSH, val));
}
inline std::unique_ptr<ASMHandler> MakePOP(const Operand& dst) {
    return std::make_unique<ASMHandler>(std::make_unique<OneAddrInst>(IROpcode::POP, dst));
}

// --- 算术 ---

inline std::unique_ptr<ASMHandler> MakeADD(const Operand& dst, const Operand& a, const Operand& b) {
    return std::make_unique<ASMHandler>(
        std::make_unique<ThreeAddrInst>(IROpcode::ADD, dst, a, b));
}
inline std::unique_ptr<ASMHandler> MakeSUB(const Operand& dst, const Operand& a, const Operand& b) {
    return std::make_unique<ASMHandler>(
        std::make_unique<ThreeAddrInst>(IROpcode::SUB, dst, a, b));
}
inline std::unique_ptr<ASMHandler> MakeMUL(const Operand& dst, const Operand& a, const Operand& b) {
    return std::make_unique<ASMHandler>(
        std::make_unique<ThreeAddrInst>(IROpcode::MUL, dst, a, b));
}
inline std::unique_ptr<ASMHandler> MakeDIV(const Operand& dst, const Operand& a, const Operand& b) {
    return std::make_unique<ASMHandler>(
        std::make_unique<ThreeAddrInst>(IROpcode::DIV, dst, a, b));
}
inline std::unique_ptr<ASMHandler> MakeMOD(const Operand& dst, const Operand& a, const Operand& b) {
    return std::make_unique<ASMHandler>(
        std::make_unique<ThreeAddrInst>(IROpcode::MOD, dst, a, b));
}

// --- 比较 ---

inline std::unique_ptr<ASMHandler> MakeCMP_EQ(const Operand& dst, const Operand& a, const Operand& b) {
    return std::make_unique<ASMHandler>(
        std::make_unique<ThreeAddrInst>(IROpcode::CMP_EQ, dst, a, b));
}
inline std::unique_ptr<ASMHandler> MakeCMP_NE(const Operand& dst, const Operand& a, const Operand& b) {
    return std::make_unique<ASMHandler>(
        std::make_unique<ThreeAddrInst>(IROpcode::CMP_NE, dst, a, b));
}
inline std::unique_ptr<ASMHandler> MakeCMP_LT(const Operand& dst, const Operand& a, const Operand& b) {
    return std::make_unique<ASMHandler>(
        std::make_unique<ThreeAddrInst>(IROpcode::CMP_LT, dst, a, b));
}
inline std::unique_ptr<ASMHandler> MakeCMP_LE(const Operand& dst, const Operand& a, const Operand& b) {
    return std::make_unique<ASMHandler>(
        std::make_unique<ThreeAddrInst>(IROpcode::CMP_LE, dst, a, b));
}
inline std::unique_ptr<ASMHandler> MakeCMP_GT(const Operand& dst, const Operand& a, const Operand& b) {
    return std::make_unique<ASMHandler>(
        std::make_unique<ThreeAddrInst>(IROpcode::CMP_GT, dst, a, b));
}
inline std::unique_ptr<ASMHandler> MakeCMP_GE(const Operand& dst, const Operand& a, const Operand& b) {
    return std::make_unique<ASMHandler>(
        std::make_unique<ThreeAddrInst>(IROpcode::CMP_GE, dst, a, b));
}

// --- 逻辑 ---

inline std::unique_ptr<ASMHandler> MakeAND(const Operand& dst, const Operand& a, const Operand& b) {
    return std::make_unique<ASMHandler>(
        std::make_unique<ThreeAddrInst>(IROpcode::AND, dst, a, b));
}
inline std::unique_ptr<ASMHandler> MakeOR(const Operand& dst, const Operand& a, const Operand& b) {
    return std::make_unique<ASMHandler>(
        std::make_unique<ThreeAddrInst>(IROpcode::OR, dst, a, b));
}
inline std::unique_ptr<ASMHandler> MakeNOT(const Operand& dst, const Operand& a) {
    return std::make_unique<ASMHandler>(
        std::make_unique<TwoAddrInst>(IROpcode::NOT, dst, a));
}

// --- 控制流 ---

inline std::unique_ptr<ASMHandler> MakeBR(const std::string& label) {
    return std::make_unique<ASMHandler>(
        std::make_unique<OneAddrInst>(IROpcode::BR, Operand::label(label)));
}
inline std::unique_ptr<ASMHandler> MakeBR_COND_NOT(const Operand& cond, const std::string& label) {
    return std::make_unique<ASMHandler>(
        std::make_unique<BrCondNotInst>(cond, Operand::label(label)));
}
inline std::unique_ptr<ASMHandler> MakeCALL(const std::string& func,
                                             const std::vector<Operand>& args,
                                             const Operand& retDest = Operand::empty()) {
    return std::make_unique<ASMHandler>(
        std::make_unique<CallInst>(func, args, retDest));
}
inline std::unique_ptr<ASMHandler> MakeRET() {
    return std::make_unique<ASMHandler>(
        std::make_unique<OneAddrInst>(IROpcode::RET, Operand::empty()));
}

// --- 类型转换 ---

inline std::unique_ptr<ASMHandler> MakeTRUNC(const Operand& dst, const Operand& src) {
    return std::make_unique<ASMHandler>(
        std::make_unique<TwoAddrInst>(IROpcode::TRUNC, dst, src));
}
inline std::unique_ptr<ASMHandler> MakeZEXT(const Operand& dst, const Operand& src) {
    return std::make_unique<ASMHandler>(
        std::make_unique<TwoAddrInst>(IROpcode::ZEXT, dst, src));
}
inline std::unique_ptr<ASMHandler> MakeFTOI(const Operand& dst, const Operand& src) {
    return std::make_unique<ASMHandler>(
        std::make_unique<TwoAddrInst>(IROpcode::FTOI, dst, src));
}
inline std::unique_ptr<ASMHandler> MakeITOF(const Operand& dst, const Operand& src) {
    return std::make_unique<ASMHandler>(
        std::make_unique<TwoAddrInst>(IROpcode::ITOF, dst, src));
}

// --- 类/对象 ---

inline std::unique_ptr<ASMHandler> MakeCLASS_BEGIN(const std::string& className) {
    return std::make_unique<ASMHandler>(
        std::make_unique<OneAddrInst>(IROpcode::CLASS_BEGIN, Operand::sym(className)));
}
inline std::unique_ptr<ASMHandler> MakeCLASS_END(const std::string& className) {
    return std::make_unique<ASMHandler>(
        std::make_unique<OneAddrInst>(IROpcode::CLASS_END, Operand::sym(className)));
}
inline std::unique_ptr<ASMHandler> MakeFIELD(const std::string& className, const std::string& fieldName) {
    return std::make_unique<ASMHandler>(
        std::make_unique<TwoAddrInst>(IROpcode::FIELD,
            Operand::sym(className), Operand::sym(fieldName)));
}
inline std::unique_ptr<ASMHandler> MakeNEW_OBJ(const Operand& dst, const std::string& className) {
    return std::make_unique<ASMHandler>(std::make_unique<NewInst>(dst, className));
}
inline std::unique_ptr<ASMHandler> MakeFIELD_LOAD(const Operand& dst, const Operand& obj,
                                                    const std::string& field) {
    return std::make_unique<ASMHandler>(
        std::make_unique<FieldInst>(IROpcode::FIELD_LOAD, obj, field, dst));
}
inline std::unique_ptr<ASMHandler> MakeFIELD_STORE(const Operand& obj, const std::string& field,
                                                     const Operand& val) {
    return std::make_unique<ASMHandler>(
        std::make_unique<FieldInst>(IROpcode::FIELD_STORE, obj, field, val));
}

// --- 数组 ---

inline std::unique_ptr<ASMHandler> MakeARRAY_NEW(const Operand& dst,
                                                   std::vector<Operand> elems) {
    auto inst = std::make_unique<ArrayInst>(IROpcode::ARRAY_NEW, dst,
        Operand::empty(), Operand::empty());
    inst->elements() = std::move(elems);
    return std::make_unique<ASMHandler>(std::move(inst));
}
inline std::unique_ptr<ASMHandler> MakeARRAY_LOAD(const Operand& dst, const Operand& arr,
                                                    const Operand& idx) {
    return std::make_unique<ASMHandler>(
        std::make_unique<ArrayInst>(IROpcode::ARRAY_LOAD, dst, arr, idx));
}
inline std::unique_ptr<ASMHandler> MakeARRAY_STORE(const Operand& arr, const Operand& idx,
                                                     const Operand& val) {
    // ArrayInst for STORE: dst=val, base=arr, src=idx
    return std::make_unique<ASMHandler>(
        std::make_unique<ArrayInst>(IROpcode::ARRAY_STORE, val, arr, idx));
}
inline std::unique_ptr<ASMHandler> MakeARRAY_LEN(const Operand& dst, const Operand& arr) {
    return std::make_unique<ASMHandler>(
        std::make_unique<ArrayInst>(IROpcode::ARRAY_LEN, dst, arr, Operand::empty()));
}

// --- 异常 ---

inline std::unique_ptr<ASMHandler> MakeTHROW(const Operand& exc) {
    return std::make_unique<ASMHandler>(
        std::make_unique<OneAddrInst>(IROpcode::THROW, exc));
}
inline std::unique_ptr<ASMHandler> MakeCATCH(const Operand& exc) {
    return std::make_unique<ASMHandler>(
        std::make_unique<OneAddrInst>(IROpcode::CATCH, exc));
}
inline std::unique_ptr<ASMHandler> MakeCATCH_END() {
    return std::make_unique<ASMHandler>(
        std::make_unique<OneAddrInst>(IROpcode::CATCH_END, Operand::empty()));
}

// --- 元编程 ---

inline std::unique_ptr<ASMHandler> MakeGRAMMAR_BEGIN(const std::string& name) {
    return std::make_unique<ASMHandler>(std::make_unique<GrammarInst>(IROpcode::GRAMMAR_BEGIN, name));
}
inline std::unique_ptr<ASMHandler> MakeGRAMMAR_RULE(const std::string& grammarName,
                                                      const std::string& ruleName,
                                                      const std::string& pattern) {
    return std::make_unique<ASMHandler>(
        std::make_unique<GrammarInst>(IROpcode::GRAMMAR_RULE, grammarName, ruleName, pattern));
}
inline std::unique_ptr<ASMHandler> MakeGRAMMAR_END(const std::string& name) {
    return std::make_unique<ASMHandler>(std::make_unique<GrammarInst>(IROpcode::GRAMMAR_END, name));
}
inline std::unique_ptr<ASMHandler> MakeEXTERN_FUNC(const std::string& funcName, const std::string& sig) {
    return std::make_unique<ASMHandler>(std::make_unique<ExternInst>(funcName, sig));
}

// --- 其他 ---

inline std::unique_ptr<ASMHandler> MakeLABEL(const std::string& name) {
    return std::make_unique<ASMHandler>(std::make_unique<LabelInst>(name));
}
inline std::unique_ptr<ASMHandler> MakeNOP() {
    return std::make_unique<ASMHandler>(
        std::make_unique<OneAddrInst>(IROpcode::NOP, Operand::empty()));
}

// ==================== 辅助：标签生成器 ====================

class LabelGen {
    int _counter;
public:
    LabelGen() : _counter(++s_globalCounter) {}
    std::string next(const char* prefix = "_L") {
        return prefix + std::to_string(_counter++);
    }
private:
    inline static int s_globalCounter = 0;
};

// ==================== Layer 2: OpHandler（语义操作） ====================

// --- 栈 ---

class AllocaHandler : public Handler {
    std::string _varName;
public:
    explicit AllocaHandler(std::string name) : _varName(std::move(name)) {}
    std::vector<std::unique_ptr<Handler>> expand() override {
        std::vector<std::unique_ptr<Handler>> r;
        r.push_back(MakeALLOCA(_varName));
        return r;
    }
    Result get() const override { return Result::resultOp(Operand::sym(_varName)); }
};

class PushHandler : public Handler {
    Operand _val;
public:
    explicit PushHandler(const Operand& v) : _val(v) {}
    std::vector<std::unique_ptr<Handler>> expand() override {
        std::vector<std::unique_ptr<Handler>> r;
        r.push_back(MakePUSH(_val));
        return r;
    }
    Result get() const override { return Result::none(); }
};

class PopHandler : public Handler {
    Operand _dst;
public:
    explicit PopHandler(const Operand& d) : _dst(d) {}
    std::vector<std::unique_ptr<Handler>> expand() override {
        std::vector<std::unique_ptr<Handler>> r;
        r.push_back(MakePOP(_dst));
        return r;
    }
    Result get() const override { return Result::resultOp(_dst); }
};

// --- 移动 ---

class MovHandler : public Handler {
    Operand _dst, _src;
public:
    MovHandler(const Operand& d, const Operand& s) : _dst(d), _src(s) {}
    std::vector<std::unique_ptr<Handler>> expand() override {
        std::vector<std::unique_ptr<Handler>> r;
        r.push_back(MakeMOV(_dst, _src));
        return r;
    }
    Result get() const override { return Result::resultOp(_dst); }
};

// --- 算术 ---

class ArithHandler : public Handler {
    IROpcode _op;
    Operand _dst, _lhs, _rhs;
public:
    ArithHandler(IROpcode op, const Operand& d, const Operand& a, const Operand& b)
        : _op(op), _dst(d), _lhs(a), _rhs(b) {}
    std::vector<std::unique_ptr<Handler>> expand() override {
        std::vector<std::unique_ptr<Handler>> r;
        switch (_op) {
        case IROpcode::ADD: r.push_back(MakeADD(_dst, _lhs, _rhs)); break;
        case IROpcode::SUB: r.push_back(MakeSUB(_dst, _lhs, _rhs)); break;
        case IROpcode::MUL: r.push_back(MakeMUL(_dst, _lhs, _rhs)); break;
        case IROpcode::DIV: r.push_back(MakeDIV(_dst, _lhs, _rhs)); break;
        case IROpcode::MOD: r.push_back(MakeMOD(_dst, _lhs, _rhs)); break;
        default: break;
        }
        return r;
    }
    Result get() const override { return Result::resultOp(_dst); }
};

// --- 比较 ---

class CmpHandler : public Handler {
    IROpcode _op;
    Operand _dst, _lhs, _rhs;
public:
    CmpHandler(IROpcode op, const Operand& d, const Operand& a, const Operand& b)
        : _op(op), _dst(d), _lhs(a), _rhs(b) {}
    std::vector<std::unique_ptr<Handler>> expand() override {
        std::vector<std::unique_ptr<Handler>> r;
        switch (_op) {
        case IROpcode::CMP_EQ: r.push_back(MakeCMP_EQ(_dst, _lhs, _rhs)); break;
        case IROpcode::CMP_NE: r.push_back(MakeCMP_NE(_dst, _lhs, _rhs)); break;
        case IROpcode::CMP_LT: r.push_back(MakeCMP_LT(_dst, _lhs, _rhs)); break;
        case IROpcode::CMP_LE: r.push_back(MakeCMP_LE(_dst, _lhs, _rhs)); break;
        case IROpcode::CMP_GT: r.push_back(MakeCMP_GT(_dst, _lhs, _rhs)); break;
        case IROpcode::CMP_GE: r.push_back(MakeCMP_GE(_dst, _lhs, _rhs)); break;
        default: break;
        }
        return r;
    }
    Result get() const override { return Result::resultOp(_dst); }
};

// --- 控制流 ---

class BrHandler : public Handler {
    std::string _label;
public:
    explicit BrHandler(std::string label) : _label(std::move(label)) {}
    std::vector<std::unique_ptr<Handler>> expand() override {
        std::vector<std::unique_ptr<Handler>> r;
        r.push_back(MakeBR(_label));
        return r;
    }
    Result get() const override { return Result::none(); }
};

class BrCondNotHandler : public Handler {
    Operand _cond;
    std::string _label;
public:
    BrCondNotHandler(const Operand& cond, std::string label)
        : _cond(cond), _label(std::move(label)) {}
    std::vector<std::unique_ptr<Handler>> expand() override {
        std::vector<std::unique_ptr<Handler>> r;
        r.push_back(MakeBR_COND_NOT(_cond, _label));
        return r;
    }
    Result get() const override { return Result::none(); }
};

class CallHandler : public Handler {
    std::string _funcName;
    std::vector<Operand> _args;
    Operand _retDest;
public:
    CallHandler(std::string func, std::vector<Operand> args, const Operand& ret = Operand::empty())
        : _funcName(std::move(func)), _args(std::move(args)), _retDest(ret) {}
    std::vector<std::unique_ptr<Handler>> expand() override {
        std::vector<std::unique_ptr<Handler>> r;
        r.push_back(MakeCALL(_funcName, _args, _retDest));
        return r;
    }
    Result get() const override {
        return _retDest.name.empty() ? Result::none() : Result::resultOp(_retDest);
    }
};

class RetHandler : public Handler {
public:
    std::vector<std::unique_ptr<Handler>> expand() override {
        std::vector<std::unique_ptr<Handler>> r;
        r.push_back(MakeRET());
        return r;
    }
    Result get() const override { return Result::none(); }
};

// --- 类型转换 ---

class FtoiHandler : public Handler {
    Operand _dst, _src;
public:
    FtoiHandler(const Operand& d, const Operand& s) : _dst(d), _src(s) {}
    std::vector<std::unique_ptr<Handler>> expand() override {
        std::vector<std::unique_ptr<Handler>> r;
        r.push_back(MakeFTOI(_dst, _src));
        return r;
    }
    Result get() const override { return Result::resultOp(_dst); }
};

class ItofHandler : public Handler {
    Operand _dst, _src;
public:
    ItofHandler(const Operand& d, const Operand& s) : _dst(d), _src(s) {}
    std::vector<std::unique_ptr<Handler>> expand() override {
        std::vector<std::unique_ptr<Handler>> r;
        r.push_back(MakeITOF(_dst, _src));
        return r;
    }
    Result get() const override { return Result::resultOp(_dst); }
};

// --- 对象 ---

class NewObjHandler : public Handler {
    Operand _dst;
    std::string _className;
public:
    NewObjHandler(const Operand& d, std::string className)
        : _dst(d), _className(std::move(className)) {}
    std::vector<std::unique_ptr<Handler>> expand() override {
        std::vector<std::unique_ptr<Handler>> r;
        r.push_back(MakeNEW_OBJ(_dst, _className));
        return r;
    }
    Result get() const override { return Result::resultOp(_dst); }
};

class FieldLoadHandler : public Handler {
    Operand _dst, _base;
    std::string _field;
public:
    FieldLoadHandler(const Operand& d, const Operand& base, std::string field)
        : _dst(d), _base(base), _field(std::move(field)) {}
    std::vector<std::unique_ptr<Handler>> expand() override {
        std::vector<std::unique_ptr<Handler>> r;
        r.push_back(MakeFIELD_LOAD(_dst, _base, _field));
        return r;
    }
    Result get() const override { return Result::resultOp(_dst); }
};

class FieldStoreHandler : public Handler {
    Operand _base, _val;
    std::string _field;
public:
    FieldStoreHandler(const Operand& base, std::string field, const Operand& val)
        : _base(base), _val(val), _field(std::move(field)) {}
    std::vector<std::unique_ptr<Handler>> expand() override {
        std::vector<std::unique_ptr<Handler>> r;
        r.push_back(MakeFIELD_STORE(_base, _field, _val));
        return r;
    }
    Result get() const override { return Result::none(); }
};

// --- 数组 ---

class ArrayNewHandler : public Handler {
    Operand _dst;
    std::vector<Operand> _elems;
public:
    ArrayNewHandler(const Operand& d, std::vector<Operand> elems)
        : _dst(d), _elems(std::move(elems)) {}
    std::vector<std::unique_ptr<Handler>> expand() override {
        std::vector<std::unique_ptr<Handler>> r;
        r.push_back(MakeARRAY_NEW(_dst, std::move(_elems)));
        return r;
    }
    Result get() const override { return Result::resultOp(_dst); }
};

class ArrayLoadHandler : public Handler {
    Operand _dst, _arr, _idx;
public:
    ArrayLoadHandler(const Operand& d, const Operand& arr, const Operand& idx)
        : _dst(d), _arr(arr), _idx(idx) {}
    std::vector<std::unique_ptr<Handler>> expand() override {
        std::vector<std::unique_ptr<Handler>> r;
        r.push_back(MakeARRAY_LOAD(_dst, _arr, _idx));
        return r;
    }
    Result get() const override { return Result::resultOp(_dst); }
};

class ArrayStoreHandler : public Handler {
    Operand _arr, _idx, _val;
public:
    ArrayStoreHandler(const Operand& arr, const Operand& idx, const Operand& val)
        : _arr(arr), _idx(idx), _val(val) {}
    std::vector<std::unique_ptr<Handler>> expand() override {
        std::vector<std::unique_ptr<Handler>> r;
        r.push_back(MakeARRAY_STORE(_arr, _idx, _val));
        return r;
    }
    Result get() const override { return Result::none(); }
};

class ArrayLenHandler : public Handler {
    Operand _dst, _arr;
public:
    ArrayLenHandler(const Operand& d, const Operand& arr) : _dst(d), _arr(arr) {}
    std::vector<std::unique_ptr<Handler>> expand() override {
        std::vector<std::unique_ptr<Handler>> r;
        r.push_back(MakeARRAY_LEN(_dst, _arr));
        return r;
    }
    Result get() const override { return Result::resultOp(_dst); }
};

// --- 标签 ---

class LabelHandler : public Handler {
    std::string _name;
public:
    explicit LabelHandler(std::string name) : _name(std::move(name)) {}
    std::vector<std::unique_ptr<Handler>> expand() override {
        std::vector<std::unique_ptr<Handler>> r;
        r.push_back(MakeLABEL(_name));
        return r;
    }
    Result get() const override { return Result::resultStr(_name); }
};

// --- 辅助：批量展开子 Handler 并移入结果向量 ---

inline void expandAll(std::vector<std::unique_ptr<Handler>>& handlers,
                      std::vector<std::unique_ptr<Handler>>& dst) {
    for (auto& h : handlers) {
        auto children = h->expand();
        if (children.empty()) {
            // Leaf (e.g., ASMHandler): push itself so walker can collect
            dst.push_back(std::move(h));
        } else {
            for (auto& c : children) dst.push_back(std::move(c));
        }
    }
}

// 将现有 IRCommand 向量包装为 ASMHandler 向量（渐进迁移用）
inline std::vector<std::unique_ptr<Handler>> wrapIR(
    std::vector<std::unique_ptr<IRCommand>>& irs) {
    std::vector<std::unique_ptr<Handler>> result;
    for (auto& ir : irs)
        result.push_back(std::make_unique<ASMHandler>(std::move(ir)));
    return result;
}

// 将单个 IRCommand 包装为 ASMHandler
inline std::unique_ptr<ASMHandler> wrapOne(std::unique_ptr<IRCommand> cmd) {
    return std::make_unique<ASMHandler>(std::move(cmd));
}

// ==================== Layer 3: CompositeHandler（语法结构） ====================

// --- VarDecl ---

class VarDeclHandler : public Handler {
    std::string _varName;
    Operand _initValue;
    bool _hasInit;
public:
    VarDeclHandler(std::string name, Operand init = Operand::empty(), bool hasInit = false)
        : _varName(std::move(name)), _initValue(std::move(init)), _hasInit(hasInit) {}
    std::vector<std::unique_ptr<Handler>> expand() override {
        std::vector<std::unique_ptr<Handler>> r;
        r.push_back(std::make_unique<AllocaHandler>(_varName));
        if (_hasInit)
            r.push_back(std::make_unique<MovHandler>(Operand::sym(_varName), _initValue));
        return r;
    }
    Result get() const override { return Result::resultOp(Operand::sym(_varName)); }
};

// --- IfElse ---

class IfElseHandler : public Handler {
    Operand _cond;
    std::vector<std::unique_ptr<Handler>> _thenBody;
    std::vector<std::unique_ptr<Handler>> _elseBody;
    LabelGen& _labels;
public:
    IfElseHandler(const Operand& cond,
                  std::vector<std::unique_ptr<Handler>> thenBody,
                  std::vector<std::unique_ptr<Handler>> elseBody,
                  LabelGen& labels)
        : _cond(cond), _thenBody(std::move(thenBody)),
          _elseBody(std::move(elseBody)), _labels(labels) {}

    std::vector<std::unique_ptr<Handler>> expand() override {
        auto elseLabel = _labels.next("_else_");
        auto endLabel = _labels.next("_end_");
        std::vector<std::unique_ptr<Handler>> r;
        r.push_back(std::make_unique<BrCondNotHandler>(_cond, elseLabel));
        expandAll(_thenBody, r);
        r.push_back(std::make_unique<BrHandler>(endLabel));
        r.push_back(std::make_unique<LabelHandler>(elseLabel));
        expandAll(_elseBody, r);
        r.push_back(std::make_unique<LabelHandler>(endLabel));
        return r;
    }
    Result get() const override { return Result::none(); }
};

// --- While ---

class WhileHandler : public Handler {
    // condition-producing handlers
    std::vector<std::unique_ptr<Handler>> _condHandlers;
    Operand _condResult;
    std::vector<std::unique_ptr<Handler>> _body;
    LabelGen& _labels;
public:
    WhileHandler(std::vector<std::unique_ptr<Handler>> condHandlers,
                 const Operand& condResult,
                 std::vector<std::unique_ptr<Handler>> body,
                 LabelGen& labels)
        : _condHandlers(std::move(condHandlers)), _condResult(condResult),
          _body(std::move(body)), _labels(labels) {}

    std::vector<std::unique_ptr<Handler>> expand() override {
        auto loopLabel = _labels.next("_loop_");
        auto endLabel = _labels.next("_wend_");
        std::vector<std::unique_ptr<Handler>> r;
        r.push_back(std::make_unique<LabelHandler>(loopLabel));
        expandAll(_condHandlers, r);
        r.push_back(std::make_unique<BrCondNotHandler>(_condResult, endLabel));
        expandAll(_body, r);
        r.push_back(std::make_unique<BrHandler>(loopLabel));
        r.push_back(std::make_unique<LabelHandler>(endLabel));
        return r;
    }
    Result get() const override { return Result::none(); }
};

// --- For ---

class ForHandler : public Handler {
    std::vector<std::unique_ptr<Handler>> _init;
    std::vector<std::unique_ptr<Handler>> _condHandlers;
    Operand _condResult;
    std::vector<std::unique_ptr<Handler>> _update;
    std::vector<std::unique_ptr<Handler>> _body;
    LabelGen& _labels;
public:
    ForHandler(std::vector<std::unique_ptr<Handler>> init,
               std::vector<std::unique_ptr<Handler>> condHandlers,
               const Operand& condResult,
               std::vector<std::unique_ptr<Handler>> update,
               std::vector<std::unique_ptr<Handler>> body,
               LabelGen& labels)
        : _init(std::move(init)), _condHandlers(std::move(condHandlers)),
          _condResult(condResult), _update(std::move(update)),
          _body(std::move(body)), _labels(labels) {}

    std::vector<std::unique_ptr<Handler>> expand() override {
        auto loopLabel = _labels.next("_for_");
        auto contLabel = _labels.next("_cont_");
        auto endLabel = _labels.next("_fend_");
        std::vector<std::unique_ptr<Handler>> r;
        expandAll(_init, r);
        r.push_back(std::make_unique<LabelHandler>(loopLabel));
        expandAll(_condHandlers, r);
        r.push_back(std::make_unique<BrCondNotHandler>(_condResult, endLabel));
        expandAll(_body, r);
        r.push_back(std::make_unique<LabelHandler>(contLabel));
        expandAll(_update, r);
        r.push_back(std::make_unique<BrHandler>(loopLabel));
        r.push_back(std::make_unique<LabelHandler>(endLabel));
        return r;
    }
    Result get() const override { return Result::none(); }
};

// --- Function ---

class FunctionHandler : public Handler {
    std::string _funcName;
    std::vector<std::string> _params;
    std::vector<std::unique_ptr<Handler>> _body;
    LabelGen& _labels;
public:
    FunctionHandler(std::string funcName,
                    std::vector<std::string> params,
                    std::vector<std::unique_ptr<Handler>> body,
                    LabelGen& labels)
        : _funcName(std::move(funcName)), _params(std::move(params)),
          _body(std::move(body)), _labels(labels) {}

    std::vector<std::unique_ptr<Handler>> expand() override {
        auto entryLabel = "_func_" + _funcName;
        auto endLabel = "_fend_" + _funcName;
        std::vector<std::unique_ptr<Handler>> r;
        r.push_back(std::make_unique<BrHandler>(endLabel));
        r.push_back(std::make_unique<LabelHandler>(entryLabel));
        for (const auto& p : _params)
            r.push_back(std::make_unique<PopHandler>(Operand::sym(p)));
        expandAll(_body, r);
        r.push_back(std::make_unique<RetHandler>());
        r.push_back(std::make_unique<LabelHandler>(endLabel));
        return r;
    }
    Result get() const override { return Result::none(); }
};

// --- Class ---

class ClassDeclHandler : public Handler {
    std::string _className;
    std::vector<std::string> _fieldNames;
    std::vector<std::unique_ptr<Handler>> _methodHandlers; // FunctionHandlers
public:
    ClassDeclHandler(std::string className,
                     std::vector<std::string> fieldNames,
                     std::vector<std::unique_ptr<Handler>> methods)
        : _className(std::move(className)), _fieldNames(std::move(fieldNames)),
          _methodHandlers(std::move(methods)) {}

    std::vector<std::unique_ptr<Handler>> expand() override {
        std::vector<std::unique_ptr<Handler>> r;
        r.push_back(MakeCLASS_BEGIN(_className));
        for (const auto& f : _fieldNames)
            r.push_back(MakeFIELD(_className, f));
        for (auto& m : _methodHandlers) {
            auto sub = m->expand();
            for (auto& s : sub) r.push_back(std::move(s));
        }
        r.push_back(MakeCLASS_END(_className));
        return r;
    }
    Result get() const override { return Result::none(); }
};

// --- Property Getter / Setter ---

class PropertyGetterHandler : public Handler {
    std::string _className, _propName;
    std::vector<std::unique_ptr<Handler>> _body;
    LabelGen& _labels;
public:
    PropertyGetterHandler(std::string className, std::string propName,
                          std::vector<std::unique_ptr<Handler>> body, LabelGen& labels)
        : _className(std::move(className)), _propName(std::move(propName)),
          _body(std::move(body)), _labels(labels) {}

    std::vector<std::unique_ptr<Handler>> expand() override {
        auto funcName = _className + ".get_" + _propName;
        auto entryLabel = "_func_" + funcName;
        auto endLabel = "_fend_" + funcName;
        std::vector<std::unique_ptr<Handler>> r;
        r.push_back(std::make_unique<BrHandler>(endLabel));
        r.push_back(std::make_unique<LabelHandler>(entryLabel));
        r.push_back(std::make_unique<PopHandler>(Operand::sym("this")));
        expandAll(_body, r);
        r.push_back(std::make_unique<RetHandler>());
        r.push_back(std::make_unique<LabelHandler>(endLabel));
        return r;
    }
    Result get() const override { return Result::none(); }
};

class PropertySetterHandler : public Handler {
    std::string _className, _propName;
    std::vector<std::unique_ptr<Handler>> _body;
    LabelGen& _labels;
public:
    PropertySetterHandler(std::string className, std::string propName,
                          std::vector<std::unique_ptr<Handler>> body, LabelGen& labels)
        : _className(std::move(className)), _propName(std::move(propName)),
          _body(std::move(body)), _labels(labels) {}

    std::vector<std::unique_ptr<Handler>> expand() override {
        auto funcName = _className + ".set_" + _propName;
        auto entryLabel = "_func_" + funcName;
        auto endLabel = "_fend_" + funcName;
        std::vector<std::unique_ptr<Handler>> r;
        r.push_back(std::make_unique<BrHandler>(endLabel));
        r.push_back(std::make_unique<LabelHandler>(entryLabel));
        r.push_back(std::make_unique<PopHandler>(Operand::sym("this")));
        r.push_back(std::make_unique<PopHandler>(Operand::sym("value")));
        expandAll(_body, r);
        r.push_back(std::make_unique<RetHandler>());
        r.push_back(std::make_unique<LabelHandler>(endLabel));
        return r;
    }
    Result get() const override { return Result::none(); }
};

// --- Lambda ---

class LambdaHandler : public Handler {
    std::string _lambdaName;
    std::vector<std::string> _params;
    std::vector<std::unique_ptr<Handler>> _body;
    bool _isExprBody;
    std::string _retTemp;
    LabelGen& _labels;
public:
    LambdaHandler(std::string lambdaName,
                  std::vector<std::string> params,
                  std::vector<std::unique_ptr<Handler>> body,
                  bool isExprBody,
                  const std::string& retTemp,
                  LabelGen& labels)
        : _lambdaName(std::move(lambdaName)), _params(std::move(params)),
          _body(std::move(body)), _isExprBody(isExprBody),
          _retTemp(retTemp), _labels(labels) {}

    std::vector<std::unique_ptr<Handler>> expand() override {
        auto entryLabel = "_func_" + _lambdaName;
        auto endLabel = "_fend_" + _lambdaName;
        std::vector<std::unique_ptr<Handler>> r;
        r.push_back(std::make_unique<BrHandler>(endLabel));
        r.push_back(std::make_unique<LabelHandler>(entryLabel));
        for (const auto& p : _params)
            r.push_back(std::make_unique<PopHandler>(Operand::sym(p)));
        expandAll(_body, r);
        if (_isExprBody && !_retTemp.empty())
            r.push_back(std::make_unique<PushHandler>(Operand::sym(_retTemp)));
        r.push_back(std::make_unique<RetHandler>());
        r.push_back(std::make_unique<LabelHandler>(endLabel));
        return r;
    }
    Result get() const override { return Result::resultStr(_lambdaName); }
};

// --- TempExpr: ALLOCA + op, 返回临时变量操作数 ---

class TempExprHandler : public Handler {
    std::string _tempName;
    std::vector<std::unique_ptr<Handler>> _ops;
public:
    TempExprHandler(std::string tempName,
                    std::vector<std::unique_ptr<Handler>> ops)
        : _tempName(std::move(tempName)), _ops(std::move(ops)) {}

    std::vector<std::unique_ptr<Handler>> expand() override {
        std::vector<std::unique_ptr<Handler>> r;
        r.push_back(std::make_unique<AllocaHandler>(_tempName));
        expandAll(_ops, r);
        return r;
    }
    Result get() const override { return Result::resultOp(Operand::sym(_tempName)); }
};

// --- Enum 声明 ---

class EnumDeclHandler : public Handler {
    std::string _enumName;
    std::vector<std::pair<std::string, int64_t>> _members;
public:
    EnumDeclHandler(std::string enumName,
                    std::vector<std::pair<std::string, int64_t>> members)
        : _enumName(std::move(enumName)), _members(std::move(members)) {}

    std::vector<std::unique_ptr<Handler>> expand() override {
        std::vector<std::unique_ptr<Handler>> r;
        for (auto& [name, val] : _members) {
            auto varName = _enumName + "_" + name;
            r.push_back(std::make_unique<AllocaHandler>(varName));
            r.push_back(std::make_unique<MovHandler>(
                Operand::sym(varName), Operand::imm(static_cast<uint64_t>(val))));
        }
        return r;
    }
    Result get() const override { return Result::none(); }
};

// ==================== Layer 4: 用户高层 Handler ====================

// --- 语句序列：{ stmt1; stmt2; ... } ---

class CodeBlockHandler : public Handler {
    std::vector<std::unique_ptr<Handler>> _stmts;
public:
    explicit CodeBlockHandler(std::vector<std::unique_ptr<Handler>> stmts)
        : _stmts(std::move(stmts)) {}

    std::vector<std::unique_ptr<Handler>> expand() override {
        std::vector<std::unique_ptr<Handler>> r;
        expandAll(_stmts, r);
        return r;
    }
    Result get() const override { return Result::none(); }
};

// --- 表达式语句（求值后丢弃结果） ---

class ExprStmtHandler : public Handler {
    std::unique_ptr<Handler> _expr;
public:
    explicit ExprStmtHandler(std::unique_ptr<Handler> expr)
        : _expr(std::move(expr)) {}

    std::vector<std::unique_ptr<Handler>> expand() override {
        return _expr->expand();
    }
    Result get() const override { return Result::none(); }
};

// --- 便捷打印 ---

class PrintHandler : public Handler {
    std::string _func;  // "Print" or "PrintLine"
    Operand _arg;
public:
    PrintHandler(const std::string& func, const Operand& arg)
        : _func(func), _arg(arg) {}

    std::vector<std::unique_ptr<Handler>> expand() override {
        CallHandler ch(_func, {_arg});
        return ch.expand();
    }
    Result get() const override { return Result::none(); }
};

// --- 带返回值的 return ---

class ReturnExprHandler : public Handler {
    std::unique_ptr<Handler> _expr;
public:
    explicit ReturnExprHandler(std::unique_ptr<Handler> expr)
        : _expr(std::move(expr)) {}

    std::vector<std::unique_ptr<Handler>> expand() override {
        std::vector<std::unique_ptr<Handler>> r;
        auto sub = _expr->expand();
        for (auto& s : sub) r.push_back(std::move(s));
        // PUSH last result + RET
        r.push_back(std::make_unique<RetHandler>());
        return r;
    }
    Result get() const override { return Result::none(); }
};

// ==================== Handler 树 walker ====================

// 递归展开 Handler 树，收集所有叶子 ASMHandler 的 IRCommand（转移所有权）
inline void collectIRTree(Handler& root,
                          std::vector<std::unique_ptr<IRCommand>>& out) {
    auto children = root.expand();
    if (children.empty()) {
        // 尝试 ASMHandler
        if (auto* asmH = dynamic_cast<ASMHandler*>(&root)) {
            auto cmd = asmH->extract();
            if (cmd) out.push_back(std::move(cmd));
        }
        return;
    }
    for (auto& child : children) {
        collectIRTree(*child, out);
    }
}

} // namespace es
