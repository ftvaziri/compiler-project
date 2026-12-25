#include "diagnostic_engine.hpp"
#include <ostream>
#include <algorithm>

namespace {
const char* severityName(Severity severity) {
    switch (severity) {
        case Severity::Error: return "error";
        case Severity::Warning: return "warning";
        case Severity::Info: return "info";
    }
    return "error";
}
void jsonString(std::ostream& out, const std::string& value) {
    out << '"';
    for (unsigned char c : value) {
        switch (c) {
            case '"': out << "\\\""; break;
            case '\\': out << "\\\\"; break;
            case '\b': out << "\\b"; break;
            case '\f': out << "\\f"; break;
            case '\n': out << "\\n"; break;
            case '\r': out << "\\r"; break;
            case '\t': out << "\\t"; break;
            default:
                if (c < 0x20) {
                    const char* hex = "0123456789abcdef";
                    out << "\\u00" << hex[c >> 4] << hex[c & 0x0f];
                } else out << static_cast<char>(c);
        }
    }
    out << '"';
}
}

namespace {
bool sameDiagnostic(const Diagnostic& a, const Diagnostic& b) {
    return a.severity == b.severity && a.stage == b.stage && a.message == b.message &&
           a.has_location == b.has_location &&
           (!a.has_location || (a.location.file == b.location.file &&
             a.location.offset == b.location.offset && a.location.line == b.location.line &&
             a.location.column == b.location.column)) &&
           a.length == b.length;
}
}

void DiagnosticEngine::add(const Diagnostic& diagnostic) {
    const auto duplicate = std::find_if(diagnostics_.begin(), diagnostics_.end(),
        [&](const Diagnostic& existing) { return sameDiagnostic(existing, diagnostic); });
    if (duplicate == diagnostics_.end()) diagnostics_.push_back(diagnostic);
}
void DiagnosticEngine::append(const std::vector<Diagnostic>& diagnostics) {
    for (const auto& diagnostic : diagnostics) add(diagnostic);
}
bool DiagnosticEngine::hasErrors() const {
    for (const auto& diagnostic : diagnostics_)
        if (diagnostic.severity == Severity::Error) return true;
    return false;
}
void DiagnosticEngine::writeText(std::ostream& out) const {
    for (const auto& diagnostic : diagnostics_) {
        if (diagnostic.has_location) {
            out << diagnostic.location.file << ':' << diagnostic.location.line << ':'
                << diagnostic.location.column;
        } else out << "<unknown>";
        out << ": " << severityName(diagnostic.severity) << " [" << diagnostic.stage << "]: "
            << diagnostic.message;
        if (diagnostic.length) out << " (length " << *diagnostic.length << ')';
        out << '\n';
    }
}
void DiagnosticEngine::writeJson(std::ostream& out) const {
    out << "[\n";
    for (std::size_t i = 0; i < diagnostics_.size(); ++i) {
        const auto& d = diagnostics_[i];
        out << "  {\"severity\":"; jsonString(out, severityName(d.severity));
        out << ",\"stage\":"; jsonString(out, d.stage);
        out << ",\"message\":"; jsonString(out, d.message);
        out << ",\"file\":";
        if (d.has_location) jsonString(out, d.location.file); else out << "null";
        out << ",\"line\":";
        if (d.has_location) out << d.location.line; else out << "null";
        out << ",\"column\":";
        if (d.has_location) out << d.location.column; else out << "null";
        out << ",\"length\":";
        if (d.length) out << *d.length; else out << "null";
        out << '}' << (i + 1 == diagnostics_.size() ? "\n" : ",\n");
    }
    out << "]\n";
}
