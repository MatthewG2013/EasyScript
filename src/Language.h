#pragma once

#include "Tree.h"

#include <string>
#include <vector>
#include <memory>
#include <utility>

namespace es {

// ==================== Language — 语言对象 ====================
//
// Language 是一组 Tree 的集合，定义一门完整的语言。
// parseNext() 循环依次问每棵 Tree，直到某棵返回 SUCCESS。

class Language {
public:
    explicit Language(std::string name) : _name(std::move(name)) {}

    const std::string& name() const { return _name; }

    void addTree(std::unique_ptr<Tree> tree) {
        _matchTrees.push_back(std::move(tree));
    }

    void clear() { _matchTrees.clear(); }

    const auto& trees() const { return _matchTrees; }
    auto& trees() { return _matchTrees; }

    size_t treeCount() const { return _matchTrees.size(); }

    // 解析循环：依次问每棵 Tree，直到某棵返回 SUCCESS
    std::pair<std::string, MatchResult> parseNext(const std::string& source) {
        for (const auto& tree : _matchTrees) {
            auto [rest, result] = tree->match(source);
            if (result.state == MatchResult::State::SUCCESS) {
                return {rest, std::move(result)};
            }
        }
        return {source, MatchResult::fail()};
    }

private:
    std::string _name;
    std::vector<std::unique_ptr<Tree>> _matchTrees;
};

} // namespace es
