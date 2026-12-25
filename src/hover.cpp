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

std::string signatureOf(const semantics::Symbol& symbol) {
    const auto& type = symbol.type.resolved;
    if (!type || type->kind != semantics::TypeKind::Function) {
        return "";
    }

    std::string result = symbol.name + "(";
    for (std::size_t i = 0; i < type->parameters.size(); ++i) {
        if (i > 0) result += ", ";
        result += semantics::typeName(type->parameters[i]);
    }
    return result + ") -> " + semantics::typeName(type->result);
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
                symbol->definition_loc,
                semantics::typeName(symbol->type.resolved),
                signatureOf(*symbol)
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