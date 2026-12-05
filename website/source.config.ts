import { defineConfig } from 'fumadocs-mdx/config';
import { tazLanguage } from './lib/taz-grammar';

export default defineConfig({
  mdxOptions: {
    rehypeCodeOptions: {
      themes: {
        light: 'github-light',
        dark: 'github-dark',
      },
      langs: ['sh', 'bash', 'bat', 'toml', 'json', 'c', 'yaml', 'lua', tazLanguage],
      // any language not listed above is shown as plain text instead of failing the build
      fallbackLanguage: 'plaintext',
    },
  },
});
