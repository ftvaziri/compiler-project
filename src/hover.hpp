#pragma once

#include "analysis.hpp"

#include <optional>
#include <string>

struct HoverInfo {
    std::string name;
    std::string kind;
    std::string file;
    Location location;
    std::string type;
    std::string signature;
};

std::optional<HoverInfo> hoverAt(
    const Analysis& analysis,
    const Location& position
);