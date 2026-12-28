; Highlight query for CMake. Captures are named like tree-sitter's own (see
; Token.cpp). When two patterns match the same text, the one lower in this file wins.

(quoted_argument) @string
(bracket_argument) @string

; Keywords of the call: PUBLIC, STATIC, REQUIRED, ...
((unquoted_argument) @constant
 (#match? @constant "^[A-Z][A-Z0-9_]+$"))

((unquoted_argument) @number
 (#match? @number "^[0-9]+([.][0-9]+)*$"))

((unquoted_argument) @constant
 (#match? @constant "^(ON|OFF|YES|NO|TRUE|FALSE|Y|N|IGNORE|NOTFOUND)$"))

(escape_sequence) @string.escape

; The name of a variable in ${NAME}, $ENV{NAME} and $CACHE{NAME}.
(variable) @property

[
 (line_comment)
 (bracket_comment)
] @comment

(normal_command (identifier) @function)

[
 (function) (endfunction) (macro) (endmacro) (block) (endblock)
 (if) (elseif) (else) (endif)
 (foreach) (endforeach) (while) (endwhile)
] @keyword

(normal_command
 (identifier) @keyword
 (#match? @keyword "^([cC][oO][nN][tT][iI][nN][uU][eE]|[bB][rR][eE][aA][kK]|[rR][eE][tT][uU][rR][nN])$"))

; Words that mean something inside if() / elseif() / while().
(if_command
 (argument_list (argument) @operator
  (#any-of? @operator
   "NOT" "AND" "OR" "COMMAND" "POLICY" "TARGET" "TEST" "DEFINED" "IN_LIST" "EXISTS"
   "IS_NEWER_THAN" "IS_DIRECTORY" "IS_SYMLINK" "IS_ABSOLUTE" "MATCHES" "LESS" "GREATER"
   "EQUAL" "LESS_EQUAL" "GREATER_EQUAL" "STRLESS" "STRGREATER" "STREQUAL" "STRLESS_EQUAL"
   "STRGREATER_EQUAL" "VERSION_LESS" "VERSION_GREATER" "VERSION_EQUAL" "VERSION_LESS_EQUAL"
   "VERSION_GREATER_EQUAL")))

(elseif_command
 (argument_list (argument) @operator
  (#any-of? @operator
   "NOT" "AND" "OR" "COMMAND" "POLICY" "TARGET" "TEST" "DEFINED" "IN_LIST" "EXISTS"
   "IS_NEWER_THAN" "IS_DIRECTORY" "IS_SYMLINK" "IS_ABSOLUTE" "MATCHES" "LESS" "GREATER"
   "EQUAL" "LESS_EQUAL" "GREATER_EQUAL" "STRLESS" "STRGREATER" "STREQUAL" "STRLESS_EQUAL"
   "STRGREATER_EQUAL" "VERSION_LESS" "VERSION_GREATER" "VERSION_EQUAL" "VERSION_LESS_EQUAL"
   "VERSION_GREATER_EQUAL")))

(while_command
 (argument_list (argument) @operator
  (#any-of? @operator
   "NOT" "AND" "OR" "COMMAND" "POLICY" "TARGET" "TEST" "DEFINED" "IN_LIST" "EXISTS"
   "IS_NEWER_THAN" "IS_DIRECTORY" "IS_SYMLINK" "IS_ABSOLUTE" "MATCHES" "LESS" "GREATER"
   "EQUAL" "LESS_EQUAL" "GREATER_EQUAL" "STRLESS" "STRGREATER" "STREQUAL" "STRLESS_EQUAL"
   "STRGREATER_EQUAL" "VERSION_LESS" "VERSION_GREATER" "VERSION_EQUAL" "VERSION_LESS_EQUAL"
   "VERSION_GREATER_EQUAL")))

; The name given to function() and macro().
(function_command
 (function)
 (argument_list . (argument) @function))
(macro_command
 (macro)
 (argument_list . (argument) @function))
