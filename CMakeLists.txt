cmake_minimum_required(VERSION 3.20)
project(EasyScript VERSION 3.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(ENABLE_LLVM "Enable LLVM AOT compilation backend" ON)

# Find LLVM (optional — interpreter works without it)
set(LLVM_FOUND FALSE)
if(ENABLE_LLVM)
    find_package(LLVM QUIET CONFIG)
    if(LLVM_FOUND)
        message(STATUS "LLVM found: ${LLVM_PACKAGE_VERSION}")
        add_definitions(-DLLVM_AVAILABLE)
    else()
        message(WARNING "LLVM not found — building without AOT compiler. Install LLVM 18+ and re-run cmake.")
    endif()
endif()

# Source files
set(CORE_SOURCES
    src/Core.cpp
    src/Filter.cpp
    src/Type.cpp
    src/IRCommand.cpp
)

set(GRAMMAR_SOURCES
    src/Item.cpp
    src/Tree.cpp
    src/Language.cpp
)

set(SEMANTIC_SOURCES
    src/SymbolTable.cpp
    src/TypeInference.cpp
)

set(DRIVER_SOURCES
    src/SourceMerger.cpp
    src/PrepareCommand.cpp
    src/PreparePhase.cpp
    src/BuiltinTrees.cpp
    src/ParsePhase.cpp
    src/CompilerContext.cpp
    src/GrammarItem.cpp
    src/ModuleFile.cpp
)

set(BACKEND_SOURCES
    src/Interpreter.cpp
)

# LLVM backend sources (conditionally compiled)
set(LLVM_SOURCES
    src/LLVMCompiler.cpp
    src/LLVMRuntime.cpp
)

add_executable(easyscript
    src/main.cpp
    ${CORE_SOURCES}
    ${GRAMMAR_SOURCES}
    ${SEMANTIC_SOURCES}
    ${DRIVER_SOURCES}
    ${BACKEND_SOURCES}
    ${LLVM_SOURCES}
)

target_include_directories(easyscript PRIVATE
    ${CMAKE_SOURCE_DIR}/src
)

if(LLVM_FOUND)
    target_include_directories(easyscript PRIVATE ${LLVM_INCLUDE_DIRS})
    target_link_libraries(easyscript PRIVATE LLVM)
endif()

target_compile_options(easyscript PRIVATE
    $<$<CXX_COMPILER_ID:GNU>:-Wall -Wextra -fno-omit-frame-pointer -fexceptions>
    $<$<CXX_COMPILER_ID:MSVC>:/W3 /EHsc /utf-8>
)

target_compile_features(easyscript PUBLIC cxx_std_23)
