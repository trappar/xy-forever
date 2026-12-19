import { useState } from 'react';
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
      className="inline-flex items-center justify-center gap-6 bg-primary px-6 py-4 max-sm:px-4 max-sm:gap-3 font-medium text-black transition-colors hover:bg-[#ffba3c] hover:text-black"
    >
      Install XY Forever <Arrow />
    </Link>
  );
}

const screens = [
  {
    name: 'Menu',
    file: 'menu',
    alt: 'XY Forever menu with Open-XY selected, two content packs on and one pending change.',
  },
  {
    name: 'Firmware',
    file: 'library',
    alt: 'Firmware list with OP-XY 1.2.1 running, Open-XY set to boot next and a test build available.',
  },
  { name: 'Content', file: 'packs', alt: 'Content packs with Drum breaks and Percussion on and Field recordings off.' },
  { name: 'USB', file: 'usb', alt: 'USB settings with MTP and serial both enabled.' },
];

function ScreenPreview() {
  const [screen, select] = useState(screens[0]!);
  return (
    <figure className="preview">
      <figcaption className="label flex items-center justify-between">
        <span>On-device menu</span>
        <span>480 × 216</span>
      </figcaption>
      <div className="display">
        <img width="480" height="216" src={`${import.meta.env.BASE_URL}menu/${screen.file}.png`} alt={screen.alt} />
      </div>
      <div role="group" aria-label="Preview screen" className="choices">
        {screens.map((s) => (
          <button key={s.file} aria-pressed={screen === s} onClick={() => select(s)}>
            {s.name}
          </button>
        ))}
      </div>
    </figure>
  );
}

// Excerpts from dev_entry, xyf.watch, dev_persist and xyf.logs. Omit test timings (simulated devices).
const examples = [
  {
    label: 'Boot once',
    command: 'uvx xy-forever dev ./build/os.ldr',
    output: 'xyf-dev started once; the next plain start goes back to the saved setup',
    description:
      'Upload a complete firmware image over USB and boot it once. The next normal power-on returns to your saved firmware. With uv installed, this command runs without cloning the repository.',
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
    <section id="cli" className="spread">
      <div>
        <h2>Command line</h2>
        <p>
          Run your own firmware on the OP-XY straight from your build directory. Connect over USB with XY Forever
          installed.
        </p>
        <p>
          For repeated use, install <code>xyf</code> in a Python 3.11+ virtual environment with{' '}
          <code>pip install xy-forever</code>.
        </p>
        <a className="reference" href={source + '/blob/main/pypi/README.md'}>
          CLI reference <Arrow />
        </a>
      </div>
      <div>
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
          <div className="label mt-7 mb-2">Example output · excerpt</div>
          <samp className="block whitespace-pre-wrap text-sm leading-relaxed text-soft">{example.output}</samp>
        </div>
        <p>{example.description}</p>
      </div>
    </section>
  );
}

const questions = [
  [
    'Which OP-XYs are supported?',
    'XY Forever requires the 1.2.1 bootloader. If you’ve installed the official 1.2.5 update, XY Forever won’t work on your device. The built-in updater can’t downgrade it.',
  ],
  [
    'What does installation involve?',
    'Back up your projects first. Use Chrome or Edge on a computer and a USB data cable. The installer walks you through the dev menu, file transfer, writing XY Forever to the boot partition and restarting. The original bootloader stays intact.',
  ],
  [
    'How do I connect after installing?',
    'Hold PLAY while switching on your OP-XY, then connect over USB. If your browser already has access, this site opens the Device page automatically. Otherwise, select Connect device.',
  ],
  [
    'What if a build won’t start?',
    'If the selected firmware is missing or fails its checks, XY Forever opens its menu. If a build crashes after it starts, power off, hold PLAY and switch on to choose another build. Only run firmware you trust. Image checks can’t tell you what the code will do.',
  ],
  [
    'How do I go back to stock?',
    'Select OP-XY 1.2.1 in Firmware to run the original OS. To remove XY Forever and its library and settings, use Uninstall on the Device page or in Settings → About on your OP-XY. Hold COM at power-on to reach the original recovery menu.',
  ],
];

export default function HomePage() {
  const connected = useConnection((s) => s.client !== null);
  useDeviceDiscovery();
  if (connected) return <Navigate to="/manage/" replace />;

  return (
    <div className="home">
      <header className="flex items-center justify-between gap-3 border-b py-6">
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
          <a href="#faq" className="max-md:hidden">
            FAQ
          </a>
          <Link to="/manage/" className="border border-input px-4 py-2.5 hover:border-primary">
            Connect<span className="max-sm:hidden"> device</span>
          </Link>
        </nav>
      </header>
      <main>
        <section className="hero spread">
          <div>
            <h1>XY Forever</h1>
            <p className="subtitle">An open-source firmware manager for the OP‑XY.</p>
            <p>
              Dual-boot the original OS and custom firmware. Test a build from your terminal over USB serial or transfer
              files over MTP.
            </p>
            <p>
              XY Forever runs before the OS, giving you an alternative to the stock boot menu while leaving the original
              bootloader intact.
            </p>
            <div className="mt-8 flex flex-wrap items-center gap-6 max-sm:gap-4">
              <InstallLink />
              <a className="reference" href={source}>
                View source <Arrow />
              </a>
            </div>
            <p className="requirements text-balance">Requires OS 1.2.1 and desktop Chrome or Edge.</p>
          </div>
          <ScreenPreview />
        </section>
        <section id="startup" className="spread">
          <div>
            <h2>Boot menu</h2>
            <p>
              Switch on normally to start your default firmware. Hold <kbd>PLAY</kbd> at power-on to open XY Forever.
            </p>
            <p>
              Add an <code>os.ldr</code> from the web app to keep your own builds alongside the official OS and Open-XY.
              On the Firmware row, turn the second knob to choose a build and press <kbd>m4</kbd> to boot it. You can
              switch without a computer.
            </p>
          </div>
          <figure className="boot">
            <figcaption className="label">Boot sequence</figcaption>
            <div>
              OP-XY bootloader <span className="text-muted-foreground">1.2.1</span>
            </div>
            <div className="text-primary">XY Forever</div>
            <ul>
              <li>Official OS</li>
              <li>Open-XY</li>
              <li>Custom build</li>
            </ul>
          </figure>
        </section>
        <DeveloperTools />
        <section id="usb" className="spread">
          <div>
            <h2>USB access</h2>
            <p>
              The XY Forever menu supports serial and MTP at the same time. Both give you access to <code>/yaffs2</code>
              , the storage area exposed by the stock dev menu.
            </p>
            <p>
              For projects, samples and presets on <code>/fat32</code>, use the original OS’s file transfer mode.
            </p>
          </div>
          <div>
            <h3>Serial</h3>
            <p>
              Automate uploads, request a boot or read device status from your own tools. The web app uses the same
              published protocol.
            </p>
            <div className="mt-4 flex flex-wrap gap-x-6 gap-y-2">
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
            <h3>MTP</h3>
            <p>
              Browse files, copy logs and transfer firmware and content packs using an MTP client, without reopening the
              dev menu.
            </p>
          </div>
        </section>
        <section className="spread">
          <h2>Content packs</h2>
          <div>
            <p>
              Install a pack once. Turn it off in the Content menu or the web app, then turn it back on without
              transferring it again. Your choices take effect on the next boot.
            </p>
          </div>
        </section>
        <section className="spread">
          <div>
            <h2>Roadmap</h2>
            <p>Planned for future releases.</p>
          </div>
          <div>
            <h3>Open-XY mods</h3>
            <p>Install, enable, disable and update individual mods from the web app and manage them on the OP-XY.</p>
            <h3>Official firmware upgrades</h3>
            <p>
              Run newer official OS releases while retaining XY Forever, the original bootloader and the option to
              switch back.
            </p>
          </div>
        </section>
        <section id="faq" className="spread">
          <h2>Compatibility and recovery</h2>
          <div>
            {questions.map(([question, answer]) => (
              <details key={question} className="group border-b first:-mt-4 last:border-0">
                <summary className="flex cursor-pointer items-center justify-between gap-4 py-4 text-lg tracking-tight hover:text-primary">
                  {question}
                  <span aria-hidden className="text-xl text-primary group-open:rotate-45">
                    +
                  </span>
                </summary>
                <p className="pb-6">{answer}</p>
              </details>
            ))}
          </div>
        </section>
        <section className="flex flex-wrap items-center justify-between gap-6 border-y py-14">
          <h2>Install on OP-XY 1.2.1</h2>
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
