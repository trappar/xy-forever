import { Link, Navigate } from '@tanstack/react-router';
import { Instrument, PlayKeyDetail } from '@/components/instrument.tsx';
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
      className="inline-flex items-center justify-center gap-6 bg-primary px-6 py-4 max-sm:w-full font-medium text-black transition-colors hover:bg-[#ffba3c] hover:text-black"
    >
      Install XY Forever <Arrow />
    </Link>
  );
}

function Artwork() {
  return (
    <div aria-hidden className="studio">
      <svg viewBox="0 0 1000 600" fill="none" className="waves">
        {Array.from({ length: 48 }, (_, i) => (
          <path
            key={i}
            stroke="currentColor"
            strokeWidth="2"
            strokeDasharray=".1 5"
            strokeLinecap="round"
            opacity={0.36 + 0.63 * Math.sin((i * Math.PI) / 48)}
            d={`M0 ${320 + i * 2} C210 ${355 + i * 5} 232 ${-139 + i * 14} 490 ${175 + i * 7} S760 ${625 - i * 14} 1000 ${240 - i * 2}`}
          />
        ))}
      </svg>
      <div className="instrument">
        <Instrument />
      </div>
    </div>
  );
}

const features = [
  {
    name: 'Switch firmware',
    icon: <path d="m2 10 16-8 16 8-16 8zM2 18l16 8 16-8M2 26l16 8 16-8" />,
    copy: 'Try a new build at home and go back to a familiar one for a show. Once both are on your OP-XY, you can switch without a computer.',
  },
  {
    name: 'Curate your sounds',
    icon: <path d="M2 15v6m5-11v16m5-22v28m6-20v12m5-17v22m5-18v14m5-10v6" />,
    copy: 'Load a new sound pack over USB. Turn off the packs you’re done with and bring them back later without reinstalling them.',
  },
  {
    name: 'Move files over USB',
    icon: <path d="M2 30V5h12l4 5h15v20H2zm0 0 4-15h28l-1 15" />,
    copy: 'Drop samples into a folder on your OP-XY, rename files, or copy a recording to your computer, all from your browser.',
  },
];

const questions = [
  [
    'Which OP-XYs are supported?',
    'XY Forever requires the 1.2.1 bootloader. If you’ve installed the official 1.2.5 update, XY Forever won’t work on your device. The built-in updater can’t downgrade it.',
  ],
  [
    'What do I need to install it?',
    'Use Chrome or Edge on a computer and a USB cable that carries data. The installer walks you through the OP-XY dev menu, the file transfer and the first restart. Back up your projects before you start.',
  ],
  [
    'How do I connect after installing?',
    'Hold PLAY while switching on your OP-XY, then connect it over USB. This site opens the Device page automatically if your browser already has access. Otherwise, select Connect at the top of this page.',
  ],
  [
    'Can I go back to the original OS?',
    'Yes. Choose OP-XY 1.2.1 in the firmware library to play the official OS. To remove XY Forever completely, use Uninstall on the Device page or in Settings → About on your OP-XY. This removes the XY Forever library and settings. The original bootloader stays untouched.',
  ],
  [
    'Can I use mods?',
    'Mod management is planned for a future release. Today you can add a custom firmware build as an .ldr file. Only use firmware from people you trust.',
  ],
];

export default function HomePage() {
  const connected = useConnection((s) => s.client !== null);
  useDeviceDiscovery();
  if (connected) return <Navigate to="/manage/" replace />;

  return (
    <div className="home overflow-clip">
      <header className="flex items-center justify-between gap-4 border-b py-6">
        <Logo className="max-sm:w-36" />
        <nav aria-label="Main" className="flex items-center gap-9 text-sm">
          <a href="#features" className="max-md:hidden">
            Features
          </a>
          <a href="#faq" className="max-md:hidden">
            FAQ
          </a>
          <a href={source} className="flex items-center gap-1 max-md:hidden">
            GitHub <Arrow className="size-4 -rotate-45" />
          </a>
          <Link
            to="/manage/"
            className="flex items-center gap-2.5 border border-input px-4 py-2.5 hover:border-primary max-sm:px-3"
          >
            <svg
              aria-hidden
              width="17"
              height="17"
              viewBox="0 0 18 18"
              fill="none"
              stroke="currentColor"
              strokeWidth="1.4"
            >
              <path d="M5 5h8v4a4 4 0 0 1-8 0zM7 1v4m4-4v4m-2 8v4" />
            </svg>
            <span>
              Connect<span className="max-sm:hidden"> device</span>
            </span>
          </Link>
        </nav>
      </header>
      <main>
        <section className="hero relative grid items-center">
          <div className="relative z-10">
            <h1 className="font-medium">
              Your OP–XY,
              <br />
              your way<span className="text-primary">.</span>
            </h1>
            <p className="intro mt-7 max-w-[26em] text-pretty text-soft">
              XY Forever is a free, open-source firmware manager for the OP-XY. Keep custom builds alongside the
              original OS and switch between them at power-on.
            </p>
            <div className="mt-9 flex flex-wrap items-center gap-x-7 gap-y-4 max-sm:justify-center">
              <InstallLink />
              <a href="#how" className="flex items-center gap-2 text-sm">
                How it works <Arrow className="size-4 rotate-90" />
              </a>
            </div>
            <p className="mt-4 text-balance text-sm text-muted-foreground max-sm:text-center">
              Requires OS 1.2.1 and desktop Chrome or Edge.
            </p>
          </div>
          <Artwork />
        </section>
        <section
          id="features"
          aria-label="Features"
          className="relative grid gap-10 border-y py-14 md:grid-cols-3 md:py-16"
        >
          {features.map(({ name, icon, copy }) => (
            <div key={name}>
              <svg
                aria-hidden
                width="36"
                height="36"
                viewBox="0 0 36 36"
                fill="none"
                stroke="currentColor"
                strokeWidth="2"
                className="text-primary"
              >
                {icon}
              </svg>
              <h2 className="mt-6 mb-3 text-2xl font-medium tracking-tight">{name}</h2>
              <p className="max-w-[37ch] text-pretty leading-relaxed text-soft">{copy}</p>
            </div>
          ))}
        </section>
        <section id="how" className="grid items-center gap-10 border-b py-18 md:grid-cols-2 md:py-24">
          <div>
            <h2 className="mb-6 text-4xl font-medium tracking-[-.045em] lg:text-5xl">Hold PLAY to choose.</h2>
            <p className="max-w-[42ch] text-lg leading-relaxed text-soft">
              Once you’ve installed XY Forever, turn on your OP-XY as usual to go straight to your music.
            </p>
            <p className="mt-4 max-w-[42ch] text-lg leading-relaxed text-soft">
              Want to try another build? Hold PLAY as you switch on. Turn the second knob on the Firmware row, then
              press m4 to start your selection.
            </p>
          </div>
          <PlayKeyDetail />
        </section>
        <section id="faq" className="grid gap-8 border-b py-16 md:grid-cols-[1fr_2fr] md:py-24">
          <h2 className="text-4xl font-medium tracking-[-.045em] lg:text-5xl">FAQ</h2>
          <div>
            {questions.map(([question, answer]) => (
              <details key={question} className="group border-b first:-mt-1 last:border-0">
                <summary className="flex cursor-pointer items-center justify-between gap-4 py-5 text-lg tracking-tight hover:text-primary md:text-xl">
                  {question}{' '}
                  <span aria-hidden className="text-2xl text-primary group-open:rotate-45">
                    +
                  </span>
                </summary>
                <p className="max-w-[62ch] pb-6 leading-relaxed text-soft">{answer}</p>
              </details>
            ))}
          </div>
        </section>
        <section className="flex flex-wrap items-center justify-between gap-6 py-16">
          <h2 className="text-4xl tracking-[-.045em] md:text-5xl">Ready to try it?</h2>
          <InstallLink />
        </section>
      </main>
      <footer className="flex flex-wrap items-center gap-6 border-t py-8 text-sm text-muted-foreground">
        <span className="mr-auto">An independent project for the OP-XY.</span>
        <a href={source + '/blob/main/docs/GUIDE.md'}>User guide</a>
        <a href={source}>GitHub ↗</a>
      </footer>
    </div>
  );
}
