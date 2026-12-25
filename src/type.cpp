#include "type.hpp"
#include <sstream>

namespace semantics {
namespace {
TypePtr make(TypeKind kind) {
    auto value = std::make_shared<Type>();
    value->kind = kind;
    return value;
}
}

TypePtr Type::primitive(TypeKind kind) { return make(kind); }
TypePtr Type::array(TypePtr element, std::optional<std::size_t> size) {
    auto value = std::make_shared<Type>();
    value->kind = TypeKind::Array;
    value->element = std::move(element);
    value->arraySize = size;
    return value;
}
TypePtr Type::function(TypePtr result, std::vector<TypePtr> parameters) {
    auto value = std::make_shared<Type>();
    value->kind = TypeKind::Function;
    value->result = std::move(result);
    value->parameters = std::move(parameters);
    return value;
}

TypePtr errorType() { static const TypePtr value = make(TypeKind::Error); return value; }
TypePtr unknownType() { static const TypePtr value = make(TypeKind::Unknown); return value; }
bool isError(const TypePtr& type) { return !type || type->kind == TypeKind::Error || type->kind == TypeKind::Unknown; }

bool sameType(const TypePtr& a, const TypePtr& b, bool wildcard) {
    if (!a || !b) return false;
    if (a->kind == TypeKind::Error || b->kind == TypeKind::Error ||
        a->kind == TypeKind::Unknown || b->kind == TypeKind::Unknown) return true;
    if (a->kind != b->kind) return false;
    if (a->kind == TypeKind::Array) {
        if (!sameType(a->element, b->element, wildcard)) return false;
        if (wildcard && (!a->arraySize || !b->arraySize)) return true;
        return a->arraySize == b->arraySize;
    }
    if (a->kind == TypeKind::Function) {
        if (!sameType(a->result, b->result, wildcard) || a->parameters.size() != b->parameters.size()) return false;
        for (std::size_t i = 0; i < a->parameters.size(); ++i)
            if (!sameType(a->parameters[i], b->parameters[i], wildcard)) return false;
    }
    return true;
}

bool isAssignableType(const TypePtr& actual, const TypePtr& expected) {
    if (!actual || !expected) return false;
    
    
    if (actual->kind == TypeKind::Error || actual->kind == TypeKind::Unknown ||
        expected->kind == TypeKind::Error || expected->kind == TypeKind::Unknown)
        return true;
    if (actual->kind != expected->kind) return false;

    if (actual->kind == TypeKind::Array) {
        if (!isAssignableType(actual->element, expected->element)) return false;
       
        
        if (!expected->arraySize) return true;
        return actual->arraySize && actual->arraySize == expected->arraySize;
    }

   
    
    return sameType(actual, expected, false);
}

std::string typeName(const TypePtr& type) {
    if (!type) return "<unknown>";
    switch (type->kind) {
        case TypeKind::Integer: return "integer";
        case TypeKind::Boolean: return "boolean";
        case TypeKind::Character: return "char";
        case TypeKind::String: return "string";
        case TypeKind::Void: return "void";
        case TypeKind::Error: return "<error>";
        case TypeKind::Unknown: return "<unknown>";
        case TypeKind::Array:
            return "array[" + (type->arraySize ? std::to_string(*type->arraySize) : "") + "] " + typeName(type->element);
        case TypeKind::Function: {
            std::ostringstream out;
            out << "function " << typeName(type->result) << '(';
            for (std::size_t i = 0; i < type->parameters.size(); ++i) {
                if (i) out << ", ";
                out << typeName(type->parameters[i]);
            }
            out << ')';
            return out.str();
        }
    }
    return "<unknown>";
}

bool isScalar(const TypePtr& type) {
    if (!type) return false;
    return type->kind == TypeKind::Integer || type->kind == TypeKind::Boolean ||
           type->kind == TypeKind::Character || type->kind == TypeKind::String;
}

} 
