#pragma once

#include <cstdint>
#include <string_view>

namespace highlight {

// What a piece of text is, as far as colors care. Themes map these to colors.
enum class Token : uint8_t {
    None,
    Keyword,
    Type,
    Function,
    String,
    Escape,
    Number,
    Comment,
    Operator,
    Constant,
    Preprocessor,
    Property,
    Label,
    Heading,  // markup: a title
    Emphasis, // markup: *italic*
    Strong,   // markup: **bold**
    Link,     // markup: addresses, link text and labels
    Count
};

// From the name of a query capture ("keyword.control" is a Keyword). Names
// that mean "nothing special" ("variable", "punctuation") give None.
Token tokenForCapture(std::string_view name);

} // namespace highlight
