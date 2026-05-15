#include "IRCommand.h"
#include "Type.h"

#include <sstream>
#include <stdexcept>

namespace es {

// ==================== Operand ====================

std::string Operand::toString() const {
    switch (type) {
        case Type::REGISTER: return "%" + name;
        case Type::IMMEDIATE:
        if (isDouble) return std::to_string(doubleValue);
        return std::to_string(value);
        case Type::LABEL:    return "@" + name;
        case Type::SYMBOL:   return "$" + name;
    }
    return "?";
}

// ==================== IRCommand ====================

static const char* opcodeName(IROpcode op) {
    switch (op) {
        case IROpcode::MOV:       return "MOV";
        case IROpcode::LOAD:      return "LOAD";
        case IROpcode::STORE:     return "STORE";
        case IROpcode::ALLOCA:    return "ALLOCA";
        case IROpcode::PUSH:      return "PUSH";
        case IROpcode::POP:       return "POP";
        case IROpcode::ADD:       return "ADD";
        case IROpcode::SUB:       return "SUB";
        case IROpcode::MUL:       return "MUL";
        case IROpcode::DIV:       return "DIV";
        case IROpcode::MOD:       return "MOD";
        case IROpcode::CMP_EQ:    return "CMP_EQ";
        case IROpcode::CMP_NE:    return "CMP_NE";
        case IROpcode::CMP_LT:    return "CMP_LT";
        case IROpcode::CMP_LE:    return "CMP_LE";
        case IROpcode::CMP_GT:    return "CMP_GT";
        case IROpcode::CMP_GE:    return "CMP_GE";
        case IROpcode::AND:       return "AND";
        case IROpcode::OR:        return "OR";
        case IROpcode::NOT:       return "NOT";
        case IROpcode::BR:        return "BR";
        case IROpcode::BR_COND:   return "BR_COND";
        case IROpcode::BR_COND_NOT: return "BR_COND_NOT";
        case IROpcode::CALL:      return "CALL";
        case IROpcode::RET:       return "RET";
        case IROpcode::TRUNC:     return "TRUNC";
        case IROpcode::ZEXT:      return "ZEXT";
        case IROpcode::FTOI:      return "FTOI";
        case IROpcode::ITOF:      return "ITOF";
        case IROpcode::CLASS_BEGIN: return "CLASS_BEGIN";
        case IROpcode::CLASS_END:   return "CLASS_END";
        case IROpcode::FIELD:       return "FIELD";
        case IROpcode::NEW_OBJ:     return "NEW_OBJ";
        case IROpcode::FIELD_LOAD:  return "FIELD_LOAD";
        case IROpcode::FIELD_STORE: return "FIELD_STORE";
        case IROpcode::ARRAY_NEW:   return "ARRAY_NEW";
        case IROpcode::ARRAY_LOAD:  return "ARRAY_LOAD";
        case IROpcode::ARRAY_STORE: return "ARRAY_STORE";
        case IROpcode::ARRAY_LEN:   return "ARRAY_LEN";
        case IROpcode::THROW:       return "THROW";
        case IROpcode::CATCH:       return "CATCH";
        case IROpcode::CATCH_END:   return "CATCH_END";
        case IROpcode::GRAMMAR_BEGIN: return "GRAMMAR_BEGIN";
        case IROpcode::GRAMMAR_RULE:  return "GRAMMAR_RULE";
        case IROpcode::GRAMMAR_END:   return "GRAMMAR_END";
        case IROpcode::EXTERN_FUNC:   return "EXTERN_FUNC";
        case IROpcode::LABEL:        return "LABEL";
        case IROpcode::NOP:          return "NOP";
    }
    return "UNKNOWN";
}

std::string IRCommand::toString() const {
    return std::string(opcodeName(_opcode));
}

// ==================== OneAddrInst ====================

std::string OneAddrInst::toString() const {
    return std::string(opcodeName(_opcode)) + " " + _a.toString();
}

// ==================== TwoAddrInst ====================

std::string TwoAddrInst::toString() const {
    return std::string(opcodeName(_opcode)) + " " + _dst.toString() + ", " + _src.toString();
}

// ==================== ThreeAddrInst ====================

std::string ThreeAddrInst::toString() const {
    return std::string(opcodeName(_opcode)) + " " +
           _dst.toString() + ", " + _src1.toString() + ", " + _src2.toString();
}

// ==================== AllocaInst ====================

void AllocaInst::concretize(const std::unordered_map<std::string, Type*>& typeMap) {
    auto it = typeMap.find(_varName);
    if (it != typeMap.end()) {
        _size = it->second->size();
    }
}

std::string AllocaInst::toString() const {
    return "ALLOCA $" + _varName + ( _size > 0 ? " (" + std::to_string(_size) + " bytes)" : "");
}

// ==================== CallInst ====================

std::string CallInst::toString() const {
    std::ostringstream oss;
    oss << "CALL " << ( _retDest.name.empty() ? "" : _retDest.toString() + " = " )
        << "$" << _funcName << "(";
    for (size_t i = 0; i < _args.size(); ++i) {
        if (i > 0) oss << ", ";
        oss << _args[i].toString();
    }
    oss << ")";
    return oss.str();
}

// ==================== BrCondNotInst ====================

std::string BrCondNotInst::toString() const {
    return "BR_COND_NOT " + _condition.toString() + ", " + _label.toString();
}

// ==================== LabelInst ====================

std::string LabelInst::toString() const {
    return "LABEL @" + _name;
}

// ==================== NewInst ====================

std::string NewInst::toString() const {
    return "NEW_OBJ " + _dst.toString() + ", " + _className;
}

// ==================== FieldInst ====================

std::string FieldInst::toString() const {
    std::string op = _opcode == IROpcode::FIELD_LOAD ? "FIELD_LOAD" : "FIELD_STORE";
    return op + " " + _base.toString() + ", ." + _field + ", " + _other.toString();
}

// ==================== ArrayInst ====================

std::string ArrayInst::toString() const {
    std::string op = opcodeName(_opcode);
    if (_opcode == IROpcode::ARRAY_NEW) {
        std::string s = op + " " + _dst.toString() + " = [";
        for (size_t i = 0; i < _elements.size(); ++i) {
            if (i > 0) s += ", ";
            s += _elements[i].toString();
        }
        s += "]";
        return s;
    }
    if (_opcode == IROpcode::ARRAY_LOAD)
        return op + " " + _dst.toString() + ", " + _base.toString() + ", " + _src.toString();
    if (_opcode == IROpcode::ARRAY_STORE)
        return op + " " + _base.toString() + ", " + _src.toString() + ", " + _dst.toString();
    if (_opcode == IROpcode::ARRAY_LEN)
        return op + " " + _dst.toString() + ", " + _base.toString();
    return op;
}

// ==================== GrammarInst ====================

std::string GrammarInst::toString() const {
    std::string op = opcodeName(_opcode);
    if (_opcode == IROpcode::GRAMMAR_RULE)
        return op + " " + _grammarName + "." + _ruleName + " = " + _patternStr;
    return op + " " + _grammarName;
}

// ==================== ExternInst ====================

void ExternInst::parseSig() {
    auto colon = _sig.find(':');
    if (colon != std::string::npos) {
        _paramTypes = _sig.substr(0, colon);
        _retType = _sig.substr(colon + 1);
    }
}

std::string ExternInst::toString() const {
    return "EXTERN_FUNC " + _funcName + "(" + _sig + ")";
}

} // namespace es
