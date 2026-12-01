/**
 * @file Tree-sitter grammar for Taz, a scripting language that compiles to C.
 * @author Karibsen Studio
 * @license MIT
 *
 * The language's source of truth is grammar/lexical.peg + grammar/syntax.peg.
 * This grammar follows them, but is deliberately a little more lenient where
 * leniency helps editing (it never needs to reject programs, only to
 * structure them for highlighting, outline, indentation…).
 *
 * Newlines terminate statements. They are produced by the external scanner
 * (src/scanner.c) only where the parser can accept a terminator, so a newline
 * after a binary operator or a comma, or inside ( ) / [ ], is plain whitespace.
 */

/// <reference types="tree-sitter-cli/dsl" />
// @ts-check

const PREC = {
  assign: -1,
  try: 1,
  or: 2,
  and: 3,
  compare: 4,
  range: 5,
  add: 10,
  mul: 11,
  unary: 12,
  postfix: 13,
  struct: 14,
};

const commaSep = (rule) => optional(commaSep1(rule));
const commaSep1 = (rule) => seq(rule, repeat(seq(',', rule)), optional(','));

module.exports = grammar({
  name: 'taz',

  externals: ($) => [
    $._newline,
    $.block_comment,
    $._string_content,
    $._error_sentinel,
  ],

  extras: ($) => [/\s/, $.line_comment, $.block_comment],

  word: ($) => $.identifier,

  supertypes: ($) => [$._expression, $._statement, $._type, $._pattern],

  conflicts: ($) => [
    // `=> {` starts either a block or a map literal.
    [$.block, $.map_literal],
    [$.var_declaration, $._primary_expression],
    [$._scoped_struct_name, $._primary_expression],
  ],

  rules: {
    source_file: ($) =>
      seq(optional($.shebang), optional($._separator), optional($._items)),

    _items: ($) =>
      seq($._item, repeat(seq($._separator, $._item)), optional($._separator)),

    _item: ($) =>
      choice(
        $.import_directive,
        $.function_declaration,
        $.struct_declaration,
        $.enum_declaration,
        $.type_declaration,
        $._statement,
      ),

    _separator: ($) => repeat1($._newline),

    shebang: (_) => token(seq('#!', /[^\n]*/)),

    // ── Directives ──────────────────────────────────────────────────────────

    import_directive: ($) =>
      choice(
        seq(field('directive', '@imp'), field('path', $.string)),
        seq(
          field('directive', '@impc'),
          field('path', $.string),
          optional(field('body', $.c_declaration_list)),
        ),
      ),

    // `@impc "h.h" { fn f(x: c_int) -> c_int / type T / let NAME: c_int }`
    c_declaration_list: ($) =>
      seq('{', optional($._member_separator),
        optional(sepByMember($, choice($.function_declaration, $.c_type_declaration, $.c_constant_declaration))),
        '}'),

    c_type_declaration: ($) =>
      seq('type', field('name', alias($.identifier, $.type_identifier))),

    c_constant_declaration: ($) =>
      seq('let', field('name', $.identifier), ':', field('type', $._type)),

    // ── Declarations ────────────────────────────────────────────────────────

    visibility: (_) => 'pub',

    function_declaration: ($) =>
      seq(
        optional($.visibility),
        optional($.extern),
        'fn',
        optional(seq(field('receiver', $.receiver_type), '.')),
        field('name', $.identifier),
        optional(field('type_parameters', $.type_parameters)),
        field('parameters', $.parameters),
        optional(seq('->', field('return_type', $._type))),
        optional(field('body', $.block)),
      ),

    extern: (_) => 'extern',

    receiver_type: ($) =>
      seq(
        field('name', alias($.identifier, $.type_identifier)),
        optional(field('type_parameters', $.type_parameters)),
      ),

    type_parameters: ($) =>
      seq('[', commaSep1(alias($.identifier, $.type_identifier)), ']'),

    parameters: ($) =>
      seq(
        '(',
        commaSep(choice($.self_parameter, $.parameter, $.variadic_parameter)),
        ')',
      ),

    self_parameter: (_) => 'self',

    parameter: ($) =>
      seq(field('name', $.identifier), ':', field('type', $._type)),

    variadic_parameter: (_) => '...',

    struct_declaration: ($) =>
      seq(
        optional($.visibility),
        'struct',
        field('name', alias($.identifier, $.type_identifier)),
        optional(field('type_parameters', $.type_parameters)),
        field('body', $.field_declaration_list),
      ),

    field_declaration_list: ($) =>
      seq('{', optional($._member_separator), optional(sepByMember($, $.field_declaration)), '}'),

    field_declaration: ($) =>
      seq(
        optional($.visibility),
        field('name', alias($.identifier, $.field_identifier)),
        ':',
        field('type', $._type),
      ),

    enum_declaration: ($) =>
      seq(
        optional($.visibility),
        'enum',
        field('name', alias($.identifier, $.type_identifier)),
        optional(field('type_parameters', $.type_parameters)),
        field('body', $.enum_variant_list),
      ),

    enum_variant_list: ($) =>
      seq('{', optional($._member_separator), optional(sepByMember($, $.enum_variant)), '}'),

    enum_variant: ($) =>
      seq(
        field('name', $.identifier),
        optional(field('payload', $.variant_payload)),
        optional(seq('=', field('value', $._expression))),
      ),

    variant_payload: ($) =>
      seq('(', commaSep(choice($.variant_field, $._type)), ')'),

    variant_field: ($) =>
      seq(
        field('name', alias($.identifier, $.field_identifier)),
        ':',
        field('type', $._type),
      ),

    // `extern type Db`, `type Id = int`
    type_declaration: ($) =>
      seq(
        optional($.visibility),
        choice(
          seq($.extern, 'type', field('name', alias($.identifier, $.type_identifier)),
            optional(field('type_parameters', $.type_parameters))),
          seq(
            'type',
            field('name', alias($.identifier, $.type_identifier)),
            optional(field('type_parameters', $.type_parameters)),
            '=',
            field('type', $._type),
          ),
        ),
      ),

    // Newline or comma, used in struct/enum bodies and match blocks.
    _member_separator: ($) =>
      choice(repeat1($._newline), seq(',', repeat($._newline))),

    // ── Statements ──────────────────────────────────────────────────────────

    _statement: ($) =>
      choice(
        $.let_declaration,
        $.var_declaration,
        $.assignment,
        $.compound_assignment,
        $.return_statement,
        $.break_statement,
        $.continue_statement,
        $.while_statement,
        $.for_statement,
        $.expression_statement,
      ),

    block: ($) =>
      seq('{', optional($._separator), optional($._block_body), '}'),

    _block_body: ($) =>
      seq(
        $._statement,
        repeat(seq($._separator, $._statement)),
        optional($._separator),
      ),

    let_declaration: ($) =>
      seq(
        optional($.visibility),
        'let',
        field('name', $.identifier),
        optional(seq(':', field('type', $._type))),
        '=',
        field('value', $._expression),
      ),

    // `noms: [str] = []` — a typed declaration by first assignment.
    var_declaration: ($) =>
      seq(
        field('name', $.identifier),
        ':',
        field('type', $._type),
        '=',
        field('value', $._expression),
      ),

    assignment: ($) =>
      prec.right(PREC.assign, seq(
        field('left', $._expression),
        '=',
        field('right', $._expression),
      )),

    compound_assignment: ($) =>
      prec.right(PREC.assign, seq(
        field('left', $._expression),
        field('operator', choice(
          '+=', '-=', '*=', '/=', '%=',
          '+%=', '-%=', '*%=',
          '&=', '|=', '^=', '<<=', '>>=',
        )),
        field('right', $._expression),
      )),

    return_statement: ($) =>
      prec.right(seq('return', optional(field('value', $._expression)))),

    break_statement: (_) => 'break',

    continue_statement: (_) => 'continue',

    while_statement: ($) =>
      seq(
        'while',
        '(',
        field('condition', $._expression),
        ')',
        field('body', $.block),
      ),

    for_statement: ($) =>
      seq(
        'for',
        '(',
        field('variable', $.identifier),
        optional(seq(',', field('variable', $.identifier))),
        'in',
        field('iterable', $._expression),
        ')',
        field('body', $.block),
      ),

    expression_statement: ($) => $._expression,

    // ── Expressions ─────────────────────────────────────────────────────────

    _expression: ($) =>
      choice(
        $.binary_expression,
        $.range_expression,
        $.unary_expression,
        $.try_expression,
        $.if_expression,
        $.match_expression,
        $.unsafe_block,
        $._primary_expression,
      ),

    _primary_expression: ($) =>
      choice(
        $.identifier,
        $.self,
        $.call_expression,
        $.member_expression,
        $.index_expression,
        $.struct_literal,
        $.list_literal,
        $.map_literal,
        $.parenthesized_expression,
        $.integer,
        $.float,
        $.string,
        $.true,
        $.false,
        $.none,
      ),

    self: (_) => 'self',
    true: (_) => 'true',
    false: (_) => 'false',
    none: (_) => 'none',

    parenthesized_expression: ($) => seq('(', $._expression, ')'),

    binary_expression: ($) => {
      const table = [
        [PREC.or, '||'],
        [PREC.and, '&&'],
        [PREC.compare, choice('==', '!=', '<', '<=', '>', '>=')],
        // Go-style levels, as in grammar/syntax.peg: | ^ bind like +, & << >> like *.
        [PREC.add, choice('+', '-', '+%', '-%', '|', '^')],
        [PREC.mul, choice('*', '/', '%', '*%', '&', '<<', '>>')],
      ];
      return choice(
        ...table.map(([p, op]) =>
          prec.left(p, seq(
            field('left', $._expression),
            // @ts-ignore
            field('operator', op),
            field('right', $._expression),
          )),
        ),
      );
    },

    range_expression: ($) =>
      prec.left(PREC.range, seq(
        field('start', $._expression),
        field('operator', choice('...', '..<')),
        field('end', $._expression),
      )),

    unary_expression: ($) =>
      prec(PREC.unary, seq(
        field('operator', choice('-', '!', '~')),
        field('operand', $._expression),
      )),

    try_expression: ($) =>
      prec.right(PREC.try, seq('try', field('operand', $._expression))),

    call_expression: ($) =>
      prec(PREC.postfix, seq(
        field('function', $._primary_expression),
        field('arguments', $.arguments),
      )),

    arguments: ($) => seq('(', commaSep($._expression), ')'),

    member_expression: ($) =>
      prec(PREC.postfix, seq(
        field('object', $._primary_expression),
        '.',
        field('member', alias($.identifier, $.field_identifier)),
      )),

    index_expression: ($) =>
      prec(PREC.postfix, seq(
        field('object', $._primary_expression),
        '[',
        commaSep1($._expression),
        ']',
      )),

    // `Point{x: 1.0, y: 2.0}`, `geo.Point{…}`, `Box[int]{v: 1}`
    struct_literal: ($) =>
      prec(PREC.struct, seq(
        field('type', $._struct_name),
        field('body', $.field_initializer_list),
      )),

    _struct_name: ($) =>
      choice(
        alias($.identifier, $.type_identifier),
        alias($._scoped_struct_name, $.scoped_type),
        // `Box[int]{…}` parses its name as an index expression.
        $.index_expression,
      ),

    _scoped_struct_name: ($) =>
      seq(
        field('module', $.identifier),
        '.',
        field('name', alias($.identifier, $.type_identifier)),
      ),

    // Inside struct and map literals newlines are whitespace; entries are
    // separated by commas.
    field_initializer_list: ($) => seq('{', commaSep($.field_initializer), '}'),

    field_initializer: ($) =>
      seq(
        field('name', alias($.identifier, $.field_identifier)),
        ':',
        field('value', $._expression),
      ),

    list_literal: ($) => seq('[', commaSep($._expression), ']'),

    map_literal: ($) => seq('{', commaSep($.map_entry), '}'),

    map_entry: ($) =>
      seq(field('key', $._expression), ':', field('value', $._expression)),

    if_expression: ($) =>
      prec.right(seq(
        'if',
        '(',
        field('condition', $._expression),
        ')',
        field('consequence', $.block),
        optional(seq('else', field('alternative', choice($.block, $.if_expression)))),
      )),

    match_expression: ($) =>
      seq(
        'match',
        '(',
        field('subject', $._expression),
        ')',
        field('body', $.match_block),
      ),

    match_block: ($) =>
      seq('{', optional($._member_separator), optional(sepByMember($, $.match_arm)), '}'),

    match_arm: ($) =>
      seq(
        field('pattern', $._pattern),
        '=>',
        field('value', choice(prec(1, $.block), $._expression, $._arm_statement)),
      ),

    _arm_statement: ($) =>
      choice(
        $.assignment,
        $.compound_assignment,
        $.return_statement,
        $.break_statement,
        $.continue_statement,
      ),

    unsafe_block: ($) => seq('unsafe', field('body', $.block)),

    // ── Patterns ────────────────────────────────────────────────────────────

    _pattern: ($) =>
      choice(
        $.wildcard_pattern,
        $._literal_pattern,
        $.range_pattern,
        $.identifier,
        $.variant_pattern,
        $.or_pattern,
      ),

    wildcard_pattern: (_) => '_',

    _literal_pattern: ($) =>
      choice(
        $.integer,
        $.float,
        $.string,
        $.true,
        $.false,
        $.none,
        $.negative_literal,
      ),

    negative_literal: ($) => seq('-', choice($.integer, $.float)),

    range_pattern: ($) =>
      seq(
        field('start', $._range_bound),
        field('operator', choice('...', '..<')),
        field('end', $._range_bound),
      ),

    _range_bound: ($) => choice($.integer, $.float, $.negative_literal, $.string),

    // `Shape.circle(r)`, `.circle(r)`, `ok(v)`, `err(e)`, `geo.Shape.empty`
    variant_pattern: ($) =>
      prec.right(seq(
        choice(
          seq(
            field('type', choice(
              alias($.identifier, $.type_identifier),
              alias($._scoped_struct_name, $.scoped_type),
            )),
            '.',
            field('name', $.identifier),
          ),
          seq('.', field('name', $.identifier)),
          seq(field('name', $.identifier), $._pattern_arguments_required),
        ),
        optional($._pattern_arguments_required),
      )),

    _pattern_arguments_required: ($) =>
      field('arguments', $.pattern_arguments),

    pattern_arguments: ($) => seq('(', commaSep($._pattern), ')'),

    or_pattern: ($) => prec.left(seq($._pattern, '|', $._pattern)),

    // ── Types ───────────────────────────────────────────────────────────────

    _type: ($) =>
      choice(
        alias($.identifier, $.type_identifier),
        $.scoped_type,
        $.generic_type,
        $.list_type,
        $.map_type,
        $.optional_type,
        $.result_type,
      ),

    scoped_type: ($) =>
      seq(
        field('module', $.identifier),
        '.',
        field('name', alias($.identifier, $.type_identifier)),
      ),

    // `ptr[T]`, `Box[int]`
    generic_type: ($) =>
      seq(
        field('name', choice(alias($.identifier, $.type_identifier), $.scoped_type)),
        field('arguments', $.type_arguments),
      ),

    type_arguments: ($) => seq('[', commaSep1($._type), ']'),

    list_type: ($) => seq('[', field('element', $._type), ']'),

    map_type: ($) =>
      seq('{', field('key', $._type), ':', field('value', $._type), '}'),

    optional_type: ($) => seq(field('type', $._type), '?'),

    result_type: ($) => seq(field('type', $._type), '!'),

    // ── Lexical ─────────────────────────────────────────────────────────────

    identifier: (_) => /[A-Za-z_][A-Za-z0-9_]*/,

    integer: (_) =>
      token(choice(
        /0[xX][0-9a-fA-F][0-9a-fA-F_]*/,
        /0[bB][01][01_]*/,
        /[0-9][0-9_]*/,
      )),

    float: (_) =>
      token(choice(
        /[0-9][0-9_]*\.[0-9][0-9_]*([eE][+-]?[0-9][0-9_]*)?/,
        /[0-9][0-9_]*[eE][+-]?[0-9][0-9_]*/,
      )),

    string: ($) =>
      seq(
        '"',
        repeat(choice(
          alias($._string_content, $.string_content),
          $.escape_sequence,
          $.interpolation,
        )),
        '"',
      ),

    escape_sequence: (_) =>
      token.immediate(seq('\\', choice(/u\{[0-9a-fA-F]*\}/, /[^\n]/))),

    interpolation: ($) => seq('{', field('expression', $._expression), '}'),

    line_comment: (_) => token(seq('//', /[^\n]*/)),
  },
});

/**
 * Items separated by newlines and/or commas, with optional trailing separator.
 * The caller handles an optional leading separator.
 */
function sepByMember($, rule) {
  return seq(
    rule,
    repeat(seq($._member_separator, rule)),
    optional($._member_separator),
  );
}
