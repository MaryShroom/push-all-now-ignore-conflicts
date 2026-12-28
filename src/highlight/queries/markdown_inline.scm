; Highlight query for Markdown, the inline level: what is inside a paragraph,
; heading or table cell. When two patterns match the same text, the one lower in
; this file wins.

(emphasis) @text.emphasis
(strong_emphasis) @text.strong
(strikethrough) @comment

[
 (code_span)
 (link_title)
] @string

[
 (emphasis_delimiter)
 (code_span_delimiter)
] @keyword

[
 (link_text)
 (image_description)
 (link_label)
] @text.reference

[
 (link_destination)
 (uri_autolink)
 (email_autolink)
] @text.uri

[
 (backslash_escape)
 (hard_line_break)
 (entity_reference)
 (numeric_character_reference)
] @string.escape

(html_tag) @comment
