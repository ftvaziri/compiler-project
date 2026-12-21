#pragma once

#include "diagnostic.hpp"
#include <vector>

class DiagnosticEngine {
public:
    void add(const Diagnostic& diagnostic);
    void append(const std::vector<Diagnostic>& diagnostics);
    const std::vector<Diagnostic>& diagnostics() const { return diagnostics_; }
    bool hasErrors() const;
    void writeText(std::ostream& out) const;
    void writeJson(std::ostream& out) const;

private:
    std::vector<Diagnostic> diagnostics_;
};
