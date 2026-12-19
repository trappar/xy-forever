import { useEffect, useRef, useState } from 'react';
import { DotField } from '@/components/dot-field.tsx';
import { Link, Navigate } from '@tanstack/react-router';
import { Logo } from '@/components/logo.tsx';
import { useConnection } from '../connection.ts';
import { useDeviceDiscovery } from '../detect.ts';
import './home.css';

const source = 'https://github.com/trappar/xy-forever';

function Arrow({ className }: { className?: string }) {
  return (
    <svg
      aria-hidden
      width="20"
      height="20"
      viewBox="0 0 20 20"
      fill="none"
      stroke="currentColor"
      strokeWidth="1.6"
      className={className}
    >
      <path d="M2 10h15M11 3.5l6.5 6.5-6.5 6.5" />
    </svg>
  );
}

function InstallLink() {
  return (
    <Link
      to="/install/"
      className="inline-flex items-center justify-center gap-6 bg-primary px-5 py-3.5 max-sm:px-4 max-sm:gap-3 font-medium text-black transition-colors hover:bg-[#ffba3c] hover:text-black"
    >
      Install XY Forever <Arrow />
    </Link>
  );
}

// Excerpts from dev_entry, xyf.watch, dev_persist and xyf.logs. Omit test timings (simulated devices).
const examples = [
  {
    label: 'Boot once',
    command: 'xyf dev ./build/os.ldr',
    output: 'xyf-dev started once; the next plain start goes back to the saved setup',
    description:
      'Upload a complete firmware image over USB and boot it once. The next normal power-on returns to your saved firmware.',
  },
  {
    label: 'Watch builds',
    command: 'xyf dev --watch ./builds',
    output: 'xyf dev: watching builds for new builds (Ctrl-C stops)',
    description:
      'Leave the CLI running while you work. Each time a new build appears in this directory, xyf uploads it and requests a one-time boot. Press Ctrl-C to stop watching.',
  },
  {
    label: 'Set default',
    command: 'xyf dev --persist ./build/os.ldr',
    output: 'boot requested. Hold PLAY at power-on for Firmware',
    description:
      'Save the build as your startup firmware, verify the selection and boot it. Hold PLAY at power-on to choose another build later. Requires protocol 1.41 or newer.',
  },
  {
    label: 'Read logs',
    command: 'xyf logs',
    output: 'xyf logs: 4 new of 4 on the OP-XY',
    description:
      'Return to the XY Forever menu after a test run. Copy new logs and boot reports to ./xyf-logs and inspect the end of the latest OS log in your terminal.',
  },
];

function CopyCommand({ command }: { command: string }) {
  const [status, setStatus] = useState('Copy');
  async function copy() {
    try {
      await navigator.clipboard.writeText(command);
      setStatus('Copied');
    } catch {
      setStatus('Copy failed');
    }
  }
  return (
    <button className="shrink-0 cursor-pointer text-sm text-soft hover:text-primary" onClick={copy} aria-live="polite">
      {status}
    </button>
  );
}

function DeveloperTools() {
  const [example, select] = useState(examples[0]!);
  return (
    <section id="cli">
      <div className="cli-heading">
        <h2>Command line</h2>
        <div>
          <p>
            Install <code>xyf</code> in a Python 3.11+ virtual environment with <code>pip install xy-forever</code>.
          </p>
          <a className="reference" href={source + '/blob/main/pypi/README.md'}>
            CLI reference <Arrow />
          </a>
        </div>
      </div>
      <div className="console">
        <div className="choices" role="group" aria-label="CLI examples">
          {examples.map((item) => (
            <button key={item.label} aria-pressed={example === item} onClick={() => select(item)}>
              {item.label}
            </button>
          ))}
        </div>
        <div className="terminal">
          <div className="flex items-start justify-between gap-4">
            <code className="select-all text-base">{example.command}</code>
            <CopyCommand key={example.label} command={example.command} />
          </div>
          <div className="label mt-4 mb-2">Example output</div>
          <samp className="block whitespace-pre-wrap text-sm leading-relaxed text-soft">{example.output}</samp>
          <p>{example.description}</p>
        </div>
      </div>
    </section>
  );
}

// Play the comparison once when it comes into view. A manual selection always wins.
function BootSequence() {
  const ref = useRef<HTMLElement>(null);
  const [installed, setInstalled] = useState(false);
  const [manual, setManual] = useState(false);
  useEffect(() => {
    if (manual || installed) return;
    let inView = false;
    let timer: number;
    const schedule = () => {
      window.clearTimeout(timer);
      if (inView && !document.hidden) timer = window.setTimeout(() => setInstalled(true), 3000);
    };
    const threshold = 0.9;
    const observer = new IntersectionObserver(
      ([entry]) => {
        inView = !!entry && entry.intersectionRatio >= threshold;
        schedule();
      },
      { threshold },
    );
    observer.observe(ref.current!);
    document.addEventListener('visibilitychange', schedule);
    return () => {
      observer.disconnect();
      document.removeEventListener('visibilitychange', schedule);
      window.clearTimeout(timer);
    };
  }, [manual, installed]);
  return (
    <figure ref={ref} className="sequence" data-installed={installed}>
      <svg
        viewBox="0 0 500 250"
        role="img"
        aria-label={
          installed
            ? 'Bootloader to XY Forever, then Official OS, Open-XY or a custom build'
            : 'Bootloader directly to Official OS'
        }
      >
        <path d="M250 52V192" stroke="currentColor" />
        <g className="branches">
          <path d="M83 192v-28h334v28" stroke="currentColor" fill="none" />
          <rect x="176" y="192" width="148" height="52" />
          <rect x="343" y="192" width="148" height="52" />
          <text x="250" y="224">
            Open-XY
          </text>
          <text x="417" y="224">
            Custom build
          </text>
        </g>
        <rect x="128" y="4" width="244" height="50" />
        <text x="250" y="35">
          OP-XY bootloader 1.2.1
        </text>
        <g className="manager">
          <rect x="152" y="88" width="196" height="50" />
          <text x="250" y="119">
            XY Forever
          </text>
        </g>
        <g className="official">
          <rect x="176" y="192" width="148" height="52" />
          <text x="250" y="224">
            Official OS
          </text>
        </g>
      </svg>
      <figcaption>
        {['Stock', 'With XY Forever'].map((label, i) => (
          <button
            key={label}
            aria-pressed={installed === Boolean(i)}
            onClick={() => {
              setManual(true);
              setInstalled(Boolean(i));
            }}
          >
            {label}
          </button>
        ))}
      </figcaption>
    </figure>
  );
}

export default function HomePage() {
  const connected = useConnection((s) => s.client !== null);
  const hero = useRef<HTMLElement>(null);
  useDeviceDiscovery();
  if (connected) return <Navigate to="/manage/" replace />;

  return (
    <div className="home">
      <header className="flex items-center justify-between gap-3 border-b py-4">
        <Logo className="max-sm:w-36" />
        <nav aria-label="Main" className="flex items-center gap-8 text-sm">
          <a href="#startup" className="max-md:hidden">
            Boot menu
          </a>
          <a href="#cli" className="max-md:hidden">
            CLI
          </a>
          <a href="#usb" className="max-md:hidden">
            USB
          </a>
          <a href="#roadmap" className="max-md:hidden">
            Roadmap
          </a>
          <Link to="/manage/" className="border border-input px-4 py-2.5 hover:border-primary">
            Connect<span className="max-sm:hidden"> device</span>
          </Link>
        </nav>
      </header>
      <main>
        <div className="opening">
          <section ref={hero} className="hero">
            <div className="hero-copy relative z-10">
              <h1 aria-label="XY Forever">
                XY <span>Forever</span>
              </h1>
              <p className="subtitle">An open-source firmware manager for the OP‑XY.</p>
              <p>
                Dual-boot the original OS and custom firmware. Test a build from your terminal over USB serial or
                transfer files over MTP.
              </p>

              <div className="mt-6 flex flex-wrap items-center gap-6 max-sm:gap-4">
                <InstallLink />
                <a className="reference" href={source}>
                  View source <Arrow />
                </a>
              </div>
              <p className="requirements text-balance">Requires OS 1.2.1 and desktop Chrome or Edge.</p>
            </div>
            <div className="signal" aria-hidden>
              <DotField hero={hero} />
            </div>
          </section>
          <section id="startup" className="split">
            <BootSequence />
            <div>
              <h2>Boot menu</h2>
              <p>
                XY Forever runs between the original bootloader and the OS. It takes the place of the dev menu for
                everyday use and leaves the bootloader untouched.
              </p>
              <p>
                Keep the official OS, Open-XY and your own builds on the device. Hold <kbd>PLAY</kbd> at power-on to
                choose one. Switch on normally to start your default.
              </p>
            </div>
          </section>
        </div>
        <DeveloperTools />
        <section id="usb">
          <h2>USB and content</h2>
          <div className="tools">
            <div>
              <svg aria-hidden viewBox="0 0 48 40">
                <path d="M3 29h7V10h9v19h9V10h9v19h8" />
              </svg>
              <h3>Serial</h3>
              <p>
                Automate uploads, request a boot or read device status. Your tools can use the same serial protocol as
                the web app.
              </p>
              <div className="mt-4 flex flex-wrap gap-x-5 gap-y-2">
                <a className="reference" href={source + '/blob/main/docs/PROTOCOL.md'}>
                  Protocol <Arrow />
                </a>
                <a className="reference" href={source + '/tree/main/xy_forever'}>
                  Python <Arrow />
                </a>
                <a className="reference" href={source + '/tree/main/clients/ts'}>
                  TypeScript <Arrow />
                </a>
              </div>
            </div>
            <div>
              <svg aria-hidden viewBox="0 0 48 40">
                <path d="M3 12h40l-8-8m8 24H3l8 8" />
              </svg>
              <h3>MTP</h3>
              <p>
                Transfer firmware, content packs and logs with an MTP client while serial stays connected. Both expose{' '}
                <code>/yaffs2</code>, the same storage as the dev menu.
              </p>
            </div>
            <div>
              <svg aria-hidden viewBox="0 0 48 40">
                <path d="M3 16v8m6-13v18m6-26v34m6-25v16m6-19v22m6-26v30m6-23v16m6-12v8" />
              </svg>
              <h3>Content packs</h3>
              <p>
                Install a pack once. Toggle it in the Content menu or the web app without copying it again. Changes take
                effect on the next boot.
              </p>
            </div>
          </div>
          <p className="storage-note">
            For projects, samples and presets on <code>/fat32</code>, use the original OS’s file transfer mode.
          </p>
        </section>
        <section id="roadmap" className="split">
          <div>
            <h2>Roadmap</h2>
            <p>Planned for future releases</p>
          </div>
          <div>
            <h3>Open-XY mods</h3>
            <p>Install, update and toggle individual mods from the web app and manage them on the OP-XY.</p>
            <h3>Official firmware upgrades</h3>
            <p>Run newer official OS versions while keeping the original bootloader and the option to switch back.</p>
          </div>
        </section>
        <section className="install-band">
          <div>
            <h2>Install on OP-XY 1.2.1</h2>
            <p>
              Back up your projects first. You’ll need a USB data cable and desktop Chrome or Edge. The official 1.2.5
              update is incompatible.
            </p>
          </div>
          <InstallLink />
        </section>
      </main>
      <footer className="flex flex-wrap items-center gap-6 py-8 text-sm text-muted-foreground">
        <span className="mr-auto">XY Forever · Independent open-source project</span>
        <a href={source + '/blob/main/docs/GUIDE.md'}>User guide</a>
        <a href={source}>GitHub ↗</a>
      </footer>
    </div>
  );
}
