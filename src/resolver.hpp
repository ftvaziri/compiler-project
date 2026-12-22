#pragma once

#include "ast.hpp"
#include "diagnostic.hpp"
#include "type.hpp"
#include <deque>
#include <functional>
#include <map>
#include <set>
#include <unordered_map>

namespace semantics {
struct TypeRef {
    const Node* syntax = nullptr;
    std::shared_ptr<const Type> resolved;
};
using SymbolId = std::size_t;
using ScopeId = std::size_t;
enum class SymbolKind { Variable, Function, Parameter };
enum class Access { Read, Write, ReadWrite };
struct SourceRange {
    Location begin;
    Location end;
    bool open_at_eof = false; // unmatched brace in an incomplete buffer
};
using RangeProvider = std::function<std::optional<SourceRange>(const Node&)>;
struct Reference {
    const Node* node;
    Location location;
    std::size_t length;
    Access access;
};
struct Signature {
    TypeRef result;
    std::vector<TypeRef> parameters;
};
struct FunctionDeclaration {
    const Node* node;
    Signature signature;
    bool has_body;
};
struct Symbol {
    SymbolId id;
    std::string name;
    SymbolKind kind;
    TypeRef type;
    ScopeId scope;
    Location definition_loc;
    std::size_t visible_from;
    std::vector<const Node*> declarations;
    std::vector<Reference> references;
    std::vector<FunctionDeclaration> signatures;
    bool is_initialized = false; // summary only; never the data-flow state
    bool is_used = false;
};
struct Scope {
    ScopeId id;
    std::optional<ScopeId> parent;
    std::vector<ScopeId> children;
    std::map<std::string, SymbolId> names;
    std::optional<SourceRange> range;
    const Node* owner;
};

// Owns symbols/scopes, borrows immutable AST nodes. AST must outlive this object.
// IDs and references remain stable when deque storage grows. Re-analysis creates
// a new Resolver; it never mutates an existing result under an IDE consumer.
class Resolver {
public:
    explicit Resolver(const Node& root, RangeProvider ranges = {});
    const std::deque<Symbol>& symbols() const { return symbols_; }
    const std::deque<Scope>& scopes() const { return scopes_; }
    const std::vector<Diagnostic>& diagnostics() const { return diagnostics_; }
    bool positionQueriesAvailable() const { return position_queries_complete_; }
    bool hasIncompleteScopes() const { return !incomplete_scopes_.empty(); }
    const Symbol* symbolFor(const Node& node) const;
    std::optional<ScopeId> scopeFor(const Node& node) const;
    std::optional<ScopeId> scopeAt(const Location& position) const;
    std::vector<SymbolId> visibleSymbols(const Location& position) const;
    std::vector<SymbolId> visibleSymbols(ScopeId scope, const Location& position) const;
    const Symbol& symbol(SymbolId id) const { return symbols_.at(id); }
    // TypeChecker fills the shared semantic type slots after name resolution.
    void setSymbolType(SymbolId id, TypePtr type);
    void setFunctionSignatureTypes(SymbolId id, std::size_t declarationIndex,
                                   TypePtr result, std::vector<TypePtr> parameters);
private:
    struct Flow {
        std::set<SymbolId> initialized;
        bool reachable = true;
        // No known uninitialized path, but missing syntax may hide writes.
        std::set<SymbolId> uncertain;
    };
    std::deque<Symbol> symbols_;
    std::deque<Scope> scopes_;
    std::vector<Diagnostic> diagnostics_;
    std::unordered_map<const Node*, SymbolId> bindings_;
    std::unordered_map<const Node*, ScopeId> node_scopes_;
    std::set<ScopeId> incomplete_scopes_;
    std::set<SymbolId> uncertain_reads_;
    RangeProvider ranges_;
    bool position_queries_complete_ = true;
    ScopeId makeScope(const Node& owner, std::optional<ScopeId> parent);
    std::optional<SymbolId> lookup(ScopeId scope, const std::string& name, const Location& at) const;
    std::optional<SymbolId> declare(const Node& node, ScopeId scope, SymbolKind kind);
    void message(const Node& node, Severity severity, const std::string& text);
    void parameters(const Node& type, ScopeId scope, Flow& flow);
    void function(const Node& node, ScopeId enclosing, const Flow& globals);
    void controlledStatement(const Node& node, ScopeId scope, Flow& flow);
    void statement(const Node& node, ScopeId scope, Flow& flow, bool reuse_block = false);
    bool condition(const Node& node, ScopeId scope, Flow& yes, Flow& no);
    bool expression(const Node& node, ScopeId scope, Flow& flow, Access access = Access::Read);
    bool target(const Node& node, ScopeId scope, Flow& flow, Access access);
    void initializeTarget(const Node& node, Flow& flow);
    void variable(const Node& node, ScopeId scope, Flow& flow, bool collected = false);
    void typeExpressions(const Node& node, ScopeId scope, Flow& flow);
    static Flow merge(const Flow& left, const Flow& right);
};

// Convert one-based byte columns to a real source offset; invalid positions fail.
std::optional<Location> positionInSource(const std::string& source, const std::string& file,
                                         std::size_t line, std::size_t column);

// Optional phase-one adapter, not a parser repair: only block braces
// belonging to surviving AST nodes are indexed. Missing ranges stay unknown.
std::unordered_map<const Node*, SourceRange> rangesFromTokens(
    const Node& root, const std::vector<Token>& tokens);
} // namespace semantics
