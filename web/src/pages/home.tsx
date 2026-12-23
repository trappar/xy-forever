import { useEffect, useRef, useState, type ReactNode } from 'react';
import { DotField } from '@/components/dot-field.tsx';
import { DotMotif } from '@/components/dot-motif.tsx';
import { ExternalLink } from '@/components/external-link.tsx';
import { ArrowRight, RotateCcw } from '@/components/icons.tsx';
import { NoBreak, OpXy } from '@/components/op-xy.tsx';
import { Link } from '@tanstack/react-router';
import { firmwareInboxSupported } from 'xy-forever';
import { pinned } from '@/install/release.ts';
import { SiteFooter } from '@/components/site-footer.tsx';
import { doc, SiteHeader, SOURCE } from '@/components/site-header.tsx';
import { cn } from '@/lib/utils.ts';
import { PlayKey } from '@/components/play-key.tsx';
import type { MotifName } from '@/lib/dot-motif.ts';
import { useConnection } from '@/link/connection.ts';
import { enterManage, useDeviceDiscovery } from '@/link/detect.ts';
// Rendered from the device code (mise run web-menu); tests/test_ui_pages.py fails while one is stale.
import menu121 from '@/assets/firmware-opxy-121.png';
import menu126 from '@/assets/firmware-opxy-126.png';
import menuOpenXy from '@/assets/firmware-open-xy.png';
import menuCustom from '@/assets/firmware-custom.png';
import '@/pages/home.css';

function InstallLink() {
  return (
    <Link
      to="/install/"
      className="inline-flex items-center justify-center gap-6 bg-primary px-5 py-3.5 max-sm:px-4 max-sm:gap-3 font-medium text-black transition-colors hover:bg-[#ffba3c] hover:text-black"
    >
      Install XY Forever <ArrowRight aria-hidden size={20} />
    </Link>
  );
}

function Reference({ href, children }: { href: string; children: string }) {
  return (
    <ExternalLink className="reference" href={href}>
      {children}
    </ExternalLink>
  );
}

// Stock: the bootloader starts OS 1.2.1. Then XY Forever steps in between and opens the Firmware page.
// It boots each firmware in turn: the menu shows it selected,
// lit dots run down to its box and the box lights. Starts soon after the figure is half in view and waits while it is
// not (or the tab is hidden); resets only once it is entirely offscreen. Reduced motion: the menu at once, Official OS
// booting, no cycle.
type Phase = 'stock' | 'xyf' | 'menu';
/** The sequence: its phase, and in the menu the boot under way (n: counts up, firmware n % FIRMWARE.length; -1 before the first). */
interface Boot {
  phase: Phase;
  n: number;
}
const FIRMWARE = [
  { id: 'opxy-121', name: 'OP-XY 1.2.1', menu: menu121 },
  { id: 'opxy-126', name: 'OP-XY 1.2.6', menu: menu126 },
  { id: 'open-xy', name: 'Open-XY 0.0.8', menu: menuOpenXy },
  { id: 'custom', name: 'Custom firmware', menu: menuCustom },
] as const;
const STOCK: Boot = { phase: 'stock', n: -1 };
/** The step after b, and how long b shows first. */
const after = (b: Boot): [number, Boot] =>
  b.phase === 'stock'
    ? [1800, { phase: 'xyf', n: -1 }]
    : b.phase === 'xyf'
      ? [1300, { phase: 'menu', n: -1 }]
      : [b.n < 0 ? 1400 : 3600, { phase: 'menu', n: b.n + 1 }];

function BootSequence() {
  const ref = useRef<HTMLElement>(null);
  const [boot, setBoot] = useState<Boot>(STOCK);
  const replay = useRef<() => void>(() => {});
  useEffect(() => {
    const still = window.matchMedia('(prefers-reduced-motion: reduce)');
    let now = STOCK;
    let inView = false;
    let timer = 0;
    const show = (b: Boot) => {
      now = b;
      setBoot(b);
    };
    const schedule = () => {
      window.clearTimeout(timer);
      if (!inView || document.hidden) return;
      if (still.matches) return show({ phase: 'menu', n: 0 });
      const [ms, next] = after(now);
      timer = window.setTimeout(() => {
        show(next);
        schedule();
      }, ms);
    };
    replay.current = () => {
      show(STOCK);
      schedule();
    };
    const threshold = 0.5;
    const observer = new IntersectionObserver(
      (entries) => {
        const entry = entries.at(-1);
        if (!entry) return;
        if (!entry.isIntersecting) show(STOCK);
        inView = entry.intersectionRatio >= threshold;
        schedule();
      },
      { threshold: [0, threshold] },
    );
    observer.observe(ref.current!);
    document.addEventListener('visibilitychange', schedule);
    return () => {
      observer.disconnect();
      document.removeEventListener('visibilitychange', schedule);
      window.clearTimeout(timer);
    };
  }, []);
  const { phase, n } = boot;
  const target = n < 0 ? null : FIRMWARE[n % FIRMWARE.length]!;
  const selected = target ?? FIRMWARE[0];
  return (
    <figure ref={ref} className="boot" data-phase={phase} data-boots={target?.id}>
      <div
        role="img"
        className="boot-diagram"
        aria-label={
          phase === 'stock'
            ? 'Bootloader directly to OP-XY 1.2.1'
            : `Bootloader to XY Forever and its Firmware menu, then ${FIRMWARE.map((f) => f.name).join(', ')}${target ? `: ${target.name} boots` : ''}`
        }
      >
        <div className="box">OP-XY bootloader 1.2.1</div>
        <i className="wire" />
        <div className="node" data-first={n <= 0 || undefined}>
          <span>XY Forever</span>
          {FIRMWARE.map((f) => (
            <img key={f.id} src={f.menu} alt="" width={960} height={432} data-on={f === selected || undefined} />
          ))}
        </div>
        <i className="wire">{target && <b key={n} className="fill" />}</i>
        <div className="fan">
          {target && (
            <span key={n} className="route" data-to={target.id}>
              <b className="h" />
              <b className="v" />
            </span>
          )}
        </div>
        <div className="branches">
          {FIRMWARE.map((f) => (
            <div key={f.id} className={cn('box', f.id)} data-lit={f === target || undefined}>
              {f.name}
            </div>
          ))}
        </div>
      </div>
      {phase === 'menu' && (
        <button type="button" className="replay" aria-label="Replay" title="Replay" onClick={() => replay.current()}>
          <RotateCcw aria-hidden size={16} />
        </button>
      )}
    </figure>
  );
}

// A way back in, drawn like the boot diagram and still: TE Boot's dev menu MTP fails; XY Forever's line runs lit to its
// own MTP and to this site's files.
function Recovery() {
  return (
    <figure className="recovery">
      <div
        role="img"
        className="recovery-diagram"
        aria-label="TE Boot's dev menu MTP fails; XY Forever's MTP and files on this site work"
      >
        <div className="box te">TE Boot</div>
        <div className="box xyf">XY Forever</div>
        <i className="wire dead" />
        <i className="wire live" />
        <div className="fan" />
        <div className="box fails">
          Dev menu MTP <b>✗</b>
        </div>
        <div className="box mtp">
          MTP <b>✓</b>
        </div>
        <div className="box site">
          Files on this site <b>✓</b>
        </div>
      </div>
    </figure>
  );
}

// Measured on one OP-XY and one Mac. TE Boot: one run each by hand, OP-XY 1.2.1, without the restart after it. XY Forever:
// the middle of three runs, OP-XY 1.2.6 with its factory files already there, a script pressing the buttons.
function Times() {
  return (
    <figure className="times">
      <table>
        <thead>
          <tr>
            <td />
            <th scope="col">TE Boot</th>
            <th scope="col">XY Forever</th>
          </tr>
        </thead>
        <tbody>
          <tr>
            <th scope="row">
              Sound pack, <NoBreak>227 MB</NoBreak>
              <small>Installing takes about as long in both</small>
            </th>
            <td>4 min 28 s</td>
            <td>3 min 48 s</td>
          </tr>
          <tr>
            <th scope="row">Official firmware</th>
            <td>2 min 21 s</td>
            <td>15 s</td>
          </tr>
        </tbody>
      </table>
      <figcaption className="note">
        One <OpXy />; TE Boot timed by hand once, XY Forever without hand time. XY Forever adds only the missing files;
        the first firmware takes about 20 s more.
      </figcaption>
    </figure>
  );
}

const cards: { motif: MotifName; title: string; line: ReactNode }[] = [
  {
    motif: 'firmware',
    title: 'Choose what boots',
    line: (
      <>
        Your favorite firmware starts automatically.{' '}
        <NoBreak>
          Hold <PlayKey />
        </NoBreak>{' '}
        at power-on to choose another.
      </>
    ),
  },
  {
    motif: 'packs',
    title: 'Manage sound packs',
    line: 'Install packs once and turn them on or off whenever you like. Every firmware shares them.',
  },
  {
    motif: 'workspace',
    title: 'Pick up where you left off',
    line: 'Each firmware keeps its own work in progress. Your saved projects are shared by all of them.',
  },
  {
    motif: 'storages',
    title: 'Access all your files',
    line: 'Browse, upload, and download files from both system and user storage, directly in your browser.',
  },
  {
    motif: 'undo',
    title: 'Change your mind',
    line: 'Review upcoming changes and undo them individually, or apply them all without booting.',
  },
  {
    motif: 'stock',
    title: 'Go back to stock',
    line: 'XY Forever keeps a checked copy of 1.2.1 and shows what comes back before you uninstall. If anything is missing, we’ll let you know.',
  },
];

// One session of the CLI's four uses, each with a line it prints (dev_entry, xyf.watch, dev_persist, xyf.logs).
const session = [
  [
    'boot a build once',
    'xyf dev ./build/os.ldr',
    'xyf dev: xyf-dev started once; the next plain start goes back to the saved setup',
  ],
  [
    'boot each new build',
    'xyf dev --watch ./builds',
    'xyf dev: watching builds; each new build boots once (Ctrl-C stops)',
  ],
  [
    'make it the startup firmware',
    'xyf dev --persist ./build/os.ldr',
    'xyf dev: boot requested; hold PLAY at power-on to switch firmware',
  ],
  ['copy the logs', 'xyf logs', 'xyf logs: copied 4 new of 4 files on the OP-XY'],
] as const;

const PIP = 'pip install xy-forever';

function CopyPip() {
  const [status, setStatus] = useState('Copy');
  async function copy() {
    try {
      await navigator.clipboard.writeText(PIP);
      setStatus('Copied');
    } catch {
      setStatus('Copy failed');
    }
  }
  return (
    <div className="pip">
      <code>{PIP}</code>
      <button className="cursor-pointer text-sm text-soft hover:text-primary" onClick={copy} aria-live="polite">
        {status}
      </button>
    </div>
  );
}

function Developers() {
  return (
    <section id="developers">
      <div className="dev">
        <div>
          <h2 className="eyebrow">For developers</h2>
          <p className="lead">Test a build from your terminal.</p>
          <CopyPip />
          <p className="note">No dev menu, no button presses: each new build boots by itself.</p>
          <p className="note">Python 3.11 or later.</p>
          <nav aria-label="Developer docs" className="links">
            <Reference href={doc('clients/python/README.md')}>CLI</Reference>
            <Reference href={doc('docs/protocol/transport.md')}>Serial</Reference>
            <Reference href={doc('docs/guide/menu.md#settings')}>MTP</Reference>
            <Reference href={doc('docs/PROTOCOL.md')}>Protocol</Reference>
            <Reference href={`${SOURCE}/tree/main/clients/python`}>Python</Reference>
            <Reference href={`${SOURCE}/tree/main/clients/ts`}>TypeScript</Reference>
          </nav>
        </div>
        <pre className="terminal">
          {session.map(([what, command, output]) => (
            <span key={command}>
              <span className="comment"># {what}</span>
              {'\n'}
              <span className="prompt">$ </span>
              <code>{command}</code>
              {'\n'}
              <samp>{output}</samp>
            </span>
          ))}
        </pre>
      </div>
    </section>
  );
}

/** A connection made while Home shows (found by itself, or the header's button): on to Manage, or the Manage page
 * that sent the visitor here. Home shows while connected too (the logo), and then stays. */
function useOnToManage(): void {
  useEffect(
    () =>
      useConnection.subscribe((now, before) => {
        if (now.client && !before.client) enterManage();
      }),
    [],
  );
}

export default function HomePage() {
  const hero = useRef<HTMLElement>(null);
  const closing = useRef<HTMLElement>(null);
  useDeviceDiscovery();
  useOnToManage();

  return (
    <div className="home">
      <SiteHeader />
      <main>
        <section ref={hero} className="hero">
          <div className="signal" aria-hidden>
            <DotField hero={hero} />
          </div>
          <div className="hero-copy relative z-10">
            <h1>
              Keep your <OpXy /> open. <em>Forever.</em>
            </h1>
            <p className="subtitle">
              Keep <a href="#firmware">official releases</a>, <NoBreak>Open-XY</NoBreak>, and your own builds side by
              side on your <OpXy />. Switch between them whenever you like.
            </p>
            <div className="mt-8 flex flex-wrap items-center gap-6 max-sm:gap-4">
              <InstallLink />
              <Reference href={SOURCE}>View source</Reference>
            </div>
            <p className="requirements">
              Installing XY Forever requires OS 1.2.1 and desktop Chrome or Edge.
              {!firmwareInboxSupported(pinned()?.protocol ?? '') && (
                <span>Firmware import is available in Preview or Canary.</span>
              )}
            </p>
          </div>
        </section>
        <section id="firmware" className="split">
          <div>
            <h2>
              Official firmware. Without the <NoBreak>lock-in.</NoBreak>
            </h2>
            <p>
              Drop a newer official .tfw on this site to add it next to your other firmware. Switch back to 1.2.1,{' '}
              <NoBreak>Open-XY</NoBreak>, or your own builds whenever you like.
            </p>
            <p className="update-warning">
              <strong>Use XY Forever’s firmware import for official updates.</strong> Updating through teenage
              engineering’s updater can permanently remove your ability to run custom firmware.
            </p>
          </div>
          <BootSequence />
        </section>
        <section id="recovery" className="split">
          <div>
            <h2>A way back in.</h2>
            <p>
              TE Boot's dev menu MTP can crash and leave no way to reach your files. XY Forever's menu has its own MTP
              for both storages, and this site can browse and fix files too. The bootloader is never written.
            </p>
          </div>
          <Recovery />
        </section>
        <section id="steps" className="split">
          <div>
            <h2>Fewer steps.</h2>
            <p>
              To add a sound pack with TE Boot, you switch off, hold COM and switch on, press track 1, copy the file to
              the disk, eject it, wait, and restart.
            </p>
            <p>With XY Forever, you drop the file on this site and press m4.</p>
          </div>
          <Times />
        </section>
        <section id="owners">
          <h2 className="sr-only">Features</h2>
          <div className="cards">
            {cards.map((card) => (
              <article key={card.motif}>
                <div className="picture" aria-hidden>
                  <DotMotif motif={card.motif} />
                </div>
                <h3>{card.title}</h3>
                <p>{card.line}</p>
              </article>
            ))}
          </div>
        </section>
        <Developers />
        <section ref={closing} className="install-band">
          <div className="signal" aria-hidden>
            <DotField hero={closing} />
          </div>
          <div className="relative z-10">
            <h2>
              Install on <OpXy /> 1.2.1
            </h2>
            <p>Back up your projects first. You’ll need a USB data cable and desktop Chrome or Edge.</p>
            <div className="mt-7">
              <InstallLink />
            </div>
          </div>
        </section>
      </main>
      <SiteFooter />
    </div>
  );
}
