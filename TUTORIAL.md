# EasyScript 语言教程 v3.0

> 版本：3.0.0
> 最后更新：2026-05-11
> 适用于：EasyScript 编译器/解释器 v3.0 及以上

---

## 前言

EasyScript 是一门**可解释也可编译**的强类型脚本语言。它编译到自研 IR 指令集，既可以用内置解释器直接执行，也可以通过 LLVM 后端编译为独立可执行文件。

本教程涵盖 EasyScript v3.0 的全部已实现特性。每个示例都可以直接运行。

---

## 目录

1. [快速入门](#1-快速入门)
2. [变量与类型](#2-变量与类型)
3. [运算符与表达式](#3-运算符与表达式)
4. [控制流](#4-控制流)
5. [函数](#5-函数)
6. [类与对象](#6-类与对象)
7. [数组](#7-数组)
8. [枚举](#8-枚举)
9. [属性](#9-属性)
10. [Lambda 表达式](#10-lambda-表达式)
11. [字符串插值](#11-字符串插值)
12. [命名空间](#12-命名空间)
13. [模块系统](#13-模块系统)
14. [泛型](#14-泛型)
15. [外部函数接口（FFI）](#15-外部函数接口ffi)
16. [元编程：Grammar 语法引擎](#16-元编程grammar-语法引擎)
17. [元编程：Handler 处理器 API](#17-元编程handler-处理器-api)
18. [LLVM AOT 编译](#18-llvm-aot-编译)
19. [工具链参考](#19-工具链参考)

---

## 1. 快速入门

### 1.1 第一个程序

创建文件 `hello.ez`：

```easyscript
###
package: hello
author: 你的名字
###

import * from std.io;

auto name = "EasyScript";
PrintLine("Hello, " + name + " v3!");
```

运行：

```bash
# 解释执行
easyscript run hello.ez

# 编译为独立 exe 并运行
easyscript compile --exe hello.ez
./hello.exe
```

输出：

```
Hello, EasyScript v3!
```

### 1.2 三种执行模式

| 命令 | 功能 |
|------|------|
| `easyscript run file.ez` | 解释执行（编译到 IR → 解释器运行） |
| `easyscript build file.ez` | 编译到 IR（打印 IR 指令和类型映射） |
| `easyscript compile file.ez` | LLVM AOT 编译 → `.o` 目标文件 |
| `easyscript compile --exe file.ez` | LLVM AOT 编译 + 链接 → `.exe` 可执行文件 |
| `easyscript module file.ez` | 生成 `.ezm` 模块文件 |

### 1.3 文件头

每个 `.ez` 文件以元信息块开始（可选但推荐）：

```easyscript
###
package: com.example.myapp
version: 1.0.0
author: Your Name
###
```

---

## 2. 变量与类型

### 2.1 基本类型

| 类型 | 说明 | 示例 |
|------|------|------|
| `int` | 64 位有符号整数 | `42`, `-17` |
| `double` | 64 位浮点数 | `3.14`, `2.718` |
| `bool` | 布尔值 | `true`, `false` |
| `str` | 字符串 | `"Hello"`, `"abc"` |

### 2.2 变量声明

```easyscript
// 类型推断 —— 最常用
auto x = 42;
auto y = 3.14;
auto name = "EasyScript";
auto flag = true;

// 显式类型
int a = 10;
double b = 2.5;
str s = "hello";
bool ok = false;
```

类型推断的工作原理：编译器根据右侧表达式的类型，自动确定变量的类型。例如 `auto x = 42` 中，`42` 是 `int` 字面量，所以 `x` 被推断为 `int`。

### 2.3 类型转换

```easyscript
// 隐式转换（int → double）
auto a = 10;       // int
auto b = 3.0;      // double
auto c = a + b;    // int 自动提升为 double，结果为 double
```

**类型提升链**：`int` → `double`

算术运算中，如果任一操作数是 `double`，两个操作数都会提升为 `double`，结果为 `double`。只有当两个操作数都是 `int` 时，结果才是 `int`。

---

## 3. 运算符与表达式

### 3.1 算术运算符

| 运算符 | 含义 | 示例 |
|--------|------|------|
| `+` | 加法 / 字符串连接 | `a + b`, `"Hello " + name` |
| `-` | 减法 | `a - b` |
| `*` | 乘法 | `a * b` |
| `/` | 除法 | `a / b` |
| `%` | 取余 | `a % b` |

### 3.2 比较运算符

| 运算符 | 含义 |
|--------|------|
| `==` | 等于 |
| `!=` | 不等于 |
| `<` | 小于 |
| `<=` | 小于等于 |
| `>` | 大于 |
| `>=` | 大于等于 |

### 3.3 逻辑运算符

| 运算符 | 含义 |
|--------|------|
| `&&` | 逻辑与 |
| `\|\|` | 逻辑或 |
| `!` | 逻辑非 |

### 3.4 运算符优先级

从低到高：

| 优先级 | 运算符 |
|--------|--------|
| 0（最低） | `=` |
| 1 | `==` `!=` `<` `<=` `>` `>=` |
| 2 | `+` `-` |
| 3（最高） | `*` `/` `%` |

后缀操作（`.` 成员访问、`[]` 索引）优先级最高。

### 3.5 注意

- **没有** `+=`、`-=`、`*=` 等复合赋值运算符。请写 `x = x + 1`。
- **没有** `++`、`--` 自增/自减运算符。
- 字符串连接使用 `+` 运算符。

---

## 4. 控制流

### 4.1 if-else

```easyscript
auto score = 85;

if (score >= 90) {
    PrintLine("优秀");
} else if (score >= 60) {
    PrintLine("及格");
} else {
    PrintLine("不及格");
}
```

### 4.2 while 循环

```easyscript
auto i = 0;
while (i < 5) {
    PrintLine(i);
    i = i + 1;
}
// 输出: 0 1 2 3 4
```

### 4.3 for 循环

C 风格的三段式 for 循环：

```easyscript
for (auto i = 0; i < 5; i = i + 1) {
    PrintLine(i);
}
// 输出: 0 1 2 3 4
```

---

## 5. 函数

### 5.1 函数定义

```easyscript
function int add(int a, int b) {
    return a + b;
}

auto result = add(3, 4);  // 7
PrintLine(result);
```

### 5.2 无返回值函数

返回类型写 `void` 或使用 `function` 语法时不写返回类型：

```easyscript
function void greet(str name) {
    PrintLine("你好, " + name);
}

greet("世界");
```

### 5.3 多个函数

```easyscript
function int add(int a, int b) {
    return a + b;
}

function int mul(int a, int b) {
    return a * b;
}

auto x = add(3, 4);     // 7
auto y = mul(5, 6);     // 30
PrintLine(x);
PrintLine(y);
```

### 5.4 泛型函数

```easyscript
function identity<T>(T value) -> T {
    return value;
}

auto i = identity(42);     // T = int, 返回 42
auto s = identity("Hi");   // T = str, 返回 "Hi"
```

泛型类型参数在函数名后用 `<T>` 声明，返回类型用 `-> T` 标注。

---

## 6. 类与对象

### 6.1 类定义与实例化

```easyscript
class Point {
    int x;
    int y;
}

auto p = new Point();
p.x = 10;
p.y = 20;
PrintLine(p.x);   // 10
PrintLine(p.y);   // 20
```

### 6.2 方法

```easyscript
class Calculator {
    function int add(int a, int b) {
        return a + b;
    }

    function int mul(int a, int b) {
        return a * b;
    }
}

auto calc = new Calculator();
auto r1 = calc.add(3, 4);   // 7
auto r2 = calc.mul(5, 6);   // 30
```

### 6.3 继承

```easyscript
class Animal {
    function void speak() {
        PrintLine("动物发声");
    }
}

class Dog extends Animal {
    function void speak() {
        PrintLine("汪汪!");
    }
}

auto dog = new Dog();
dog.speak();  // 汪汪!
```

### 6.4 抽象类与抽象方法

```easyscript
abstract class Shape {
    function int area();
}

class Square extends Shape {
    int side;

    function int area() {
        return side * side;
    }
}

auto sq = new Square();
sq.side = 5;
PrintLine(sq.area());  // 25
```

子类如果没有实现所有抽象方法，编译器会报错。

### 6.5 访问控制

```easyscript
class Person {
    public:
        str name;
        int age;

    private:
        int id;
}
```

| 修饰符 | 可见性 |
|--------|--------|
| `public`（默认） | 任何地方可访问 |
| `private` | 仅类内部可访问 |
| `protected` | 类内部及派生类可访问 |

---

## 7. 数组

### 7.1 创建与访问

```easyscript
auto arr = [10, 20, 30];

PrintLine(arr[0]);   // 10
PrintLine(arr[1]);   // 20
PrintLine(arr[2]);   // 30
```

### 7.2 元素赋值

```easyscript
auto arr = [10, 20, 30];
arr[0] = 100;
PrintLine(arr[0]);   // 100
```

### 7.3 动态索引

```easyscript
auto arr = [10, 20, 30, 40, 50];
auto i = 2;
PrintLine(arr[i]);       // 30
PrintLine(arr[i + 1]);   // 40
```

---

## 8. 枚举

```easyscript
enum Color {
    Red,
    Green,
    Blue
}

auto c = Color_Red;

if (c == Color_Red) {
    PrintLine("红色");
}
```

枚举值可以直接指定：

```easyscript
enum Priority {
    Low = 10,
    Medium = 20,
    High = 30
}
```

未指定值的枚举成员自动递增。

---

## 9. 属性

属性允许你在字段访问时自动调用 getter/setter：

```easyscript
class Temperature {
    int _celsius;

    property int celsius {
        get {
            return _celsius;
        }
        set {
            _celsius = value;
        }
    }
}

auto t = new Temperature();
t.celsius = 25;           // 调用 setter
PrintLine(t.celsius);     // 调用 getter, 输出 25
```

在 setter 体内部，`value` 是隐式的传入值变量。

---

## 10. Lambda 表达式

两种写法：

### 10.1 箭头语法

```easyscript
auto add = (a, b) => a + b;
auto result = add(3, 4);   // 7
PrintLine(result);
```

### 10.2 匿名函数语法

```easyscript
auto mul = function(int a, int b) {
    return a * b;
};

auto result = mul(5, 6);   // 30
PrintLine(result);
```

---

## 11. 字符串插值

在 `Print` / `PrintLine` 调用中，可以使用 `${}` 嵌入表达式：

```easyscript
auto name = "小明";
auto age = 18;
PrintLine("我叫${name}，今年${age}岁");
// 输出: 我叫小明，今年18岁
```

---

## 12. 命名空间

### 12.1 基本用法

```easyscript
namespace math {
    function int add(int a, int b) {
        return a + b;
    }
}

auto result = math::add(3, 4);
PrintLine(result);   // 7
```

### 12.2 嵌套命名空间

```easyscript
namespace outer {
    namespace inner {
        class Data {
            int value;
        }
    }
}

auto d = new outer::inner::Data();
d.value = 42;
PrintLine(d.value);   // 42
```

也可以用简写形式：

```easyscript
namespace tools::string {
    function int length(str s) {
        return strlen(s);
    }
}
```

---

## 13. 模块系统

### 13.1 定义模块

创建 `libcalc.ez`：

```easyscript
###
package: libcalc
###

namespace calc {
    function int add(int a, int b) {
        return a + b;
    }
}
```

### 13.2 导入模块

在主文件中：

```easyscript
###
package: myapp
###

import libcalc;

auto result = calc::add(3, 4);
PrintLine(result);   // 7
```

### 13.3 编译为模块

```bash
easyscript module libcalc.ez   # 生成 libcalc.ezm
```

`.ezm` 文件包含符号表信息（类、函数签名等），供其他文件导入使用。

---

## 14. 泛型

### 14.1 泛型类

```easyscript
class Box<T> {
    T value;
}

auto bi = new Box<int>();
bi.value = 42;

auto bs = new Box<str>();
bs.value = "Hello";
```

### 14.2 类型约束

```easyscript
class Animal {
    str name;
}

class Cage<T extends Animal> {
    T occupant;
}

class Dog extends Animal { }
class Cat extends Animal { }

auto dogCage = new Cage<Dog>();   // OK
// auto intCage = new Cage<int>(); // 编译错误: int 不是 Animal 的子类
```

支持的约束类型：

| 约束 | 含义 |
|------|------|
| `extends Class` | 必须是某类的子类 |

---

## 15. 外部函数接口（FFI）

通过 `extern` 块声明外部 C 函数：

```easyscript
extern {
    sin(x: double): double;
    cos(x: double): double;
    sqrt(x: double): double;
    pow(x: double, y: double): double;
    strlen(s: str): int;
}

auto angle = 0.5;
auto result = sin(angle);
PrintLine(result);

auto len = strlen("Hello");
PrintLine(len);   // 5
```

**可用签名格式**：

| 签名字符串 | 含义 |
|-----------|------|
| `d:d` | double fn(double) |
| `dd:d` | double fn(double, double) |
| `i:i` | int fn(int) |
| `s:i` | int fn(str) |
| `s:s` | str fn(str) |
| `v:v` | void fn() |

可用的 C 数学库函数（自动解析）：`sin`, `cos`, `tan`, `asin`, `acos`, `atan`, `atan2`, `sqrt`, `pow`, `exp`, `log`, `log10`, `fabs`, `ceil`, `floor`, `round`, `abs`, `fmod`, `strlen`。

---

## 16. 元编程：Grammar 语法引擎

Grammar 是 EasyScript 的**编译器扩展系统**——定义语法规则的同时直接创建 Language 对象。每个 grammar 定义会产出对应的 `Language`，可挂载到 `export` 块做编译期语法切换，也可在运行时做模式匹配。

Grammar 是 EasyScript **Language 元编程**的核心：用户定义的语法和内置语法是完全平等的。

### 16.1 基础语法

```easyscript
grammar MyLang {
    tree Primary {
        item Number matches <int> { }
        item Ident matches <ident> { }
    }
    tree Binary {
        item AddExpr matches Number "+" Number { }
    }
}
```

**结构层级**：
- `grammar Name` —— 定义一个名为 `Name` 的 Language 对象
- `tree X { ... }` —— 定义一个语法树（匹配优先级组）
- `item Y matches Pattern { handler }` —— 定义一条匹配规则

### 16.2 模式类型

| 语法 | 含义 | 示例 |
|------|------|------|
| `<int>` | 匹配整数 | `42`, `-7` |
| `<double>` | 匹配浮点数 | `3.14` |
| `<string>` | 匹配双引号字符串 | `"hello"` |
| `<ident>` | 匹配标识符 | `myVar` |
| `<bool>` | 匹配布尔值 | `true`, `false` |
| `"文本"` | 匹配字面文本 | `"+"`, `"("` |
| `OtherItem` | 引用同 grammar 的另一个 item | `Number` |

### 16.3 高级运算符

| 运算符 | 含义 | 示例 |
|--------|------|------|
| `\|` | 交替（匹配其中一个） | `"+" \| "-"` |
| `( ... )` | 分组 | `("+" Number)` |
| `*` | 重复零次或多次 | `("+" Number)*` |
| `+` | 重复一次或多次 | `(<int> ",")+` |
| `?` | 可选（零次或一次） | `(";")?` |

**运算符优先级**：`*` `+` `?` > 并置（序列） > `|`

### 16.4 compile-time：export 块语法切换

grammar 定义的 Language 可在 `export` 块中切换解析器：

```easyscript
grammar MyExprLang {
    tree Calc {
        item AddExpr matches <int> "+" <int> { }
    }
}

// 编译期切换到 MyExprLang 的语法
export MyExprLang {
    42 + 7   // 用 MyExprLang 的语法解析
}
// 出块自动恢复 EasyScript 语法
```

### 16.5 runtime：Language 作为一等对象

Language 是运行时可用的对象，支持 `parse()`、`execute()` 等方法（后续版本陆续开放）：

```easyscript
// 注册一个 Language
auto lang = language_register("MyLang");

// 运行时用 Language 解析字符串 → 得 ASM
auto asm = MyExprLang.parse("42 + 7");
```

### 16.6 type_bridge 类型桥接

`type_bridge` 声明连接两个 Language 的基础类型，使 `struct`/`class` 可以直接互操作：

```easyscript
type_bridge mylib::int = es::int;
type_bridge mylib::double = es::double;
type_bridge mylib::bool = es::bool;
```

基础类型连上后，其他类型（都是 struct/class）自动按字段对齐桥接。

### 16.7 工作原理

1. **Prepare 阶段**：`grammar Name` → 注册 Language 变量 `Name`（类型 `Language`）
2. **Parse 阶段**：`{ tree X { item Y matches P { } } }` → 创建 `Language` 对象 → 创建 `Tree` → 创建 `GrammarItem`（Item 子类，内嵌 `GrammarMatcher`）→ Tree 挂载到 Language → Language 注册到 SymbolTable
3. **export 块**：编译期 `export Name { body }` → 切换到 Name Language 的 `parseNext()` 解析 body
4. **type_bridge**：编译期存入 SymbolTable 类型桥接表，export 块内类型引用自动桥接

---

## 17. 元编程：Handler 处理器 API

Handler 是 EasyScript 的**编译器后端抽象**——每种语言操作（MOV / ADD / CALL / if-else / while 等）都对应一个 Handler 实例。Handler 体系从最底层的 ASM 指令到最高层的语法结构，共分为四层。

### 17.1 四层架构

```
CodeBlockHandler    ← 第4层：用户级组合（语句序列）
ForHandler          ← 第3层：复合结构（if / while / for / class）
AllocaHandler       ← 第2层：语义操作（ALLOCA / MOV / ADD / CALL）
ASMHandler          ← 第1层：原子 IR 指令
```

**核心设计原则**：Handler 存储结果但不立即执行。`expand()` 展开为子 Handler 列表，`get()` 获取最终结果。编译器/解释器最终 walk Handler 树并消费 IR。

### 17.2 可用 Handler 类型

**第 1 层 — 工厂函数**（消除魔法字符串）：

```cpp
MakeALLOCA(name)         MakeMOV(dst, src)
MakeADD(dst, a, b)       MakeSUB / MakeMUL / MakeDIV / MakeMOD
MakeCMP_EQ / NE / LT ...  MakeBR(label)
MakeBR_COND_NOT(cond, l)  MakeCALL(func, args)
MakeCLASS_BEGIN / END     MakeFIELD / MakeNEW_OBJ
MakeARRAY_NEW / LOAD / STORE / LEN
// ... 共 42 个
```

**第 2 层 — OpHandler**（18 个语义操作类）：

| 类 | 对应操作 |
|---|---|
| `AllocaHandler` / `MovHandler` | 栈分配 / 值移动 |
| `ArithHandler` / `CmpHandler` | 算术 / 比较 |
| `BrHandler` / `BrCondNotHandler` | 无条件 / 条件跳转 |
| `CallHandler` / `RetHandler` | 函数调用 / 返回 |
| `FieldLoadHandler` / `FieldStoreHandler` | 字段读写 |
| `ArrayNewHandler` / `ArrayLoadHandler` / ... | 数组操作 |
| `PushHandler` / `PopHandler` / `LabelHandler` | 栈操作 / 标签 |

**第 3 层 — CompositeHandler**（8 个语法结构）：

| 类 | 对应语法 |
|---|---|
| `VarDeclHandler` | `auto x = value;` |
| `IfElseHandler` | `if (cond) { } else { }` |
| `WhileHandler` / `ForHandler` | while / for 循环 |
| `FunctionHandler` | `function f(params) { }` |
| `ClassDeclHandler` | `class Name { fields; methods; }` |
| `LambdaHandler` | `(params) => expr` |

**第 4 层 — 用户级 Handler**：

| 类 | 用途 |
|---|---|
| `CodeBlockHandler` | 语句序列 |
| `ExprStmtHandler` | 表达式语句 |
| `PrintHandler` | 便捷打印 |
| `ReturnExprHandler` | 带返回值的 return |

### 17.3 内置函数

```easyscript
// 注册自定义 Handler（编译期执行，无运行时 IR）
handler_register("MyHandler");

// 注册 Language（编译期执行）
language_register("MyLang");

// 列出已注册
list_handlers();
language_list();
```

### 17.4 C++ 用户 API

通过 `HandlerAPI.h` 一次性引入所有 Handler 类型和扩展接口：

```cpp
#include "HandlerAPI.h"  // Handler + Language + Tree + Item

// 创建自定义 CompositeHandler
class MyLoopHandler : public Handler {
    std::vector<std::unique_ptr<Handler>> _body;
    LabelGen& _labels;
public:
    std::vector<std::unique_ptr<Handler>> expand() override {
        auto loopL = _labels.next("_myloop_");
        auto endL = _labels.next("_myend_");
        std::vector<std::unique_ptr<Handler>> r;
        r.push_back(std::make_unique<LabelHandler>(loopL));
        expandAll(_body, r);
        r.push_back(std::make_unique<BrHandler>(loopL));
        r.push_back(std::make_unique<LabelHandler>(endL));
        return r;
    }
    Result get() const override { return Result::none(); }
};

// 注册到编译器
compilerContext.registerHandler("my_loop",
    std::make_unique<MyLoopHandler>(body, ctx.labels()));
```

### 17.5 编译期扩展流程

```
EasyScript 源码
      │
      ▼
编译阶段 parsePhase
      │
      ├── 解析 register_handler("X") 调用
      │     → 执行 builtin → 注册 Handler 到 SymbolTable
      │
      ├── 后续语法解析可调用已注册的 Handler
      │     → Handler::expand() → 产出 IR
      │
      └── collectIRTree → 收集最终 IR 流 → 给 Interpreter/LLVM
```

---

## 18. LLVM AOT 编译

EasyScript v3.0 支持通过 LLVM 将 EasyScript 代码编译为独立可执行文件。

### 18.1 基本用法

```bash
# 编译为 .o 目标文件
easyscript compile hello.ez
# 生成 hello.o

# 编译为 .exe 可执行文件
easyscript compile --exe hello.ez
# 生成 hello.o → 链接 → hello.exe
```

### 18.2 编译流程

```
EasyScript 源码
      │
      ▼
CompilerContext::compile()
      │
      ▼
EasyScript IR 指令集
      │
      ├──→ Interpreter::execute()     （解释执行）
      │
      └──→ LLVMCompiler::compile()    （AOT 编译）
              │
              ▼
         LLVM IR
              │
              ▼
         .o 目标文件
              │
              ▼
         链接 (g++) → .exe
```

### 18.3 当前支持的 LLVM 编译特性

| 特性 | 状态 |
|------|------|
| 整数/浮点运算 | 支持 |
| 字符串（打印） | 支持 |
| if-else 分支 | 支持 |
| while 循环 | 支持 |
| 类与对象字段 | 支持 |
| 数组创建/读写 | 支持 |
| 函数定义/调用 | 待支持 |

### 18.4 与解释执行对比

```bash
# 解释执行（开发调试快）
easyscript run test/binary.ez

# AOT 编译（运行性能高）
easyscript compile --exe test/binary.ez
./test/binary.exe
```

两者产生相同输出。解释器适合开发调试，编译器适合生产部署。

---

## 19. 工具链参考

### 19.1 CLI 命令汇总

```bash
easyscript run <file>            # 解释执行
easyscript build <file>          # 编译（输出 IR）
easyscript compile <file>        # LLVM AOT → .o
easyscript compile --exe <file>  # LLVM AOT → .exe
easyscript module <file>         # 生成 .ezm 模块
easyscript --help                # 显示帮助
easyscript --version             # 显示版本
```

### 19.2 编译阶段

| 阶段 | 名称 | 说明 |
|------|------|------|
| 0 | 合并 | 递归合并所有 import 的源文件 |
| 1 | Prepare | 提取类型原型、类继承关系、函数签名 |
| 2 | Parse | 语法解析，生成 IR 指令和 AST |
| 3 | 类型推断 | 为所有 auto 变量确定具体类型 |
| 4 | IR 实例化 | 用具体类型信息完成 IR 指令 |

### 19.3 项目结构建议

```
myproject/
├── src/
│   └── main.ez
├── lib/
│   └── libcalc.ez
├── test/
│   └── test_main.ez
└── README.md
```

### 19.4 文件扩展名

| 扩展名 | 用途 |
|--------|------|
| `.ez` | EasyScript 源文件 |
| `.ezm` | EasyScript 模块文件 |
| `.o` | LLVM 编译产物 |
| `.exe` | 链接后的可执行文件 |

---

**欢迎使用 EasyScript v3.0 —— 能解释也能编译的脚本语言。**
