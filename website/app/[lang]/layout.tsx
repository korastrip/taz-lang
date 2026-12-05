import type { Metadata } from 'next';
import { notFound } from 'next/navigation';
import { RootProvider } from 'fumadocs-ui/provider/next';
import { i18nProvider } from 'fumadocs-ui/i18n';
import { translations } from '@/lib/layout.shared';
import { i18n } from '@/lib/i18n';
import '../global.css';

const descriptions: Record<string, string> = {
  fr: 'Taz, un petit langage typé pour écrire des outils en ligne de commande, compilé en C99.',
  en: 'Taz, a small statically typed language for command-line tools that compiles to C99.',
};

export async function generateMetadata(props: LayoutProps<'/[lang]'>): Promise<Metadata> {
  const { lang } = await props.params;
  return {
    title: { template: '%s | Taz', default: 'Taz' },
    description: descriptions[lang] ?? descriptions.fr,
    icons: { icon: '/logo.svg' },
  };
}

export function generateStaticParams() {
  return i18n.languages.map((lang) => ({ lang }));
}

export default async function Layout({ params, children }: LayoutProps<'/[lang]'>) {
  const { lang } = await params;
  if (!(i18n.languages as readonly string[]).includes(lang)) notFound();

  return (
    <html lang={lang} suppressHydrationWarning>
      <body className="flex flex-col min-h-screen font-sans">
        <RootProvider i18n={i18nProvider(translations, lang)}>{children}</RootProvider>
      </body>
    </html>
  );
}
