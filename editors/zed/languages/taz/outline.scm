(function_declaration
  (visibility)? @context
  (extern)? @context
  "fn" @context
  receiver: (receiver_type)? @name
  "."? @name
  name: (identifier) @name
  parameters: (parameters
    "(" @context.extra
    ")" @context.extra)) @item

(struct_declaration
  (visibility)? @context
  "struct" @context
  name: (type_identifier) @name) @item

(field_declaration
  name: (field_identifier) @name) @item

(enum_declaration
  (visibility)? @context
  "enum" @context
  name: (type_identifier) @name) @item

(enum_variant
  name: (identifier) @name) @item

(type_declaration
  (visibility)? @context
  (extern)? @context
  "type" @context
  name: (type_identifier) @name) @item

(source_file
  (let_declaration
    (visibility)? @context
    "let" @context
    name: (identifier) @name) @item)
