#include "Token.h"

namespace highlight {

Token tokenForCapture(std::string_view name)
{
    // Only the part before the first dot picks the token: function.builtin
    // is a Function, keyword.return a Keyword.
    const std::string_view head = name.substr(0, name.find('.'));
    const std::string_view rest = name.size() > head.size() ? name.substr(head.size() + 1) : std::string_view();
    if (head == "keyword" || head == "conditional" || head == "repeat" || head == "exception")
        return Token::Keyword;
    if (head == "type")
        return Token::Type;
    if (head == "function" || head == "method")
        return Token::Function;
    if (head == "string")
        return rest == "escape" ? Token::Escape : Token::String;
    if (head == "escape")
        return Token::Escape;
    if (head == "number" || head == "float")
        return Token::Number;
    if (head == "comment")
        return Token::Comment;
    if (head == "operator")
        return Token::Operator;
    if (head == "constant" || head == "boolean")
        return Token::Constant;
    if (head == "preproc" || head == "include" || head == "macro")
        return Token::Preprocessor;
    if (head == "property" || head == "field")
        return Token::Property;
    if (head == "label")
        return Token::Label;
    if (head == "variable" && rest == "builtin")
        return Token::Keyword;
    return Token::None;
}

} // namespace highlight
