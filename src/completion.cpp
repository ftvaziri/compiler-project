#include "completion.hpp"

#include <cctype>
#include <algorithm>

namespace {

bool isIdentifierChar(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) || c == '_';
}

semantics::TypePtr expectedArgumentType(
    const Analysis& analysis,
    const Node& node,
    const Location& position,
    std::size_t argumentIndex
) {
    semantics::TypePtr result;

    if (node.kind == "CallExpr" &&
        position.offset >= node.location.offset &&
        position.offset <= node.end.offset &&
        !node.children.empty() &&
        node.children[0]) {

        const auto* functionSymbol =
            analysis.resolver().symbolFor(*node.children[0]);

        if (functionSymbol &&
            functionSymbol->type.resolved &&
            functionSymbol->type.resolved->kind ==
                semantics::TypeKind::Function &&
            argumentIndex <
                functionSymbol->type.resolved->parameters.size()) {

            result =
                functionSymbol->type.resolved->parameters[argumentIndex];
        }
    }

    for (const auto& child : node.children) {
        if (!child) {
            continue;
        }

        auto nested = expectedArgumentType(
            analysis,
            *child,
            position,
            argumentIndex
        );

        if (nested) {
            result = nested;
        }
    }

    return result;
}

} // namespace

std::optional<CompletionContextInfo> completionContextAt(
    const Analysis& analysis,
    const Location& position
) {
    const auto& source = analysis.source();

    if (position.offset > source.size()) {
        return std::nullopt;
    }

    // Find the identifier prefix before the cursor.
    std::size_t prefixStart = position.offset;

    while (prefixStart > 0 &&
           isIdentifierChar(source[prefixStart - 1])) {
        --prefixStart;
    }

    std::string prefix = source.substr(
        prefixStart,
        position.offset - prefixStart
    );

    const auto& tokens = analysis.tokens();

    const Token* previous = nullptr;
    std::vector<std::size_t> argumentCounts;

    for (const auto& token : tokens) {
        if (token.location.offset >= position.offset) {
            break;
        }

        if (token.kind == TokenKind::Whitespace ||
            token.kind == TokenKind::Comment ||
            token.kind == TokenKind::End) {
            continue;
        }

        if (token.lexeme == "(") {
            argumentCounts.push_back(0);
        }
        else if (token.lexeme == ")") {
            if (!argumentCounts.empty()) {
                argumentCounts.pop_back();
            }
        }
        else if (token.lexeme == "," &&
                !argumentCounts.empty()) {
            ++argumentCounts.back();
        }

        previous = &token;
        }

        CompletionContext context = CompletionContext::Unknown;

        if (previous && previous->lexeme == ":") {
            context = CompletionContext::ExpectedType;
        } else if (!argumentCounts.empty()) {
            context = CompletionContext::FunctionArgument;
        } else {
            context = CompletionContext::ExpressionOrStatement;
        }

        return CompletionContextInfo{
            context,
            prefix,
            prefixStart,
            !prefix.empty(),
            argumentCounts.empty() ? 0 : argumentCounts.back()
        };
}

namespace {

std::string completionKindName(semantics::SymbolKind kind) {
    switch (kind) {
        case semantics::SymbolKind::Variable:
            return "variable";
        case semantics::SymbolKind::Parameter:
            return "parameter";
        case semantics::SymbolKind::Function:
            return "function";
    }

    return "unknown";
}

} // namespace

std::vector<CompletionItem> completeAt(
    const Analysis& analysis,
    const Location& position
) {
    std::vector<CompletionItem> items;

    auto context = completionContextAt(analysis, position);

    if (!context) {
        return items;
    }

    const auto visible =
        analysis.resolver().visibleSymbols(position);

    semantics::TypePtr expectedType;

    if (context->kind == CompletionContext::FunctionArgument) {
        expectedType = expectedArgumentType(
            analysis,
            analysis.tree(),
            position,
            context->argumentIndex
        );
    }

    for (const auto symbolId : visible) {
        const auto& symbol =
            analysis.resolver().symbol(symbolId);

        if (expectedType &&
            (!symbol.type.resolved ||
            !semantics::sameType(
                symbol.type.resolved,
                expectedType,
                true
            ))) {
            continue;
        }

        if (!context->prefix.empty() &&
            symbol.name.compare(
                0,
                context->prefix.size(),
                context->prefix
            ) != 0) {
            continue;
        }

        items.push_back({
            symbol.name,
            completionKindName(symbol.kind),
            "",
            context->replacementStart
        });
    }

        std::stable_sort(
        items.begin(),
        items.end(),
        [&](const CompletionItem& a, const CompletionItem& b) {
            const bool aExact = a.label == context->prefix;
            const bool bExact = b.label == context->prefix;

            if (aExact != bExact) {
                return aExact;
            }

            if (a.label.size() != b.label.size()) {
                return a.label.size() < b.label.size();
            }

            return a.label < b.label;
        }
    );

    return items;
}