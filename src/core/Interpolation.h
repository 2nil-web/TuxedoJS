#pragma once
#include "core/Json.h"
#include <string>

namespace sm {

// Safe interpolation host used by TuxedoUI documents.
// Only state/values/event paths and small numeric expressions are evaluated.
// No JavaScript, Python or shell code is ever executed here.
struct Interpolation {
    // Renders a JSON value as display text (numbers without trailing .0, JSON for objects).
    static std::string display(const JsonValue& v);
    // Replaces {{...}} placeholders; invalid expressions are kept verbatim.
    static std::string substitute(const std::string& text, const JsonObjectOrdered& state,
                                  const JsonObjectOrdered& values, const JsonObjectOrdered& event);
    // Evaluates a whole value: a lone {{...}} keeps its JSON type, otherwise placeholders are substituted.
    static JsonValue eval(const JsonValue& v, const JsonObjectOrdered& state,
                          const JsonObjectOrdered& values, const JsonObjectOrdered& event);
};

} // namespace sm
