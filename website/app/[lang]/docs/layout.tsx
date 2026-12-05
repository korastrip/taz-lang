import { DocsLayout } from 'fumadocs-ui/layouts/docs';
import { baseOptions } from '@/lib/layout.shared';
import { source } from '@/lib/source';

export default async function Layout({ params, children }: LayoutProps<'/[lang]/docs'>) {
  const { lang } = await params;
  const { links, ...options } = baseOptions(lang);
  return (
    <DocsLayout {...options} links={links?.slice(1)} tree={source.getPageTree(lang)}>
      {children}
    </DocsLayout>
  );
}
