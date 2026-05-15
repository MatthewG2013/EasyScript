#pragma once

#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <cstddef>
#include <cctype>
#include <cstdlib>
#include <sstream>

namespace es {

// ==================== Grammar 元编程数据结构 ====================

enum class GrammarPatternKind { Token, Ref, Literal, Group, Choice, Repeat };

struct GrammarPattern {
    GrammarPatternKind kind;
    std::string value;                       // Token/Ref/Literal
    std::vector<GrammarPattern> subPatterns; // Group/Choice/Repeat
    int minRepeat = 1;                       // Repeat: min reps (0=*|?, 1=+)
    int maxRepeat = 1;                       // Repeat: max reps (-1=unlimited)
};

struct GrammarRule {
    std::string name;
    std::vector<GrammarPattern> patterns;
};

struct GrammarDef {
    std::string name;
    std::vector<GrammarRule> rules;
};

/// Runtime pattern matching engine for grammar definitions.
class GrammarMatcher {
public:
    GrammarMatcher() = default;

    /// Compile a grammar definition into internal form.
    void compile(const GrammarDef& def) {
        _rules.clear();
        for (const auto& rule : def.rules) {
            _rules[rule.name] = rule;
        }
        _compiled = true;
    }

    /// Attempt to match input starting at position pos against a named rule.
    std::pair<size_t, std::unordered_map<std::string, std::string>>
    match(const std::string& ruleName, const std::string& input, size_t pos = 0) {
        std::unordered_map<std::string, std::string> captures;
        auto it = _rules.find(ruleName);
        if (it == _rules.end()) {
            if (ruleName == "int") {
                auto [consumed, val] = matchInt(input, pos);
                if (consumed > 0) captures[ruleName] = val;
                return {consumed, captures};
            }
            if (ruleName == "double") {
                auto [consumed, val] = matchDouble(input, pos);
                if (consumed > 0) captures[ruleName] = val;
                return {consumed, captures};
            }
            if (ruleName == "string") {
                auto [consumed, val] = matchString(input, pos);
                if (consumed > 0) captures[ruleName] = val;
                return {consumed, captures};
            }
            if (ruleName == "ident") {
                auto [consumed, val] = matchIdent(input, pos);
                if (consumed > 0) captures[ruleName] = val;
                return {consumed, captures};
            }
            if (ruleName == "bool") {
                auto [consumed, val] = matchBool(input, pos);
                if (consumed > 0) captures[ruleName] = val;
                return {consumed, captures};
            }
            return {0, captures};
        }

        const auto& rule = it->second;
        size_t savedPos = pos;

        for (const auto& pat : rule.patterns) {
            auto [consumed, patCaptures] = matchPattern(pat, input, pos, captures);
            if (consumed == 0 && !(pat.kind == GrammarPatternKind::Repeat && pat.minRepeat == 0))
                return {0, captures};
            pos += consumed;
            for (auto& [k, v] : patCaptures) {
                captures[k] = std::move(v);
            }
        }

        std::string matchedText = input.substr(savedPos, pos - savedPos);
        captures[rule.name] = matchedText;
        return {pos - savedPos, captures};
    }

    /// Try each rule and return the first one that consumes all input.
    bool matchAll(const std::string& /*startRule*/, const std::string& input,
                  std::unordered_map<std::string, std::string>& captures) {
        for (const auto& [name, rule] : _rules) {
            auto [consumed, caps] = match(name, input, 0);
            if (consumed == input.size()) {
                captures = std::move(caps);
                return true;
            }
        }
        return false;
    }

private:
    std::pair<size_t, std::unordered_map<std::string, std::string>>
    matchPattern(const GrammarPattern& pat, const std::string& input,
                 size_t pos, std::unordered_map<std::string, std::string> captures) {
        switch (pat.kind) {
        case GrammarPatternKind::Token: {
            if (pat.value == "int") {
                auto [consumed, val] = matchInt(input, pos);
                if (consumed > 0) captures[pat.value] = val;
                return {consumed, captures};
            }
            if (pat.value == "double") {
                auto [consumed, val] = matchDouble(input, pos);
                if (consumed > 0) captures[pat.value] = val;
                return {consumed, captures};
            }
            if (pat.value == "string") {
                auto [consumed, val] = matchString(input, pos);
                if (consumed > 0) captures[pat.value] = val;
                return {consumed, captures};
            }
            if (pat.value == "ident") {
                auto [consumed, val] = matchIdent(input, pos);
                if (consumed > 0) captures[pat.value] = val;
                return {consumed, captures};
            }
            if (pat.value == "bool") {
                auto [consumed, val] = matchBool(input, pos);
                if (consumed > 0) captures[pat.value] = val;
                return {consumed, captures};
            }
            return {0, captures};
        }
        case GrammarPatternKind::Ref: {
            auto [consumed, subCaptures] = match(pat.value, input, pos);
            for (auto& [k, v] : subCaptures) {
                captures[k] = std::move(v);
            }
            return {consumed, captures};
        }
        case GrammarPatternKind::Literal: {
            if (input.compare(pos, pat.value.size(), pat.value) == 0) {
                return {pat.value.size(), captures};
            }
            return {0, captures};
        }
        case GrammarPatternKind::Group: {
            size_t savedPos = pos;
            for (const auto& sub : pat.subPatterns) {
                auto [consumed, subCaps] = matchPattern(sub, input, pos, captures);
                if (consumed == 0 && !(sub.kind == GrammarPatternKind::Repeat && sub.minRepeat == 0))
                return {0, captures};
                pos += consumed;
                for (auto& [k, v] : subCaps) captures[k] = std::move(v);
            }
            return {pos - savedPos, captures};
        }
        case GrammarPatternKind::Choice: {
            for (const auto& alt : pat.subPatterns) {
                auto copyCaps = captures;
                auto [consumed, altCaps] = matchPattern(alt, input, pos, copyCaps);
                if (consumed > 0) {
                    for (auto& [k, v] : altCaps) captures[k] = std::move(v);
                    return {consumed, captures};
                }
            }
            return {0, captures};
        }
        case GrammarPatternKind::Repeat: {
            size_t savedPos = pos;
            int count = 0;
            while (pat.maxRepeat == -1 || count < pat.maxRepeat) {
                auto [consumed, repCaps] = matchPattern(
                    pat.subPatterns[0], input, pos, captures);
                if (consumed == 0) break;
                pos += consumed;
                for (auto& [k, v] : repCaps) captures[k] = std::move(v);
                ++count;
            }
            if (count < pat.minRepeat) return {0, captures};
            return {pos - savedPos, captures};
        }
        }
        return {0, captures};
    }

    static std::pair<size_t, std::string> matchInt(const std::string& s, size_t pos) {
        if (pos >= s.size()) return {0, ""};
        size_t start = pos;
        if (s[pos] == '-' || s[pos] == '+') ++pos;
        if (pos >= s.size() || !std::isdigit(static_cast<unsigned char>(s[pos])))
            return {0, ""};
        while (pos < s.size() && std::isdigit(static_cast<unsigned char>(s[pos])))
            ++pos;
        return {pos - start, s.substr(start, pos - start)};
    }

    static std::pair<size_t, std::string> matchDouble(const std::string& s, size_t pos) {
        if (pos >= s.size()) return {0, ""};
        size_t start = pos;
        if (s[pos] == '-' || s[pos] == '+') ++pos;
        bool hasDigits = false;
        while (pos < s.size() && std::isdigit(static_cast<unsigned char>(s[pos]))) {
            ++pos; hasDigits = true;
        }
        if (pos < s.size() && s[pos] == '.') {
            ++pos;
            while (pos < s.size() && std::isdigit(static_cast<unsigned char>(s[pos]))) {
                ++pos; hasDigits = true;
            }
        }
        if (!hasDigits) return {0, ""};
        return {pos - start, s.substr(start, pos - start)};
    }

    static std::pair<size_t, std::string> matchString(const std::string& s, size_t pos) {
        if (pos >= s.size() || s[pos] != '"') return {0, ""};
        size_t start = pos;
        ++pos;
        while (pos < s.size() && s[pos] != '"') {
            if (s[pos] == '\\' && pos + 1 < s.size()) ++pos;
            ++pos;
        }
        if (pos >= s.size()) return {0, ""};
        ++pos;
        return {pos - start, s.substr(start, pos - start)};
    }

    static std::pair<size_t, std::string> matchIdent(const std::string& s, size_t pos) {
        if (pos >= s.size()) return {0, ""};
        if (!std::isalpha(static_cast<unsigned char>(s[pos])) && s[pos] != '_')
            return {0, ""};
        size_t start = pos;
        ++pos;
        while (pos < s.size() && (std::isalnum(static_cast<unsigned char>(s[pos])) || s[pos] == '_'))
            ++pos;
        return {pos - start, s.substr(start, pos - start)};
    }

    static std::pair<size_t, std::string> matchBool(const std::string& s, size_t pos) {
        if (s.compare(pos, 4, "true") == 0) return {4, "true"};
        if (s.compare(pos, 5, "false") == 0) return {5, "false"};
        return {0, ""};
    }

    std::unordered_map<std::string, GrammarRule> _rules;
    bool _compiled = false;
};

} // namespace es
