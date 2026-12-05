// A small TextMate grammar for Taz, used by Shiki to highlight ```taz code blocks.
// Covers keywords, directives, comments, numbers, types and strings with {expr}
// interpolation. It is not a full parser: the compiler decides what is valid.
import type { LanguageRegistration } from 'shiki';

export const tazLanguage = {
  name: 'taz',
  scopeName: 'source.taz',
  aliases: ['tz'],
  patterns: [{ include: '#code' }],
  repository: {
    code: {
      patterns: [
        { include: '#shebang' },
        { include: '#comments' },
        { include: '#directives' },
        { include: '#strings' },
        { include: '#numbers' },
        { include: '#declarations' },
        { include: '#keywords' },
        { include: '#types' },
        { include: '#calls' },
        { include: '#operators' },
        { include: '#braces' },
      ],
    },
    braces: {
      begin: '\\{',
      end: '\\}',
      beginCaptures: { 0: { name: 'punctuation.section.block.begin.taz' } },
      endCaptures: { 0: { name: 'punctuation.section.block.end.taz' } },
      patterns: [{ include: '#code' }],
    },
    shebang: {
      match: '\\A#!.*$',
      name: 'comment.line.shebang.taz',
    },
    comments: {
      patterns: [
        { match: '//.*$', name: 'comment.line.double-slash.taz' },
        {
          begin: '/\\*',
          end: '\\*/',
          name: 'comment.block.taz',
          patterns: [{ include: '#nested-block-comment' }],
        },
      ],
    },
    'nested-block-comment': {
      begin: '/\\*',
      end: '\\*/',
      name: 'comment.block.taz',
      patterns: [{ include: '#nested-block-comment' }],
    },
    directives: {
      match: '@(impc|imp)\\b',
      name: 'keyword.control.import.taz',
    },
    strings: {
      begin: '"',
      end: '"',
      name: 'string.quoted.double.taz',
      patterns: [
        { match: '\\\\(u\\{[0-9A-Fa-f]+\\}|[ntr0\\\\"{}])', name: 'constant.character.escape.taz' },
        {
          begin: '\\{',
          end: '\\}',
          name: 'meta.embedded.line.taz',
          contentName: 'source.taz.embedded',
          beginCaptures: { 0: { name: 'keyword.operator.interpolation.begin.taz' } },
          endCaptures: { 0: { name: 'keyword.operator.interpolation.end.taz' } },
          patterns: [{ include: '#interpolation-code' }],
        },
        { match: '%(%|[-0]?[0-9]*(\\.[0-9]+)?[dxfsv])', name: 'constant.other.placeholder.taz' },
      ],
    },
    'interpolation-code': {
      patterns: [
        { include: '#strings' },
        { include: '#numbers' },
        { include: '#keywords' },
        { include: '#types' },
        { include: '#calls' },
        { include: '#operators' },
        { match: '\\b[a-z_][A-Za-z0-9_]*\\b', name: 'variable.other.taz' },
        {
          begin: '\\{',
          end: '\\}',
          patterns: [{ include: '#interpolation-code' }],
        },
      ],
    },
    numbers: {
      patterns: [
        { match: '\\b0x[0-9A-Fa-f_]+\\b', name: 'constant.numeric.hex.taz' },
        { match: '\\b0b[01_]+\\b', name: 'constant.numeric.binary.taz' },
        { match: '\\b[0-9][0-9_]*\\.[0-9][0-9_]*([eE][+-]?[0-9]+)?\\b', name: 'constant.numeric.float.taz' },
        { match: '\\b[0-9][0-9_]*([eE][+-]?[0-9]+)?\\b', name: 'constant.numeric.integer.taz' },
      ],
    },
    declarations: {
      patterns: [
        {
          match: '\\b(fn)\\s+([A-Za-z_][A-Za-z0-9_]*)(?:(\\.)([A-Za-z_][A-Za-z0-9_]*))?',
          captures: {
            1: { name: 'storage.type.function.taz' },
            2: { name: 'entity.name.function.taz' },
            3: { name: 'punctuation.accessor.taz' },
            4: { name: 'entity.name.function.taz' },
          },
        },
        {
          match: '\\b(struct|enum|type)\\s+([A-Za-z_][A-Za-z0-9_]*)',
          captures: {
            1: { name: 'storage.type.taz' },
            2: { name: 'entity.name.type.taz' },
          },
        },
      ],
    },
    keywords: {
      patterns: [
        { match: '\\b(if|else|while|for|in|break|continue|return|match|try)\\b', name: 'keyword.control.taz' },
        { match: '\\b(fn|let|struct|enum|type)\\b', name: 'storage.type.taz' },
        { match: '\\b(pub|extern|unsafe)\\b', name: 'storage.modifier.taz' },
        { match: '\\b(true|false|none)\\b', name: 'constant.language.taz' },
        { match: '\\bself\\b', name: 'variable.language.self.taz' },
      ],
    },
    types: {
      patterns: [
        {
          match: '\\b(int|float|bool|str|void|range|ptr|c_[a-z0-9]+)\\b(?!\\s*\\()',
          name: 'support.type.primitive.taz',
        },
        { match: '\\b[A-Z][A-Za-z0-9_]*\\b', name: 'entity.name.type.taz' },
      ],
    },
    calls: {
      match: '\\b([a-z_][A-Za-z0-9_]*)(?=\\s*(\\[[A-Za-z0-9_, ]*\\])?\\()',
      name: 'entity.name.function.call.taz',
    },
    operators: {
      patterns: [
        { match: '=>|->', name: 'keyword.operator.arrow.taz' },
        { match: '\\.\\.\\.|\\.\\.<', name: 'keyword.operator.range.taz' },
        { match: '\\+%|-%|\\*%', name: 'keyword.operator.arithmetic.wrapping.taz' },
        { match: '==|!=|<=|>=|&&|\\|\\||<<|>>', name: 'keyword.operator.taz' },
        { match: '[-+*/%]=?|[<>!=~^&|?]', name: 'keyword.operator.taz' },
      ],
    },
  },
} as unknown as LanguageRegistration;
