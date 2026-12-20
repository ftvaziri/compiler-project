
#pragma once

#include "lexer.hpp"
#include "parser.hpp"
#include "resolver.hpp"

#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

class Analysis {
public:
    Analysis(std::string source, std::string file);

    const std::string& source() const { return source_; }
    const std::string& file() const { return file_; }

    const std::vector<Token>& tokens() const {
        return tokens_;
    }

    const Node& tree() const {
        return *tree_;
    }

    const std::vector<Diagnostic>& diagnostics() const {
        return diagnostics_;
    }

    const semantics::Resolver& resolver() const {
        return *resolver_;
    }

    const std::unordered_map<const Node*, semantics::SourceRange>& ranges() const {
        return ranges_;
    }

private:
    // Declaration order matters:
    // Resolver must be destroyed before the AST.
    std::string source_;
    std::string file_;

    std::vector<Token> tokens_;
    NodePtr tree_;

    std::unordered_map<const Node*, semantics::SourceRange> ranges_;

    std::unique_ptr<semantics::Resolver> resolver_;

    std::vector<Diagnostic> diagnostics_;
};
