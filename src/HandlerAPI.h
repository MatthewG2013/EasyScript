#pragma once

// EasyScript Handler 公开 API
// 用户（C++ / EasyScript 元编程）通过此头文件获得：
//   - 全部 Handler 类型（Layer 0-4）
//   - 全部 IRCommand / Operand 类型
//   - Language / Tree / Item 扩展接口
//   - 工厂函数 + walker

#include "Handler.h"
#include "Language.h"
#include "Item.h"
