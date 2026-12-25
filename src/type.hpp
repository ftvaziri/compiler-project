#pragma once

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace semantics {

enum class TypeKind {
    Integer, Boolean, Character, String, Void,
    Array, Function, Error, Unknown
};


struct Type;
using TypePtr = std::shared_ptr<const Type>;

struct Type {
    TypeKind kind = TypeKind::Unknown;
    TypePtr element;
    std::optional<std::size_t> arraySize;
    TypePtr result;
    std::vector<TypePtr> parameters;

    static TypePtr primitive(TypeKind kind);
    static TypePtr array(TypePtr element, std::optional<std::size_t> size);
    static TypePtr function(TypePtr result, std::vector<TypePtr> parameters);
};

TypePtr errorType();
TypePtr unknownType();
bool sameType(const TypePtr& left, const TypePtr& right,
              bool unsizedArrayIsWildcard = false);

              
bool isAssignableType(const TypePtr& actual, const TypePtr& expected);
std::string typeName(const TypePtr& type);
bool isScalar(const TypePtr& type);
bool isError(const TypePtr& type);

} 
