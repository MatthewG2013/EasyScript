#include "GrammarItem.h"
#include "Filter.h"
#include "IRCommand.h"

namespace es {

std::pair<std::string, MatchResult> GrammarItem::match(const std::string& source) {
    GrammarMatcher matcher;

    if (_sharedDef) {
        // 使用共享 GrammarDef（支持跨 item 交叉引用）
        matcher.compile(*_sharedDef);
    } else {
        // 回退：单规则
        GrammarDef def;
        def.name = "GrammarItem_" + name();
        GrammarRule rule;
        rule.name = name();
        rule.patterns.push_back(_pattern);
        def.rules.push_back(std::move(rule));
        matcher.compile(def);
    }

    auto [consumed, caps] = matcher.match(name(), source, 0);
    if (consumed == 0)
        return {source, MatchResult::fail()};

    auto rest = source.substr(consumed);
    auto node = std::make_unique<ASTNode>(ASTNode::Kind::Expression);
    return {rest, MatchResult::success(std::move(node), {}, {})};
}

} // namespace es
