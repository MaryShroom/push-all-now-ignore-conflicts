; Highlight query for Markdown, the block level: headings, fences, lists, quotes.
; The text inside paragraphs is parsed again with markdown_inline.scm. When two
; patterns match the same text, the one lower in this file wins.

(atx_heading) @text.title
(setext_heading) @text.title

[
 (fenced_code_block)
 (indented_code_block)
] @string

(info_string) @label
(fenced_code_block_delimiter) @keyword

[
 (list_marker_plus)
 (list_marker_minus)
 (list_marker_star)
 (list_marker_dot)
 (list_marker_parenthesis)
 (task_list_marker_checked)
 (task_list_marker_unchecked)
 (thematic_break)
 (block_quote_marker)
 (block_continuation)
] @keyword

[
 (atx_h1_marker) (atx_h2_marker) (atx_h3_marker)
 (atx_h4_marker) (atx_h5_marker) (atx_h6_marker)
 (setext_h1_underline) (setext_h2_underline)
] @keyword

(link_label) @text.reference
(link_destination) @text.uri
(link_title) @string

[
 (pipe_table_delimiter_row)
 (pipe_table_delimiter_cell)
] @comment

(backslash_escape) @string.escape

[
 (minus_metadata)
 (plus_metadata)
 (html_block)
] @comment
