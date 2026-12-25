#include "lexer.hpp"
#include "parser.hpp"
#include "resolver.hpp"
#include "type_checker.hpp"
#include <algorithm>
#include <iostream>
#include <stdexcept>
#include <utility>

using namespace semantics;
namespace {
int checks = 0;
void check(bool value, const char* message) {
    ++checks;
    if (!value) throw std::runtime_error(message);
}
struct Fixture {
    std::string source;
    std::vector<Token> tokens;
    NodePtr tree;
    std::unique_ptr<Resolver> resolver;
    std::unique_ptr<TypeChecker> checker;
    Fixture(std::string text) : source(std::move(text)) {
        static int fixtureNumber = 0;
        ++fixtureNumber;
        Lexer lexer(source, "types.bminor");
        tokens = lexer.scan();
        Parser parser(tokens);
        tree = parser.parse();
        if (!lexer.errors().empty() || !parser.errors().empty()) {
            for (const auto& error : lexer.errors()) std::cerr << error << '\n';
            for (const auto& error : parser.errors()) std::cerr << error << '\n';
            throw std::runtime_error("fixture parses #" + std::to_string(fixtureNumber));
        }
        auto ranges = rangesFromTokens(*tree, tokens);
        resolver = std::make_unique<Resolver>(*tree, [&ranges](const Node& n) -> std::optional<SourceRange> {
            auto it = ranges.find(&n);
            return it == ranges.end() ? std::nullopt : std::optional<SourceRange>(it->second);
        });
        checker = std::make_unique<TypeChecker>(*tree, *resolver);
        checker->check();
    }
    int errors() const {
        int result = 0;
        for (const auto& d : checker->diagnostics()) if (d.severity == Severity::Error) ++result;
        return result;
    }
    bool contains(const std::string& part) const {
        for (const auto& d : checker->diagnostics()) if (d.message.find(part) != std::string::npos) return true;
        return false;
    }
};
void typeModel() {
    auto i = Type::primitive(TypeKind::Integer);
    auto b = Type::primitive(TypeKind::Boolean);
    auto sized = Type::array(i, 4);
    auto unsized = Type::array(i, std::nullopt);
    check(sameType(i, Type::primitive(TypeKind::Integer)), "primitive equality");
    check(!sameType(i, b), "different primitives mismatch");
    check(!sameType(sized, unsized), "array sizes matter by default");
    check(sameType(sized, unsized, true), "symmetric wildcard comparison remains available for signatures");
    check(isAssignableType(sized, unsized), "a fixed-size actual array is assignable to an unsized expected parameter");
    check(!isAssignableType(unsized, sized), "an unsized actual array is not assignable to a fixed-size expected array");
    auto nestedSized = Type::array(sized, 2);
    auto nestedUnsized = Type::array(unsized, 2);
    check(isAssignableType(nestedSized, nestedUnsized), "directional array compatibility works for nested arrays");
    check(!isAssignableType(nestedUnsized, nestedSized), "nested unsized arrays cannot satisfy fixed-size expectations");
    check(typeName(Type::function(b, {i, sized})) == "function boolean(integer, array[4] integer)", "function type rendering");
}
void validPrograms() {
    Fixture f(R"(
        add: function integer(x: integer, y: integer);
        add: function integer(x: integer, y: integer) = { return x + y; }
        main: function integer() = {
            a: integer = 2;
            flag: boolean = true;
            values: array [3] integer = {1, 2, 3};
            values[0] = add(a, values[1]);
            if (flag && values[0] > 0) a++;
            i: integer = 0;
            for (i = 0; i < 2; i++) print values[i];
            return add(a, 1);
        }
    )");
    check(f.errors() == 0, "valid program has no type errors");
    const Symbol* add = nullptr;
    for (const auto& symbol : f.resolver->symbols()) if (symbol.name == "add") add = &symbol;
    check(add && add->type.resolved && add->type.resolved->kind == TypeKind::Function, "resolver symbol receives resolved function type");
    check(add && add->signatures.size() == 2 && add->signatures[0].signature.result.resolved,
          "prototype signature type refs are populated");
}
void invalidPrograms() {
    Fixture f(R"(
        f: function integer(x: integer);
        f: function boolean(x: boolean) = { return x; }
        main: function integer() = {
            a: boolean = 7;
            n: integer = true + 1;
            if (n) print a;
            a = n;
            f(true, 2);
            return false;
        }
    )");
    check(f.errors() >= 6, "independent type errors are reported");
    check(f.contains("incompatible with the previous signature"), "prototype mismatch detected");
    check(f.contains("initializer type mismatch"), "initializer mismatch detected");
    check(f.contains("if condition must be boolean"), "condition type checked");
    check(f.contains("expects 1 arguments"), "call arity checked");
    check(f.contains("return type mismatch"), "return type checked");
}
void arraysAndFunctions() {
    Fixture sizedParameter("consume: function void(a: array [3] integer); main: function integer() = { return 0; }");
    check(sizedParameter.errors() == 0, "fixed-size parameter type resolves once without duplicate diagnostics");
    Fixture arrays(R"(
        consume: function void(a: array [] integer);
        main: function integer() = {
            data: array [2] integer = {1, 2};
            bad: array [2] integer = {1};
            consume(data);
            data[true] = 4;
            copy: array [2] integer = {3, 4};
            data = copy;
            return 0;
        }
    )");
    check(arrays.contains("array initializer has 1 elements"), "array initializer length checked");
    check(arrays.contains("array index must be an integer"), "array index type checked");
    check(arrays.errors() == 2, "valid unsized array parameter and assignment accepted");

    Fixture unknownToFixed(R"(
        consumeFixed: function void(values: array [2] integer);
        forward: function integer(values: array [] integer) = {
            consumeFixed(values);
            destination: array [2] integer = {1, 2};
            destination = values;
            return 0;
        }
        main: function integer() = { return 0; }
    )");
    check(unknownToFixed.contains("argument 1 type mismatch"),
          "unsized actual array is rejected by a fixed-size function parameter");
    check(unknownToFixed.contains("assignment type mismatch"),
          "unsized actual array is rejected by a fixed-size assignment target");
    check(unknownToFixed.errors() == 2,
          "directional array checks report only the two incompatible uses");
}


bool expressionNodesAnnotated(const Node& node, const TypeChecker& checker) {
    const bool isExpression = node.kind == "Literal" || node.kind == "Identifier" ||
        node.kind == "GroupExpr" || node.kind == "UnaryExpr" || node.kind == "PostfixExpr" ||
        node.kind == "IndexExpr" || node.kind == "CallExpr" || node.kind == "BinaryExpr" ||
        node.kind == "InitList";
    if (isExpression && checker.typeOf(node)->kind == TypeKind::Unknown) return false;
    for (const auto& nested : node.children)
        if (nested && !expressionNodesAnnotated(*nested, checker)) return false;
    return true;
}

void literalAndOperatorMatrix() {
    Fixture valid(R"(
        main: function integer() = {
            letter: char = 'x';
            message: string = "hello";
            flag: boolean = (letter == 'x') && (message == "hello");
            number: integer = -2 + (3 ^ 2);
            number++;
            number--;
            if (flag) print message;
            return number;
        }
    )");
    check(valid.errors() == 0, "char/string literals and valid unary/binary operators are accepted");
    check(expressionNodesAnnotated(*valid.tree, *valid.checker), "all expression and initializer nodes receive inferred types");

    Fixture invalid(R"(
        main: function integer() = {
            flag: boolean = 1 && true;
            badOrder: boolean = 'a' < 'z';
            badEquality: boolean = "a" == 'a';
            letters: array [2] char = {'a', "not a char"};
            if ("not a condition") print 1;
            return 0;
        }
    )");
    check(invalid.contains("logical operator requires boolean operands"), "logical operands are strictly boolean");
    check(invalid.contains("relational operator requires integer operands"), "ordered comparisons require integers");
    check(invalid.contains("equality operands must have the same scalar type"), "equality requires matching scalar types");
    check(invalid.contains("initializer type mismatch"), "array element initializer types are checked");
    check(invalid.contains("if condition must be boolean"), "control conditions require boolean");
}

void errorTypePropagation() {
    Fixture f(R"(
        takesInteger: function integer(value: integer);
        main: function integer() = {
            values: array [2] integer = {1, 2};
            a: integer = !5;
            b: integer = (true + 1) + 2;
            c: integer = values[false];
            d: integer = (1 = 2);
            e: integer = takesInteger(true);
            return 0;
        }
    )");
    check(f.errors() == 5, "invalid subexpressions produce primary errors without cascades");
    check(f.contains("unary '!' requires a boolean operand"), "unary mismatch is diagnosed");
    check(f.contains("arithmetic operator requires integer operands"), "arithmetic mismatch is diagnosed");
    check(f.contains("array index must be an integer"), "index mismatch is diagnosed");
    check(f.contains("left side of assignment is not assignable"), "invalid assignment target is diagnosed");
    check(f.contains("argument 1 type mismatch"), "call argument mismatch is diagnosed");
}


void unknownSymbolDoesNotCascade() {
    Fixture f(R"(
        main: function integer() = {
            result: integer = missingName + true;
            return 0;
        }
    )");
    int resolverErrors = 0;
    for (const auto& diagnostic : f.resolver->diagnostics())
        if (diagnostic.severity == Severity::Error) ++resolverErrors;
    check(resolverErrors == 1, "unknown identifier is diagnosed once by name resolution");
    check(f.errors() == 0, "Type Checker suppresses follow-up errors for an unresolved identifier");
}


void phaseTwoRegressionCases() {
    Fixture prototype(R"(
        calculate: function integer(value: integer);
        calculate: function boolean(value: boolean) = { return value; }
        main: function integer() = { return 0; }
    )");
    check(prototype.contains("incompatible with the previous signature"),
          "incompatible prototype is diagnosed");
    check(!prototype.contains("return type mismatch"),
          "definition body is checked against its own signature, not the old prototype");

    Fixture missingReturn(R"(
        noReturn: function integer() = { value: integer = 3; }
        oneBranch: function integer(flag: boolean) = {
            if (flag) return 1;
        }
        bothBranches: function integer(flag: boolean) = {
            if (flag) return 1;
            else return 2;
        }
        main: function integer() = { return bothBranches(true); }
    )");
    int missing = 0;
    for (const auto& diagnostic : missingReturn.checker->diagnostics())
        if (diagnostic.message.find("may reach the end without returning") != std::string::npos) ++missing;
    check(missing == 2, "non-void functions require a return on every reachable branch");

    Fixture operandLocation(R"(
        main: function integer() = {
            value: integer = true + 1;
            return 0;
        }
    )");
    bool pointsAtOperand = false;
    for (const auto& diagnostic : operandLocation.checker->diagnostics()) {
        if (diagnostic.message.find("arithmetic operator requires integer operands") != std::string::npos) {
            pointsAtOperand = diagnostic.location.line == 3 && diagnostic.location.column == 30;
        }
    }
    check(pointsAtOperand, "binary operand diagnostics point to the incompatible operand token");

    const std::string equalitySource = R"(
        main: function integer() = {
            data: array [2] integer = {1, 2};
            leftBad: boolean = data == 1;
            rightBad: boolean = 1 == data;
            bothBad: boolean = data == data;
            return 0;
        }
    )";
    Fixture equalityLocation(equalitySource);
    auto locationOf = [&equalitySource](const std::string& marker, std::size_t offsetWithinMarker = 0) {
        const std::size_t markerOffset = equalitySource.find(marker);
        const std::size_t offset = markerOffset == std::string::npos
            ? std::string::npos : markerOffset + offsetWithinMarker;
        if (offset == std::string::npos) throw std::runtime_error("test marker not found: " + marker);
        const std::size_t line = 1 + static_cast<std::size_t>(
            std::count(equalitySource.begin(), equalitySource.begin() + static_cast<std::ptrdiff_t>(offset), '\n'));
        const std::size_t previousNewline = equalitySource.rfind('\n', offset);
        const std::size_t lineStart = previousNewline == std::string::npos ? 0 : previousNewline + 1;
        const std::size_t column = offset - lineStart + 1;
        return std::pair<std::size_t, std::size_t>{line, column};
    };
    auto hasDiagnosticAt = [&equalityLocation](const std::pair<std::size_t, std::size_t>& expected) {
        for (const auto& diagnostic : equalityLocation.checker->diagnostics()) {
            if (diagnostic.message.find("equality operands must have the same scalar type") != std::string::npos &&
                diagnostic.location.line == expected.first && diagnostic.location.column == expected.second)
                return true;
        }
        return false;
    };
    check(hasDiagnosticAt(locationOf("data == 1")),
          "equality diagnostics point to a non-scalar left operand");
    check(hasDiagnosticAt(locationOf("rightBad: boolean = 1 == data;", std::string("rightBad: boolean = 1 == ").size())),
          "equality diagnostics point to a non-scalar right operand");
    const std::size_t bothOffset = equalitySource.find("data == data");
    const std::size_t rightBothOffset = bothOffset + std::string("data == ").size();
    const std::size_t rightBothLine = 1 + static_cast<std::size_t>(
        std::count(equalitySource.begin(), equalitySource.begin() + static_cast<std::ptrdiff_t>(rightBothOffset), '\n'));
    const std::size_t rightBothNewline = equalitySource.rfind('\n', rightBothOffset);
    const std::size_t rightBothLineStart = rightBothNewline == std::string::npos ? 0 : rightBothNewline + 1;
    const std::pair<std::size_t, std::size_t> rightBothLocation{
        rightBothLine, rightBothOffset - rightBothLineStart + 1};
    check(hasDiagnosticAt(locationOf("data == data")) && hasDiagnosticAt(rightBothLocation),
          "equality diagnostics report both non-scalar operands when both are invalid");
}


void guaranteedReturnAndConstantArrayExpressions() {
    Fixture guaranteed(R"(
        loopForever: function integer() = {
            for (;;) return 1;
        }
        knownTrue: function integer() = {
            if (true) return 1;
        }
        knownTrueParenthesized: function integer() = {
            if (((true))) return 1;
        }
        loopConditionTrue: function integer() = {
            for (; true; ) print 1;
        }
        loopConditionTrueParenthesized: function integer() = {
            for (; ((true)); ) print 1;
        }
        main: function integer() = { return 0; }
    )");
    int missingReturns = 0;
    for (const auto& diagnostic : guaranteed.checker->diagnostics())
        if (diagnostic.message.find("may reach the end without returning") != std::string::npos)
            ++missingReturns;
    check(missingReturns == 0,
          "unconditional loops and parenthesized if(true) do not produce false missing-return diagnostics");

    Fixture knownFalse(R"(
        knownFalse: function integer() = {
            if (((false))) return 1;
        }
        main: function integer() = { return 0; }
    )");
    check(knownFalse.contains("may reach the end without returning"),
          "parenthesized if(false) without else does not guarantee a return");

    Fixture falseElseAndLogicalConstants(R"(
        falseElseReturn: function integer() = {
            if (false) print 1;
            else return 1;
        }
        negatedFalse: function integer() = {
            if (!false) return 1;
        }
        groupedNegatedFalse: function integer() = {
            if ((!((false)))) return 1;
        }
        combinedConstant: function integer() = {
            if (false || (!false && true)) return 1;
        }
        booleanEquality: function integer() = {
            if (true == !false) return 1;
        }
        falseElseFallsThrough: function integer() = {
            if (false) return 1;
            else print 2;
        }
        main: function integer() = { return 0; }
    )");
    int returnDiagnostics = 0;
    for (const auto& diagnostic : falseElseAndLogicalConstants.checker->diagnostics())
        if (diagnostic.message.find("may reach the end without returning") != std::string::npos)
            ++returnDiagnostics;
    check(returnDiagnostics == 1,
          "false else selects its reachable branch and constant !, &&, || and boolean equality are folded");

    Fixture power(R"(
        values: array [1^64] integer = {7};
        main: function integer() = { return values[0]; }
    )");
    check(power.errors() == 0,
          "constant array sizes support large exponents when the result fits in signed 64-bit");

    Fixture overflow(R"(
        values: array [2^63] integer;
        main: function integer() = { return 0; }
    )");
    check(overflow.contains("array size must be a positive integer constant"),
          "overflowing constant array-size expressions are rejected");

    Fixture multiplicationFits(R"(
        values: array [3037000499 * 3037000499] integer;
        main: function integer() = { return 0; }
    )");
    check(multiplicationFits.errors() == 0,
          "constant multiplication immediately below the signed 64-bit limit is accepted");

    Fixture multiplicationOverflows(R"(
        positive: array [3037000500 * 3037000500] integer;
        negative: array [(-3037000500) * (-3037000500)] integer;
        main: function integer() = { return 0; }
    )");
    check(multiplicationOverflows.errors() == 2 &&
          multiplicationOverflows.contains("array size must be a positive integer constant"),
          "positive and negative multiplication overflow are rejected without executing an overflowing multiply");
}


void parenthesizedReturnDiagnosticRange() {
    const std::string source = R"(
main: function integer() = {
    return (true);
}
)";
    Fixture f(source);
    bool pointsToBooleanLiteral = false;
    for (const auto& diagnostic : f.checker->diagnostics()) {
        if (diagnostic.message.find("return type mismatch") != std::string::npos) {
            pointsToBooleanLiteral =
                diagnostic.location.line == 3 &&
                diagnostic.location.column == 13 &&
                diagnostic.length && *diagnostic.length == 4;
        }
    }
    check(pointsToBooleanLiteral,
          "parenthesized return mismatch highlights the incompatible literal, not the opening parenthesis");

    const std::string nestedSource = R"(
main: function integer() = {
    return (((true)));
}
)";
    Fixture nested(nestedSource);
    bool pointsToNestedBooleanLiteral = false;
    for (const auto& diagnostic : nested.checker->diagnostics()) {
        if (diagnostic.message.find("return type mismatch") != std::string::npos) {
            pointsToNestedBooleanLiteral =
                diagnostic.location.line == 3 &&
                diagnostic.location.column == 15 &&
                diagnostic.length && *diagnostic.length == 4;
        }
    }
    check(pointsToNestedBooleanLiteral,
          "nested parenthesized return mismatch highlights the innermost incompatible literal");
}

void returnAndOperators() {
    Fixture integerLimits("min: integer = -9223372036854775808; tooLarge: integer = 9223372036854775808; main: function integer() = { return min; }");
    check(integerLimits.errors() == 1 && integerLimits.contains("outside the signed 64-bit range"),
          "signed 64-bit minimum is valid but positive overflow is rejected");
    Fixture f(R"(
        v: function void() = { return 1; }
        g: function integer() = { return; }
        h: function integer() = { x: integer = 1; x = (x + 1); x++; return x; }
        main: function integer() = { x: integer = 1; (x + 2)++; return h(); }
    )");
    check(f.contains("void function cannot return a value"), "void return rejected");
    check(f.contains("non-void function must return a value"), "missing return value rejected");
    check(f.contains("left side of assignment is not assignable") == false, "grouped variable assignment accepted");
    check(f.contains("increment/decrement requires an assignable expression"), "non-lvalue increment rejected");
}
}
int main() {
    try {
        typeModel(); validPrograms(); invalidPrograms(); arraysAndFunctions(); literalAndOperatorMatrix();
        errorTypePropagation(); unknownSymbolDoesNotCascade(); phaseTwoRegressionCases(); guaranteedReturnAndConstantArrayExpressions(); parenthesizedReturnDiagnosticRange(); returnAndOperators();
        std::cout << checks << " type checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL: " << error.what() << '\n';
        return 1;
    }
}
