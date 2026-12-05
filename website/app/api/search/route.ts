import { createFromSource } from 'fumadocs-core/search/server';
import { source } from '@/lib/source';

// Every language is indexed; the search dialog only searches the current one.
export const { GET } = createFromSource(source);
