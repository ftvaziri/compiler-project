#include "completion.hpp"

#include <iostream>
#include <string>
#include <algorithm>
#include <vector>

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

                // An empty 'wanted' means no suggestions at all.
        if (wanted.empty() ? items.empty()
                           : items.size() == 1 && items[0].label == wanted) {
            return true;
        }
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

        // A parenthesized callee is still a call.
    ok = check("(f)(|);\n}", "alpha") && ok;
    ok = check("((f))(alpha, |);\n}", "beta") && ok;

    // An unfinished call ends with its statement.
    ok = check("f((alpha;\nprint bet|\n}", "beta") && ok;
    ok = check("f(alpha\nprint bet|\n}", "beta") && ok;

    // No suggestions inside comments or literals.
    ok = check("// alp|\n}", "") && ok;
    ok = check("/* alp| */\n}", "") && ok;
    ok = check("print \"alp|\";\n}", "") && ok;
    ok = check("print \"alp|", "") && ok;
    ok = check("/* x */alp|\n}", "alpha") && ok;

    // Array arguments: only an unsized parameter accepts any size.
    const std::string arrays =
        "anySize: function void(p: array [] integer) = {}\n"
        "three: function void(p: array [3] integer) = {}\n"
        "nested: function void(p: array [] array [2] integer) = {}\n"
        "g: function void(open: array [] integer) = {\n"
        "small: array [3] integer;\n"
        "large: array [4] integer;\n"
        "flags: array [3] boolean;\n"
        "grid: array [5] array [2] integer;\n"
        "wide: array [5] array [4] integer;\n";

    const auto checkArrays = [&](const std::string& call,
                                 std::vector<std::string> wanted) {
        std::string source = arrays + call + "\n}";
        const auto cursor = source.find('|');
        source.erase(cursor, 1);

        Analysis analysis(source, "a.bminor");
        std::vector<std::string> labels;
        for (const auto& item :
             completeAt(analysis, Location{"a.bminor", cursor, 1, 1})) {
            labels.push_back(item.label);
        }

        std::sort(labels.begin(), labels.end());
        std::sort(wanted.begin(), wanted.end());
        if (labels == wanted) return true;
        std::cerr << "wrong suggestions for: " << call << '\n';
        return false;
    };

    ok = checkArrays("anySize(|);", {"open", "small", "large"}) && ok;
    ok = checkArrays("three(|);", {"small"}) && ok;
    ok = checkArrays("nested(|);", {"grid"}) && ok;

    return ok ? 0 : 1;
}