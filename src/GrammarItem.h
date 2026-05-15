#pragma once

#include "Item.h"
#include "GrammarMatcher.h"

namespace es {

// ==================== GrammarItem — grammar 中的 item ====================
//
// 每个 GrammarItem 封装一个 pattern 匹配规则。
// match() 使用 GrammarMatcher 对输入进行模式匹配。

class GrammarItem : public Item {
public:
    GrammarItem(std::string name, GrammarPattern pattern)
        : Item(std::move(name)), _pattern(std::move(pattern)) {}

    std::pair<std::string, MatchResult> match(const std::string& source) override;

    const GrammarPattern& pattern() const { return _pattern; }

    // 跨 item 交叉引用：shareDef() 设置后，match() 使用共享 GrammarDef
    void shareDef(const GrammarDef* def) { _sharedDef = def; }

private:
    GrammarPattern _pattern;
    const GrammarDef* _sharedDef = nullptr;
};

} // namespace es
