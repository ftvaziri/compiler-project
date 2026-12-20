#pragma once

#include "analysis.hpp"

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

enum class CompletionContext {
    ExpressionOrStatement,
    DeclarationIdentifier,
    FunctionArgument,
    ExpectedType,
    Unknown
};

struct CompletionContextInfo {
    CompletionContext kind;
    std::string prefix;
    std::size_t replacementStart;
};

struct CompletionItem {
    std::string label;
    std::string kind;
    std::string detail;
    std::size_t replacementStart;
};

std::optional<CompletionContextInfo> completionContextAt(
    const Analysis& analysis,
    const Location& position
);

std::vector<CompletionItem> completeAt(
    const Analysis& analysis,
    const Location& position
);