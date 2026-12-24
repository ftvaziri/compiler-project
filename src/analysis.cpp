#include "analysis.hpp"
#include "type_checker.hpp"
#include "diagnostic_engine.hpp"

#include <utility>

Analysis::Analysis(std::string source, std::string file)
    : source_(std::move(source)),
      file_(std::move(file)) {

    // 1. Lexing
    Lexer lexer(source_, file_);
    tokens_ = lexer.scan();

    diagnostics_.insert(
        diagnostics_.end(),
        lexer.errors().begin(),
        lexer.errors().end()
    );

    // 2. Parsing
    Parser parser(tokens_);
    tree_ = parser.parse();

    diagnostics_.insert(
        diagnostics_.end(),
        parser.errors().begin(),
        parser.errors().end()
    );

    // 3. Build AST source ranges
    ranges_ = semantics::rangesFromTokens(*tree_, tokens_);

    // 4. Create Resolver with access to source ranges
    semantics::RangeProvider rangeProvider =
        [this](const Node& node)
        -> std::optional<semantics::SourceRange> {

            auto it = ranges_.find(&node);

            if (it == ranges_.end()) {
                return std::nullopt;
            }

            return it->second;
        };

    resolver_ = std::make_unique<semantics::Resolver>(
        *tree_,
        std::move(rangeProvider)
    );

    // 5. Collect semantic diagnostics
    diagnostics_.insert(
        diagnostics_.end(),
        resolver_->diagnostics().begin(),
        resolver_->diagnostics().end()
    );

    // 6. Type checking
    semantics::TypeChecker typeChecker(*tree_, *resolver_);
    typeChecker.check();

    diagnostics_.insert(
        diagnostics_.end(),
        typeChecker.diagnostics().begin(),
        typeChecker.diagnostics().end()
    );

    // Keep the public analysis result free of duplicate reports as well.
    DiagnosticEngine uniqueDiagnostics;
    uniqueDiagnostics.append(diagnostics_);
    diagnostics_ = uniqueDiagnostics.diagnostics();
}