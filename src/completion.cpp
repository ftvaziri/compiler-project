#include "completion.hpp"

#include <cctype>
#include <algorithm>

namespace {

bool isIdentifierChar(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) || c == '_';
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

    for (const auto& token : tokens) {
        if (token.location.offset >= position.offset) {
            break;
        }

        if (token.kind != TokenKind::Whitespace &&
            token.kind != TokenKind::Comment &&
            token.kind != TokenKind::End) {
            previous = &token;
        }
    }

    CompletionContext context = CompletionContext::Unknown;

    if (previous) {
        if (previous->lexeme == ":") {
            context = CompletionContext::ExpectedType;
        } else if (previous->lexeme == "(" ||
                   previous->lexeme == ",") {
            context = CompletionContext::FunctionArgument;
        } else {
            context = CompletionContext::ExpressionOrStatement;
        }
    } else {
        context = CompletionContext::ExpressionOrStatement;
    }

    return CompletionContextInfo{
        context,
        prefix,
        prefixStart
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

    for (const auto symbolId : visible) {
        const auto& symbol =
            analysis.resolver().symbol(symbolId);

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