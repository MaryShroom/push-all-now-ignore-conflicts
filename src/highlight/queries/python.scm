; Highlight query for Python. When two patterns match the same text, the one
; lower in this file wins, so general rules come first.

(string) @string

; What is inside {} in an f-string is code, not string.
(interpolation) @none

((identifier) @type
 (#match? @type "^[A-Z]"))

((identifier) @constant
 (#match? @constant "^[A-Z][A-Z0-9_]+$"))

((identifier) @variable.builtin
 (#match? @variable.builtin "^(self|cls)$"))

(class_definition name: (identifier) @type)
(function_definition name: (identifier) @function)
(type (identifier) @type)

(attribute attribute: (identifier) @property)

(call function: (identifier) @function)
(call function: (attribute attribute: (identifier) @function))

((call function: (identifier) @function)
 (#match? @function "^[A-Z]"))

(decorator "@" @function)
(decorator (identifier) @function)
(decorator (attribute) @function)
(decorator (call function: (identifier) @function))
(decorator (call function: (attribute) @function))

[
 (none)
 (true)
 (false)
] @constant

[
 (integer)
 (float)
] @number

[
 "-" "-=" "!=" "*" "**" "**=" "*=" "/" "//" "//=" "/=" "&" "&=" "%" "%=" "^" "^="
 "+" "->" "+=" "<" "<<" "<<=" "<=" "<>" "=" ":=" "==" ">" ">=" ">>" ">>=" "|" "|="
 "~" "@=" "and" "in" "is" "not" "or" "is not" "not in"
] @operator

[
 "as" "assert" "async" "await" "break" "class" "continue" "def" "del" "elif" "else"
 "except" "finally" "for" "from" "global" "if" "import" "lambda" "nonlocal" "pass"
 "raise" "return" "try" "while" "with" "yield" "match" "case" "type"
] @keyword

(escape_sequence) @string.escape

; A string standing alone on a line is a docstring or a note to the reader.
(expression_statement (string) @comment)

(comment) @comment
