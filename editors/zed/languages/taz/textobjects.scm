; functions
(function_declaration
  body: (block
    "{"
    (_)* @function.inside
    "}")) @function.around

(function_declaration
  !body) @function.around

; classes: structs and enums
(struct_declaration
  body: (field_declaration_list
    "{"
    [
      (_)
      ","?
    ]* @class.inside
    "}")) @class.around

(enum_declaration
  body: (enum_variant_list
    "{"
    [
      (_)
      ","?
    ]* @class.inside
    "}")) @class.around

; comments
(line_comment)+ @comment.around

(block_comment) @comment.around
