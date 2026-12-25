#include "type_checker.hpp"
#include <functional>
#include <algorithm>
#include <climits>
#include <limits>
#include <stdexcept>

namespace semantics {
namespace {
const Node* child(const Node& node, std::size_t index) {
    return index < node.children.size() ? node.children[index].get() : nullptr;
}
TypePtr primitiveFor(const std::string& name) {
    if (name == "integer") return Type::primitive(TypeKind::Integer);
    if (name == "boolean") return Type::primitive(TypeKind::Boolean);
    if (name == "char") return Type::primitive(TypeKind::Character);
    if (name == "string") return Type::primitive(TypeKind::String);
    if (name == "void") return Type::primitive(TypeKind::Void);
    return errorType();
}

// Evaluate only boolean expressions that the TypeChecker has already
// confirmed to have boolean type. This keeps invalid conditions conservative
// while recognizing literals, parentheses, !, &&, || and boolean equality.
std::optional<bool> constantBoolean(const Node* node) {
    while (node && node->kind == "GroupExpr") node = child(*node, 0);
    if (!node || !node->inferredType || *node->inferredType != "boolean")
        return std::nullopt;

    if (node->kind == "Literal" && node->token.kind == TokenKind::Boolean) {
        if (node->token.lexeme == "true") return true;
        if (node->token.lexeme == "false") return false;
        return std::nullopt;
    }

    if (node->kind == "UnaryExpr" && node->token.lexeme == "!") {
        const auto operand = constantBoolean(child(*node, 0));
        return operand ? std::optional<bool>(!*operand) : std::nullopt;
    }

    if (node->kind == "BinaryExpr") {
        const auto op = node->token.lexeme;
        const auto left = constantBoolean(child(*node, 0));
        if (op == "&&") {
            // Short-circuiting makes false && unknown statically false.
            if (left && !*left) return false;
            const auto right = constantBoolean(child(*node, 1));
            if (left && right) return *left && *right;
            return std::nullopt;
        }
        if (op == "||") {
            // Likewise, true || unknown is statically true.
            if (left && *left) return true;
            const auto right = constantBoolean(child(*node, 1));
            if (left && right) return *left || *right;
            return std::nullopt;
        }
        if (op == "==" || op == "!=") {
            const auto right = constantBoolean(child(*node, 1));
            if (left && right)
                return op == "==" ? (*left == *right) : (*left != *right);
        }
    }
    return std::nullopt;
}

std::optional<long long> checkedMultiply(long long left, long long right) {
    if (left == 0 || right == 0) return 0;
    if ((left == -1 && right == LLONG_MIN) ||
        (right == -1 && left == LLONG_MIN)) return std::nullopt;

    if (left > 0) {
        if ((right > 0 && left > LLONG_MAX / right) ||
            (right < 0 && right < LLONG_MIN / left)) return std::nullopt;
    } else {
        if ((right > 0 && left < LLONG_MIN / right) ||
            (right < 0 && left < LLONG_MAX / right)) return std::nullopt;
    }
    return left * right;
}
}

TypeChecker::TypeChecker(Node& root, Resolver& resolver) : root_(root), resolver_(resolver) {}

TypePtr TypeChecker::remember(const Node& node, TypePtr type) {
    if (!type) type = errorType();
    node_types_[&node] = type;
    const_cast<Node&>(node).inferredType = typeName(type);
    return type;
}

TypePtr TypeChecker::typeOf(const Node& node) const {
    auto found = node_types_.find(&node);
    return found == node_types_.end() ? unknownType() : found->second;
}

TypePtr TypeChecker::typeOf(SymbolId id) const {
    auto found = symbol_types_.find(id);
    return found == symbol_types_.end() ? unknownType() : found->second;
}

void TypeChecker::report(const Node& node, Severity severity, const std::string& message) {
    Diagnostic diagnostic{node.token.location, "type", message};
    diagnostic.severity = severity;
    diagnostic.has_location = !node.token.location.file.empty() &&
                              node.token.location.line > 0 && node.token.location.column > 0;
    if (diagnostic.has_location) diagnostic.length = node.token.lexeme.size();
    diagnostics_.push_back(std::move(diagnostic));
}

bool TypeChecker::require(const Node& node, const TypePtr& actual, const TypePtr& expected,
                          const std::string& context) {
    if (isError(actual) || isError(expected) || isAssignableType(actual, expected)) return true;
    report(node, Severity::Error, context + ": expected " + typeName(expected) +
                                  ", found " + typeName(actual));
    return false;
}

std::optional<long long> TypeChecker::constantInteger(const Node& node) const {
    if (node.kind == "Literal" && node.token.kind == TokenKind::Integer) {
        try {
            std::size_t used = 0;
            long long value = std::stoll(node.token.lexeme, &used, 10);
            if (used != node.token.lexeme.size()) return std::nullopt;
            return value;
        } catch (...) { return std::nullopt; }
    }
    if (node.kind == "GroupExpr" && child(node, 0)) return constantInteger(*child(node, 0));
    if (node.kind == "UnaryExpr" && child(node, 0)) {
        if (node.token.lexeme == "-" && child(node, 0)->kind == "Literal" &&
            child(node, 0)->token.kind == TokenKind::Integer &&
            child(node, 0)->token.lexeme == "9223372036854775808")
            return std::numeric_limits<long long>::min();
        auto value = constantInteger(*child(node, 0));
        if (!value) return std::nullopt;
        if (node.token.lexeme == "-") {
            if (*value == std::numeric_limits<long long>::min()) return std::nullopt;
            return -*value;
        }
        return std::nullopt;
    }
    if (node.kind == "BinaryExpr" && child(node, 0) && child(node, 1)) {
        auto left = constantInteger(*child(node, 0));
        auto right = constantInteger(*child(node, 1));
        if (!left || !right) return std::nullopt;
        const auto op = node.token.lexeme;
        if (op == "+") {
            if ((*right > 0 && *left > LLONG_MAX - *right) || (*right < 0 && *left < LLONG_MIN - *right)) return std::nullopt;
            return *left + *right;
        }
        if (op == "-") {
            if ((*right < 0 && *left > LLONG_MAX + *right) || (*right > 0 && *left < LLONG_MIN + *right)) return std::nullopt;
            return *left - *right;
        }
        if (op == "*") return checkedMultiply(*left, *right);
        if (op == "/" && *right != 0 && !(*left == LLONG_MIN && *right == -1)) return *left / *right;
        if (op == "%" && *right != 0 && !(*left == LLONG_MIN && *right == -1)) return *left % *right;
        if (op == "^" && *right >= 0) {
            // Exponentiation by squaring avoids an arbitrary exponent limit.
            // Check every multiplication before performing it.
            auto multiply = checkedMultiply;
            long long result = 1;
            long long base = *left;
            unsigned long long exponent = static_cast<unsigned long long>(*right);
            while (exponent > 0) {
                if (exponent & 1ULL) {
                    auto next = multiply(result, base);
                    if (!next) return std::nullopt;
                    result = *next;
                }
                exponent >>= 1ULL;
                if (exponent > 0) {
                    auto square = multiply(base, base);
                    if (!square) return std::nullopt;
                    base = *square;
                }
            }
            return result;
        }
    }
    return std::nullopt;
}

TypePtr TypeChecker::fromTypeNode(const Node* node, bool parameter) {
    if (!node || node->kind != "Type") return errorType();
    auto cached = node_types_.find(node);
    if (cached != node_types_.end()) return cached->second;
    TypePtr result;
    const std::string& name = node->token.lexeme;
    if (name == "array") {
        const Node* sizeNode = child(*node, 0);
        std::optional<std::size_t> size;
        bool validSize = true;
        if (sizeNode && sizeNode->kind != "Omitted") {
            auto value = constantInteger(*sizeNode);
            if (!value || *value <= 0 || static_cast<unsigned long long>(*value) > std::numeric_limits<std::size_t>::max()) {
                report(*sizeNode, Severity::Error, "array size must be a positive integer constant");
                validSize = false;
            } else size = static_cast<std::size_t>(*value);
        } else if (!parameter) {
            report(*node, Severity::Error, "array size is required for a variable type");
            validSize = false;
        }
        TypePtr elementType = fromTypeNode(child(*node, 1), parameter);
        result = validSize && !isError(elementType) ? Type::array(elementType, size) : errorType();
    } else if (name == "function") {
        TypePtr returnType = fromTypeNode(child(*node, 0));
        std::vector<TypePtr> parameters;
        for (std::size_t i = 1; i < node->children.size(); ++i) {
            const Node* param = child(*node, i);
            parameters.push_back(param ? fromTypeNode(child(*param, 0), true) : errorType());
        }
        result = Type::function(returnType, std::move(parameters));
    } else {
        result = primitiveFor(name);
    }
    const_cast<Node&>(*node).inferredType = typeName(result);
    node_types_[node] = result;
    return result;
}

void TypeChecker::check() {
    diagnostics_.clear();
    symbol_types_.clear();
    node_types_.clear();
    declaration_types_.clear();

    for (const auto& symbol : resolver_.symbols()) {
        if (symbol.kind == SymbolKind::Function) continue;
        TypePtr type = fromTypeNode(symbol.type.syntax,
                                    symbol.kind == SymbolKind::Parameter);
        symbol_types_[symbol.id] = type;
        resolver_.setSymbolType(symbol.id, type);
    }

    for (const auto& symbol : resolver_.symbols()) {
        if (symbol.kind != SymbolKind::Function) continue;
        TypePtr canonical;
        for (std::size_t i = 0; i < symbol.signatures.size(); ++i) {
            const auto& declaration = symbol.signatures[i];
            const Node* typeNode = child(*declaration.node, 0);
            TypePtr functionType = fromTypeNode(typeNode);
            declaration_types_[declaration.node] = functionType;
            std::vector<TypePtr> params;
            if (functionType && functionType->kind == TypeKind::Function) params = functionType->parameters;
            resolver_.setFunctionSignatureTypes(symbol.id, i,
                functionType && functionType->kind == TypeKind::Function ? functionType->result : errorType(), params);
            if (!canonical) canonical = functionType;
            else if (!sameType(canonical, functionType, true))
                report(*declaration.node, Severity::Error,
                       "function declaration is incompatible with the previous signature of '" + symbol.name + "'");
        }
        if (canonical) {
            symbol_types_[symbol.id] = canonical;
            resolver_.setSymbolType(symbol.id, canonical);
        }
    }

    
    std::vector<const Node*> pending{&root_};
    while (!pending.empty()) {
        const Node* current = pending.back();
        pending.pop_back();
        if (current->kind == "Type" && current->token.lexeme == "array") {
            const Node* size = child(*current, 0);
            if (size && size->kind != "Omitted") expression(*size);
        }
        for (const auto& nested : current->children) if (nested) pending.push_back(nested.get());
    }

    for (const auto& item : root_.children) {
        if (!item) continue;
        if (item->kind == "VarDecl") declaration(*item);
        else if (item->kind == "FuncDecl") function(*item);
    }
}

void TypeChecker::declaration(const Node& node) {
    const Symbol* symbol = resolver_.symbolFor(node);
    TypePtr declared = symbol ? typeOf(symbol->id) : fromTypeNode(child(node, 0));
    if (child(node, 1)) initializer(*child(node, 1), declared);
}

void TypeChecker::function(const Node& node) {
    auto declared = declaration_types_.find(&node);
    TypePtr functionType = declared == declaration_types_.end()
        ? fromTypeNode(child(node, 0)) : declared->second;
    if (!child(node, 1)) return; // prototype
    TypePtr previous = current_return_type_;
    current_return_type_ = functionType && functionType->kind == TypeKind::Function
        ? functionType->result : errorType();
    const Node& body = *child(node, 1);
    statement(body);
    std::function<bool(const Node&)> containsErrorNode = [&](const Node& candidate) {
        if (candidate.kind == "Error") return true;
        for (const auto& nested : candidate.children)
            if (nested && containsErrorNode(*nested)) return true;
        return false;
    };
    if (current_return_type_ && current_return_type_->kind != TypeKind::Void &&
        !isError(current_return_type_) && !containsErrorNode(body) && !guaranteesReturn(body)) {
        report(body, Severity::Error,
               "non-void function may reach the end without returning a value");
    }
    current_return_type_ = std::move(previous);
}

bool TypeChecker::guaranteesReturn(const Node& node) const {
    if (node.kind == "ReturnStmt") return true;
    if (node.kind == "BlockStmt") {
        for (const auto& item : node.children)
            if (item && guaranteesReturn(*item)) return true;
        return false;
    }
    if (node.kind == "IfStmt") {
        const Node* condition = child(node, 0);
        const Node* thenBranch = child(node, 1);
        const Node* elseBranch = child(node, 2);
        const auto conditionValue = constantBoolean(condition);

        // A constant condition makes exactly one branch reachable. A false
        // condition must therefore use the else branch, when one exists.
        if (conditionValue.has_value()) {
            if (*conditionValue)
                return thenBranch && guaranteesReturn(*thenBranch);
            return elseBranch && guaranteesReturn(*elseBranch);
        }

        return thenBranch && elseBranch &&
               guaranteesReturn(*thenBranch) && guaranteesReturn(*elseBranch);
    }
    if (node.kind == "ForStmt") {
        const Node* condition = child(node, 1);
        const bool hasNoCondition = !condition || condition->kind == "Omitted";
        const bool conditionIsTrue = constantBoolean(condition).value_or(false);
        // There is no break statement in BMinor, so an unconditional loop
        // cannot fall through to the end of the function.
        return hasNoCondition || conditionIsTrue;
    }
    return false;
}

TypePtr TypeChecker::initializer(const Node& node, const TypePtr& expected) {
    if (node.kind == "InitList") {
        if (isError(expected)) {
            for (const auto& item : node.children) if (item) initializer(*item, errorType());
            return remember(node, errorType());
        }
        if (!expected || expected->kind != TypeKind::Array) {
            report(node, Severity::Error, "initializer list requires an array type");
            for (const auto& item : node.children) if (item) expression(*item);
            return remember(node, errorType());
        }
        bool valid = true;
        if (expected->arraySize && node.children.size() != *expected->arraySize) {
            report(node, Severity::Error, "array initializer has " + std::to_string(node.children.size()) +
                   " elements; expected " + std::to_string(*expected->arraySize));
            valid = false;
        }
        for (const auto& item : node.children) if (item) {
            if (isError(initializer(*item, expected->element))) valid = false;
        }
        return remember(node, valid ? expected : errorType());
    }
    TypePtr actual = expression(node);
    if (isError(actual)) return errorType();
    return require(node, actual, expected, "initializer type mismatch") ? actual : errorType();
}

bool TypeChecker::lvalue(const Node& node) const {
    if (node.kind == "Identifier") {
        const Symbol* symbol = resolver_.symbolFor(node);
        return symbol && symbol->kind != SymbolKind::Function;
    }
    if (node.kind == "GroupExpr" && child(node, 0)) return lvalue(*child(node, 0));
    if (node.kind == "IndexExpr" && child(node, 0)) {
        TypePtr base = typeOf(*child(node, 0));
        return base && base->kind == TypeKind::Array;
    }
    return false;
}

TypePtr TypeChecker::expression(const Node& node) {
    if (node.kind == "Error") return remember(node, errorType());
    if (node.kind == "Literal") {
        TypePtr type = errorType();
        switch (node.token.kind) {
            case TokenKind::Integer:
                try {
                    std::size_t used = 0;
                    std::stoll(node.token.lexeme, &used, 10);
                    if (used != node.token.lexeme.size()) throw std::out_of_range("integer literal");
                    type = primitiveFor("integer");
                } catch (...) {
                    report(node, Severity::Error, "integer literal is outside the signed 64-bit range");
                }
                break;
            case TokenKind::Boolean: type = primitiveFor("boolean"); break;
            case TokenKind::Character: type = primitiveFor("char"); break;
            case TokenKind::String: type = primitiveFor("string"); break;
            default: break;
        }
        return remember(node, type);
    }
    if (node.kind == "Identifier") {
        const Symbol* symbol = resolver_.symbolFor(node);
        return remember(node, symbol ? typeOf(symbol->id) : errorType());
    }
    if (node.kind == "GroupExpr")
        return remember(node, child(node, 0) ? expression(*child(node, 0)) : errorType());
    if (node.kind == "UnaryExpr") {
        const Node* operandNode = child(node, 0);
        TypePtr operand;
       
        if (node.token.lexeme == "-" && operandNode && operandNode->kind == "Literal" &&
            operandNode->token.kind == TokenKind::Integer &&
            operandNode->token.lexeme == "9223372036854775808") {
            operand = remember(*operandNode, primitiveFor("integer"));
        } else operand = operandNode ? expression(*operandNode) : errorType();
        if (isError(operand)) return remember(node, errorType());
        const bool valid = node.token.lexeme == "-"
            ? (operandNode && require(*operandNode, operand, primitiveFor("integer"), "unary '-' requires an integer operand"))
            : (operandNode && require(*operandNode, operand, primitiveFor("boolean"), "unary '!' requires a boolean operand"));
        return remember(node, valid
            ? (node.token.lexeme == "-" ? primitiveFor("integer") : primitiveFor("boolean"))
            : errorType());
    }
    if (node.kind == "PostfixExpr") {
        const Node* operandNode = child(node, 0);
        TypePtr operand = operandNode ? expression(*operandNode) : errorType();
        if (isError(operand)) return remember(node, errorType());
        bool valid = true;
        if (operandNode && !lvalue(*operandNode)) {
            report(*operandNode, Severity::Error, "increment/decrement requires an assignable expression");
            valid = false;
        }
        valid = require(node, operand, primitiveFor("integer"), "increment/decrement requires an integer operand") && valid;
        return remember(node, valid ? primitiveFor("integer") : errorType());
    }
    if (node.kind == "IndexExpr") {
        TypePtr base = child(node, 0) ? expression(*child(node, 0)) : errorType();
        TypePtr index = child(node, 1) ? expression(*child(node, 1)) : errorType();
        if (isError(base) || isError(index)) return remember(node, errorType());
        bool validIndex = child(node, 1) &&
            require(*child(node, 1), index, primitiveFor("integer"), "array index must be an integer");
        if (base->kind != TypeKind::Array) {
            report(node, Severity::Error, "indexing requires an array expression");
            return remember(node, errorType());
        }
        return remember(node, validIndex ? base->element : errorType());
    }
    if (node.kind == "CallExpr") {
        TypePtr callee = child(node, 0) ? expression(*child(node, 0)) : errorType();
        std::vector<TypePtr> args;
        for (std::size_t i = 1; i < node.children.size(); ++i)
            args.push_back(node.children[i] ? expression(*node.children[i]) : errorType());
        if (isError(callee)) return remember(node, errorType());
        if (callee->kind != TypeKind::Function) {
            report(node, Severity::Error, "called expression is not a function");
            return remember(node, errorType());
        }
        bool valid = true;
        if (args.size() != callee->parameters.size()) {
            report(node, Severity::Error, "function expects " + std::to_string(callee->parameters.size()) +
                   " arguments, but received " + std::to_string(args.size()));
            valid = false;
        }
        const std::size_t count = std::min(args.size(), callee->parameters.size());
        for (std::size_t i = 0; i < count; ++i) {
            if (isError(args[i])) valid = false;
            else valid = require(*node.children[i + 1], args[i], callee->parameters[i],
                    "argument " + std::to_string(i + 1) + " type mismatch") && valid;
        }
        return remember(node, valid ? callee->result : errorType());
    }
    if (node.kind == "BinaryExpr") {
        const std::string op = node.token.lexeme;
        TypePtr left = child(node, 0) ? expression(*child(node, 0)) : errorType();
        TypePtr right = child(node, 1) ? expression(*child(node, 1)) : errorType();
        if (op == "=") {
            if (isError(left) || isError(right)) return remember(node, errorType());
            bool valid = true;
            if (child(node, 0) && !lvalue(*child(node, 0))) {
                report(*child(node, 0), Severity::Error, "left side of assignment is not assignable");
                valid = false;
            }
            if (child(node, 1))
                valid = require(*child(node, 1), right, left, "assignment type mismatch") && valid;
            return remember(node, valid ? left : errorType());
        }
        if (op == "&&" || op == "||") {
            if (isError(left) || isError(right)) return remember(node, errorType());
            bool validLeft = child(node, 0) && require(*child(node, 0), left, primitiveFor("boolean"), "logical operator requires boolean operands");
            bool validRight = child(node, 1) && require(*child(node, 1), right, primitiveFor("boolean"), "logical operator requires boolean operands");
            return remember(node, validLeft && validRight ? primitiveFor("boolean") : errorType());
        }
        if (op == "==" || op == "!=") {
            if (isError(left) || isError(right)) return remember(node, errorType());

            // Point diagnostics at each operand that is not scalar. If both are
            // non-scalar, both source locations are useful; if both are scalar
            // but have different types, the right operand is the one that
            // conflicts with the left operand's type.
            const bool leftScalar = isScalar(left);
            const bool rightScalar = isScalar(right);
            if (!leftScalar || !rightScalar) {
                if (!leftScalar && child(node, 0))
                    report(*child(node, 0), Severity::Error,
                           "equality operands must have the same scalar type");
                if (!rightScalar && child(node, 1))
                    report(*child(node, 1), Severity::Error,
                           "equality operands must have the same scalar type");
                return remember(node, errorType());
            }
            if (!sameType(left, right)) {
                report(child(node, 1) ? *child(node, 1) : node, Severity::Error,
                       "equality operands must have the same scalar type");
                return remember(node, errorType());
            }
            return remember(node, primitiveFor("boolean"));
        }
        if (op == "<" || op == "<=" || op == ">" || op == ">=") {
            if (isError(left) || isError(right)) return remember(node, errorType());
            bool validLeft = child(node, 0) && require(*child(node, 0), left, primitiveFor("integer"), "relational operator requires integer operands");
            bool validRight = child(node, 1) && require(*child(node, 1), right, primitiveFor("integer"), "relational operator requires integer operands");
            return remember(node, validLeft && validRight ? primitiveFor("boolean") : errorType());
        }
        if (isError(left) || isError(right)) return remember(node, errorType());
        bool validLeft = child(node, 0) && require(*child(node, 0), left, primitiveFor("integer"), "arithmetic operator requires integer operands");
        bool validRight = child(node, 1) && require(*child(node, 1), right, primitiveFor("integer"), "arithmetic operator requires integer operands");
        return remember(node, validLeft && validRight ? primitiveFor("integer") : errorType());
    }
    return remember(node, errorType());
}

void TypeChecker::statement(const Node& node) {
    if (node.kind == "Error" || node.kind == "EmptyStmt") return;
    if (node.kind == "BlockStmt") {
        for (const auto& childNode : node.children) if (childNode) statement(*childNode);
        return;
    }
    if (node.kind == "VarDecl") { declaration(node); return; }
    if (node.kind == "FuncDecl") { function(node); return; }
    if (node.kind == "IfStmt") {
        TypePtr condition = child(node, 0) ? expression(*child(node, 0)) : errorType();
        if (child(node, 0)) require(*child(node, 0), condition, primitiveFor("boolean"), "if condition must be boolean");
        if (child(node, 1)) statement(*child(node, 1));
        if (child(node, 2)) statement(*child(node, 2));
        return;
    }
    if (node.kind == "ForStmt") {
        for (std::size_t i = 0; i < 3; ++i) {
            const Node* part = child(node, i);
            if (!part || part->kind == "Omitted") continue;
            TypePtr type = expression(*part);
            if (i == 1) require(*part, type, primitiveFor("boolean"), "for condition must be boolean");
        }
        if (child(node, 3)) statement(*child(node, 3));
        return;
    }
    if (node.kind == "ReturnStmt") {
        const Node* value = child(node, 0);
        if (!current_return_type_) {
            report(node, Severity::Error, "return statement is outside a function");
            if (value) expression(*value);
        } else if (current_return_type_->kind == TypeKind::Void) {
            if (value) {
                expression(*value);
                report(*value, Severity::Error, "void function cannot return a value");
            }
        } else if (!value) {
            report(node, Severity::Error, "non-void function must return a value");
        } else {
            TypePtr actual = expression(*value);

            // Parentheses are syntactic grouping, not the value whose type is
            // incompatible with the function's return type. Point the
            // diagnostic at the innermost expression so `(true)` highlights
            // `true`, not the opening parenthesis.
            const Node* diagnosticValue = value;
            while (diagnosticValue && diagnosticValue->kind == "GroupExpr" &&
                   child(*diagnosticValue, 0)) {
                diagnosticValue = child(*diagnosticValue, 0);
            }
            require(*diagnosticValue, actual, current_return_type_, "return type mismatch");
        }
        return;
    }
    if (node.kind == "PrintStmt") {
        for (const auto& value : node.children) if (value) {
            TypePtr type = expression(*value);
            if (!isError(type) && !isScalar(type))
                report(*value, Severity::Error, "print accepts only scalar values");
        }
        return;
    }
    if (node.kind == "ExprStmt") {
        if (child(node, 0)) expression(*child(node, 0));
        return;
    }
    expression(node);
}

} 
