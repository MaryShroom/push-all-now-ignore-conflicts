; Highlight queries for C and C++ (the part both grammars understand).
; Captures are named like tree-sitter's own (see Token.cpp). When two patterns
; match the same text, the one lower in this file wins.

((identifier) @constant
 (#match? @constant "^[A-Z][A-Z0-9_]+$"))

[
 "break" "case" "const" "continue" "default" "do" "else" "enum" "extern" "for"
 "goto" "if" "inline" "return" "sizeof" "static" "struct" "switch" "typedef"
 "union" "volatile" "while" "register" "restrict" "_Atomic" "_Noreturn"
 "noreturn" "constexpr" "alignas" "alignof" "_Alignas" "_Alignof" "offsetof"
 "thread_local" "_Generic" "asm" "__asm__" "__attribute__" "__declspec"
 "__inline" "__inline__" "__forceinline" "__extension__"
] @keyword

[
 "#define" "#elif" "#elifdef" "#elifndef" "#else" "#endif" "#if" "#ifdef"
 "#ifndef" "#include" "defined"
] @preproc
(preproc_directive) @preproc

[
 "!" "!=" "%" "%=" "&" "&&" "&=" "*" "*=" "+" "++" "+=" "-" "--" "-=" "->" "/"
 "/=" "<" "<<" "<<=" "<=" "=" "==" ">" ">=" ">>" ">>=" "?" "^" "^=" "|" "|="
 "||" "~"
] @operator

(type_identifier) @type
(primitive_type) @type
(sized_type_specifier) @type

(field_identifier) @property
(statement_identifier) @label

(enumerator name: (identifier) @constant)
(preproc_def name: (identifier) @constant)
(preproc_function_def name: (identifier) @function)

(call_expression function: (identifier) @function)
(call_expression function: (field_expression field: (field_identifier) @function))
(function_declarator declarator: (identifier) @function)

(true) @constant
(false) @constant
(null) @constant
(number_literal) @number
(char_literal) @string
(string_literal) @string
(system_lib_string) @string
(escape_sequence) @escape

(comment) @comment
