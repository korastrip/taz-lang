import Image from 'next/image';
import Link from 'next/link';
import { TazCode } from '@/components/taz-code';
import { repoUrl } from '@/lib/shared';

const sample = `@imp "tz/cli"
@imp "tz/io"

fn main() {
  app = cli.app("greet", "Say hello")
  app.str("name", "n", "world", "Who to greet")
  app.int("times", "t", 1, "How many times")
  m = app.run()
  for (i in 0..<m.int("times")) {
    io.print("hello {m.str("name")}")
  }
}`;

const content = {
  fr: {
    tagline: 'Un petit langage typé pour écrire des outils en ligne de commande.',
    lead: "Vous l'écrivez comme un script, vous le lancez avec taz run, puis taz build en fait un binaire natif de quelques dizaines de kilo-octets, compilé en C99.",
    start: 'Commencer',
    tour: 'Le tour en cinq minutes',
    install: 'Installation',
    sampleTitle: 'greet.tz',
    sampleCmd: 'taz run greet.tz --name Ada -t 2',
    features: [
      {
        title: 'Compilé en C99 lisible',
        body: "Un fichier .c et un .h par module, une fonction C par fonction Taz, un commentaire file.tz:ligne devant chacune. Aucun avertissement avec -Wall -Wextra -Wpedantic.",
      },
      {
        title: 'Lancé comme un script',
        body: "taz run met le binaire en cache : la deuxième exécution démarre en quelques millisecondes. Une ligne #!/usr/bin/env taz suffit pour lancer ./outil.tz.",
      },
      {
        title: 'Arithmétique vérifiée',
        body: "Débordement d'entier, division par zéro, index hors limites : le programme s'arrête avec le fichier et la ligne au lieu d'un comportement indéfini.",
      },
      {
        title: 'Erreurs dans les types',
        body: "Une fonction qui peut échouer renvoie T!, try remonte l'erreur, match la traite sur place. Les valeurs absentes sont des T?, il n'y a pas de null.",
      },
      {
        title: 'Une bibliothèque pour la ligne de commande',
        body: 'Options et sous-commandes avec --help généré, couleurs, tableaux, barres de progression, fichiers, processus, JSON, HTTP et SQLite.',
      },
      {
        title: 'Appel direct au C',
        body: "Déclarez les fonctions d'un en-tête dans un bloc @impc et appelez-les. taz bind écrit ces déclarations pour vous.",
      },
    ],
  },
  en: {
    tagline: 'A small statically typed language for writing command-line tools.',
    lead: 'Write it like a script, run it with taz run, then taz build turns it into a native binary of a few dozen kilobytes, compiled through C99.',
    start: 'Get started',
    tour: 'Five-minute tour',
    install: 'Installation',
    sampleTitle: 'greet.tz',
    sampleCmd: 'taz run greet.tz --name Ada -t 2',
    features: [
      {
        title: 'Compiles to readable C99',
        body: 'One .c and one .h per module, one C function per Taz function, each preceded by a file.tz:line comment. No warnings under -Wall -Wextra -Wpedantic.',
      },
      {
        title: 'Runs like a script',
        body: 'taz run caches the binary, so the second run starts in a few milliseconds. A #!/usr/bin/env taz line is enough to run ./tool.tz.',
      },
      {
        title: 'Checked arithmetic',
        body: 'Integer overflow, division by zero and out-of-bounds indexes stop the program with the file and line instead of undefined behavior.',
      },
      {
        title: 'Errors in the types',
        body: 'A function that can fail returns T!, try passes the error up, match handles it in place. Missing values are T?; there is no null.',
      },
      {
        title: 'A standard library for the command line',
        body: 'Flags and subcommands with generated --help, colors, tables, progress bars, files, processes, JSON, HTTP and SQLite.',
      },
      {
        title: 'Calls C directly',
        body: 'Declare the functions of a header in an @impc block and call them. taz bind writes those declarations for you.',
      },
    ],
  },
} as const;

export default async function HomePage(props: PageProps<'/[lang]'>) {
  const { lang } = await props.params;
  const t = content[lang as keyof typeof content] ?? content.fr;

  return (
    <main className="flex flex-1 flex-col">
      <section className="relative overflow-hidden border-b">
        <div
          aria-hidden
          className="pointer-events-none absolute inset-x-0 -top-40 mx-auto h-80 max-w-3xl rounded-full bg-gradient-to-r from-taz-orange/25 to-taz-amber/25 blur-3xl"
        />
        <div className="relative mx-auto flex max-w-5xl flex-col items-center px-6 py-20 text-center md:py-28">
          <Image src="/logo.svg" alt="" width={88} height={88} priority unoptimized />
          <h1 className="mt-6 text-5xl font-bold tracking-tight md:text-6xl">Taz</h1>
          <p className="mt-4 max-w-2xl text-xl font-medium text-fd-foreground md:text-2xl">{t.tagline}</p>
          <p className="mt-4 max-w-2xl text-fd-muted-foreground">{t.lead}</p>

          <div className="mt-8 flex flex-wrap items-center justify-center gap-3">
            <Link
              href={`/${lang}/docs`}
              className="rounded-lg bg-fd-primary px-5 py-2.5 font-medium text-fd-primary-foreground shadow-sm transition-opacity hover:opacity-90"
            >
              {t.start}
            </Link>
            <Link
              href={`/${lang}/docs/first-program`}
              className="rounded-lg border bg-fd-card px-5 py-2.5 font-medium transition-colors hover:bg-fd-accent"
            >
              {t.tour}
            </Link>
            <a
              href={repoUrl}
              className="rounded-lg border bg-fd-card px-5 py-2.5 font-medium transition-colors hover:bg-fd-accent"
            >
              GitHub
            </a>
          </div>

          <div className="mt-8 w-full max-w-xl rounded-lg border bg-fd-card text-left font-mono text-sm">
            <div className="border-b px-4 py-2 text-xs text-fd-muted-foreground">{t.install}</div>
            <pre className="overflow-x-auto px-4 py-3 leading-relaxed">
              <code>
                <span className="select-none text-fd-muted-foreground">$ </span>git clone {repoUrl} taz && cd taz
                {'\n'}
                <span className="select-none text-fd-muted-foreground">$ </span>make && cp build/taz /usr/local/bin/
                {'\n'}
                <span className="select-none text-fd-muted-foreground">$ </span>taz --version
              </code>
            </pre>
          </div>
        </div>
      </section>

      <section className="mx-auto grid w-full max-w-5xl gap-4 px-6 py-16 sm:grid-cols-2 lg:grid-cols-3">
        {t.features.map((f) => (
          <div key={f.title} className="rounded-xl border bg-fd-card p-5">
            <div className="mb-3 h-1 w-10 rounded-full bg-gradient-to-r from-taz-orange to-taz-amber" />
            <h2 className="font-semibold">{f.title}</h2>
            <p className="mt-2 text-sm text-fd-muted-foreground">{f.body}</p>
          </div>
        ))}
      </section>

      <section className="mx-auto w-full max-w-3xl px-6 pb-24">
        <div className="overflow-hidden rounded-xl border bg-fd-card">
          <div className="flex items-center justify-between border-b px-4 py-2 font-mono text-xs text-fd-muted-foreground">
            <span>{t.sampleTitle}</span>
          </div>
          <TazCode code={sample} />
          <div className="border-t px-4 py-2 font-mono text-xs text-fd-muted-foreground">
            $ {t.sampleCmd}
          </div>
        </div>
      </section>
    </main>
  );
}
