import { createHighlighter } from 'shiki';
import { tazLanguage } from '@/lib/taz-grammar';

const highlighter = createHighlighter({
  themes: ['github-light', 'github-dark'],
  langs: [tazLanguage],
});

// Server component: highlights a Taz snippet with the same grammar as the docs.
export async function TazCode({ code }: { code: string }) {
  const html = (await highlighter).codeToHtml(code, {
    lang: 'taz',
    themes: { light: 'github-light', dark: 'github-dark' },
    defaultColor: false,
  });
  return <div className="taz-code" dangerouslySetInnerHTML={{ __html: html }} />;
}
