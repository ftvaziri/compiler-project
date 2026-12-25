#include "completion.hpp"

#include <iostream>
#include <string>

int main() {
    const std::string head =
        "f: function void(q: integer, z: boolean) = {}\n"
        "main: function void() = {\n"
        "alpha: integer = 1;\n"
        "beta: boolean = true;\n";

    const auto check = [&](std::string body, const std::string& wanted) {
        std::string source = head + body;
        const auto cursor = source.find('|');
        source.erase(cursor, 1);

        Analysis analysis(source, "a.bminor");
        const auto items =
            completeAt(analysis, Location{"a.bminor", cursor, 1, 1});

        if (items.size() == 1 && items[0].label == wanted) return true;
        std::cerr << "wrong suggestions for: " << body << '\n';
        return false;
    };

    bool ok = check("f( |);\n}", "alpha");
    ok = check("f(alpha, |);\n}", "beta") && ok;
    ok = check("f(|", "alpha") && ok;
    ok = check("f(f(alpha, |), beta);\n}", "beta") && ok;
    ok = check("f((|), beta);\n}", "alpha") && ok;

    // Locals stay visible in an unfinished function at end of file.
    ok = check("alp|", "alpha") && ok;
    ok = check("alp|\n", "alpha") && ok;

    // Parameters may have a function type.
    ok = check("g: function void(cb: fun|", "function") && ok;

    return ok ? 0 : 1;
}