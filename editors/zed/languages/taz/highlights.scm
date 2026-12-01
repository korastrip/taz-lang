; Taz syntax highlighting.
; Zed applies the last matching pattern, so general rules come first and
; specific ones after.

; Identifiers ------------------------------------------------------------------

(identifier) @variable

((identifier) @constant
  (#match? @constant "^[A-Z][A-Z0-9_]+$"))

(field_identifier) @property

(type_identifier) @type

((type_identifier) @type.builtin
  (#any-of? @type.builtin "int" "float" "bool" "str" "void" "ptr" "range"))

(self) @variable.special
(self_parameter) @variable.special

(parameter name: (identifier) @variable.parameter)

(scoped_type module: (identifier) @namespace)

; Declarations -----------------------------------------------------------------

(function_declaration name: (identifier) @function)
(receiver_type name: (type_identifier) @type)

(enum_variant name: (identifier) @variant)

(let_declaration name: (identifier) @variable)

; Calls ------------------------------------------------------------------------

(call_expression function: (identifier) @function)

(call_expression
  function: (member_expression member: (field_identifier) @function.method))

; `int(x)`, `float(x)`, `str(x)` conversions and builtin functions.
(call_expression
  function: (identifier) @function.builtin
  (#any-of? @function.builtin "len" "print" "ok" "err" "int" "float" "str" "bool"))

; `Shape.circle(1.0)`: capitalized receiver means an enum construction.
(call_expression
  function: (member_expression
    object: (identifier) @type
    member: (field_identifier) @variant)
  (#match? @type "^[A-Z]"))

(member_expression
  object: (identifier) @type
  member: (field_identifier) @variant
  (#match? @type "^[A-Z]"))

; Patterns ---------------------------------------------------------------------

(variant_pattern name: (identifier) @variant)

((variant_pattern name: (identifier) @function.builtin)
  (#any-of? @function.builtin "ok" "err"))

(wildcard_pattern) @variable.special

; Keywords ---------------------------------------------------------------------

[
  "fn"
  "let"
  "struct"
  "enum"
  "type"
  (visibility)
  (extern)
  "unsafe"
] @keyword

[
  "if"
  "else"
  "while"
  "for"
  "in"
  "match"
  "return"
  "try"
  (break_statement)
  (continue_statement)
] @keyword

[
  "@imp"
  "@impc"
] @preproc

(shebang) @preproc

; Literals ---------------------------------------------------------------------

[
  (true)
  (false)
] @boolean

(none) @constant.builtin

(integer) @number
(float) @number

(string) @string
(escape_sequence) @string.escape

(import_directive path: (string) @string.special)

(interpolation
  "{" @punctuation.special
  "}" @punctuation.special) @embedded

[
  (line_comment)
  (block_comment)
] @comment

((line_comment) @comment.doc
  (#match? @comment.doc "^///"))

; Operators and punctuation ----------------------------------------------------

[
  "+" "-" "*" "/" "%"
  "+%" "-%" "*%"
  "==" "!=" "<" "<=" ">" ">="
  "&&" "||" "!"
  "&" "|" "^" "<<" ">>" "~"
  "=" "+=" "-=" "*=" "/=" "%="
  "+%=" "-%=" "*%=" "&=" "|=" "^=" "<<=" ">>="
  "..." "..<"
  "->" "=>"
] @operator

(optional_type "?" @operator)
(result_type "!" @operator)
(variadic_parameter) @operator

["(" ")" "[" "]" "{" "}"] @punctuation.bracket

(interpolation
  "{" @punctuation.special
  "}" @punctuation.special)

["," "." ":"] @punctuation.delimiter
