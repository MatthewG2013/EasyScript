#pragma once

#include "Item.h"

#include <string>
#include <vector>
#include <memory>
#include <sstream>

namespace es {

// ==================== Node ====================

struct Edge; // 前向声明

struct Node {
    std::string name;
    std::vector<Edge> outgoingEdges;
    bool isAcceptState = false; // 是否为合法终点
};

// ==================== Edge ====================

struct Edge {
    std::unique_ptr<Item> item; // 边上的匹配单元
    Node* target = nullptr;     // 目标节点
};

// ==================== Tree — 语法规则图 ====================
//
// Tree 是一棵语法规则图（DAG），同时它自身也是一个 Item，
// 因此可以嵌入到更大的 Tree 中作为子图。
//
// match() 从根节点出发 DFS 遍历，到达 accept state 时成功。

class Tree : public Item {
public:
    explicit Tree(std::string name);

    Node* root() { return _root; }
    const Node* root() const { return _root; }

    // 添加新节点
    Node* addNode(const std::string& name);

    // 添加边
    void addEdge(Node* from, Node* to, std::unique_ptr<Item> item);

    // 给根节点添加一条边（常用操作）
    void addRootEdge(std::unique_ptr<Item> item);

    // Item::match 实现
    std::pair<std::string, MatchResult> match(
        const std::string& source) override;

    // 转储为 DOT 格式（调试用）
    std::string toDot() const;

private:
    // DFS 辅助：从给定节点出发尝试匹配
    // 返回 (剩余字符串, 匹配结果, 是否成功)
    struct DFSResult {
        std::string rest;
        MatchResult result;
        bool matched;
    };

    DFSResult dfs(Node* node, const std::string& source);

    Node* _root;
    std::vector<std::unique_ptr<Node>> _allNodes;
};

} // namespace es
