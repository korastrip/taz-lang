# Taz website

The documentation site of Taz, built with [Fumadocs](https://fumadocs.dev)
(Next.js App Router, fumadocs-ui, fumadocs-mdx). French is the default
language; every page also exists in English.

```sh
npm install
npm run dev      # http://localhost:3000 (redirects to /fr)
npm run build    # production build
npm start        # serve the production build
```

Node.js 20 or later.

## Layout

| Path | Content |
|---|---|
| `content/docs/fr/`, `content/docs/en/` | the pages (MDX), one folder per language with the same file names |
| `content/docs/<lang>/meta.json` | sidebar order and section titles; each folder has its own `meta.json` |
| `app/[lang]/(home)/page.tsx` | landing page (texts for both languages at the top of the file) |
| `app/[lang]/docs/` | docs layout and page |
| `lib/i18n.ts` | languages (`fr` default, `en`), folder-per-language parser |
| `lib/layout.shared.tsx` | nav bar (logo, links) and the French labels of the Fumadocs interface |
| `lib/taz-grammar.ts` | TextMate grammar used by Shiki for ```taz code blocks |
| `source.config.ts` | MDX options: code themes and languages |
| `proxy.ts` | redirects `/` and paths without a language to `/fr/...` |
| `public/logo.svg`, `app/icon.svg` | logo and favicon (copies of `../assets/logo.svg`) |

## Writing pages

- Add a page in both `content/docs/fr/` and `content/docs/en/` under the same
  path, then list it in the `meta.json` of its folder.
- Frontmatter: `title` and `description`.
- Taz code blocks use the `taz` language; links between pages are absolute
  with the language: `/fr/docs/guide/errors`.
- In MDX prose, write `{`, `}` and `<` inside backticks or escape them.
