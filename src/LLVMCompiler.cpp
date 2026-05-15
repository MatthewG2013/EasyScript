#ifdef LLVM_AVAILABLE

#include "LLVMCompiler.h"
#include "LLVMRuntime.h"
#include "SymbolTable.h"

#include <llvm/IR/Verifier.h>
#include <llvm/IR/LegacyPassManager.h>
#include <llvm/MC/TargetRegistry.h>
#include <llvm/Support/FileSystem.h>
#include <llvm/Support/TargetSelect.h>
#include <llvm/Support/raw_ostream.h>
#include <llvm/Target/TargetMachine.h>
#include <llvm/Target/TargetOptions.h>
#include <llvm/TargetParser/Host.h>
#include <llvm/TargetParser/Triple.h>
#include <iostream>
#include <cstring>
#include <sstream>

namespace es {

// Forward declarations for static helpers
static llvm::Value* buildESValue(llvm::IRBuilder<>&, llvm::StructType*,
                                  llvm::Value*, llvm::Value*);
// Note: esvTy kept in buildESValue signature for clarity, removed from extract helpers
static llvm::Value* extractI64FromPayload(llvm::IRBuilder<>&, llvm::Value*);
static llvm::Value* extractDoubleFromPayload(llvm::IRBuilder<>&, llvm::Value*);

// Serialize a GrammarDef to the format expected by parseSerializedGrammar in LLVMRuntime.
// Format: "name:rule1:kind:val,kind:val;rule2:kind:val"
// where kind is 'T'=Token, 'R'=Ref, 'L'=Literal
// ==================== LLVMCompiler Constructor ====================

LLVMCompiler::LLVMCompiler() {
    _ctx = std::make_unique<llvm::LLVMContext>();

    // ---- LLVM primitive types ----
    _int64Ty  = llvm::Type::getInt64Ty(*_ctx);
    _doubleTy = llvm::Type::getDoubleTy(*_ctx);
    _int8Ty   = llvm::Type::getInt8Ty(*_ctx);
    _int8PtrTy = llvm::PointerType::getUnqual(*_ctx);
    _int1Ty   = llvm::Type::getInt1Ty(*_ctx);
    _int32Ty  = llvm::Type::getInt32Ty(*_ctx);
    _voidTy   = llvm::Type::getVoidTy(*_ctx);

    // ESValue = { i64 (tag), i64 (payload) }
    _esValueTy = llvm::StructType::create(
        *_ctx, {_int64Ty, _int64Ty}, "ESValue");
    _esValuePtrTy = llvm::PointerType::getUnqual(*_ctx); // opaque pointer
}

LLVMCompiler::~LLVMCompiler() = default;

// ==================== Compile Entry ====================

std::unique_ptr<llvm::Module>
LLVMCompiler::compile(const std::vector<std::unique_ptr<IRCommand>>& irSet,
                      const std::string& moduleName) {
    // Create fresh module
    _module = std::make_unique<llvm::Module>(moduleName, *_ctx);

    // Set target triple BEFORE generating any IR — critical for ABI
    _module->setTargetTriple(llvm::Triple(llvm::sys::getDefaultTargetTriple()));

    _builder = std::make_unique<llvm::IRBuilder<>>(*_ctx);
    _blocks.clear();
    _labelToBB.clear();
    _locals.clear();
    _globals.clear();
    _userFuncs.clear();
    _funcRefs.clear();
    _builtinFns.clear();
    _externFns.clear();

    // ---- Declare runtime functions (all pointer-based to avoid ABI issues) ----

    // void es_add/sub/mul/div/mod(ESValue* ret, ESValue* a, ESValue* b)
    auto esvBinOpTy = llvm::FunctionType::get(
        _voidTy, {_esValuePtrTy, _esValuePtrTy, _esValuePtrTy}, false);
    _esAddFn = _module->getOrInsertFunction("es_add", esvBinOpTy);
    _esSubFn = _module->getOrInsertFunction("es_sub", esvBinOpTy);
    _esMulFn = _module->getOrInsertFunction("es_mul", esvBinOpTy);
    _esDivFn = _module->getOrInsertFunction("es_div", esvBinOpTy);
    _esModFn = _module->getOrInsertFunction("es_mod", esvBinOpTy);

    // int64_t es_cmp(ESValue*, ESValue*)
    auto cmpTy = llvm::FunctionType::get(_int64Ty, {_esValuePtrTy, _esValuePtrTy}, false);
    _esCmpFn = _module->getOrInsertFunction("es_cmp", cmpTy);

    // bool es_to_bool(ESValue*)
    auto toBoolTy = llvm::FunctionType::get(_int1Ty, {_esValuePtrTy}, false);
    _esToBoolFn = _module->getOrInsertFunction("es_to_bool", toBoolTy);

    // void es_log_not(ESValue* ret, ESValue* v)
    auto notTy = llvm::FunctionType::get(_voidTy, {_esValuePtrTy, _esValuePtrTy}, false);
    _esLogNotFn = _module->getOrInsertFunction("es_log_not", notTy);

    // void es_print(ESValue*)
    auto printTy = llvm::FunctionType::get(_voidTy, {_esValuePtrTy}, false);
    _esPrintFn = _module->getOrInsertFunction("es_print", printTy);

    // void es_println(ESValue*)
    _esPrintlnFn = _module->getOrInsertFunction("es_println", printTy);

    // int64_t es_new_object()
    auto newObjTy = llvm::FunctionType::get(_int64Ty, {}, false);
    _esNewObjectFn = _module->getOrInsertFunction("es_new_object", newObjTy);

    // int64_t es_new_array(int32_t, ESValue*)
    auto newArrTy = llvm::FunctionType::get(_int64Ty, {_int32Ty, _esValuePtrTy}, false);
    _esNewArrayFn = _module->getOrInsertFunction("es_new_array", newArrTy);

    // void es_field_load(ESValue* ret, int64_t objId, i8* fieldName)
    auto fieldLoadTy = llvm::FunctionType::get(
        _voidTy, {_esValuePtrTy, _int64Ty, _int8PtrTy}, false);
    _esFieldLoadFn = _module->getOrInsertFunction("es_field_load", fieldLoadTy);

    // void es_field_store(int64_t objId, i8* fieldName, ESValue* val)
    auto fieldStoreTy = llvm::FunctionType::get(
        _voidTy, {_int64Ty, _int8PtrTy, _esValuePtrTy}, false);
    _esFieldStoreFn = _module->getOrInsertFunction("es_field_store", fieldStoreTy);

    // void es_array_load(ESValue* ret, int64_t arrId, int64_t idx)
    auto arrLoadTy = llvm::FunctionType::get(
        _voidTy, {_esValuePtrTy, _int64Ty, _int64Ty}, false);
    _esArrayLoadFn = _module->getOrInsertFunction("es_array_load", arrLoadTy);

    // void es_array_store(int64_t arrId, int64_t idx, ESValue* val)
    auto arrStoreTy = llvm::FunctionType::get(
        _voidTy, {_int64Ty, _int64Ty, _esValuePtrTy}, false);
    _esArrayStoreFn = _module->getOrInsertFunction("es_array_store", arrStoreTy);

    // int64_t es_array_len(int64_t)
    auto arrLenTy = llvm::FunctionType::get(_int64Ty, {_int64Ty}, false);
    _esArrayLenFn = _module->getOrInsertFunction("es_array_len", arrLenTy);

    // ---- Register builtin convenience wrappers ----
    _builtinFns["PrintLine"] = _esPrintlnFn;
    _builtinFns["Print"] = _esPrintFn;

    // ---- Pass 1: Build CFG and scan user functions ----
    buildCFG(irSet);
    scanUserFunctions(irSet);

    // Create entry function
    createEntryFunction();

    // ---- Pass 2: Emit IR ----
    emitProgram(irSet);

    // Verify the module
    if (llvm::verifyModule(*_module, &llvm::errs())) {
        std::cerr << "[LLVM] Module verification failed\n";
        return nullptr;
    }

    if (options.dumpLLVM) {
        _module->print(llvm::errs(), nullptr);
    }

    return std::move(_module);
}

// ==================== Pass 1: CFG Construction ====================

void LLVMCompiler::buildCFG(const std::vector<std::unique_ptr<IRCommand>>& irSet) {
    // First, find all label positions
    std::unordered_map<std::string, size_t> labelPositions;
    for (size_t i = 0; i < irSet.size(); ++i) {
        auto* label = dynamic_cast<const LabelInst*>(irSet[i].get());
        if (label) {
            labelPositions[label->name()] = i;
        }
    }

    // Build blocks
    size_t blockStart = 0;
    std::string currentLabel;

    for (size_t i = 0; i < irSet.size(); ++i) {
        auto* label = dynamic_cast<const LabelInst*>(irSet[i].get());
        if (label) {
            // If there's a non-empty preceding block, finalize it
            if (i > blockStart) {
                BasicBlockInfo prevBlock;
                prevBlock.startIp = blockStart;
                prevBlock.endIp = i - 1;
                prevBlock.label = currentLabel;
                _blocks.push_back(prevBlock);
            }
            // Start new block at this label
            blockStart = i;
            currentLabel = label->name();
            continue;
        }

        // Check for terminators
        auto opc = irSet[i]->opcode();
        bool isTerminator = (opc == IROpcode::BR ||
                             opc == IROpcode::BR_COND ||
                             opc == IROpcode::BR_COND_NOT ||
                             opc == IROpcode::RET);
        if (isTerminator) {
            BasicBlockInfo block;
            block.startIp = blockStart;
            block.endIp = i;
            block.label = currentLabel;
            _blocks.push_back(block);

            blockStart = i + 1;
            currentLabel.clear();
        }
    }

    // Final block
    if (blockStart < irSet.size()) {
        BasicBlockInfo block;
        block.startIp = blockStart;
        block.endIp = irSet.size() - 1;
        block.label = currentLabel;
        _blocks.push_back(block);
    }

    // Set fallthrough labels
    for (size_t i = 0; i < _blocks.size(); ++i) {
        if (i + 1 < _blocks.size() && !_blocks[i + 1].label.empty()) {
            _blocks[i].fallthroughLabel = _blocks[i + 1].label;
        }
    }
}

void LLVMCompiler::scanUserFunctions(const std::vector<std::unique_ptr<IRCommand>>& irSet) {
    // Find all _func_xxx labels, count POPs after each to determine arg count
    for (size_t i = 0; i < irSet.size(); ++i) {
        auto* label = dynamic_cast<const LabelInst*>(irSet[i].get());
        if (!label || !label->name().starts_with("_func_")) continue;

        std::string funcName = label->name().substr(6); // remove "_func_"
        if (_userFuncs.find(funcName) != _userFuncs.end()) continue;

        // Count consecutive POP instructions starting after this label
        int numArgs = 0;
        for (size_t j = i + 1; j < irSet.size(); ++j) {
            // Stop at labels or non-POP/non-ALLOCA instructions
            auto opc = irSet[j]->opcode();
            if (opc == IROpcode::LABEL) break;
            if (opc == IROpcode::POP) { ++numArgs; continue; }
            if (opc == IROpcode::ALLOCA) continue; // local vars, still counting args
            break; // first real instruction — stop counting
        }

        // Create function with correct signature: void (ptr ret, ptr arg0, ..., ptr argN)
        std::vector<llvm::Type*> paramTys(numArgs + 1, _esValuePtrTy);
        auto* funcTy = llvm::FunctionType::get(_voidTy, paramTys, false);
        auto* func = llvm::Function::Create(
            funcTy, llvm::Function::ExternalLinkage, "_func_" + funcName, _module.get());
        _userFuncs[funcName] = func;
    }
}

void LLVMCompiler::createEntryFunction() {
    auto* mainTy = llvm::FunctionType::get(_int32Ty, {}, false);
    _mainFunc = llvm::Function::Create(
        mainTy, llvm::Function::ExternalLinkage, "main", _module.get());
    _currentFunc = _mainFunc;
}

void LLVMCompiler::assignBlocksToFunctions() {
    std::string currentFunc;
    for (auto& block : _blocks) {
        if (block.label.starts_with("_func_")) {
            currentFunc = block.label.substr(6); // remove "_func_"
        } else if (block.label.starts_with("_fend_")) {
            currentFunc.clear();
        }
        block.funcName = currentFunc;
    }
}

// ==================== Pass 2: Emit Program ====================

void LLVMCompiler::emitProgram(const std::vector<std::unique_ptr<IRCommand>>& irSet) {
    assignBlocksToFunctions();

    // ---- Emit main function ----
    _currentFunc = _mainFunc;

    for (auto& block : _blocks) {
        if (!block.funcName.empty()) continue; // skip function body blocks
        std::string bbName = block.label.empty() ? "entry" : block.label;
        block.llvmBB = llvm::BasicBlock::Create(*_ctx, bbName, _mainFunc);
        if (!block.label.empty()) _labelToBB[block.label] = block.llvmBB;
    }

    bool firstBlock = true;
    for (auto& block : _blocks) {
        if (!block.funcName.empty()) continue;
        if (firstBlock) { _builder->SetInsertPoint(block.llvmBB); firstBlock = false; }
        emitBlock(block, irSet);
    }

    if (!_mainFunc->back().getTerminator()) {
        _builder->SetInsertPoint(&_mainFunc->back());
        _builder->CreateRet(_builder->getInt32(0));
    }

    // ---- Emit user functions ----
    for (auto& [funcName, func] : _userFuncs) {
        emitFunctionBody(func, funcName, irSet);
    }
}

void LLVMCompiler::emitFunctionBody(llvm::Function* func, const std::string& funcName,
                                     const std::vector<std::unique_ptr<IRCommand>>& irSet) {
    _currentFunc = func;
    _locals.clear(); // fresh scope for function
    _popIndex = 0;

    // Collect blocks for this function
    std::vector<BasicBlockInfo*> funcBlocks;
    for (auto& block : _blocks) {
        if (block.funcName == funcName) funcBlocks.push_back(&block);
    }
    if (funcBlocks.empty()) return;

    // Create BasicBlocks inside the function
    for (auto* block : funcBlocks) {
        std::string bbName = block->label.empty() ? "entry" : block->label;
        block->llvmBB = llvm::BasicBlock::Create(*_ctx, bbName, func);
        if (!block->label.empty()) _labelToBB[block->label] = block->llvmBB;
    }

    // Emit function body
    bool firstBlock = true;
    for (auto* block : funcBlocks) {
        if (firstBlock) { _builder->SetInsertPoint(block->llvmBB); firstBlock = false; }
        emitBlock(*block, irSet);
    }

    // Ensure function ends with ret void
    if (!func->back().getTerminator()) {
        _builder->SetInsertPoint(&func->back());
        _builder->CreateRetVoid();
    }
}

void LLVMCompiler::emitBlock(BasicBlockInfo& block,
                              const std::vector<std::unique_ptr<IRCommand>>& irSet) {
    _builder->SetInsertPoint(block.llvmBB);

    for (size_t ip = block.startIp; ip <= block.endIp; ++ip) {
        const auto* cmd = irSet[ip].get();

        // Skip labels (already handled)
        if (dynamic_cast<const LabelInst*>(cmd))
            continue;

        emitInstruction(*_builder, cmd);

        // If we just emitted a terminator, stop
        auto opc = cmd->opcode();
        if (opc == IROpcode::BR || opc == IROpcode::BR_COND ||
            opc == IROpcode::BR_COND_NOT || opc == IROpcode::RET)
            break;
    }

    // Handle fallthrough: if block has no terminator, branch to next block
    auto* currentBB = _builder->GetInsertBlock();
    if (currentBB && !currentBB->getTerminator()) {
        if (!block.fallthroughLabel.empty()) {
            auto it = _labelToBB.find(block.fallthroughLabel);
            if (it != _labelToBB.end()) {
                _builder->CreateBr(it->second);
            }
        } else if (_currentFunc == _mainFunc) {
            _builder->CreateRet(_builder->getInt32(0));
        } else {
            _builder->CreateRetVoid();
        }
    }
}

// ==================== Instruction Translation ====================

void LLVMCompiler::emitInstruction(llvm::IRBuilder<>& builder, const IRCommand* cmd) {
    using enum IROpcode;

    switch (cmd->opcode()) {

    // ---- MOV ----
    case IROpcode::MOV: {
        auto* inst = dynamic_cast<const TwoAddrInst*>(cmd);
        if (!inst) break;
        // Lambda function reference: MOV $var, $_lambda_N
        if (!inst->src().name.empty() && inst->src().name.find("_lambda_") == 0) {
            _funcRefs[inst->dst().name] = inst->src().name;
            break;
        }
        llvm::Value* src = operandToValue(builder, inst->src());
        if (!inst->dst().name.empty()) {
            storeToOperand(builder, inst->dst(), src);
        }
        break;
    }

    // ---- ALLOCA ----
    case IROpcode::ALLOCA: {
        auto* inst = dynamic_cast<const AllocaInst*>(cmd);
        if (!inst) break;
        getOrCreateVariable(inst->varName());
        break;
    }

    // ---- POP (function arg mapping) ----
    case IROpcode::POP: {
        if (_currentFunc == _mainFunc) break; // only valid in function context
        auto* inst = dynamic_cast<const OneAddrInst*>(cmd);
        if (!inst) break;
        // Map variable name to function parameter (skip param 0 = ret slot)
        llvm::Value* argPtr = _currentFunc->getArg(_popIndex + 1);
        _locals[inst->a().name] = argPtr;
        _popIndex++;
        break;
    }

    // ---- PUSH (function return value) ----
    case IROpcode::PUSH: {
        if (_currentFunc == _mainFunc) break; // only valid in function context
        auto* inst = dynamic_cast<const OneAddrInst*>(cmd);
        if (!inst) break;
        llvm::Value* val = operandToValue(builder, inst->a());
        // Store return value to ret slot (param 0 of the function)
        llvm::Value* retSlot = _currentFunc->getArg(0);
        builder.CreateStore(val, retSlot);
        break;
    }

    // ---- ADD ----
    case IROpcode::ADD: {
        auto* inst = dynamic_cast<const ThreeAddrInst*>(cmd);
        if (!inst) break;
        llvm::Value* a = operandToValue(builder, inst->src1());
        llvm::Value* b = operandToValue(builder, inst->src2());
        llvm::Value* retSlot = getOrCreateVariable(inst->dst().name);
        llvm::Value* aSlot = builder.CreateAlloca(_esValueTy, nullptr);
        llvm::Value* bSlot = builder.CreateAlloca(_esValueTy, nullptr);
        builder.CreateStore(a, aSlot);
        builder.CreateStore(b, bSlot);
        builder.CreateCall(_esAddFn, {retSlot, aSlot, bSlot});
        break;
    }

    // ---- SUB ----
    case IROpcode::SUB: {
        auto* inst = dynamic_cast<const ThreeAddrInst*>(cmd);
        if (!inst) break;
        llvm::Value* a = operandToValue(builder, inst->src1());
        llvm::Value* b = operandToValue(builder, inst->src2());
        llvm::Value* retSlot = getOrCreateVariable(inst->dst().name);
        llvm::Value* aSlot = builder.CreateAlloca(_esValueTy, nullptr);
        llvm::Value* bSlot = builder.CreateAlloca(_esValueTy, nullptr);
        builder.CreateStore(a, aSlot);
        builder.CreateStore(b, bSlot);
        builder.CreateCall(_esSubFn, {retSlot, aSlot, bSlot});
        break;
    }

    // ---- MUL ----
    case IROpcode::MUL: {
        auto* inst = dynamic_cast<const ThreeAddrInst*>(cmd);
        if (!inst) break;
        llvm::Value* a = operandToValue(builder, inst->src1());
        llvm::Value* b = operandToValue(builder, inst->src2());
        llvm::Value* retSlot = getOrCreateVariable(inst->dst().name);
        llvm::Value* aSlot = builder.CreateAlloca(_esValueTy, nullptr);
        llvm::Value* bSlot = builder.CreateAlloca(_esValueTy, nullptr);
        builder.CreateStore(a, aSlot);
        builder.CreateStore(b, bSlot);
        builder.CreateCall(_esMulFn, {retSlot, aSlot, bSlot});
        break;
    }

    // ---- DIV ----
    case IROpcode::DIV: {
        auto* inst = dynamic_cast<const ThreeAddrInst*>(cmd);
        if (!inst) break;
        llvm::Value* a = operandToValue(builder, inst->src1());
        llvm::Value* b = operandToValue(builder, inst->src2());
        llvm::Value* retSlot = getOrCreateVariable(inst->dst().name);
        llvm::Value* aSlot = builder.CreateAlloca(_esValueTy, nullptr);
        llvm::Value* bSlot = builder.CreateAlloca(_esValueTy, nullptr);
        builder.CreateStore(a, aSlot);
        builder.CreateStore(b, bSlot);
        builder.CreateCall(_esDivFn, {retSlot, aSlot, bSlot});
        break;
    }

    // ---- MOD ----
    case IROpcode::MOD: {
        auto* inst = dynamic_cast<const ThreeAddrInst*>(cmd);
        if (!inst) break;
        llvm::Value* a = operandToValue(builder, inst->src1());
        llvm::Value* b = operandToValue(builder, inst->src2());
        llvm::Value* retSlot = getOrCreateVariable(inst->dst().name);
        llvm::Value* aSlot = builder.CreateAlloca(_esValueTy, nullptr);
        llvm::Value* bSlot = builder.CreateAlloca(_esValueTy, nullptr);
        builder.CreateStore(a, aSlot);
        builder.CreateStore(b, bSlot);
        builder.CreateCall(_esModFn, {retSlot, aSlot, bSlot});
        break;
    }

    // ---- CMP_EQ ----
    case IROpcode::CMP_EQ: {
        auto* inst = dynamic_cast<const ThreeAddrInst*>(cmd);
        if (!inst) break;
        llvm::Value* a = operandToValue(builder, inst->src1());
        llvm::Value* b = operandToValue(builder, inst->src2());
        llvm::Value* aSlot = builder.CreateAlloca(_esValueTy, nullptr);
        llvm::Value* bSlot = builder.CreateAlloca(_esValueTy, nullptr);
        builder.CreateStore(a, aSlot);
        builder.CreateStore(b, bSlot);
        llvm::Value* cmp = builder.CreateCall(_esCmpFn, {aSlot, bSlot});
        llvm::Value* isZero = builder.CreateICmpEQ(cmp, builder.getInt64(0));
        storeToOperand(builder, inst->dst(), isZero);
        break;
    }

    // ---- CMP_NE ----
    case IROpcode::CMP_NE: {
        auto* inst = dynamic_cast<const ThreeAddrInst*>(cmd);
        if (!inst) break;
        llvm::Value* a = operandToValue(builder, inst->src1());
        llvm::Value* b = operandToValue(builder, inst->src2());
        llvm::Value* aSlot = builder.CreateAlloca(_esValueTy, nullptr);
        llvm::Value* bSlot = builder.CreateAlloca(_esValueTy, nullptr);
        builder.CreateStore(a, aSlot);
        builder.CreateStore(b, bSlot);
        llvm::Value* cmp = builder.CreateCall(_esCmpFn, {aSlot, bSlot});
        llvm::Value* isNotZero = builder.CreateICmpNE(cmp, builder.getInt64(0));
        storeToOperand(builder, inst->dst(), isNotZero);
        break;
    }

    // ---- CMP_LT ----
    case IROpcode::CMP_LT: {
        auto* inst = dynamic_cast<const ThreeAddrInst*>(cmd);
        if (!inst) break;
        llvm::Value* a = operandToValue(builder, inst->src1());
        llvm::Value* b = operandToValue(builder, inst->src2());
        llvm::Value* aSlot = builder.CreateAlloca(_esValueTy, nullptr);
        llvm::Value* bSlot = builder.CreateAlloca(_esValueTy, nullptr);
        builder.CreateStore(a, aSlot);
        builder.CreateStore(b, bSlot);
        llvm::Value* cmp = builder.CreateCall(_esCmpFn, {aSlot, bSlot});
        llvm::Value* isNeg1 = builder.CreateICmpEQ(cmp, builder.getInt64(-1));
        storeToOperand(builder, inst->dst(), isNeg1);
        break;
    }

    // ---- CMP_LE ----
    case IROpcode::CMP_LE: {
        auto* inst = dynamic_cast<const ThreeAddrInst*>(cmd);
        if (!inst) break;
        llvm::Value* a = operandToValue(builder, inst->src1());
        llvm::Value* b = operandToValue(builder, inst->src2());
        llvm::Value* aSlot = builder.CreateAlloca(_esValueTy, nullptr);
        llvm::Value* bSlot = builder.CreateAlloca(_esValueTy, nullptr);
        builder.CreateStore(a, aSlot);
        builder.CreateStore(b, bSlot);
        llvm::Value* cmp = builder.CreateCall(_esCmpFn, {aSlot, bSlot});
        llvm::Value* notGT = builder.CreateICmpNE(cmp, builder.getInt64(1));
        storeToOperand(builder, inst->dst(), notGT);
        break;
    }

    // ---- CMP_GT ----
    case IROpcode::CMP_GT: {
        auto* inst = dynamic_cast<const ThreeAddrInst*>(cmd);
        if (!inst) break;
        llvm::Value* a = operandToValue(builder, inst->src1());
        llvm::Value* b = operandToValue(builder, inst->src2());
        llvm::Value* aSlot = builder.CreateAlloca(_esValueTy, nullptr);
        llvm::Value* bSlot = builder.CreateAlloca(_esValueTy, nullptr);
        builder.CreateStore(a, aSlot);
        builder.CreateStore(b, bSlot);
        llvm::Value* cmp = builder.CreateCall(_esCmpFn, {aSlot, bSlot});
        llvm::Value* is1 = builder.CreateICmpEQ(cmp, builder.getInt64(1));
        storeToOperand(builder, inst->dst(), is1);
        break;
    }

    // ---- CMP_GE ----
    case IROpcode::CMP_GE: {
        auto* inst = dynamic_cast<const ThreeAddrInst*>(cmd);
        if (!inst) break;
        llvm::Value* a = operandToValue(builder, inst->src1());
        llvm::Value* b = operandToValue(builder, inst->src2());
        llvm::Value* aSlot = builder.CreateAlloca(_esValueTy, nullptr);
        llvm::Value* bSlot = builder.CreateAlloca(_esValueTy, nullptr);
        builder.CreateStore(a, aSlot);
        builder.CreateStore(b, bSlot);
        llvm::Value* cmp = builder.CreateCall(_esCmpFn, {aSlot, bSlot});
        llvm::Value* notLT = builder.CreateICmpNE(cmp, builder.getInt64(-1));
        storeToOperand(builder, inst->dst(), notLT);
        break;
    }

    // ---- AND ----
    case IROpcode::AND: {
        auto* inst = dynamic_cast<const ThreeAddrInst*>(cmd);
        if (!inst) break;
        llvm::Value* a = operandToValue(builder, inst->src1());
        llvm::Value* b = operandToValue(builder, inst->src2());
        llvm::Value* aSlot = builder.CreateAlloca(_esValueTy, nullptr);
        llvm::Value* bSlot = builder.CreateAlloca(_esValueTy, nullptr);
        builder.CreateStore(a, aSlot);
        builder.CreateStore(b, bSlot);
        llvm::Value* aBool = builder.CreateCall(_esToBoolFn, {aSlot});
        llvm::Value* bBool = builder.CreateCall(_esToBoolFn, {bSlot});
        llvm::Value* result = builder.CreateLogicalAnd(aBool, bBool);
        storeToOperand(builder, inst->dst(), result);
        break;
    }

    // ---- OR ----
    case IROpcode::OR: {
        auto* inst = dynamic_cast<const ThreeAddrInst*>(cmd);
        if (!inst) break;
        llvm::Value* a = operandToValue(builder, inst->src1());
        llvm::Value* b = operandToValue(builder, inst->src2());
        llvm::Value* aSlot = builder.CreateAlloca(_esValueTy, nullptr);
        llvm::Value* bSlot = builder.CreateAlloca(_esValueTy, nullptr);
        builder.CreateStore(a, aSlot);
        builder.CreateStore(b, bSlot);
        llvm::Value* aBool = builder.CreateCall(_esToBoolFn, {aSlot});
        llvm::Value* bBool = builder.CreateCall(_esToBoolFn, {bSlot});
        llvm::Value* result = builder.CreateLogicalOr(aBool, bBool);
        storeToOperand(builder, inst->dst(), result);
        break;
    }

    // ---- NOT ----
    case IROpcode::NOT: {
        auto* inst = dynamic_cast<const OneAddrInst*>(cmd);
        if (!inst) break;
        llvm::Value* v = operandToValue(builder, inst->a());
        llvm::Value* vSlot = builder.CreateAlloca(_esValueTy, nullptr);
        builder.CreateStore(v, vSlot);
        llvm::Value* retSlot = getOrCreateVariable(inst->a().name);
        builder.CreateCall(_esLogNotFn, {retSlot, vSlot});
        break;
    }

    // ---- BR (unconditional) ----
    case IROpcode::BR: {
        auto* inst = dynamic_cast<const OneAddrInst*>(cmd);
        if (!inst) break;
        std::string labelName = inst->a().name;
        auto it = _labelToBB.find(labelName);
        if (it != _labelToBB.end()) {
            builder.CreateBr(it->second);
        }
        break;
    }

    // ---- BR_COND (branch if true) ----
    case IROpcode::BR_COND: {
        auto* condInst = dynamic_cast<const BrCondNotInst*>(cmd);
        if (!condInst) break;
        llvm::Value* cond = operandToValue(builder, condInst->condition());
        llvm::Value* condSlot = builder.CreateAlloca(_esValueTy, nullptr);
        builder.CreateStore(cond, condSlot);
        llvm::Value* boolVal = builder.CreateCall(_esToBoolFn, {condSlot});

        auto itTrue = _labelToBB.find(condInst->label().name);
        if (itTrue == _labelToBB.end()) break;

        // Find false path: prefer fallthrough label, then next sequential block
        llvm::BasicBlock* falseBB = nullptr;
        int64_t blkIdx = -1;
        for (size_t i = 0; i < _blocks.size(); ++i) {
            if (_blocks[i].llvmBB == builder.GetInsertBlock()) {
                blkIdx = static_cast<ssize_t>(i);
                if (!_blocks[i].fallthroughLabel.empty()) {
                    auto it = _labelToBB.find(_blocks[i].fallthroughLabel);
                    if (it != _labelToBB.end()) falseBB = it->second;
                }
                break;
            }
        }
        if (!falseBB && blkIdx >= 0 && static_cast<size_t>(blkIdx + 1) < _blocks.size()) {
            falseBB = _blocks[blkIdx + 1].llvmBB;
        }
        if (!falseBB) {
            falseBB = llvm::BasicBlock::Create(*_ctx, "merge", _mainFunc);
        }

        builder.CreateCondBr(boolVal, itTrue->second, falseBB);
        break;
    }

    // ---- BR_COND_NOT (branch if false) ----
    case IROpcode::BR_COND_NOT: {
        auto* condInst = dynamic_cast<const BrCondNotInst*>(cmd);
        if (!condInst) break;
        llvm::Value* cond = operandToValue(builder, condInst->condition());
        llvm::Value* condSlot = builder.CreateAlloca(_esValueTy, nullptr);
        builder.CreateStore(cond, condSlot);
        llvm::Value* boolVal = builder.CreateCall(_esToBoolFn, {condSlot});
        llvm::Value* notBool = builder.CreateNot(boolVal);

        auto itFalseTarget = _labelToBB.find(condInst->label().name);
        if (itFalseTarget == _labelToBB.end()) break;

        // Find fallthrough path: prefer fallthrough label, then next sequential block
        llvm::BasicBlock* fallBB = nullptr;
        int64_t blkIdx2 = -1;
        for (size_t i = 0; i < _blocks.size(); ++i) {
            if (_blocks[i].llvmBB == builder.GetInsertBlock()) {
                blkIdx2 = static_cast<ssize_t>(i);
                if (!_blocks[i].fallthroughLabel.empty()) {
                    auto it = _labelToBB.find(_blocks[i].fallthroughLabel);
                    if (it != _labelToBB.end()) fallBB = it->second;
                }
                break;
            }
        }
        if (!fallBB && blkIdx2 >= 0 && static_cast<size_t>(blkIdx2 + 1) < _blocks.size()) {
            fallBB = _blocks[blkIdx2 + 1].llvmBB;
        }
        if (!fallBB) {
            fallBB = llvm::BasicBlock::Create(*_ctx, "fallthrough", _mainFunc);
        }

        builder.CreateCondBr(notBool, itFalseTarget->second, fallBB);
        break;
    }

    // ---- CALL ----
    case IROpcode::CALL: {
        auto* inst = dynamic_cast<const CallInst*>(cmd);
        if (!inst) break;

        // Resolve lambda function references
        std::string effectiveFuncName = inst->funcName();
        auto refIt = _funcRefs.find(effectiveFuncName);
        if (refIt != _funcRefs.end()) {
            effectiveFuncName = refIt->second;
        }

        // Check for builtins first
        auto builtinIt = _builtinFns.find(effectiveFuncName);
        if (builtinIt != _builtinFns.end()) {
            if (!inst->args().empty()) {
                llvm::Value* arg = operandToValue(builder, inst->args()[0]);
                llvm::Value* argSlot = builder.CreateAlloca(_esValueTy, nullptr);
                builder.CreateStore(arg, argSlot);
                builder.CreateCall(builtinIt->second, {argSlot});
            } else {
                llvm::Value* empty = makeStringValue(builder, "");
                llvm::Value* argSlot = builder.CreateAlloca(_esValueTy, nullptr);
                builder.CreateStore(empty, argSlot);
                builder.CreateCall(builtinIt->second, {argSlot});
            }
            break;
        }

        // Check for extern C functions
        auto extIt = _externFns.find(effectiveFuncName);
        if (extIt != _externFns.end()) {
            auto& info = extIt->second;
            // Extract native args from ESValue operands
            std::vector<llvm::Value*> nativeArgs;
            for (size_t i = 0; i < info.paramTypes.size() && i < inst->args().size(); ++i) {
                llvm::Value* esv = operandToValue(builder, inst->args()[i]);
                char pt = info.paramTypes[i];
                if (pt == 'd') {
                    nativeArgs.push_back(extractDoubleFromPayload(builder, esv));
                } else if (pt == 'i') {
                    nativeArgs.push_back(extractI64FromPayload(builder, esv));
                } else if (pt == 's') {
                    // String: extract the pointer from payload
                    llvm::Value* ptrAsInt = extractI64FromPayload(builder, esv);
                    nativeArgs.push_back(builder.CreateIntToPtr(ptrAsInt, _int8PtrTy));
                }
            }
            // Call the C function
            llvm::Value* nativeRet = builder.CreateCall(info.llvmFn, nativeArgs);
            // Wrap result back into ESValue
            llvm::Value* result = nullptr;
            if (info.retType == "d") {
                llvm::Value* bits = builder.CreateBitCast(nativeRet, _int64Ty);
                result = buildESValue(builder, _esValueTy, builder.getInt64(1), bits); // Double tag
            } else if (info.retType == "i") {
                result = buildESValue(builder, _esValueTy, builder.getInt64(0), nativeRet); // Int64 tag
            } else if (info.retType == "s") {
                // String: need to intern
                auto* internTy = llvm::FunctionType::get(_int8PtrTy, {_int8PtrTy}, false);
                auto internFn = _module->getOrInsertFunction("es_intern_string", internTy);
                llvm::Value* interned = builder.CreateCall(internFn, {nativeRet});
                llvm::Value* ptrAsInt = builder.CreatePtrToInt(interned, _int64Ty);
                result = buildESValue(builder, _esValueTy, builder.getInt64(2), ptrAsInt); // String tag
            }
            if (result && !inst->retDest().name.empty()) {
                llvm::Value* retSlot = getOrCreateVariable(inst->retDest().name);
                builder.CreateStore(result, retSlot);
            }
            break;
        }

        // Check for user-defined functions
        auto funcIt = _userFuncs.find(effectiveFuncName);
        if (funcIt != _userFuncs.end()) {
            auto* func = funcIt->second;

            llvm::Value* retSlot = nullptr;
            if (!inst->retDest().name.empty()) {
                retSlot = getOrCreateVariable(inst->retDest().name);
            } else {
                retSlot = builder.CreateAlloca(_esValueTy, nullptr, "tmpret");
            }

            std::vector<llvm::Value*> callArgs = {retSlot};
            for (const auto& arg : inst->args()) {
                auto* argSlot = builder.CreateAlloca(_esValueTy, nullptr, "arg");
                llvm::Value* argVal = operandToValue(builder, arg);
                builder.CreateStore(argVal, argSlot);
                callArgs.push_back(argSlot);
            }

            builder.CreateCall(func, callArgs);
            break;
        }

        break;
    }

    // ---- RET ----
    case IROpcode::RET: {
        if (_currentFunc == _mainFunc) {
            builder.CreateRet(builder.getInt32(0));
        } else {
            // In function context: PUSH may have already stored the return value.
            // The CALL handler loads from the ret slot after the call returns.
            builder.CreateRetVoid();
        }
        break;
    }

    // ---- NEW_OBJ ----
    case IROpcode::NEW_OBJ: {
        auto* inst = dynamic_cast<const NewInst*>(cmd);
        if (!inst) break;
        llvm::Value* objId = builder.CreateCall(_esNewObjectFn, {});
        llvm::Value* result = buildESValue(builder, _esValueTy,
            builder.getInt64(3), objId);  // Object tag
        storeToOperand(builder, inst->dst(), result);
        break;
    }

    // ---- FIELD_LOAD ----
    case IROpcode::FIELD_LOAD: {
        auto* inst = dynamic_cast<const FieldInst*>(cmd);
        if (!inst) break;
        llvm::Value* objVal = operandToValue(builder, inst->base());
        llvm::Value* objId = extractI64FromPayload(builder, objVal);
        llvm::Value* fieldNamePtr = builder.CreateGlobalString(inst->field());
        llvm::Value* retSlot = getOrCreateVariable(inst->other().name);
        builder.CreateCall(_esFieldLoadFn, {retSlot, objId, fieldNamePtr});
        break;
    }

    // ---- FIELD_STORE ----
    case IROpcode::FIELD_STORE: {
        auto* inst = dynamic_cast<const FieldInst*>(cmd);
        if (!inst) break;
        llvm::Value* objVal = operandToValue(builder, inst->base());
        llvm::Value* objId = extractI64FromPayload(builder, objVal);
        llvm::Value* fieldNamePtr = builder.CreateGlobalString(inst->field());
        llvm::Value* val = operandToValue(builder, inst->other());
        llvm::Value* valSlot = builder.CreateAlloca(_esValueTy, nullptr);
        builder.CreateStore(val, valSlot);
        builder.CreateCall(_esFieldStoreFn, {objId, fieldNamePtr, valSlot});
        break;
    }

    // ---- ARRAY_NEW ----
    case IROpcode::ARRAY_NEW: {
        auto* inst = dynamic_cast<const ArrayInst*>(cmd);
        if (!inst) break;

        size_t n = inst->elements().size();
        auto* arrTy = llvm::ArrayType::get(_esValueTy, n > 0 ? n : 1);
        llvm::Value* arrPtr;
        if (n > 0) {
            arrPtr = builder.CreateAlloca(arrTy, nullptr, "arrdata");
            for (size_t i = 0; i < n; ++i) {
                llvm::Value* elem = operandToValue(builder, inst->elements()[i]);
                llvm::Value* gep = builder.CreateGEP(
                    arrTy, arrPtr,
                    {builder.getInt64(0), builder.getInt64(i)});
                builder.CreateStore(elem, gep);
            }
        } else {
            arrPtr = llvm::ConstantPointerNull::get(_esValuePtrTy);
        }

        llvm::Value* objId = builder.CreateCall(
            _esNewArrayFn, {builder.getInt32(static_cast<uint32_t>(n)), arrPtr});
        llvm::Value* result = buildESValue(builder, _esValueTy,
            builder.getInt64(3), objId);  // Object tag
        storeToOperand(builder, inst->dst(), result);
        break;
    }

    // ---- ARRAY_LOAD ----
    case IROpcode::ARRAY_LOAD: {
        auto* inst = dynamic_cast<const ArrayInst*>(cmd);
        if (!inst) break;
        llvm::Value* arrVal = operandToValue(builder, inst->base());
        llvm::Value* objId = extractI64FromPayload(builder, arrVal);
        llvm::Value* idx = extractI64FromPayload(builder,
            operandToValue(builder, inst->src()));
        llvm::Value* retSlot = getOrCreateVariable(inst->dst().name);
        builder.CreateCall(_esArrayLoadFn, {retSlot, objId, idx});
        break;
    }

    // ---- ARRAY_STORE ----
    case IROpcode::ARRAY_STORE: {
        auto* inst = dynamic_cast<const ArrayInst*>(cmd);
        if (!inst) break;
        llvm::Value* arrVal = operandToValue(builder, inst->base());
        llvm::Value* objId = extractI64FromPayload(builder, arrVal);
        llvm::Value* idx = extractI64FromPayload(builder,
            operandToValue(builder, inst->src()));
        llvm::Value* val = operandToValue(builder, inst->dst());
        llvm::Value* valSlot = builder.CreateAlloca(_esValueTy, nullptr);
        builder.CreateStore(val, valSlot);
        builder.CreateCall(_esArrayStoreFn, {objId, idx, valSlot});
        break;
    }

    // ---- ARRAY_LEN ----
    case IROpcode::ARRAY_LEN: {
        auto* inst = dynamic_cast<const ArrayInst*>(cmd);
        if (!inst) break;
        llvm::Value* arrVal = operandToValue(builder, inst->base());
        llvm::Value* objId = extractI64FromPayload(builder, arrVal);
        llvm::Value* length = builder.CreateCall(_esArrayLenFn, {objId});
        llvm::Value* result = buildESValue(builder, _esValueTy,
            builder.getInt64(0), length);  // Int64 tag
        storeToOperand(builder, inst->dst(), result);
        break;
    }

    // ---- FTOI ----
    case IROpcode::FTOI: {
        auto* inst = dynamic_cast<const TwoAddrInst*>(cmd);
        if (!inst) break;
        llvm::Value* srcVal = operandToValue(builder, inst->src());
        llvm::Value* dval = extractDoubleFromPayload(builder, srcVal);
        llvm::Value* ival = builder.CreateFPToSI(dval, _int64Ty);
        llvm::Value* result = buildESValue(builder, _esValueTy,
            builder.getInt64(0), ival);  // Int64 tag
        storeToOperand(builder, inst->dst(), result);
        break;
    }

    // ---- ITOF ----
    case IROpcode::ITOF: {
        auto* inst = dynamic_cast<const TwoAddrInst*>(cmd);
        if (!inst) break;
        llvm::Value* srcVal = operandToValue(builder, inst->src());
        llvm::Value* ival = extractI64FromPayload(builder, srcVal);
        llvm::Value* dval = builder.CreateSIToFP(ival, _doubleTy);
        llvm::Value* bits = builder.CreateBitCast(dval, _int64Ty);
        llvm::Value* result = buildESValue(builder, _esValueTy,
            builder.getInt64(1), bits);  // Double tag
        storeToOperand(builder, inst->dst(), result);
        break;
    }

    // ---- EXTERN_FUNC ----
    case IROpcode::EXTERN_FUNC: {
        auto* inst = dynamic_cast<const ExternInst*>(cmd);
        if (!inst) break;
        // Parse signature
        std::string sig = inst->sig();
        auto colon = sig.find(':');
        std::string paramTypes = (colon != std::string::npos) ? sig.substr(0, colon) : sig;
        std::string retType = (colon != std::string::npos) ? sig.substr(colon + 1) : "v";
        // Map signature char to LLVM type
        auto toTy = [&](char c) -> llvm::Type* {
            switch (c) { case 'd': return _doubleTy; case 'i': return _int64Ty; case 's': return _int8PtrTy; default: return _voidTy; }
        };
        std::vector<llvm::Type*> llvmParamTys;
        for (char c : paramTypes) llvmParamTys.push_back(toTy(c));
        llvm::Type* llvmRetTy = retType.empty() ? _voidTy : toTy(retType[0]);
        auto* fnTy = llvm::FunctionType::get(llvmRetTy, llvmParamTys, false);
        ExternFuncInfo info;
        info.llvmFn = _module->getOrInsertFunction(inst->funcName(), fnTy);
        info.paramTypes = paramTypes;
        info.retType = retType;
        _externFns[inst->funcName()] = info;
        break;
    }

    // ---- NOP, LABEL, CLASS_BEGIN, CLASS_END, FIELD, GRAMMAR_* ----
    default:
        break;
    }
}

// ==================== Value Helpers ====================

llvm::Value* LLVMCompiler::getOrCreateVariable(const std::string& name) {
    // Check locals first (function scope)
    auto it = _locals.find(name);
    if (it != _locals.end()) return it->second;

    // Check globals (module scope)
    auto git = _globals.find(name);
    if (git != _globals.end()) return git->second;

    // Create alloca at the start of the function
    llvm::BasicBlock& entryBB = _currentFunc->getEntryBlock();
    llvm::IRBuilder<> entryBuilder(&entryBB, entryBB.begin());
    auto* alloca = entryBuilder.CreateAlloca(_esValueTy, nullptr, name);

    // Initialize to null ESValue
    llvm::Value* zero = buildESValue(entryBuilder, _esValueTy,
        entryBuilder.getInt64(5),   // Null tag
        entryBuilder.getInt64(0));  // zero payload
    entryBuilder.CreateStore(zero, alloca);

    _locals[name] = alloca;
    return alloca;
}

llvm::Value* LLVMCompiler::loadValue(llvm::Value* varPtr) {
    return _builder->CreateLoad(_esValueTy, varPtr);
}

void LLVMCompiler::storeValue(llvm::Value* varPtr, llvm::Value* val) {
    _builder->CreateStore(val, varPtr);
}

llvm::Value* LLVMCompiler::operandToValue(llvm::IRBuilder<>& builder, const Operand& op) {
    if (op.type == Operand::Type::IMMEDIATE) {
        if (op.isDouble) {
            return makeDoubleValue(builder, op.doubleValue);
        }
        return makeIntValue(builder, static_cast<int64_t>(op.value));
    }
    if (op.type == Operand::Type::SYMBOL || op.type == Operand::Type::REGISTER) {
        // String literal
        if (!op.name.empty() && op.name.front() == '"') {
            std::string str = op.name.substr(1, op.name.size() - 2);
            return makeStringValue(builder, str);
        }
        // Variable
        llvm::Value* varPtr = getOrCreateVariable(op.name);
        return loadValue(varPtr);
    }
    // Fallback: null
    return llvm::PoisonValue::get(_esValueTy);
}

void LLVMCompiler::storeToOperand(llvm::IRBuilder<>& builder,
                                   const Operand& dst, llvm::Value* val) {
    if (dst.name.empty()) return;
    if (val->getType() == _int1Ty) {
        val = buildESValue(builder, _esValueTy,
            builder.getInt64(4),  // Bool tag
            builder.CreateZExt(val, _int64Ty));
    }
    llvm::Value* varPtr = getOrCreateVariable(dst.name);
    storeValue(varPtr, val);
}

// Helper: create an ESValue directly with insertvalue
static llvm::Value* buildESValue(llvm::IRBuilder<>& builder, llvm::StructType* esvTy,
                                  llvm::Value* tag, llvm::Value* payloadI64) {
    llvm::Value* result = llvm::PoisonValue::get(esvTy);
    result = builder.CreateInsertValue(result, tag, {0});
    result = builder.CreateInsertValue(result, payloadI64, {1});
    return result;
}

// Helper: extract i64 from ESValue payload
static llvm::Value* extractI64FromPayload(llvm::IRBuilder<>& builder,
                                           llvm::Value* esv) {
    return builder.CreateExtractValue(esv, {1});
}

// Helper: extract double from ESValue payload (payload holds i64 with double bits)
static llvm::Value* extractDoubleFromPayload(llvm::IRBuilder<>& builder,
                                               llvm::Value* esv) {
    llvm::Value* i64val = builder.CreateExtractValue(esv, {1});
    return builder.CreateBitCast(i64val, builder.getDoubleTy());
}

llvm::Value* LLVMCompiler::makeIntValue(llvm::IRBuilder<>& builder, int64_t v) {
    return buildESValue(builder, _esValueTy,
                        builder.getInt64(0),    // Int64 tag
                        builder.getInt64(v));
}

llvm::Value* LLVMCompiler::makeDoubleValue(llvm::IRBuilder<>& builder, double v) {
    uint64_t bitsVal; std::memcpy(&bitsVal, &v, sizeof(bitsVal));
    llvm::Value* bits = builder.getInt64(bitsVal);
    return buildESValue(builder, _esValueTy,
                        builder.getInt64(1),    // Double tag
                        bits);
}

llvm::Value* LLVMCompiler::makeStringValue(llvm::IRBuilder<>& builder, const std::string& s) {
    auto* internTy = llvm::FunctionType::get(_int8PtrTy, {_int8PtrTy}, false);
    auto internFn = _module->getOrInsertFunction("es_intern_string", internTy);
    llvm::Value* strPtr = builder.CreateGlobalString(s);
    llvm::Value* interned = builder.CreateCall(internFn, {strPtr});
    llvm::Value* ptrAsInt = builder.CreatePtrToInt(interned, _int64Ty);
    return buildESValue(builder, _esValueTy,
                        builder.getInt64(2),    // String tag
                        ptrAsInt);
}

llvm::Value* LLVMCompiler::makeBoolValue(llvm::IRBuilder<>& builder, bool v) {
    return buildESValue(builder, _esValueTy,
                        builder.getInt64(4),    // Bool tag
                        builder.getInt64(v ? 1 : 0));
}

// ==================== Object File Emission ====================

bool LLVMCompiler::emitObjectFile(llvm::Module* module, const std::string& outputPath) {
    // Initialize targets
    llvm::InitializeAllTargetInfos();
    llvm::InitializeAllTargets();
    llvm::InitializeAllTargetMCs();
    llvm::InitializeAllAsmParsers();
    llvm::InitializeAllAsmPrinters();

    llvm::Triple targetTriple(llvm::sys::getDefaultTargetTriple());
    module->setTargetTriple(targetTriple);

    std::string error;
    const llvm::Target* target = llvm::TargetRegistry::lookupTarget(targetTriple, error);
    if (!target) {
        std::cerr << "[LLVM] Target lookup error: " << error << "\n";
        return false;
    }

    llvm::TargetOptions opt;
    std::unique_ptr<llvm::TargetMachine> targetMachine(
        target->createTargetMachine(
            targetTriple, "generic", "", opt, std::optional<llvm::Reloc::Model>()));
    if (!targetMachine) {
        std::cerr << "[LLVM] Failed to create TargetMachine\n";
        return false;
    }

    module->setDataLayout(targetMachine->createDataLayout());

    std::error_code ec;
    llvm::raw_fd_ostream dest(outputPath, ec, llvm::sys::fs::OF_None);
    if (ec) {
        std::cerr << "[LLVM] Could not open output file: " << ec.message() << "\n";
        return false;
    }

    llvm::legacy::PassManager pm;
    if (targetMachine->addPassesToEmitFile(pm, dest, nullptr,
                                           llvm::CodeGenFileType::ObjectFile)) {
        std::cerr << "[LLVM] TargetMachine can't emit object file\n";
        return false;
    }

    pm.run(*module);
    dest.flush();

    if (options.dumpAsm) {
        module->print(llvm::errs(), nullptr);
    }

    return true;
}

} // namespace es

#endif // LLVM_AVAILABLE
