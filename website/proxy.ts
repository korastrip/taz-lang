import { createI18nMiddleware } from 'fumadocs-core/i18n/middleware';
import { i18n } from '@/lib/i18n';

// Redirects `/` and `/docs/...` to the reader's language (French by default).
export default createI18nMiddleware(i18n);

export const config = {
  // skip the search API, Next.js internals and files such as /logo.svg
  matcher: ['/((?!api|_next|.*\\..*).*)'],
};
