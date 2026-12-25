#include "resolver.hpp"
#include <algorithm>
#include <iterator>
#include <stdexcept>

namespace semantics {
namespace {
const Node* child(const Node& n, std::size_t i) {
    return i < n.children.size() ? n.children[i].get() : nullptr;
}
bool array(const Symbol& s) { return s.type.syntax && s.type.syntax->token.lexeme == "array"; }
Signature signature(const Node& n) {
    Signature result;
    const Node* type = child(n, 0);
    if (!type || type->kind != "Type") return result;
    result.result.syntax = child(*type, 0);
    for (std::size_t i = 1; i < type->children.size(); ++i) {
        const Node* param = child(*type, i);
        const Node* syntax = param && param->kind == "ParamDecl" ? child(*param, 0) : nullptr;
        result.parameters.push_back({syntax, {}});
    }
    return result;
}
bool contains(const SourceRange& r, const Location& p, bool eof) {
    return r.begin.file == p.file && r.end.file == p.file &&
        r.begin.offset <= p.offset && (p.offset < r.end.offset || ((eof || r.open_at_eof) && p.offset == r.end.offset));
}
}

ScopeId Resolver::makeScope(const Node& owner, std::optional<ScopeId> parent) {
    ScopeId id = scopes_.size();

    SourceRange range{owner.location, owner.end};
    if (ranges_) {
        if (auto supplied = ranges_(owner)) range = *supplied;
    }

    if (range.begin.file.empty() ||
        range.begin.file != range.end.file ||
        range.begin.offset > range.end.offset) {
        position_queries_complete_ = false;
    }

    scopes_.push_back({id, parent, {}, {}, range, &owner});

    if (parent) {
        scopes_[*parent].children.push_back(id);
    }

    node_scopes_[&owner] = id;
    return id;
}

void Resolver::message(const Node& node, Severity severity, const std::string& text) {
    Diagnostic d{node.token.location, "semantic", text};
    d.severity = severity;
    d.has_location = !node.token.location.file.empty() && node.token.location.line > 0 && node.token.location.column > 0;
    // Empty filename denotes unavailable source metadata, not a fabricated span.
    if (d.has_location) d.length = node.token.lexeme.size();
    diagnostics_.push_back(std::move(d));
}

std::optional<SymbolId> Resolver::lookup(ScopeId scope, const std::string& name, const Location& at) const {
    for (;;) {
        const auto& current = scopes_.at(scope);
        auto found = current.names.find(name);
        if (found != current.names.end()) {
            const auto& s = symbols_[found->second];
            if (s.definition_loc.file == at.file && s.visible_from <= at.offset) return s.id;
        }
        if (!current.parent) return std::nullopt;
        scope = *current.parent;
    }
}

std::optional<SymbolId> Resolver::declare(const Node& node, ScopeId scope, SymbolKind kind) {
    node_scopes_[&node] = scope;
    auto& names = scopes_[scope].names;
    auto previous = names.find(node.token.lexeme);
    if (previous != names.end()) {
        Symbol& s = symbols_[previous->second];
        if (kind == SymbolKind::Function && s.kind == SymbolKind::Function) {
            bool body = child(node, 1) != nullptr;
            bool already_defined = std::any_of(s.signatures.begin(), s.signatures.end(),
                [](const FunctionDeclaration& d) { return d.has_body; });
            if (!(body && already_defined)) {
                s.declarations.push_back(&node);
                s.signatures.push_back({&node, signature(node), body});
                bindings_[&node] = s.id;
                return s.id; 
            }
        }
        message(node, Severity::Error, "Illegal duplicate declaration: " + node.token.lexeme);
        return std::nullopt;
    }
    if (scopes_[scope].parent && lookup(*scopes_[scope].parent, node.token.lexeme, node.token.location))
        message(node, Severity::Warning, "Shadowing: " + node.token.lexeme + " hides an outer declaration");
    SymbolId id = symbols_.size();
    Symbol s{id, node.token.lexeme, kind, {child(node, 0), {}}, scope,
             node.token.location, node.token.location.offset + node.token.lexeme.size(),
             {&node}, {}, {}, false, false};
    if (kind == SymbolKind::Function) s.signatures.push_back({&node, signature(node), child(node, 1) != nullptr});
    symbols_.push_back(std::move(s));
    names.emplace(node.token.lexeme, id);
    bindings_[&node] = id;
    return id;
}

Resolver::Resolver(const Node& root, RangeProvider ranges) : ranges_(std::move(ranges)) {
    makeScope(root, std::nullopt);

    for (const auto& n : root.children) if (n && (n->kind == "VarDecl" || n->kind == "FuncDecl"))
        declare(*n, 0, n->kind == "FuncDecl" ? SymbolKind::Function : SymbolKind::Variable);
    Flow globals;
    for (auto& s : symbols_) if (s.kind == SymbolKind::Variable) {
        globals.initialized.insert(s.id);
        s.is_initialized = true;
    }

    for (const auto& n : root.children) {
        if (!n) continue;
        if (n->kind == "VarDecl") variable(*n, 0, globals, true);
        else if (n->kind == "FuncDecl") function(*n, 0, globals);
        else statement(*n, 0, globals);
    }

    for (const auto& s : symbols_) if (s.kind == SymbolKind::Variable && !s.is_used &&
        !uncertain_reads_.count(s.id))
        message(*s.declarations.front(), Severity::Info, "Unused variable: " + s.name);
}

void Resolver::typeExpressions(const Node& n, ScopeId scope, Flow& flow) {
    node_scopes_[&n] = scope;
    if (n.kind == "Error") {
        incomplete_scopes_.insert(scope);
    } else if (n.kind == "Type" && n.token.lexeme == "function") {
        Flow signatureFlow = flow;
        parameters(n, makeScope(n, scope), signatureFlow);
    } else if (n.kind == "Type" && n.token.lexeme == "array") {
        if (auto size = child(n, 0)) {
            // Array bounds must be constant. Resolve references for diagnostics
            // and hover, but an invalid assignment here never runs.
            Flow boundFlow = flow;
            expression(*size, scope, boundFlow);
        }
        if (auto element = child(n, 1)) typeExpressions(*element, scope, flow);
    }
}

void Resolver::variable(const Node& n, ScopeId scope, Flow& flow, bool collected) {
    std::optional<SymbolId> id;
    if (collected) {
        auto found = bindings_.find(&n);
        if (found != bindings_.end()) id = found->second;
    } else id = declare(n, scope, SymbolKind::Variable);
    if (auto t = child(n, 0)) typeExpressions(*t, scope, flow);
    bool valid = true;
    if (auto init = child(n, 1)) valid = expression(*init, scope, flow);
    if (id && flow.reachable && ((child(n, 1) && valid) || array(symbols_[*id]) || collected)) {
        flow.initialized.insert(*id);
        symbols_[*id].is_initialized = true;
    }
}

void Resolver::function(const Node& n, ScopeId enclosing, const Flow& globals) {
    node_scopes_[&n] = enclosing;
    const Node* type = child(n, 0);
    const Node* body = child(n, 1);
    if (!type && !body) {
        incomplete_scopes_.insert(enclosing);
        return;
    }
    ScopeId scope = makeScope(body ? n : *type, enclosing);
    node_scopes_[&n] = enclosing;
    Flow flow = globals;
    if (type && type->kind == "Type") {
        parameters(*type, scope, flow);
    } else {
        if (type) node_scopes_[type] = scope;
        incomplete_scopes_.insert(scope);
    }
    if (body) statement(*body, scope, flow, true);
}

void Resolver::parameters(const Node& type, ScopeId scope, Flow& flow) {
    node_scopes_[&type] = scope;
    if (auto result = child(type, 0)) typeExpressions(*result, scope, flow);
    for (std::size_t i = 1; i < type.children.size(); ++i) {
        auto param = child(type, i);
        if (!param || param->kind != "ParamDecl") {
            if (param) node_scopes_[param] = scope;
            incomplete_scopes_.insert(scope);
            continue;
        }
        auto id = declare(*param, scope, SymbolKind::Parameter);
        if (id) { flow.initialized.insert(*id); symbols_[*id].is_initialized = true; }
        if (auto t = child(*param, 0)) typeExpressions(*t, scope, flow);
    }
}

bool Resolver::expression(const Node& n, ScopeId scope, Flow& flow, Access access) {
    node_scopes_[&n] = scope;
    if (n.kind == "Error") {
        // Lost syntax can only refer to names already in scope at this point.
        // Local declarations are inserted in traversal order. An Error node
        // may carry a recovery token that predates the missing statement.
        std::set<std::string> seen;
        for (auto current = std::optional<ScopeId>(scope); current; current = scopes_[*current].parent) {
            for (const auto& [name, id] : scopes_[*current].names) {
                if (*current == 0 && symbols_[id].visible_from > n.token.location.offset) continue;
                if (!seen.insert(name).second) continue;
                uncertain_reads_.insert(id);
                if (flow.reachable && !flow.initialized.count(id)) flow.uncertain.insert(id);
            }
        }
        incomplete_scopes_.insert(scope);
        return false;
    }
    if (n.kind == "Identifier") {
        auto id = lookup(scope, n.token.lexeme, n.token.location);
        if (!id) { message(n, Severity::Error, "Undefined symbol: " + n.token.lexeme); return false; }
        bindings_[&n] = *id;
        Symbol& s = symbols_[*id];
        s.references.push_back({&n, n.token.location, n.token.lexeme.size(), access});
        if (access != Access::Write) {
            s.is_used = true;
            if (s.kind != SymbolKind::Function && flow.reachable && !flow.uncertain.count(*id) && !flow.initialized.count(*id))
                message(n, Severity::Warning, "Use before initialization: " + s.name + " may be read before assignment");
        }
        return true;
    }
    if (n.kind == "BinaryExpr" && n.token.lexeme == "=") {
        auto left = child(n, 0); auto right = child(n, 1);
        bool ok = right && expression(*right, scope, flow); 
        bool bound = left && target(*left, scope, flow, Access::Write);
        if (ok && bound && flow.reachable) initializeTarget(*left, flow);
        return ok && bound;
    }
    if (n.kind == "PostfixExpr") {
        auto operand = child(n, 0);
        bool ok = operand && target(*operand, scope, flow, Access::ReadWrite);

        return ok;
    }
    if (n.kind == "BinaryExpr" && (n.token.lexeme == "&&" || n.token.lexeme == "||")) {
        Flow yes = flow, no = flow;
        bool valid = condition(n, scope, yes, no);
        flow = merge(yes, no);
        return valid;
    }
    bool ok = true;
    for (const auto& c : n.children) if (c) {
        bool valid = expression(*c, scope, flow);
        ok = valid && ok;
    }
    return ok;
}

// Keep true and false exits separate until the enclosing statement joins them.
// Still visit unreachable operands to bind names and record their references.
bool Resolver::condition(const Node& n, ScopeId scope, Flow& yes, Flow& no) {
    node_scopes_[&n] = scope;
    const auto* left = child(n, 0);
    if (left && n.kind == "GroupExpr") return condition(*left, scope, yes, no);
    if (left && n.kind == "UnaryExpr" && n.token.lexeme == "!")
        return condition(*left, scope, no, yes);
    // A comparison with a boolean literal either preserves or swaps
    // the two exits. Joining them here would lose short-circuit writes.
    if (n.kind == "BinaryExpr" && (n.token.lexeme == "==" || n.token.lexeme == "!=")
        && left && child(n, 1)) {
        for (std::size_t i : {0u, 1u}) {
            const Node* literal = child(n, i);
            while (literal && literal->kind == "GroupExpr") literal = child(*literal, 0);
            if (!literal || literal->kind != "Literal") continue;
            const auto& value = literal->token.lexeme;
            if (value != "true" && value != "false") continue;
            expression(*child(n, i), scope, yes);
            const auto& other = *child(n, 1 - i);
            const bool preserve = (value == "true") == (n.token.lexeme == "==");
            return preserve ? condition(other, scope, yes, no)
                            : condition(other, scope, no, yes);
        }
    }
    // An assignment has its RHS truth value. Visit the target just
    // once, but carry the write into each reachable exit.
    if (n.kind == "BinaryExpr" && n.token.lexeme == "=" && left && child(n, 1)) {
        const Node* name = left;
        while (name && name->kind == "GroupExpr") name = child(*name, 0);
        if (name && name->kind == "IndexExpr") {
            bool valid = condition(*child(n, 1), scope, yes, no);
            // The index runs after either RHS outcome. Carry its definite
            // writes to both exits without losing facts specific to one exit.
            Flow index = merge(yes, no);
            bool bound = target(*left, scope, index, Access::Write);
            for (Flow* exit : {&yes, &no}) {
                if (!exit->reachable) continue;
                exit->initialized.insert(index.initialized.begin(), index.initialized.end());
                for (auto id : index.uncertain)
                    if (!exit->initialized.count(id)) exit->uncertain.insert(id);
                for (auto id : index.initialized) exit->uncertain.erase(id);
            }
            return valid && bound;
        }
        if (name && name->kind == "Identifier") {
            bool valid = condition(*child(n, 1), scope, yes, no);
            bool bound = target(*left, scope, yes, Access::Write);
            if (valid && bound) {
                if (yes.reachable) initializeTarget(*name, yes);
                if (no.reachable) initializeTarget(*name, no);
            }
            return valid && bound;
        }
    }
    if (n.kind == "BinaryExpr" && (n.token.lexeme == "&&" || n.token.lexeme == "||")) {
        const auto* right = child(n, 1);
        bool valid = left && condition(*left, scope, yes, no);
        if (!right) return false;
        if (n.token.lexeme == "&&") {
            Flow rhsFalse = yes;
            bool rhs = condition(*right, scope, yes, rhsFalse);
            no = merge(no, rhsFalse);
            return valid && rhs;
        }
        Flow rhsTrue = no;
        bool rhs = condition(*right, scope, rhsTrue, no);
        yes = merge(yes, rhsTrue);
        return valid && rhs;
    }
    bool valid = expression(n, scope, yes);
    no = yes;
    if (n.kind == "Literal" && n.token.lexeme == "true") no.reachable = false;
    if (n.kind == "Literal" && n.token.lexeme == "false") yes.reachable = false;
    return valid;
}

bool Resolver::target(const Node& n, ScopeId scope, Flow& flow, Access access) {
    node_scopes_[&n] = scope;
    if (n.kind == "GroupExpr") {
        auto c = child(n, 0); return c && target(*c, scope, flow, access);
    }
    if (n.kind == "IndexExpr") {
        auto base = child(n, 0); auto index = child(n, 1);
        bool a = base && target(*base, scope, flow, access);
        bool b = index && expression(*index, scope, flow);
        return a && b;
    }

    return expression(n, scope, flow, n.kind == "Identifier" ? access : Access::Read);
}

void Resolver::initializeTarget(const Node& n, Flow& flow) {
    if (n.kind == "GroupExpr") { if (auto c = child(n, 0)) initializeTarget(*c, flow); return; }

    if (n.kind != "Identifier") return;
    auto found = bindings_.find(&n);
    if (found == bindings_.end() || symbols_[found->second].kind == SymbolKind::Function) return;
    flow.uncertain.erase(found->second);
    flow.initialized.insert(found->second);
    symbols_[found->second].is_initialized = true;
}

Resolver::Flow Resolver::merge(const Flow& a, const Flow& b) {
    if (a.reachable != b.reachable) return a.reachable ? a : b;
    // Even when neither branch continues, keep the summary symmetric.
    Flow result;
    result.reachable = a.reachable;
    // A known uninitialized path is sufficient for a warning even if the
    // other path lost syntax. Only suppress a read when all paths are
    // either initialized or uncertain and at least one is uncertain.
    for (auto id : a.uncertain)
        if (b.initialized.count(id) || b.uncertain.count(id)) result.uncertain.insert(id);
    for (auto id : b.uncertain)
        if (a.initialized.count(id)) result.uncertain.insert(id);
    std::set_intersection(a.initialized.begin(), a.initialized.end(), b.initialized.begin(), b.initialized.end(),
                          std::inserter(result.initialized, result.initialized.end()));
    return result;
}

void Resolver::controlledStatement(const Node& n, ScopeId scope, Flow& flow) {
    // The grammar accepts a declaration as the entire body without braces.
    // Its lifetime is that single statement, just as in a one-item block.
    if (n.kind == "VarDecl" || n.kind == "FuncDecl") scope = makeScope(n, scope);
    statement(n, scope, flow);
}

void Resolver::statement(const Node& n, ScopeId scope, Flow& flow, bool reuse_block) {
    node_scopes_[&n] = scope;
    if (n.kind == "BlockStmt") {
        ScopeId block = reuse_block ? scope : makeScope(n, scope);
        node_scopes_[&n] = block;
        for (const auto& c : n.children) if (c) statement(*c, block, flow);
        for (const auto& entry : scopes_[block].names)
            symbols_[entry.second].is_initialized = flow.initialized.count(entry.second) != 0;
        return;
    }
    if (n.kind == "VarDecl") { variable(n, scope, flow); return; }
    if (n.kind == "FuncDecl") {
        declare(n, scope, SymbolKind::Function);
        function(n, scope, flow);
        return;
    }
    if (n.kind == "IfStmt") {
        Flow yes = flow, no = flow;
        if (auto cond = child(n, 0)) condition(*cond, scope, yes, no);
        if (auto body = child(n, 1)) controlledStatement(*body, scope, yes);
        if (auto body = child(n, 2)) controlledStatement(*body, scope, no);
        flow = merge(yes, no);
        return;
    }
    if (n.kind == "ForStmt") {
        if (auto init = child(n, 0)) expression(*init, scope, flow);
        Flow iteration = flow;
        if (auto cond = child(n, 1)) {
            if (cond->kind == "Omitted") {
                node_scopes_[cond] = scope;
                flow.reachable = false; // no break statement in this grammar
            } else condition(*cond, scope, iteration, flow);
        }
        if (auto body = child(n, 3)) controlledStatement(*body, scope, iteration);
        if (auto update = child(n, 2)) expression(*update, scope, iteration);
        // The condition's false exit may skip the entire body, including errors.
        return;
    }
    expression(n, scope, flow);
    if (n.kind == "ReturnStmt") flow.reachable = false;
}

void Resolver::setSymbolType(SymbolId id, TypePtr type) {
    symbols_.at(id).type.resolved = std::move(type);
}

void Resolver::setFunctionSignatureTypes(SymbolId id, std::size_t declarationIndex,
                                         TypePtr result, std::vector<TypePtr> parameters) {
    auto& declarations = symbols_.at(id).signatures;
    auto& signature = declarations.at(declarationIndex).signature;
    signature.result.resolved = std::move(result);
    if (signature.parameters.size() != parameters.size())
        throw std::logic_error("function signature parameter count changed during type resolution");
    for (std::size_t i = 0; i < parameters.size(); ++i)
        signature.parameters[i].resolved = std::move(parameters[i]);
}

const Symbol* Resolver::symbolFor(const Node& n) const {
    auto found = bindings_.find(&n);
    return found == bindings_.end() ? nullptr : &symbols_[found->second];
}
std::optional<ScopeId> Resolver::scopeFor(const Node& n) const {
    auto found = node_scopes_.find(&n);
    return found == node_scopes_.end() ? std::nullopt : std::optional<ScopeId>(found->second);
}
std::optional<ScopeId> Resolver::scopeAt(const Location& at) const {
    if (!position_queries_complete_) return std::nullopt;
    std::optional<ScopeId> result;
    for (const auto& s : scopes_) if (s.range && contains(*s.range, at, s.id == 0)) {

        result = s.id;
    }
    return result;
}
std::vector<SymbolId> Resolver::visibleSymbols(const Location& at) const {
    auto scope = scopeAt(at);
    return scope ? visibleSymbols(*scope, at) : std::vector<SymbolId>{};
}
std::vector<SymbolId> Resolver::visibleSymbols(ScopeId scope, const Location& at) const {
    std::map<std::string, SymbolId> visible;
    if (scope >= scopes_.size()) return {};
    const auto& range = scopes_[scope].range;
    if (position_queries_complete_ && range && !contains(*range, at, scope == 0)) return {};
    for (;;) {
        for (const auto& entry : scopes_[scope].names) {
            const auto& s = symbols_[entry.second];
            if (s.definition_loc.file == at.file && s.visible_from <= at.offset) visible.emplace(entry);
        }
        if (!scopes_[scope].parent) break;
        scope = *scopes_[scope].parent;
    }
    std::vector<SymbolId> result;
    for (const auto& entry : visible) result.push_back(entry.second);
    return result;
}

std::optional<Location> positionInSource(const std::string& source, const std::string& file,
                                         std::size_t line, std::size_t column) {
    if (file.empty() || line == 0 || column == 0) return std::nullopt;
    Location at{file, 0, 1, 1};
    for (;;) {
        if (at.line == line && at.column == column) return at;
        if (at.offset == source.size()) return std::nullopt;
        char c = source[at.offset++];
        if (c == '\r' || c == '\n') {
            if (c == '\r' && at.offset < source.size() && source[at.offset] == '\n') ++at.offset;
            ++at.line;
            at.column = 1;
        } else ++at.column;
    }
}

std::unordered_map<const Node*, SourceRange> rangesFromTokens(const Node& root, const std::vector<Token>& tokens) {
    std::unordered_map<const Node*, SourceRange> result;
    if (tokens.empty() || tokens.back().kind != TokenKind::End) return result;
    result[&root] = {tokens.front().location, tokens.back().location};
    std::map<std::size_t, SourceRange> blocks;
    std::vector<Location> open;
    std::vector<Location> parentheses;
    std::map<std::size_t, Location> closing;
    for (const auto& t : tokens) {
        if (t.kind != TokenKind::Delimiter) continue;
        if (t.lexeme == "(") parentheses.push_back(t.location);
        if (t.lexeme == ")" && !parentheses.empty()) {
            Location end = t.location;
            ++end.offset;
            ++end.column;
            closing.emplace(parentheses.back().offset, end);
            parentheses.pop_back();
        }
        if (t.lexeme == "{") open.push_back(t.location);
        else if (t.lexeme == "}" && !open.empty()) {
            Location end = t.location; ++end.offset; ++end.column;
            blocks.emplace(open.back().offset, SourceRange{open.back(), end});
            open.pop_back();
        }
    }
    // Only unmatched blocks include the cursor at the very end of the buffer.
    for (const auto& begin : open)
        blocks.emplace(begin.offset, SourceRange{begin, tokens.back().location, true});
    std::vector<const Node*> pending{&root};
    while (!pending.empty()) {
        auto n = pending.back(); pending.pop_back();
        if (n->kind == "BlockStmt") {
            auto found = blocks.find(n->location.offset);
            if (found != blocks.end()) result[n] = found->second;
        }
        if (n->kind == "FuncDecl" && child(*n, 1)) {
            auto body = child(*n, 1);
            auto found = blocks.find(body->location.offset);
            if (found != blocks.end()) result[n] = {n->location, found->second.end, found->second.open_at_eof};
        }
        // A callback signature ends at its own ')', even inside another type.
        if (n->kind == "Type" && n->token.lexeme == "function") {
            auto pair = closing.lower_bound(n->location.offset);
            if (pair != closing.end() && pair->second.offset >= n->end.offset)
                result[n] = {n->location, pair->second};
        }
        for (const auto& c : n->children) if (c) pending.push_back(c.get());
    }
    return result;
}
} 
