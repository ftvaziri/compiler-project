#include "hover.hpp"

#include <iostream>
#include <string>

int main() {
    const std::string source =
        "x: integer = 1;\n"
        "f: function void() = { x: boolean = true; print x; }\n"
        "g: function void() = { print x; }\n";

    Analysis analysis(source, "hover.bminor");

    auto typeAt = [&](std::size_t offset) {
        auto info = hoverAt(analysis, Location{"hover.bminor", offset, 1, 1});
        return info ? info->type : std::string("none");
    };

    const auto inner = source.find("print x") + 6;
    const auto outer = source.rfind("print x") + 6;

    if (typeAt(inner) != "boolean" || typeAt(outer) != "integer") {
        std::cerr << "hover picked the wrong declaration\n";
        return 1;
    }
    return 0;
}