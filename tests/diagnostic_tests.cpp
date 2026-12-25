#include "diagnostic_engine.hpp"
#include "lexer.hpp"
#include "parser.hpp"
#include "resolver.hpp"
#include "type_checker.hpp"
#include <iostream>
#include <sstream>
#include <stdexcept>

int main() {
    try {
        DiagnosticEngine engine;
        Diagnostic warning{{"unit.bminor", 3, 4, 2}, "semantic", "unused \"value\""};
        warning.severity = Severity::Warning;
        warning.length = 5;
        Diagnostic error{{"unit.bminor", 9, 20, 1}, "type", "bad\nvalue"};
        error.severity = Severity::Error;
        error.length = 2;
        Diagnostic unknown{{"", 0, 1, 1}, "parser", "missing location"};
        unknown.has_location = false;
        engine.add(warning);
        engine.append({error, unknown});
        if (!engine.hasErrors()) throw std::runtime_error("error severity not detected");
        std::ostringstream json;
        engine.writeJson(json);
        const std::string output = json.str();
        if (output.find("\\\"value\\\"") == std::string::npos) throw std::runtime_error("JSON quote escaping failed");
        if (output.find("bad\\nvalue") == std::string::npos) throw std::runtime_error("JSON newline escaping failed");
        if (output.find("\"file\":null") == std::string::npos || output.find("\"length\":null") == std::string::npos)
            throw std::runtime_error("unknown source range must be null");
        std::ostringstream text;
        engine.writeText(text);
        if (text.str().find("warning [semantic]") == std::string::npos ||
            text.str().find("error [type]") == std::string::npos)
            throw std::runtime_error("text output omitted severity or stage");
        // Repeated reports from multiple analysis passes are collapsed.
        DiagnosticEngine deduplicated;
        deduplicated.add(error);
        deduplicated.add(error);
        deduplicated.append({error, error});
        if (deduplicated.diagnostics().size() != 1)
            throw std::runtime_error("duplicate diagnostics were not suppressed");

        // EOF is a known zero-width source position.
        Lexer eofLexer("main: function void() = {", "eof.bminor");
        Parser eofParser(eofLexer.scan());
        eofParser.parse();
        bool sawZeroWidthEof = false;
        for (const auto& item : eofParser.errors()) {
            if (item.location.file == "eof.bminor" && item.length && *item.length == 0)
                sawZeroWidthEof = true;
        }
        if (!sawZeroWidthEof)
            throw std::runtime_error("EOF parser diagnostic must carry a zero-width length");

        // End-to-end aggregation: phase-one lexical/syntax diagnostics and
        // semantic type diagnostics must share the same report stream.
        const std::string source = R"(
            main: function integer() = {
                x: integer = "wrong";
                print @;
                return false;
            }
        )";
        Lexer lexer(source, "integration.bminor");
        auto tokens = lexer.scan();
        Parser parser(tokens);
        auto tree = parser.parse();
        auto ranges = semantics::rangesFromTokens(*tree, tokens);
        semantics::Resolver resolver(*tree, [&ranges](const Node& node) -> std::optional<semantics::SourceRange> {
            auto found = ranges.find(&node);
            return found == ranges.end() ? std::nullopt : std::optional<semantics::SourceRange>(found->second);
        });
        semantics::TypeChecker checker(*tree, resolver);
        checker.check();
        DiagnosticEngine integrated;
        integrated.append(lexer.errors());
        integrated.append(parser.errors());
        integrated.append(resolver.diagnostics());
        integrated.append(checker.diagnostics());
        bool sawLexer = false, sawParser = false, sawType = false;
        for (const auto& item : integrated.diagnostics()) {
            sawLexer = sawLexer || item.stage == "lexer";
            sawParser = sawParser || item.stage == "parser";
            sawType = sawType || item.stage == "type";
        }
        if (!sawLexer || !sawParser || !sawType)
            throw std::runtime_error("shared report omitted one of the analysis stages");
        std::ostringstream integratedJson;
        integrated.writeJson(integratedJson);
        const std::string integratedOutput = integratedJson.str();
        if (integratedOutput.find("integration.bminor") == std::string::npos ||
            integratedOutput.find("\"severity\"") == std::string::npos ||
            integratedOutput.find("\"column\"") == std::string::npos ||
            integratedOutput.find("\"length\"") == std::string::npos)
            throw std::runtime_error("integrated JSON report omitted required fields");


        // A malformed return expression is already a syntax error. It must not
        // trigger a secondary "may reach the end" diagnostic.
        const std::string malformedReturn = R"(
main: function integer() = {
    return 1 + ;
}
)";
        Lexer malformedLexer(malformedReturn, "malformed-return.bminor");
        auto malformedTokens = malformedLexer.scan();
        Parser malformedParser(malformedTokens);
        auto malformedTree = malformedParser.parse();
        auto malformedRanges = semantics::rangesFromTokens(*malformedTree, malformedTokens);
        semantics::Resolver malformedResolver(*malformedTree,
            [&malformedRanges](const Node& node) -> std::optional<semantics::SourceRange> {
                auto found = malformedRanges.find(&node);
                return found == malformedRanges.end() ? std::nullopt
                    : std::optional<semantics::SourceRange>(found->second);
            });
        semantics::TypeChecker malformedChecker(*malformedTree, malformedResolver);
        malformedChecker.check();
        bool sawMissingReturnCascade = false;
        for (const auto& item : malformedChecker.diagnostics())
            sawMissingReturnCascade = sawMissingReturnCascade ||
                item.message.find("may reach the end without returning") != std::string::npos;
        if (malformedParser.errors().empty() || sawMissingReturnCascade)
            throw std::runtime_error("malformed return should report syntax error without missing-return cascade");

        std::cout << "diagnostic engine and integration checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL: " << error.what() << '\n';
        return 1;
    }
}
