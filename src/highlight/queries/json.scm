; Highlight query for JSON (and JSON with comments). When two patterns match the
; same text, the one lower in this file wins.

(string) @string
(escape_sequence) @string.escape

; Object keys: blue, so they stand apart from string values.
(pair key: (string) @constant)

(number) @number

[
 (null)
 (true)
 (false)
] @keyword

(comment) @comment
