; What C++ adds to c_common.scm.

[
 "catch" "class" "co_await" "co_return" "co_yield" "constinit" "consteval"
 "delete" "explicit" "final" "friend" "mutable" "namespace" "noexcept" "new"
 "override" "private" "protected" "public" "template" "throw" "try" "typename"
 "using" "concept" "requires" "virtual" "operator" "static_assert" "decltype"
 "and" "or" "not" "xor" "and_eq" "or_eq" "not_eq" "bitand" "bitor" "compl"
] @keyword

(this) @keyword
(auto) @type
"nullptr" @constant

((namespace_identifier) @type
 (#match? @type "^[A-Z]"))
(raw_string_literal) @string

(call_expression function: (qualified_identifier name: (identifier) @function))
(call_expression function: (template_function name: (identifier) @function))
(call_expression function: (qualified_identifier name: (template_function name: (identifier) @function)))
(template_method name: (field_identifier) @function)
(function_declarator declarator: (qualified_identifier name: (identifier) @function))
(function_declarator declarator: (field_identifier) @function)
(function_declarator declarator: (destructor_name) @function)
(operator_name) @function
