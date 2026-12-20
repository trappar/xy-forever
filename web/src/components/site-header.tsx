// The header of the pages without the sidebar (Home, Install, Manage before it connects): the logo, which leads Home,
// the user guide and the source (from tablet width up), and one button to the OP-XY: "Open my OP-XY" once this
// browser has connected to it (or is now), else "Connect device". With status, the link's state beside it.
import { Link } from '@tanstack/react-router';
import { useIsMutating } from '@tanstack/react-query';
import { Logo } from '@/components/logo.tsx';
import { cn } from '@/lib/utils.ts';
import { remembered, useConnection } from '../connection.ts';
import { CONNECTING } from '../device.ts';

export const SOURCE = 'https://github.com/trappar/xy-forever';
export const doc = (path: string) => `${SOURCE}/blob/main/${path}`;

export function SiteHeader({ action = true, status = false }: { action?: boolean; status?: boolean }) {
  const connected = useConnection((s) => s.client !== null);
  const known = connected || remembered();
  return (
    <header className="flex h-[74px] shrink-0 items-center justify-between gap-3 px-[max(6vw,calc((100vw-1280px)/2))]">
      <Link to="/" className="w-fit">
        <Logo className="max-sm:w-32" />
      </Link>
      <nav aria-label="Main" className="flex items-center gap-8 text-sm max-sm:gap-3">
        <a href={doc('docs/GUIDE.md')} className="max-md:hidden">
          User guide
        </a>
        <a href={SOURCE} className="max-md:hidden">
          GitHub ↗
        </a>
        {status && <LinkStatus />}
        {action && (
          <Link
            to="/manage/"
            // a click: after Disconnect, Manage may look for the OP-XY again (detect.ts)
            onClick={() => useConnection.setState({ held: false })}
            className="border border-input px-4 py-2.5 whitespace-nowrap text-foreground hover:border-primary max-sm:px-3"
          >
            {known ? (
              'Open my OP-XY'
            ) : (
              <>
                Connect<span className="max-sm:hidden"> device</span>
              </>
            )}
          </Link>
        )}
      </nav>
    </header>
  );
}

const Dot = ({ className }: { className: string }) => (
  <span aria-hidden className={cn('size-2 shrink-0 rounded-full', className)} />
);

/** The link without the sidebar: Connected, Connecting (the Find click) or Not connected. */
function LinkStatus() {
  const connected = useConnection((s) => s.client !== null);
  const connecting = useIsMutating({ predicate: (m) => m.meta?.label === CONNECTING }) > 0;
  const working = useIsMutating() > 0;
  const [dot, text] = connected
    ? [working ? 'pulse-dot bg-primary' : 'bg-connected', 'Connected']
    : connecting
      ? ['pulse-dot bg-primary', 'Connecting']
      : ['bg-input', 'Not connected'];
  return (
    <span className="flex items-center gap-2 text-muted-foreground" data-testid="link">
      <Dot className={dot} />
      <span className="max-sm:sr-only">{text}</span>
    </span>
  );
}

/** The title of a page under this header (Install, Connect), in Home's type. */
export const COLUMN_TITLE =
  'm-0 text-[clamp(38px,4.4vw,64px)] leading-[1.02] font-medium tracking-[-0.05em] text-balance';
