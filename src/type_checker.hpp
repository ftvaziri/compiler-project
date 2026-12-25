#pragma once

#include "resolver.hpp"
#include <unordered_map>

namespace semantics {

class TypeChecker {
public:
    TypeChecker(Node& root, Resolver& resolver);
    void check();
    const std::vector<Diagnostic>& diagnostics() const { return diagnostics_; }
    TypePtr typeOf(const Node& node) const;
    TypePtr typeOf(SymbolId id) const;

private:
    Node& root_;
    Resolver& resolver_;
    std::unordered_map<SymbolId, TypePtr> symbol_types_;
    std::unordered_map<const Node*, TypePtr> node_types_;
    std::unordered_map<const Node*, TypePtr> declaration_types_;
    std::vector<Diagnostic> diagnostics_;
    TypePtr current_return_type_;

    TypePtr fromTypeNode(const Node* node, bool parameter = false);
    TypePtr expression(const Node& node);
    TypePtr initializer(const Node& node, const TypePtr& expected);
    void statement(const Node& node);
    void declaration(const Node& node);
    void function(const Node& node);
    bool guaranteesReturn(const Node& node) const;
    void report(const Node& node, Severity severity, const std::string& message);
    TypePtr remember(const Node& node, TypePtr type);
    bool require(const Node& node, const TypePtr& actual, const TypePtr& expected,
                 const std::string& context);
    bool lvalue(const Node& node) const;
    std::optional<long long> constantInteger(const Node& node) const;
};

} 
