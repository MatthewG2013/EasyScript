#include "Core.h"
#include "Filter.h"
#include "Handler.h"
#include "IRCommand.h"

#include <iostream>
#include <utility>

namespace es {

// ==================== MatchResult 特殊成员 ====================

MatchResult::MatchResult() = default;

MatchResult::~MatchResult() = default;

MatchResult::MatchResult(MatchResult&&) noexcept = default;

MatchResult& MatchResult::operator=(MatchResult&&) noexcept = default;

// ==================== MatchResult 工厂方法 ====================

MatchResult MatchResult::success(
    std::unique_ptr<ASTNode> tree,
    std::vector<std::unique_ptr<Filter>> filters,
    std::vector<std::unique_ptr<IRCommand>> ir)
{
    MatchResult r;
    r.state = State::SUCCESS;
    r.objectTree = std::move(tree);
    r.expectedFilters = std::move(filters);
    r.irSet = std::move(ir);
    return r;
}

// ==================== ErrorCollector ====================

void ErrorCollector::printAll() const {
    for (size_t i = 0; i < _errors.size(); ++i) {
        const auto& e = _errors[i];
        std::cerr << "[" << (i + 1) << "] "
                  << e.location.toString()
                  << ": " << e.message;
        if (!e.suggestion.empty()) {
            std::cerr << "\n  建议: " << e.suggestion;
        }
        std::cerr << "\n";
    }
}

// ==================== SourceMap ====================

SourceLocation SourceMap::resolve(size_t offset) const {
    for (const auto& r : _ranges) {
        if (offset >= r.startOffset && offset < r.endOffset) {
            SourceLocation loc;
            loc.filePath = r.sourceFile;
            loc.offset = offset;
            loc.line = r.lineOffset + 1;
            loc.column = 0;
            return loc;
        }
    }
    SourceLocation unknown;
    unknown.filePath = "<unknown>";
    unknown.offset = offset;
    return unknown;
}

} // namespace es
