import { defineI18n } from 'fumadocs-core/i18n';

export const i18n = defineI18n({
  defaultLanguage: 'fr',
  languages: ['fr', 'en'],
  // content/docs/fr/... and content/docs/en/...
  parser: 'dir',
});

export type Locale = (typeof i18n.languages)[number];
