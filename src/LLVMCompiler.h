#pragma once

#ifdef LLVM_AVAILABLE

#include "IRCommand.h"
#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/Module.h>
#include <llvm/IR/IRBuilder.h>
#include <llvm/IR/Type.h>
#include <llvm/IR/Function.h>
#include <llvm/IR/BasicBlock.h>
#include <llvm/IR/Value.h>
#include <llvm/IR/Constants.h>
#include <memory>
#include <vector>
#include <unordered_map>
#include <string>
#include <stack>

namespace es {

/// Options for controlling LLVM code generation
struct CompileOptions {
    bool optimize = false;      // run LLVM optimization passes
    bool dumpLLVM = false;      // print LLVM IR to stderr
    bool dumpAsm = false;       // print assembly to stderr
};

/// Info for an extern C function declared via EXTERN_FUNC
struct ExternFuncInfo {
    llvm::FunctionCallee llvmFn;
    std::string paramTypes;     // e.g. "d", "dd", "i", "s"
    std::string retType;        // e.g. "d", "i", "v"
};

/// Translates EasyScript IR to LLVM IR and emits object files.
class LLVMCompiler {
public:
    LLVMCompiler();
    ~LLVMCompiler();

    /// Compile IR vector to LLVM Module (in-memory).
    /// Returns nullptr on failure.
    std::unique_ptr<llvm::Module> compile(
        const std::vector<std::unique_ptr<IRCommand>>& irSet,
        const std::string& moduleName = "easyscript");

    /// Write compiled module to object file.
    bool emitObjectFile(llvm::Module* module, const std::string& outputPath);

    /// Compilation options.
    CompileOptions options;

private:
    // ---- Pass 1: CFG construction ----

    struct BasicBlockInfo {
        std::string label;          // label name (empty for anonymous blocks)
        size_t startIp = 0;         // index of first instruction in block
        size_t endIp = 0;           // index of last instruction in block
        llvm::BasicBlock* llvmBB = nullptr;
        std::string fallthroughLabel; // next block's label (for implicit control flow)
        std::string funcName;       // owning function (empty = main)
    };

    void buildCFG(const std::vector<std::unique_ptr<IRCommand>>& irSet);
    void scanUserFunctions(const std::vector<std::unique_ptr<IRCommand>>& irSet);
    void assignBlocksToFunctions();
    void createEntryFunction();
    void createUserFunctionDecls();

    // ---- Pass 2: IR emission ----

    void emitProgram(const std::vector<std::unique_ptr<IRCommand>>& irSet);
    void emitBlock(BasicBlockInfo& block,
                   const std::vector<std::unique_ptr<IRCommand>>& irSet);
    void emitFunctionBody(llvm::Function* func, const std::string& funcName,
                          const std::vector<std::unique_ptr<IRCommand>>& irSet);
    void emitInstruction(llvm::IRBuilder<>& builder,
                         const IRCommand* cmd);

    // ---- Value helpers ----

    llvm::Value* getOrCreateVariable(const std::string& name);
    llvm::Value* loadValue(llvm::Value* varPtr);
    void storeValue(llvm::Value* varPtr, llvm::Value* val);
    llvm::Value* operandToValue(llvm::IRBuilder<>& builder, const Operand& op);
    void storeToOperand(llvm::IRBuilder<>& builder, const Operand& dst, llvm::Value* val);
    llvm::Value* makeIntValue(llvm::IRBuilder<>& builder, int64_t v);
    llvm::Value* makeDoubleValue(llvm::IRBuilder<>& builder, double v);
    llvm::Value* makeStringValue(llvm::IRBuilder<>& builder, const std::string& s);
    llvm::Value* makeBoolValue(llvm::IRBuilder<>& builder, bool v);
    llvm::Value* wrapInESValue(llvm::IRBuilder<>& builder,
                               llvm::Value* payload, llvm::Value* tag);

    // ---- LLVM state ----

    std::unique_ptr<llvm::LLVMContext> _ctx;
    std::unique_ptr<llvm::Module> _module;
    std::unique_ptr<llvm::IRBuilder<>> _builder;

    // LLVM types
    llvm::Type* _int64Ty;
    llvm::Type* _doubleTy;
    llvm::Type* _int8Ty;
    llvm::Type* _int8PtrTy;
    llvm::Type* _int1Ty;
    llvm::Type* _int32Ty;
    llvm::Type* _voidTy;
    llvm::StructType* _esValueTy;    // { i64, [8 x i8] }
    llvm::PointerType* _esValuePtrTy;

    // Entry function
    llvm::Function* _mainFunc;

    // User-defined functions: funcName -> LLVM Function
    std::unordered_map<std::string, llvm::Function*> _userFuncs;
    // Function reference aliases: varName -> actualFunctionName (for lambda MOV)
    std::unordered_map<std::string, std::string> _funcRefs;
    // Current function being emitted (nullptr = main)
    llvm::Function* _currentFunc;

    // Variables: EasyScript name -> LLVM alloca of ESValue
    std::unordered_map<std::string, llvm::Value*> _globals;
    std::unordered_map<std::string, llvm::Value*> _locals;

    // Current POP index when emitting function body (arg mapping)
    int _popIndex = 0;

    // Basic blocks: label -> LLVM BasicBlock
    std::vector<BasicBlockInfo> _blocks;
    std::unordered_map<std::string, llvm::BasicBlock*> _labelToBB;

    // Runtime function declarations
    llvm::FunctionCallee _esAddFn;
    llvm::FunctionCallee _esSubFn;
    llvm::FunctionCallee _esMulFn;
    llvm::FunctionCallee _esDivFn;
    llvm::FunctionCallee _esModFn;
    llvm::FunctionCallee _esCmpFn;
    llvm::FunctionCallee _esToBoolFn;
    llvm::FunctionCallee _esLogNotFn;
    llvm::FunctionCallee _esPrintFn;
    llvm::FunctionCallee _esPrintlnFn;
    llvm::FunctionCallee _esNewObjectFn;
    llvm::FunctionCallee _esNewArrayFn;
    llvm::FunctionCallee _esFieldLoadFn;
    llvm::FunctionCallee _esFieldStoreFn;
    llvm::FunctionCallee _esArrayLoadFn;
    llvm::FunctionCallee _esArrayStoreFn;
    llvm::FunctionCallee _esArrayLenFn;

    // Builtin wrappers: funcName -> LLVM Function (for app-level builtins)
    std::unordered_map<std::string, llvm::FunctionCallee> _builtinFns;
    // Extern C functions: funcName -> LLVM Function + signature info
    std::unordered_map<std::string, ExternFuncInfo> _externFns;
};

} // namespace es

#endif // LLVM_AVAILABLE
