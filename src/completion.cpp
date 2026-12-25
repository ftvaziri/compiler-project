#include "completion.hpp"

#include <cctype>
#include <algorithm>

namespace {

bool isIdentifierChar(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) || c == '_';
}

// One open '(' or '[' before the cursor.
struct Bracket {
    char open;
    std::string callee; // empty unless this '(' starts a call
    std::size_t argument = 0;
    bool forHeader = false; // the only parentheses that may contain ';'
};

// The function name in front of a '(': either 'f(' or '(f)('.
std::string calleeName(const std::vector<const Token*>& before) {
    std::size_t i = before.size();
    std::size_t closed = 0;
    while (i > 0 && before[i - 1]->lexeme == ")") {
        --i;
        ++closed;
    }
    if (i == 0 || before[i - 1]->kind != TokenKind::Identifier) return "";

    const std::string name = before[--i]->lexeme;
    if (closed == 0) return name;

    for (; closed > 0; --closed) {
        if (i == 0 || before[i - 1]->lexeme != "(") return "";
        --i;
    }
    // In 'g(f)(' the parentheses belong to the call of g.
    if (i > 0 && (before[i - 1]->kind == TokenKind::Identifier ||
                  before[i - 1]->lexeme == ")")) return "";
    return name;
}

// The innermost call that contains the cursor, or nullptr.
const Bracket* enclosingCall(const Analysis& analysis, std::size_t cursor,
                             std::vector<Bracket>& stack) {
    std::vector<const Token*> before;

    for (const auto& token : analysis.tokens()) {
        if (token.location.offset >= cursor) break;
        if (token.kind == TokenKind::Whitespace ||
            token.kind == TokenKind::Comment ||
            token.kind == TokenKind::End) continue;

        const std::string& text = token.lexeme;

        // These keywords start a statement, so earlier brackets are stale.
        if (text == "print" || text == "return" || text == "if" ||
            text == "for") {
            stack.clear();
        }

        if (text == "(") {
            const bool forHeader =
                !before.empty() && before.back()->lexeme == "for";
            stack.push_back({'(', calleeName(before), 0, forHeader});
        } else if (text == "[") {
            stack.push_back({'[', ""});
        } else if ((text == ")" || text == "]") && !stack.empty()) {
            stack.pop_back();
        } else if (text == "," && !stack.empty()) {
            ++stack.back().argument;
        } else if (text == "{" || text == "}" ||
                   (text == ";" && !stack.empty() &&
                    !stack.back().forHeader)) {
            // An unfinished call cannot continue past a statement.
            stack.clear();
        }

        before.push_back(&token);
    }

    // Grouping parentheses are transparent; an index is not an argument.
    for (auto it = stack.rbegin(); it != stack.rend(); ++it) {
        if (it->open == '[') return nullptr;
        if (!it->callee.empty()) return &*it;
    }
    return nullptr;
}

semantics::TypePtr expectedArgumentType(const Analysis& analysis,
                                        const Location& position,
                                        std::size_t cursor) {
    std::vector<Bracket> stack;
    const Bracket* call = enclosingCall(analysis, cursor, stack);
    if (!call) return nullptr;

    for (const auto id : analysis.resolver().visibleSymbols(position)) {
        const auto& symbol = analysis.resolver().symbol(id);
        const auto& type = symbol.type.resolved;

        if (symbol.name == call->callee && type &&
            type->kind == semantics::TypeKind::Function &&
            call->argument < type->parameters.size()) {
            return type->parameters[call->argument];
        }
    }
    return nullptr;
}

// True when a type name must follow: after ':', 'function' or 'array [size]'.
bool expectsType(const std::vector<const Token*>& before) {
    if (before.empty()) return false;

    const std::string& last = before.back()->lexeme;
    if (last == ":" || last == "function") return true;
    if (last != "]") return false;

    // Find the matching '[' and check that it belongs to an array type.
    std::size_t depth = 0;
    for (std::size_t i = before.size(); i-- > 0;) {
        if (before[i]->lexeme == "]") {
            ++depth;
        } else if (before[i]->lexeme == "[" && --depth == 0) {
            return i > 0 && before[i - 1]->lexeme == "array";
        }
    }
    return false;
}

std::vector<std::string> typeCandidates(const Analysis& analysis,
                                        std::size_t cursor) {
    std::string last;
    int parentheses = 0;

    for (const auto& token : analysis.tokens()) {
        if (token.location.offset >= cursor) break;
        if (token.kind == TokenKind::Whitespace ||
            token.kind == TokenKind::Comment) continue;
        last = token.lexeme;
    }

    std::vector<std::string> types{"integer", "boolean", "char", "string"};
    if (last == "function") {
        types.push_back("void");
        return types;
    }

    types.push_back("array");
    // Variables and parameters may both have a function type.
    if (last == ":") types.push_back("function");
    return types;
}

// True when the cursor is inside a comment or a string/char literal.
bool insideCommentOrLiteral(const Analysis& analysis, std::size_t cursor) {
    for (const auto& token : analysis.tokens()) {
        const std::size_t start = token.location.offset;
        const std::size_t end = start + token.lexeme.size();
        if (cursor <= start || cursor > end) continue;

        const std::string& text = token.lexeme;
        const bool lineComment = text.rfind("//", 0) == 0;
        const bool blockComment = text.rfind("/*", 0) == 0;
        const bool quoted = text[0] == '"' || text[0] == '\'';
        if (!lineComment && !blockComment && !quoted) return false;

        // At the very end we are still inside only if it was never closed.
        if (cursor < end || lineComment) return true;
        if (blockComment) return token.kind == TokenKind::Invalid;
        return token.kind == TokenKind::Invalid &&
               (text.size() < 2 || text.back() != text[0]);
    }
    return false;
}

} // namespace

std::optional<CompletionContextInfo> completionContextAt(
    const Analysis& analysis,
    const Location& position
) {
    const auto& source = analysis.source();

        if (position.offset > source.size() ||
        insideCommentOrLiteral(analysis, position.offset)) {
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

    std::vector<const Token*> before;

    for (const auto& token : tokens) {
        if (token.location.offset >= prefixStart) {
            break;
        }

        if (token.kind == TokenKind::Whitespace ||
            token.kind == TokenKind::Comment ||
            token.kind == TokenKind::End) {
            continue;
        }

        before.push_back(&token);
        }

        CompletionContext context = CompletionContext::Unknown;

        std::vector<Bracket> stack;
        const Bracket* call = enclosingCall(analysis, prefixStart, stack);

        if (expectsType(before)) {
            context = CompletionContext::ExpectedType;
        } else if (call) {
            context = CompletionContext::FunctionArgument;
        } else {
            context = CompletionContext::ExpressionOrStatement;
        }

        return CompletionContextInfo{
            context,
            prefix,
            prefixStart,
            !prefix.empty(),
            call ? call->argument : 0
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

        // A type position offers type names only, never symbols.
    if (context->kind == CompletionContext::ExpectedType) {
        for (const auto& type :
             typeCandidates(analysis, context->replacementStart)) {
            if (type.compare(0, context->prefix.size(), context->prefix) == 0) {
                items.push_back({type, "type", "", context->replacementStart});
            }
        }

        return items;
    }

    const auto visible =
        analysis.resolver().visibleSymbols(position);

    semantics::TypePtr expectedType;

    if (context->kind == CompletionContext::FunctionArgument) {
        expectedType = expectedArgumentType(
            analysis, position, context->replacementStart);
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
            semantics::typeName(symbol.type.resolved),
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