#include "hover.hpp"

namespace {

const char* symbolKindName(semantics::SymbolKind kind) {
    switch (kind) {
        case semantics::SymbolKind::Variable:
            return "variable";
        case semantics::SymbolKind::Function:
            return "function";
        case semantics::SymbolKind::Parameter:
            return "parameter";
    }

    return "unknown";
}

std::optional<HoverInfo> findHover(
    const Node& node,
    const Analysis& analysis,
    const Location& position
) {
    if (node.token.kind == TokenKind::Identifier &&
        node.location.file == position.file &&
        position.offset >= node.location.offset &&
        position.offset < node.location.offset + node.token.lexeme.size()) {

        const auto* symbol = analysis.resolver().symbolFor(node);

        if (symbol) {
            return HoverInfo{
                symbol->name,
                symbolKindName(symbol->kind),
                symbol->definition_loc.file,
                symbol->definition_loc
            };
        }
    }

    for (const auto& child : node.children) {
        if (auto result = findHover(*child, analysis, position)) {
            return result;
        }
    }

    return std::nullopt;
}

} // namespace

std::optional<HoverInfo> hoverAt(
    const Analysis& analysis,
    const Location& position
) {
    return findHover(analysis.tree(), analysis, position);
}