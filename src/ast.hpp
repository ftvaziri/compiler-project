#pragma once

#include "token.hpp"
#include <memory>
#include <optional>
#include <ostream>
#include <vector>

// Children keep their grammar order; each node owns its children.
struct Node {
    std::string kind;
    Token token;
    Location location;
    Location end;
    std::optional<std::string> inferredType;
    std::size_t height = 1;
    std::vector<std::unique_ptr<Node>> children;

    Node(std::string kind, const Token& token)
        : kind(std::move(kind)), token(token), location(token.location), end(token.location) {
            end.offset += token.lexeme.size();
            end.column += token.lexeme.size();
        }
};

using NodePtr = std::unique_ptr<Node>;

void printAst(const Node& root, std::ostream& out);
