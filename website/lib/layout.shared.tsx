import Image from 'next/image';
import { uiTranslations } from 'fumadocs-ui/i18n';
import type { BaseLayoutProps } from 'fumadocs-ui/layouts/shared';
import { i18n } from './i18n';
import { appName, repoUrl } from './shared';

// Labels of the Fumadocs interface. English is built in; French is added here.
export const translations = i18n
  .translations()
  .extend(uiTranslations())
  .add({
    fr: {
      displayName: 'Français',
      'Search(search trigger)': 'Rechercher',
      'Search(search dialog)': 'Rechercher',
      'Open Search(search trigger)(aria-label)': 'Ouvrir la recherche',
      'Close Search(search dialog)(aria-label)': 'Fermer la recherche',
      'No results found(search dialog)': 'Aucun résultat',
      'Search failed(search dialog)': 'La recherche a échoué',
      'Search failed, showing results for {query}(search dialog)':
        'La recherche a échoué, résultats pour {query}',
      'On this page(table of contents)': 'Sur cette page',
      'No Headings(table of contents)': 'Aucun titre',
      'Table of Contents(inline table of contents)': 'Table des matières',
      'Next Page(pagination)': 'Page suivante',
      'Previous Page(pagination)': 'Page précédente',
      'Last updated on(page footer)': 'Dernière mise à jour le',
      'Edit on GitHub(edit page)': 'Modifier sur GitHub',
      'Choose a language(language switcher)': 'Choisir une langue',
      'Language(language switcher)': 'Langue',
      'Theme(site menu)': 'Thème',
      'Toggle Theme(theme switcher)(aria-label)': 'Changer de thème',
      'Light(theme switcher)(aria-label)': 'Clair',
      'Dark(theme switcher)(aria-label)': 'Sombre',
      'System(theme switcher)(aria-label)': 'Système',
      'Open Sidebar(aria-label)': 'Ouvrir le menu',
      'Close Sidebar(aria-label)': 'Fermer le menu',
      'Open Sidebar(sidebar)(aria-label)': 'Ouvrir le menu',
      'Close Sidebar(sidebar)(aria-label)': 'Fermer le menu',
      'Collapse Sidebar(sidebar)(aria-label)': 'Replier le menu',
      'Hide Sidebar(sidebar)': 'Masquer le menu',
      'Show Sidebar(sidebar)': 'Afficher le menu',
      'Toggle Menu(home layout header)(aria-label)': 'Afficher le menu',
      'Copy Text(code block)(aria-label)': 'Copier',
      'Copied Text(code block)(aria-label)': 'Copié',
      'Copy Anchor Link(heading anchor)(aria-label)': 'Copier le lien',
      'Copied Anchor Link(heading anchor)(aria-label)': 'Lien copié',
      'Skip to Content(skip link)': 'Aller au contenu',
      'Page Not Found(404 not found page)': 'Page introuvable',
      'Back to Home(404 not found page)': "Retour à l'accueil",
      'The page you are looking for might have been removed, had its name changed, or is temporarily unavailable.(404 not found page)':
        "Cette page n'existe pas ou a été déplacée.",
    },
    en: {
      displayName: 'English',
    },
  });

const navLabels = {
  fr: { docs: 'Documentation', guide: 'Guide', modules: 'Modules' },
  en: { docs: 'Docs', guide: 'Guide', modules: 'Modules' },
} as const;

export function baseOptions(locale: string): BaseLayoutProps {
  const labels = navLabels[locale as keyof typeof navLabels] ?? navLabels.fr;
  return {
    nav: {
      title: (
        <>
          <Image src="/logo.svg" alt="" width={24} height={24} unoptimized />
          <span className="font-semibold">{appName}</span>
        </>
      ),
      url: `/${locale}`,
    },
    links: [
      { text: labels.docs, url: `/${locale}/docs`, active: 'none' },
      { text: labels.guide, url: `/${locale}/docs/guide/variables`, active: 'nested-url' },
      { text: labels.modules, url: `/${locale}/docs/modules`, active: 'nested-url' },
    ],
    githubUrl: repoUrl,
  };
}
