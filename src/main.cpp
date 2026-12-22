#include "highlighter.hpp"
#include "diagnostic_engine.hpp"
#include "resolver.hpp"
#include "type_checker.hpp"
#include "lexer.hpp"
#include "parser.hpp"
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <iterator>
#include "analysis.hpp"
#include "completion.hpp"
#include "hover.hpp"

namespace {
void usage(std::ostream& out) {
    out << "Usage: bminor [--ansi|--tokens|--ast|--check] source.bminor\n"
        << "       bminor --html output.html source.bminor\n"
        << "       bminor --json output.json source.bminor\n"
        << "       bminor --complete source.bminor line column\n"
        << "       bminor --hover source.bminor line column\n";
}

std::string visible(const std::string& text) {
    std::string result;
    for (unsigned char c : text) {
        if (c == '\n') result += "\\n";
        else if (c == '\r') result += "\\r";
        else if (c == '\t') result += "\\t";
        else if (c == '\0') result += "\\0";
        else result += static_cast<char>(c);
    }
    return result;
}

Location locationFromLineColumn(
    const std::string& source,
    const std::string& file,
    std::size_t line,
    std::size_t column
) {
    if (line == 0 || column == 0) {
        throw std::runtime_error("line and column must be greater than zero");
    }

    std::size_t offset = 0;
    std::size_t currentLine = 1;

    while (currentLine < line && offset < source.size()) {
        if (source[offset] == '\n') {
            ++currentLine;
        }
        ++offset;
    }

    if (currentLine != line) {
        throw std::runtime_error("line is out of range");
    }

    std::size_t currentColumn = 1;

    while (currentColumn < column &&
           offset < source.size() &&
           source[offset] != '\n') {
        ++offset;
        ++currentColumn;
    }

    if (currentColumn != column) {
        throw std::runtime_error("column is out of range");
    }

    return Location{file, offset, line, column};
}
}

int main(int argc, char* argv[]) {
    try {
        std::string mode = "--ansi";
        std::string inputPath;
        std::string outputPath;
        std::string lineArg;
        std::string columnArg;
        if (argc == 2 && std::string(argv[1]) == "--help") {
            usage(std::cout);
            return 0;
        }
        else if (argc == 5 &&
                (std::string(argv[1]) == "--complete" ||
                std::string(argv[1]) == "--hover")) {
            mode = argv[1];
            inputPath = argv[2];
            lineArg = argv[3];
            columnArg = argv[4];
        }
        else if (argc == 2 && std::string(argv[1]).rfind("--", 0) != 0) {
            inputPath = argv[1];
        }
        else if (argc == 3) {
            mode = argv[1];
            inputPath = argv[2];
        }
        else if (argc == 4 &&
                (std::string(argv[1]) == "--html" ||
                std::string(argv[1]) == "--json")) {
            mode = argv[1];
            outputPath = argv[2];
            inputPath = argv[3];
        }
        else {
            usage(std::cerr);
            return 2;
        }
        if (mode != "--ansi" && mode != "--tokens" && mode != "--ast" && mode != "--check" &&
            mode != "--html" && mode != "--json" && mode != "--complete" && mode != "--hover") {
            usage(std::cerr);
            return 2;
        }
        if ((mode == "--html" || mode == "--json") && outputPath.empty()) { usage(std::cerr); return 2; }
        std::ifstream input(inputPath, std::ios::binary);
        if (!input) throw std::runtime_error("cannot open input file: " + inputPath);
        std::string source((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
        if (input.bad()) throw std::runtime_error("cannot read input file: " + inputPath);
        Analysis analysis(source, inputPath);

        const auto& tokens = analysis.tokens();
        const auto& tree = analysis.tree();
        const auto& diagnostics = analysis.diagnostics();

        DiagnosticEngine diagnosticEngine;
        diagnosticEngine.append(diagnostics);
        diagnosticEngine.writeText(std::cerr);

        if (mode == "--complete") {
            auto location = locationFromLineColumn(
                source, inputPath,
                std::stoull(lineArg),
                std::stoull(columnArg)
            );

            auto items = completeAt(analysis, location);

            for (const auto& item : items) {
                std::cout << item.label << "\t"
                        << item.kind << "\t"
                        << item.detail << '\n';
            }
        }
        else if (mode == "--hover") {
            auto location = locationFromLineColumn(
                source, inputPath,
                std::stoull(lineArg),
                std::stoull(columnArg)
            );

            auto result = hoverAt(analysis, location);

            if (result) {
                std::cout << "Name: " << result->name << '\n'
                          << "Kind: " << result->kind << '\n';
                if (result->signature.empty()) {
                        std::cout << "Type: " << result->type << '\n';
                } else {
                        std::cout << "Signature: " << result->signature << '\n';
                }
                std::cout << "Declared at: " << result->file << ':'
                          << result->location.line << ':'
                          << result->location.column << '\n';
            }
            else {
                std::cout << "No symbol at this position\n";
            }
        } else if (mode == "--tokens") {
            for (const auto& token : tokens) {
                std::cout << token.location.file << ':' << token.location.line << ':' << token.location.column
                          << ' ' << tokenName(token.kind) << ' ' << std::quoted(visible(token.lexeme)) << '\n';
            }
        } else if (mode == "--ast") printAst(tree, std::cout);
        else if (mode == "--json") {
            if (std::filesystem::exists(outputPath) && std::filesystem::equivalent(inputPath, outputPath))
                throw std::runtime_error("output file must differ from input file");
            std::ofstream output(outputPath, std::ios::binary);
            if (!output) throw std::runtime_error("cannot open output file: " + outputPath);
            diagnosticEngine.writeJson(output);
            output.close();
            if (!output) throw std::runtime_error("cannot write output file: " + outputPath);
        } else if (mode != "--check") {
            auto styles = classify(tokens, tree, diagnostics);
            if (mode == "--ansi") writeAnsi(tokens, styles, std::cout);
            else {
                if (std::filesystem::exists(outputPath) && std::filesystem::equivalent(inputPath, outputPath)) {
                    throw std::runtime_error("output file must differ from input file");
                }
                std::ofstream output(outputPath, std::ios::binary);
                if (!output) throw std::runtime_error("cannot open output file: " + outputPath);
                writeHtml(tokens, styles, output);
                output.close();
                if (!output) throw std::runtime_error("cannot write output file: " + outputPath);
            }
        }
        if (!std::cout) throw std::runtime_error("cannot write standard output");
        return diagnosticEngine.hasErrors() ? 1 : 0;
    } catch (const std::exception& error) {
        std::cerr << "bminor: " << error.what() << '\n';
        return 2;
    }
}
