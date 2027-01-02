// The header of the pages without the sidebar (Home, Install, the tutorial): the logo, which leads Home, the user guide and the
// source (as icons on phones), the link's state (Install: once connected), and one button to the OP-XY (Install: at its
// first step only): "Open my OP-XY" once this browser has connected to it (or is now), else "Connect device". Connected,
// it leads to Manage; else it connects in place: an OP-XY this browser was given that answers, otherwise the connect
// dialog (Find my OP-XY: the browser's chooser).
import { Link, useMatch } from '@tanstack/react-router';
import { useIsMutating } from '@tanstack/react-query';
import { useFrom } from '@/app/back.tsx';
import { ExternalLink } from '@/components/external-link.tsx';
import { BookOpen, GitHubMark } from '@/components/icons.tsx';
import { Logo } from '@/components/logo.tsx';
import { cn } from '@/lib/utils.ts';
import { remembered, useConnection } from '@/link/connection.ts';
import { enterManage, findDevice } from '@/link/detect.ts';
import { CONNECTING, adopt } from '@/link/device.ts';

export const SOURCE = 'https://github.com/trappar/xy-forever';
export const doc = (path: string) => `${SOURCE}/blob/main/${path}`;
/** The side margins of the header and the footer: wide windows centre 1280 px. */
export const SITE_GUTTER = 'px-[max(6vw,calc((100vw-1280px)/2))]';

/** Text from tablet width up; on phones an icon in a 40 px tap target, muted until hovered or focused. */
const ICON_LINK =
  'max-md:-mx-1.5 max-md:grid max-md:size-10 max-md:shrink-0 max-md:place-items-center max-md:text-muted-foreground max-md:hover:text-foreground max-md:focus-visible:text-foreground';

export function SiteHeader() {
  // that page finds or connects the OP-XY itself: no button once its first step is done, or for a visitor another site
  // sent, whom Manage would lead away from it
  const installing = useMatch({ from: '/install/', shouldThrow: false }) !== undefined;
  const learning = useMatch({ from: '/tutorial', shouldThrow: false }) !== undefined; // finds the OP-XY itself too
  const sent = useFrom() !== undefined;
  const started = useConnection((s) => s.installStep !== 1);
  return (
    <header className={cn('flex h-[74px] shrink-0 items-center justify-between gap-3', SITE_GUTTER)}>
      <Link to="/" className="w-fit">
        <Logo className="max-sm:w-32 max-[359px]:w-24!" />
      </Link>
      <nav aria-label="Main" className="flex items-center gap-8 text-sm max-sm:gap-3">
        <ExternalLink
          href={`${SOURCE}#for-op-xy-owners`}
          label="User guide"
          className={ICON_LINK}
          arrowClassName="max-md:hidden"
        >
          <span className="max-md:hidden">User guide</span>
          <BookOpen aria-hidden size={18} className="md:hidden" />
        </ExternalLink>
        <ExternalLink href={SOURCE} label="GitHub" className={ICON_LINK} arrowClassName="max-md:hidden">
          <span className="max-md:hidden">GitHub</span>
          <GitHubMark size={18} className="md:hidden" />
        </ExternalLink>
        {/* on phones the button alone, beside the icons */}
        <LinkStatus className="max-sm:hidden" installing={installing || learning} />
        {!learning && !(installing && (sent || started)) && <OpenButton />}
      </nav>
    </header>
  );
}

const BUTTON =
  'border border-input px-4 py-2.5 whitespace-nowrap text-foreground hover:border-primary disabled:opacity-60 max-sm:px-3';

/** Manage while connected; else a look for the OP-XY this browser was given, then the connect dialog. */
function OpenButton() {
  const connected = useConnection((s) => s.client !== null);
  const known = connected || remembered();
  const looking = useConnection((s) => s.connecting === 'looking');
  const label = known ? (
    <>
      <span className="max-sm:hidden">Open my</span>
      <span className="sm:hidden">My</span> OP-XY
    </>
  ) : (
    <>
      Connect<span className="max-sm:hidden"> device</span>
    </>
  );
  if (connected)
    return (
      <Link to="/manage/" className={BUTTON}>
        {label}
      </Link>
    );
  const open = async () => {
    // a click: after Disconnect, looks are allowed again (link/detect.ts)
    useConnection.setState({ held: false, connecting: 'looking' });
    const found = await findDevice();
    const { client, connecting } = useConnection.getState();
    if (!found) {
      // gone to another page meanwhile, or connected by the page's own look: nothing to ask
      if (connecting === 'looking') useConnection.setState({ connecting: client ? null : 'asking' });
      return;
    }
    useConnection.setState({ connecting: null });
    adopt(found);
    enterManage();
  };
  return (
    <button type="button" className={BUTTON} disabled={looking} onClick={() => void open()}>
      {label}
    </button>
  );
}

export const Dot = ({ className }: { className: string }) => (
  <span aria-hidden className={cn('size-2 shrink-0 rounded-full', className)} />
);

/** The link without the sidebar: Connected, Connecting (the Find click) or Not connected (not on Install: its owner is
 * plugged in, at TE Boot). */
function LinkStatus({ className, installing }: { className?: string; installing: boolean }) {
  const connected = useConnection((s) => s.client !== null);
  const connecting = useIsMutating({ predicate: (m) => m.meta?.label === CONNECTING }) > 0;
  const working = useIsMutating() > 0;
  if (installing && !connected && !connecting) return null;
  const [dot, text] = connected
    ? [working ? 'pulse-dot bg-primary' : 'bg-connected', 'Connected']
    : connecting
      ? ['pulse-dot bg-primary', 'Connecting']
      : ['bg-input', 'Not connected'];
  return (
    <span className={cn('flex items-center gap-2 text-muted-foreground', className)} data-testid="link">
      <Dot className={dot} />
      <span className="max-sm:sr-only">{text}</span>
    </span>
  );
}

/** The title of a page under this header (Install), in Home's type. */
export const COLUMN_TITLE =
  'm-0 text-[clamp(38px,4.4vw,64px)] leading-[1.02] font-medium tracking-[-0.05em] text-balance';
