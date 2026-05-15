#include "Tree.h"
#include "Filter.h"
#include "IRCommand.h"

#include <algorithm>
#include <utility>
#include <sstream>

namespace es {

// ==================== Tree ====================

Tree::Tree(std::string name) : Item(std::move(name)) {
    _root = addNode("_ROOT_");
    _root->isAcceptState = false;
}

Node* Tree::addNode(const std::string& name) {
    auto node = std::make_unique<Node>();
    node->name = name;
    auto* ptr = node.get();
    _allNodes.push_back(std::move(node));
    return ptr;
}

void Tree::addEdge(Node* from, Node* to, std::unique_ptr<Item> item) {
    from->outgoingEdges.push_back({std::move(item), to});
}

void Tree::addRootEdge(std::unique_ptr<Item> item) {
    // 创建叶子节点作为此边的目标
    auto* leaf = addNode("_leaf_" + item->name());
    leaf->isAcceptState = true;
    addEdge(_root, leaf, std::move(item));
}

// ==================== match ====================

std::pair<std::string, MatchResult> Tree::match(const std::string& source) {
    auto dfsResult = dfs(_root, source);
    if (dfsResult.matched) {
        return {dfsResult.rest, std::move(dfsResult.result)};
    }
    return {source, MatchResult::fail()};
}

Tree::DFSResult Tree::dfs(Node* node, const std::string& source) {
    // 如果当前节点是接受状态，返回成功（空匹配）
    if (node->isAcceptState) {
        // 但我们要尝试从各条边继续匹配
    }

    // 尝试所有出边
    for (auto& edge : node->outgoingEdges) {
        auto [rest, result] = edge.item->match(source);

        if (result.state == MatchResult::State::FAIL) {
            continue; // 此边不匹配，试下一条
        }

        // 匹配成功：如果目标节点有出边，继续 DFS
        if (edge.target->outgoingEdges.empty()) {
            // 叶子节点：直接返回结果
            DFSResult ok;
            ok.rest = rest;
            ok.result = std::move(result);
            ok.matched = true;
            return ok;
        }

        // 从目标节点继续匹配
        auto subResult = dfs(edge.target, rest);
        if (subResult.matched) {
            // 合并结果
            subResult.result.irSet.insert(
                subResult.result.irSet.begin(),
                std::make_move_iterator(result.irSet.begin()),
                std::make_move_iterator(result.irSet.end()));
            subResult.result.expectedFilters.insert(
                subResult.result.expectedFilters.begin(),
                std::make_move_iterator(result.expectedFilters.begin()),
                std::make_move_iterator(result.expectedFilters.end()));
            return subResult;
        }

        // 子匹配失败，也试下一条边
    }

    // 所有出边都失败：如果当前节点是接受状态，返回空成功
    if (node->isAcceptState) {
        DFSResult ok;
        ok.rest = source;
        ok.matched = true;
        // 空匹配结果
        ok.result.state = MatchResult::State::SUCCESS;
        return ok;
    }

    return {"", MatchResult::fail(), false};
}

std::string Tree::toDot() const {
    std::ostringstream oss;
    oss << "digraph Tree_" << name() << " {\n";
    oss << "  rankdir=LR;\n";

    for (size_t i = 0; i < _allNodes.size(); ++i) {
        const auto& node = _allNodes[i];
        std::string shape = node->isAcceptState ? "doublecircle" : "circle";
        std::string nodeId = "node" + std::to_string(i);
        oss << "  " << nodeId << " [label=\"" << node->name
            << "\", shape=" << shape << "];\n";

        for (const auto& edge : node->outgoingEdges) {
            // 找到目标节点的 index
            auto it = std::find_if(_allNodes.begin(), _allNodes.end(),
                [&](const std::unique_ptr<Node>& n) { return n.get() == edge.target; });
            if (it != _allNodes.end()) {
                size_t targetIdx = std::distance(_allNodes.begin(), it);
                oss << "  " << nodeId << " -> node" << targetIdx
                    << " [label=\"" << edge.item->name() << "\"];\n";
            }
        }
    }
    oss << "}\n";
    return oss.str();
}

} // namespace es
