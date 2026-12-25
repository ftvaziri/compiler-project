#include "resolver.hpp"
#include "lexer.hpp"
#include "parser.hpp"
#include "hover.hpp"
#include "completion.hpp"
#include <algorithm>
#include <iostream>
#include <stdexcept>

using namespace semantics;
namespace {
int checks = 0;
void check(bool value, const std::string& label) {
    ++checks;
    if (!value) throw std::runtime_error(label);
}
struct Fixture {
    std::string source;
    std::vector<Token> tokens;
    NodePtr tree;
    std::vector<Diagnostic> parse_errors;
    std::unordered_map<const Node*, SourceRange> ranges;
    std::unique_ptr<Resolver> result;
    explicit Fixture(std::string text, bool invalid = false) : source(std::move(text)) {
        Lexer lexer(source, "test.bminor"); tokens = lexer.scan();
        Parser parser(tokens); tree = parser.parse(); parse_errors = parser.errors();
        if (!invalid) check(lexer.errors().empty() && parse_errors.empty(), "fixture parses");
        analyze();
    }
    void analyze() {
        ranges = rangesFromTokens(*tree, tokens);
        result = std::make_unique<Resolver>(*tree, [this](const Node& n) -> std::optional<SourceRange> {
            auto it = ranges.find(&n); return it == ranges.end() ? std::nullopt : std::optional<SourceRange>(it->second);
        });
    }
    std::vector<const Symbol*> named(const std::string& name) const {
        std::vector<const Symbol*> found;
        for (const auto& s : result->symbols()) if (s.name == name) found.push_back(&s);
        return found;
    }
    int messages(const std::string& prefix) const {
        int count = 0;
        for (const auto& d : result->diagnostics()) if (d.message.find(prefix) == 0) ++count;
        return count;
    }
    Location at(const std::string& marker, std::size_t extra = 0) const {
        auto offset = source.find(marker); check(offset != std::string::npos, "marker exists");
        offset += extra;
        Location loc{"test.bminor", offset, 1, 1};
        for (std::size_t i = 0; i < offset; ++i) {
            if (source[i] == '\n') { ++loc.line; loc.column = 1; } else ++loc.column;
        }
        return loc;
    }
    std::vector<std::string> visible(const Location& loc) const {
        std::vector<std::string> names;
        for (auto id : result->visibleSymbols(loc)) names.push_back(result->symbol(id).name);
        return names;
    }
};
std::string body(const std::string& text) { return "main: function integer(p: boolean) = { " + text + " }"; }
void scopesAndBindings() {
    Fixture f("g: integer; main: function integer(p: integer) = { x: integer = p; { x: integer = 2; print x, g; } print x; return p; }");
    check(f.messages("Undefined") == 0, "globals and parameters resolve");
    check(f.messages("Shadowing") == 1, "one shadow warning");
    auto xs = f.named("x"); check(xs.size() == 2 && xs[0]->id != xs[1]->id, "stable distinct identity");
    check(xs[0]->references.size() == 1 && xs[1]->references.size() == 1, "shadow references separate");
    for (auto x : xs) for (const auto& ref : x->references) {
        check(f.result->symbolFor(*ref.node) == x, "reference binding returns correct symbol");
        check(ref.location.file == "test.bminor" && ref.length == 1, "reference location and length");
    }
    auto param = f.named("p").front();
    check(param->kind == SymbolKind::Parameter && param->is_initialized, "parameter initialized");
    check(f.result->scopeAt(param->definition_loc) == param->scope, "parameter header belongs to function scope");
    check(f.result->scopeFor(*param->references[0].node) == param->scope, "identifier node has scope");
    check(param->references.size() == 2 && param->scope == xs[0]->scope, "parameter and outer body share scope");
    check(f.result->scopes().at(xs[1]->scope).parent == xs[0]->scope, "nested scope parent");
    Fixture duplicate("main: function integer(p: integer) = { p: integer; return p; }");
    check(duplicate.messages("Illegal duplicate") == 1 && duplicate.messages("Shadowing") == 0, "parameter redeclaration is duplicate");
    Fixture outside(body("{ local: integer = 1; } print local, missing; return 0;"));
    check(outside.messages("Undefined") == 2, "out of scope and independent unresolved names");
    Fixture ordering("g: integer; main: function integer() = { print g; g: integer = 1; print g; print future; future: integer = 2; }");
    check(ordering.messages("Undefined") == 1, "local declaration order respected");
    check(ordering.named("g")[0]->references.size() == 1 && ordering.named("g")[1]->references.size() == 1, "before shadow uses outer");
}
void functionsAndOrder() {
    Fixture f("f: function integer(x: integer); main: function integer() = { return f(1); } f: function integer(x: integer) = { return f(x); }");
    auto fn = f.named("f");
    check(fn.size() == 1 && fn[0]->declarations.size() == 2, "prototype and definition share identity");
    check(fn[0]->references.size() == 2 && f.messages("Undefined") == 0, "prototype forward call and recursion");
    check(fn[0]->signatures.size() == 2 && fn[0]->signatures[0].signature.parameters.size() == 1, "all signatures retained");
    check(fn[0]->signatures[0].signature.result.syntax->token.lexeme == "integer", "return type syntax available");
    Fixture noPrototype("main: function integer() = { return later(); } later: function integer() = { return 1; }");
    check(noPrototype.messages("Undefined") == 1, "collection is not forward visibility");
    Fixture forwardGlobal("main: function integer() = { return g; } g: integer = 1;");
    check(forwardGlobal.messages("Undefined") == 1, "later global not visible");
    Fixture duplicates("f: function integer(); f: function boolean(); f: function integer() = { return 1; } f: function integer() = { return 2; }");
    check(duplicates.messages("Illegal duplicate") == 1, "second definition rejected, signatures delegated");
    check(duplicates.named("f")[0]->signatures.size() == 3, "mismatching prototype retained for checker");
    Fixture collision("x: integer; x: function integer();");
    check(collision.messages("Illegal duplicate") == 1, "variable/function collision");
}
void initialization() {
    Fixture write(body("x: integer; x = 1; return 0;"));
    auto x = write.named("x").front();
    check(!x->is_used && x->is_initialized, "write initializes without read");
    check(x->references.size() == 1 && x->references[0].access == Access::Write, "write reference recorded");
    check(write.messages("Unused variable") == 1, "write-only variable unused");
    Fixture read(body("x: integer; print x; x = 1; print x; return 0;"));
    check(read.messages("Use before") == 1 && read.messages("Unused") == 0, "only early read warns");
    Fixture self(body("x: integer = x; y: integer; y = y + 1; return 0;"));
    check(self.messages("Use before") == 2, "self initializer and RHS before LHS");
    auto y = self.named("y").front();
    check(y->references.size() == 2 && y->references[0].access == Access::Read && y->references[1].access == Access::Write, "RHS evaluated first");
    Fixture increment(body("x: integer; x++; return 0;"));
    check(increment.messages("Use before") == 1 && increment.named("x")[0]->references[0].access == Access::ReadWrite, "increment reads and writes");
    Fixture both(body("x: integer; if(p) x = 1; else x = 2; print x;"));
    check(both.messages("Use before") == 0 && both.named("x")[0]->is_initialized, "intersection both branches");
    Fixture one(body("x: integer; if(p) x = 1; print x;"));
    check(one.messages("Use before") == 1 && !one.named("x")[0]->is_initialized, "one branch not definite");
    Fixture returns(body("x: integer; if(p) return 0; else x = 1; print x;"));
    check(returns.messages("Use before") == 0, "returned path excluded from merge");
    Fixture unreachable(body("x: integer; return 0; print x;"));
    check(unreachable.messages("Use before") == 0, "no initialization warning on unreachable read");
    Fixture loop(body("x: integer; for(;p;) x = 1; print x;"));
    check(loop.messages("Use before") == 1, "zero-iteration loop");
    Fixture initLoop(body("x: integer; for(x = 1;p;) {} print x;"));
    check(initLoop.messages("Use before") == 0, "loop initializer always executes");
    Fixture shortCircuit(body("x: boolean; p && (x = true); print x;"));
    check(shortCircuit.messages("Use before") == 1, "short-circuit RHS not definite");
    Fixture arrays("g: integer; main: function integer() = { a: array [3] integer; i: integer; a[i] = g; print a[0]; return 0; }");
    check(arrays.messages("Use before") == 1, "zero-initialized array and global, uninitialized index");
    check(arrays.named("a")[0]->references.size() == 2, "array read and write references");
    Fixture args("f: function integer(v: integer); main: function integer() = { x: integer; return f(x); }");
    check(args.messages("Use before") == 1, "argument read");
    Fixture undefined(body("x: integer; x = missing; print x;"));
    check(undefined.messages("Undefined") == 1 && undefined.messages("Use before") == 1, "unresolved RHS does not initialize target");
}
void visibilityAndMetadata() {
    Fixture f("g: integer; f: function integer(p: integer) = { print g; x: integer = 0; { g: integer = 1; print g; } print x; return p; }");
    auto before = f.visible(f.at("print g"));
    check(before == std::vector<std::string>({"f", "g", "p"}), "visible names sorted and future local excluded");
    auto inside = f.at("print g; }");
    auto ids = f.result->visibleSymbols(inside);
    check(ids.size() == 4, "visible inner scope");
    auto gs = f.named("g");
    check(std::find(ids.begin(), ids.end(), gs[1]->id) != ids.end() && std::find(ids.begin(), ids.end(), gs[0]->id) == ids.end(), "shadow suppresses outer suggestion");
    auto after = f.result->visibleSymbols(f.at("print x"));
    check(std::find(after.begin(), after.end(), gs[0]->id) != after.end() && std::find(after.begin(), after.end(), gs[1]->id) == after.end(), "inner symbol disappears");
    Location other = inside; other.file = "other.bminor";
    check(!f.result->scopeAt(other), "file is part of position");
    check(f.result->scopeAt(f.tokens.back().location) == ScopeId(0), "EOF in global scope");
    Fixture diagnostic(body("print absent; x: integer; { x: integer; }"));
    for (const auto& d : diagnostic.result->diagnostics()) {
        check(d.location.file == "test.bminor" && d.length.has_value() && *d.length > 0, "real diagnostic span");
        if (d.message.find("Undefined") == 0) check(d.severity == Severity::Error, "undefined severity");
        if (d.message.find("Shadowing") == 0) check(d.severity == Severity::Warning, "shadow severity");
        if (d.message.find("Unused") == 0) check(d.severity == Severity::Info, "unused severity");
    }
    Resolver withoutRanges(*f.tree);
    check(withoutRanges.scopeAt(inside).has_value(),
      "AST ranges work without an external range provider");
    auto id = withoutRanges.symbolFor(*gs[1]->declarations[0]);
    check(id && !withoutRanges.visibleSymbols(id->scope, inside).empty(), "explicit scope API works without ranges");
}
void boundaryCases() {
    Fixture triple(body("x: integer = 1; { y: integer = x; { z: integer = y; print x, y, z; } print y; } return x;"));
    check(triple.messages("Undefined") == 0 && triple.result->scopes().size() == 4, "three lexical levels");
    Fixture returning(body("x: integer; if(p) return 1; else return 2; print x;"));
    check(returning.messages("Use before") == 0, "both branches return");
    Fixture update(body("x: integer; for(;p;x = 1) {} print x;"));
    check(update.messages("Use before") == 1, "loop update not guaranteed");
    Fixture condition(body("x: boolean; if(x = p) {} print x;"));
    check(condition.messages("Use before") == 0, "condition assignment executes before branches");
    Fixture self(body("x: integer = 1; { x: integer = x; }"));
    check(self.messages("Use before") == 1 && self.named("x")[1]->references.size() == 1, "self initializer binds inner variable");
    Fixture external("f: function integer(a: integer); main: function integer() = { f(1); print a; return 0; }");
    check(external.messages("Undefined") == 1, "prototype parameters do not leak");
    check(external.visible(external.at("f(1)")) == std::vector<std::string>({"f", "main"}), "prototype visibility at call");
    Fixture later("main: function integer() = { return 0; } later: function integer();");
    check(later.visible(later.at("return")) == std::vector<std::string>({"main"}), "later prototype not proposed");
    Fixture writes(body("a: array [2] integer; a[0] = 1; return 0;"));
    check(!writes.named("a")[0]->is_used, "array write is not a read");
    Fixture sideEffects(body("x: integer; { x = 1; } print x;"));
    check(sideEffects.messages("Use before") == 0, "inner block writes outer state");
    Fixture unchanged(body("x: integer = 1; if(p) print x; print x;"));
    check(unchanged.messages("Use before") == 0, "existing initialization survives merge");
    auto crlf = positionInSource("a\r\nb\rc\n", "f", 2, 1);
    check(crlf && crlf->offset == 3, "CRLF position conversion");
    auto last = positionInSource("a\r\nb\rc\n", "f", 4, 1);
    check(last && last->offset == 7, "CR and LF position conversion and EOF");
    check(!positionInSource("abc", "f", 2, 1) && !positionInSource("abc", "f", 1, 5), "invalid coordinates rejected");
    check(!positionInSource("abc", "f", 0, 1), "zero line rejected");
    Fixture unknown(body("print absent;"));
    auto& identifier = *unknown.tree->children[0]->children[1]->children[0]->children[0];
    identifier.token.location.file.clear();
    unknown.analyze();
    const auto& d = unknown.result->diagnostics().front();
    check(!d.has_location && !d.length, "unknown source metadata explicitly absent");
    check(unknown.result->symbolFor(identifier) == nullptr, "unresolved identifier has no false binding");
}
void editorBindings() {
    const std::string source = "x: integer; f: function void() = { { x: integer = 1; print x; } print x; }";
    Analysis analysis(source, "editor.bminor");
    auto hover = [&](std::size_t offset) {
        return hoverAt(analysis, Location{"editor.bminor", offset, 1, offset + 1});
    };
    auto inner = hover(source.find("print x") + 6);
    auto outer = hover(source.rfind("print x") + 6);
    check(inner && outer && inner->location.offset == source.rfind("x:") &&
          outer->location.offset == 0, "hover uses the binding on each side of a block boundary");

    const std::string partial = "f: function void() = { { resultHidden: integer; } result: integer; res";
    Analysis incomplete(partial, "incomplete.bminor");
    const auto items = completeAt(incomplete, incomplete.tokens().back().location);
    check(items.size() == 1 && items.front().label == "result",
          "completion at incomplete EOF excludes the sibling block");
}
void controlledDeclarations() {
    Fixture branches(body("if(p) x: integer = 1; else x: integer = 2; print x;"));
    check(branches.messages("Illegal duplicate") == 0 && branches.messages("Undefined symbol: x") == 1,
          "declarations in separate arms cannot leak into their sibling or successor");
    auto names = branches.named("x");
    check(names.size() == 2 && names[0]->scope != names[1]->scope, "separate arm bindings");
    auto after = branches.at("print x");
    check(branches.visible(after) == std::vector<std::string>({"main", "p"}),
          "no suggestions from completed arms");
    check(branches.result->visibleSymbols(names[0]->scope, after).empty(),
          "explicit query rejects an expired scope");
    Fixture outer(body("x: integer = 1; if(p) x: integer = x; else print x; return x;"));
    auto xs = outer.named("x");
    check(xs.size() == 2 && xs[0]->references.size() == 2 && xs[1]->references.size() == 1 &&
          outer.messages("Shadowing") == 1 && outer.messages("Use before") == 1,
          "self initializer and outer reads use distinct bindings");
    Fixture loop(body("for(;p;) local: integer; print local;"));
    check(loop.messages("Undefined symbol: local") == 1, "loop declaration expires");
    Fixture proto(body("if(p) helper: function void(); helper();"));
    check(proto.messages("Undefined symbol: helper") == 1, "conditional prototype expires");
}
void partialPaths() {
    Fixture branch(body("x: integer; if(p) { bad: integer = ; } print x;"), true);
    check(!branch.parse_errors.empty() && branch.messages("Use before initialization: x") == 1,
          "valid uninitialized path survives an incomplete sibling");
    Fixture loop(body("x: integer; for(;p;) { bad: integer = ; } print x;"), true);
    check(!loop.parse_errors.empty() && loop.messages("Use before initialization: x") == 1,
          "zero iterations avoid damaged loop body");
    Fixture unknown(body("x: integer; if(p) { bad: integer = ; } else x = 1; print x;"), true);
    check(!unknown.parse_errors.empty() && unknown.messages("Use before") == 0,
          "no warning when only damaged path might leave x unset");
    Fixture reset(body("x: integer; bad: integer = ; x = 1; print x;"), true);
    check(!reset.parse_errors.empty() && reset.messages("Use before") == 0,
          "assignment recovers certainty");
}
void indexedConditions() {
    Fixture always(body("a: array [1] boolean; x: integer; if(a[0] = true) x = 1; return x;"));
    check(always.messages("Use before") == 0, "indexed assignment keeps a true condition");
    Fixture never(body("a: array [1] boolean; x: integer; if(a[0] = false) print x; print x;"));
    check(never.messages("Use before") == 1 &&
          never.result->diagnostics().front().location.offset == never.source.rfind("x;"),
          "only reachable read warns after a false indexed assignment");
    Fixture paths(body("a: array [1] boolean; x: boolean; i: integer; "
                       "if(a[i = 0] = p && (x = true)) print x; print i; print x;"));
    check(paths.messages("Use before") == 1 &&
          paths.result->diagnostics().front().location.offset == paths.source.rfind("x;"),
          "index writes reach both paths while short-circuit writes stay conditional");
    check(paths.named("i").front()->references.size() == 2 &&
          paths.named("a").front()->references.size() == 1, "index and target visited once");
    Fixture index(body("a: array [1] boolean; i: integer; if(a[i] = false) return 1;"));
    check(index.messages("Use before initialization: i") == 1,
          "index is evaluated even when assigned value is false");
}
void comparisonAndSizeFlow() {
    Fixture equality(body("x: boolean; if ((p && (x = true)) == true) print x; print x;"));
    check(equality.messages("Use before initialization: x") == 1 &&
          equality.result->diagnostics().front().location.offset == equality.source.rfind("x;"),
          "only the read after the conditional may lack a write");
    check(equality.named("x").front()->references.size() == 3, "comparison visits each use once");
    Fixture reverse(body("x: boolean; if ((true) != (p || (x = false))) print x;"));
    check(reverse.messages("Use before") == 0, "left literal and inequality preserve the false exit");
    Fixture other(body("x: boolean; if ((p && (x = true)) == false) print x;"));
    check(other.messages("Use before") == 1, "short-circuit path still warns");
    Fixture size(body("i: integer; a: array [i = 2] integer; print i;"));
    check(size.messages("Use before initialization: i") == 1 &&
          !size.named("i").front()->is_initialized && size.named("i").front()->references.size() == 2,
          "invalid array size binds names without a runtime write");
}
void signatureAndFlowBoundaries() {
    Fixture header("f: function void(cb: function void(arg: integer   ), y: integer)  ;");
    check(header.visible(header.at("   )")) == std::vector<std::string>({"arg", "cb", "f"}),
          "callback parameter visible through whitespace before its closing parenthesis");
    check(header.visible(header.at(", y")) == std::vector<std::string>({"cb", "f"}),
          "callback scope ends at its own closing parenthesis");
    check(header.visible(header.at("  ;")) == std::vector<std::string>{"f"},
          "prototype parameters expire before trailing whitespace");
    Fixture nested("n: integer; f: function void(a: array [(n + 1)] integer /* ) */ );");
    check(nested.visible(nested.at("/*")) == std::vector<std::string>({"a", "f", "n"}),
          "grouping and comment text do not close a signature");
    Fixture assigned(body("x: boolean; flag: boolean; if(flag = p && (x = true)) print x; print flag;"));
    check(assigned.messages("Use before") == 0, "assignment condition retains RHS path facts");
    auto flag = assigned.named("flag").front();
    check(flag->references.size() == 2 && flag->references.front().access == Access::Write,
          "condition target recorded once across both exits");
    Fixture exits(body("x: integer; if(p) return 1; else { x = 1; return 2; }"));
    check(!exits.named("x").front()->is_initialized, "two returns do not select an arbitrary exit");
    Fixture diagnostic("f: function void() = {\n  tmp: integer;\n  print tmp;\n  tmp: integer;\n}");
    const auto& messages = diagnostic.result->diagnostics();
    check(messages.size() == 2 && messages[0].severity == Severity::Warning &&
          messages[0].location.line == 3 && messages[0].location.column == 9 &&
          messages[0].length == 3 && messages[1].severity == Severity::Error &&
          messages[1].location.line == 4 && messages[1].location.column == 3 &&
          messages[1].length == 3, "read and duplicate point at their exact identifier spans");
}
void resolutionRegressions() {
    Fixture spaced("  g: integer; // end\n");
    check(spaced.result->scopeAt(spaced.at("  ")) == ScopeId(0), "leading whitespace belongs to global scope");
    check(spaced.visible(spaced.tokens.back().location) == std::vector<std::string>{"g"},
          "global names visible after trailing trivia");
    Fixture open("f: function void(p: integer) = { { x: integer; pri", true);
    check(!open.parse_errors.empty() && open.visible(open.tokens.back().location) ==
          std::vector<std::string>({"f", "p", "x"}), "EOF stays inside unclosed nested blocks");
    Fixture closed("f: function void() = { x: integer; }");
    check(closed.visible(closed.tokens.back().location) == std::vector<std::string>{"f"},
          "closed function does not leak locals at EOF");

    Fixture recovered(body("broken: integer = ; x: integer; print x; y: integer;"), true);
    check(!recovered.parse_errors.empty() && recovered.result->hasIncompleteScopes(),
          "parser recovery reaches resolver");
    check(recovered.messages("Use before initialization: x") == 1 &&
          recovered.messages("Unused variable: y") == 1, "error cannot affect later declarations");
    Fixture other("bad: integer = ; f: function void() = { z: integer; print z; }", true);
    check(!other.parse_errors.empty() && other.messages("Use before initialization: z") == 1,
          "global error does not disable function analysis");
    Fixture callback("apply: function void(cb: function integer(n: integer, n: integer)) = { print n; }");
    check(callback.messages("Illegal duplicate declaration: n") == 1 &&
          callback.messages("Undefined symbol: n") == 1, "callback parameters have their own scope");
    Fixture bound("size: integer; f: function void(cb: function void(a: array [size] integer));");
    check(bound.named("size").front()->references.size() == 1, "nested parameter bound is resolved");

    Fixture constant(body("x: integer; if(true) x = 1; print x;"));
    check(constant.messages("Use before") == 0, "true branch executes");
    Fixture skipped(body("x: boolean; false && x; true || x; for(;false;) print x;"));
    check(skipped.messages("Use before") == 0 && skipped.named("x").front()->references.size() == 3,
          "unreachable reads still bind without flow warnings");
    Fixture branches(body("x: boolean; if(p && (x = true)) print x; print x;"));
    check(branches.messages("Use before") == 1 &&
          branches.result->diagnostics().front().location.offset == branches.source.rfind("x;"),
          "conditional write is definite only inside the true branch");
    Fixture negated(body("x: boolean; if(!(p || (x = false))) print x;"));
    check(negated.messages("Use before") == 0, "negated disjunction tracks the false exit");
    Fixture forever(body("x: integer; for(;;) {} print x;"));
    check(forever.messages("Use before") == 0, "no fallthrough after unconditional loop");
}
void errorsAndStability() {
    Fixture recovered(body("x: integer = ; y: integer = 2; print y; return 0;"), true);
    check(!recovered.parse_errors.empty() && recovered.named("y").size() == 1, "pipeline continues after parser Error node");
    Fixture missing("main: function integer() = { x: integer = 1; pri", true);
    check(!missing.parse_errors.empty() && missing.named("x").size() == 1,
      "missing closing brace preserves valid declarations");
    Fixture missingSemicolon(
    body("x: integer = 1 y: integer = 2; print y; return 0;"),
    true
    );
    check(
        !missingSemicolon.parse_errors.empty() &&
        missingSemicolon.named("y").size() == 1,
        "missing semicolon preserves the next declaration"
    );
    Fixture partialIdentifier(
    body("print res; return 0;"),
    true
    );
    check(
        partialIdentifier.parse_errors.empty() &&
        partialIdentifier.named("res").empty() &&
        partialIdentifier.messages("Undefined") == 1,
        "partial identifier remains in AST for semantic analysis"
    );
    // A missing header must not discard a surviving function body.
    Fixture missingType("f: function void() = { x: integer; print x; }");
    missingType.tree->children.front()->children[0].reset();
    missingType.analyze();
    check(missingType.result->hasIncompleteScopes() && missingType.named("x").size() == 1 &&
          missingType.messages("Use before initialization: x") == 1,
          "body survives missing function type in a partial AST");
    // Simulate recovery inside a parameter list independently of the parser.
    Fixture header("f: function integer(bad: integer, good: integer) = { return good; }");
    auto& params = header.tree->children[0]->children[0]->children;
    params[1] = std::make_unique<Node>("Error", params[1]->token);
    header.analyze();
    check(header.result->hasIncompleteScopes() && header.named("bad").empty() &&
          header.result->symbolFor(*params[1]) == nullptr, "error token is not a parameter");
    check(header.named("good").front()->references.size() == 1 &&
          header.named("f").front()->signatures.front().signature.parameters.size() == 2,
          "later parameter still resolves without shifting signature slots");
    // Explicit partial-AST fixture, distinct from the preceding pipeline test.
    Fixture partial(body("x: integer; print x;"));
    auto& block = *partial.tree->children[0]->children[1];
    block.children.insert(block.children.begin() + 1,
        std::make_unique<Node>("Error", block.children[0]->token));
    partial.analyze();
    check(partial.named("x").size() == 1 && partial.messages("Use before") == 0, "partial AST keeps symbols, avoids uncertain warning");
    Fixture duplicate(body("x: integer; x: integer; print missing, missing2;"));
    check(duplicate.messages("Illegal duplicate") == 1 && duplicate.messages("Undefined") == 2, "independent diagnostics");
    std::string source = "first: integer; ";
    for (int i = 0; i < 1500; ++i) source += "v" + std::to_string(i) + ": integer; ";
    source += "main: function integer() = { return first; }";
    Fixture many(source);
    auto first = many.named("first")[0];
    check(first->id == 0 && first->references.size() == 1 && many.result->symbolFor(*first->references[0].node) == first, "bindings survive container growth");
    Resolver repeat(*many.tree);
    check(repeat.symbolFor(*first->references[0].node)->id == first->id, "deterministic IDs for same AST");
    }
    void hoverQueries() {
    const std::string source =
        "main: function integer() = { "
        "x: integer = 1; "
        "print x; "
        "return x; "
        "}";

    Analysis analysis(source, "test.bminor");

    auto hoverAtOffset = [&](std::size_t offset) {
        Location position{"test.bminor", offset, 1, 1};
        return hoverAt(analysis, position);
    };

    auto declarationOffset = source.find("x: integer");
    auto referenceOffset = source.find("print x") + 6;

    auto declarationHover = hoverAtOffset(declarationOffset);
    auto referenceHover = hoverAtOffset(referenceOffset);

    check(declarationHover.has_value(),
          "hover on variable declaration");

    check(referenceHover.has_value(),
          "hover on variable reference");

    check(declarationHover->name == "x" &&
          referenceHover->name == "x",
          "hover returns correct symbol name");

    check(declarationHover->kind == "variable" &&
          referenceHover->kind == "variable",
          "hover returns correct symbol kind");

    check(declarationHover->location.offset ==
          referenceHover->location.offset,
          "declaration and reference resolve to same symbol");
    }
    void completionContextTests() {
    const std::string source =
        "main: function integer() = { "
        "x: integer = 1; "
        "xyz: integer = 2; "
        "return x; "
        "}";

    Analysis analysis(source, "test.bminor");

    auto contextAt = [&](std::size_t offset) {
        Location position{"test.bminor", offset, 1, 1};
        return completionContextAt(analysis, position);
    };

    // After declaration colon: expected type
    auto typeContext = contextAt(source.find("x:") + 2);

    check(typeContext.has_value(), "type context exists");
    check(typeContext->kind == CompletionContext::ExpectedType,
          "detect expected type context");

    // Inside an expression
    auto expressionContext = contextAt(source.find("return x") + 8);

    check(expressionContext.has_value(), "expression context exists");
    check(expressionContext->kind ==
          CompletionContext::ExpressionOrStatement,
          "detect expression context");

    // Prefix extraction
    check(expressionContext->prefix == "x",
          "extract identifier prefix");

    check(expressionContext->isPartialIdentifier,
        "detect partial identifier");
    
              const std::string callSource =
        "main: function integer() = { "
        "foo(1, 2); "
        "return 0; "
        "}";

    Analysis callAnalysis(callSource, "call-test.bminor");

    Location argumentPosition{
        "call-test.bminor",
        callSource.find("2"),
        1,
        1
    };

    auto argumentContext =
        completionContextAt(callAnalysis, argumentPosition);

    check(argumentContext.has_value(),
          "function argument context exists");

    check(argumentContext->kind ==
          CompletionContext::FunctionArgument,
          "detect function argument context");
    
    // Argument index
    Analysis argumentAnalysis(callSource, "test.bminor");

    const auto secondArgumentOffset = callSource.find("2");

    Location secondArgumentPosition{
        "test.bminor",
        secondArgumentOffset,
        1,
        1
    };

    auto secondArgumentContext = completionContextAt(
        argumentAnalysis,
        secondArgumentPosition
    );

    check(secondArgumentContext.has_value(),
        "second argument context exists");

    check(secondArgumentContext->kind ==
        CompletionContext::FunctionArgument,
        "detect second function argument");

    check(secondArgumentContext->argumentIndex == 1,
        "detect second argument index");

    const std::string nestedSource =
    "main: function integer() = { "
    "foo(1, bar(2, 3), 4); "
    "return 0; "
    "}";

    Analysis nestedAnalysis(nestedSource, "test.bminor");

    const auto nestedOffset = nestedSource.find("3");

    Location nestedPosition{
        "test.bminor",
        nestedOffset,
        1,
        1
    };

    auto nestedContext = completionContextAt(
        nestedAnalysis,
        nestedPosition
    );

    check(nestedContext.has_value(),
        "nested call context exists");

    check(nestedContext->kind ==
        CompletionContext::FunctionArgument,
        "detect nested function argument");

    check(nestedContext->argumentIndex == 1,
        "detect nested call argument index");
        
    const auto afterThreeOffset = nestedSource.find("3") + 1;

    Location afterThreePosition{
        "test.bminor",
        afterThreeOffset,
        1,
        1
    };

    auto afterThreeContext = completionContextAt(
        nestedAnalysis,
        afterThreePosition
    );

    check(afterThreeContext.has_value(),
        "nested call context after expression exists");

    check(afterThreeContext->kind ==
        CompletionContext::FunctionArgument,
        "detect context after nested argument expression");

    check(afterThreeContext->argumentIndex == 1,
        "keep nested argument index after expression");
        
    const auto outerArgumentOffset = nestedSource.find("4");

    Location outerArgumentPosition{
        "test.bminor",
        outerArgumentOffset,
        1,
        1
    };

    auto outerArgumentContext = completionContextAt(
        nestedAnalysis,
        outerArgumentPosition
    );

    check(outerArgumentContext.has_value(),
        "outer call context exists after nested call");

    check(outerArgumentContext->kind ==
        CompletionContext::FunctionArgument,
        "detect outer function argument after nested call");

    check(outerArgumentContext->argumentIndex == 2,
        "restore outer argument index after nested call");

    // Expected type context
    const std::string typeSource =
        "main: function integer() = { "
        "x: integer = 1; "
        "return x; "
        "}";

    Analysis typeAnalysis(typeSource, "test.bminor");

    const auto typeOffset = typeSource.find("x: integer") + 3;

    Location typePosition{
        "test.bminor",
        typeOffset,
        1,
        1
    };

    auto expectedTypeContext = completionContextAt(
        typeAnalysis,
        typePosition
    );

    check(expectedTypeContext.has_value(),
        "expected type context exists");

    check(expectedTypeContext->kind ==
        CompletionContext::ExpectedType,
        "detect expected type context");


    // Completion candidates and prefix filtering
    const auto completionOffset = source.find("return x") + 8;

    Location completionPosition{
        "test.bminor",
        completionOffset,
        1,
        1
    };

    auto items = completeAt(analysis, completionPosition);

    check(!items.empty(),
          "completion returns visible candidates");

    bool foundX = false;

    for (const auto& item : items) {
        if (item.label == "x") {
            foundX = true;
            break;
        }
    }

    check(foundX,
          "completion includes visible variable");

    check(items.size() >= 2,
      "completion returns multiple prefix matches");

    check(items.front().label == "x",
        "exact prefix match is ranked first");

    check(items.front().replacementStart == completionOffset - 1,
          "completion preserves prefix replacement start");
    
    // Type information integration
    const std::string typedSource =
        "foo: function integer(a: integer, b: string); "
        "main: function integer() = { "
        "    x: integer = 10; "
        "    y: string = \"hello\"; "
        "    foo(x, y); "
        "    return 0; "
        "}";

    Analysis typedAnalysis(typedSource, "test.bminor");

    const semantics::Symbol* fooSymbol = nullptr;

    for (const auto& symbol : typedAnalysis.resolver().symbols()) {
        if (symbol.name == "foo") {
            fooSymbol = &symbol;
            break;
        }
    }

    check(fooSymbol != nullptr,
        "find typed function symbol");

    check(fooSymbol->type.resolved != nullptr,
        "function type is resolved");

    check(fooSymbol->type.resolved->kind ==
        semantics::TypeKind::Function,
        "function has function type");

    check(fooSymbol->type.resolved->parameters.size() == 2,
        "function parameter types are resolved");

    check(semantics::typeName(
            fooSymbol->type.resolved->parameters[0]) == "integer",
        "first parameter type is integer");

    check(semantics::typeName(
            fooSymbol->type.resolved->parameters[1]) == "string",
        "second parameter type is string");

    // Type-aware completion inside function arguments
    const std::string argumentSource =
        "takeInt: function integer(value: integer); "
        "main: function integer() = { "
        "    number: integer = 10; "
        "    textValue: string = \"hello\"; "
        "    takeInt(number); "
        "    return 0; "
        "}";

    Analysis typedArgumentAnalysis(argumentSource, "test.bminor");

    const auto argumentOffset = argumentSource.rfind("number");
    Location typedArgumentPosition{
        "test.bminor",
        argumentOffset,
        1,
        1
    };

    const auto argumentItems =
        completeAt(typedArgumentAnalysis, typedArgumentPosition);

    bool hasNumber = false;
    bool hasTextValue = false;

    for (const auto& item : argumentItems) {
        if (item.label == "number") {
            hasNumber = true;
        }
        if (item.label == "textValue") {
            hasTextValue = true;
        }
    }

    check(hasNumber,
        "integer variable is suggested for integer parameter");

    check(!hasTextValue,
        "string variable is not suggested for integer parameter");

    }
}

int main() {
    try {
        scopesAndBindings(); functionsAndOrder(); initialization(); visibilityAndMetadata(); boundaryCases(); editorBindings(); controlledDeclarations(); partialPaths(); indexedConditions(); comparisonAndSizeFlow(); signatureAndFlowBoundaries(); resolutionRegressions(); errorsAndStability(); hoverQueries(); completionContextTests();
        std::cout << checks << " resolver checks passed\n";
        return 0;
    } catch (const std::exception& e) { std::cerr << "FAIL: " << e.what() << '\n'; return 1; }
}
