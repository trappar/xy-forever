// The header of the pages without the sidebar (Home, Install, Manage before it connects): the logo, which leads Home,
// the user guide and the source (as icons on phones), and one button to the OP-XY: "Open my OP-XY" once this
// browser has connected to it (or is now), else "Connect device". With status, the link's state beside it.
import { Link } from '@tanstack/react-router';
import { useIsMutating } from '@tanstack/react-query';
import { Logo } from '@/components/logo.tsx';
import { cn } from '@/lib/utils.ts';
import { remembered, useConnection } from '../connection.ts';
import { CONNECTING } from '../device.ts';

export const SOURCE = 'https://github.com/trappar/xy-forever';
export const doc = (path: string) => `${SOURCE}/blob/main/${path}`;

/** Text from tablet width up; on phones an icon in a 40 px tap target, muted until hovered or focused. */
const ICON_LINK =
  'max-md:-mx-1.5 max-md:grid max-md:size-10 max-md:shrink-0 max-md:place-items-center max-md:text-muted-foreground max-md:hover:text-foreground max-md:focus-visible:text-foreground';
const ICON = { width: 18, height: 18, className: 'md:hidden' };

export function SiteHeader({ action = true, status = false }: { action?: boolean; status?: boolean }) {
  const connected = useConnection((s) => s.client !== null);
  const known = connected || remembered();
  return (
    <header className="flex h-[74px] shrink-0 items-center justify-between gap-3 px-[max(6vw,calc((100vw-1280px)/2))]">
      <Link to="/" className="w-fit">
        <Logo className="max-sm:w-32 max-[359px]:w-24!" />
      </Link>
      <nav aria-label="Main" className="flex items-center gap-8 text-sm max-sm:gap-3">
        <a href={`${SOURCE}#for-op-xy-owners`} aria-label="User guide" className={ICON_LINK}>
          <span className="max-md:hidden">User guide</span>
          <svg
            aria-hidden
            viewBox="0 0 24 24"
            fill="none"
            stroke="currentColor"
            strokeWidth="2"
            strokeLinecap="round"
            strokeLinejoin="round"
            {...ICON}
          >
            {/* Lucide book-open (ISC) */}
            <path d="M12 7v14" />
            <path d="M3 18a1 1 0 0 1-1-1V4a1 1 0 0 1 1-1h5a4 4 0 0 1 4 4 4 4 0 0 1 4-4h5a1 1 0 0 1 1 1v13a1 1 0 0 1-1 1h-6a3 3 0 0 0-3 3 3 3 0 0 0-3-3z" />
          </svg>
        </a>
        <a href={SOURCE} aria-label="GitHub" className={ICON_LINK}>
          <span className="max-md:hidden">GitHub ↗</span>
          <svg aria-hidden viewBox="0 0 24 24" fill="currentColor" {...ICON}>
            {/* Simple Icons GitHub mark (CC0) */}
            <path d="M12 .297c-6.63 0-12 5.373-12 12 0 5.303 3.438 9.8 8.205 11.385.6.113.82-.258.82-.577 0-.285-.01-1.04-.015-2.04-3.338.724-4.042-1.61-4.042-1.61C4.422 18.07 3.633 17.7 3.633 17.7c-1.087-.744.084-.729.084-.729 1.205.084 1.838 1.236 1.838 1.236 1.07 1.835 2.809 1.305 3.495.998.108-.776.417-1.305.76-1.605-2.665-.3-5.466-1.332-5.466-5.93 0-1.31.465-2.38 1.235-3.22-.135-.303-.54-1.523.105-3.176 0 0 1.005-.322 3.3 1.23.96-.267 1.98-.399 3-.405 1.02.006 2.04.138 3 .405 2.28-1.552 3.285-1.23 3.285-1.23.645 1.653.24 2.873.12 3.176.765.84 1.23 1.91 1.23 3.22 0 4.61-2.805 5.625-5.475 5.92.42.36.81 1.096.81 2.22 0 1.606-.015 2.896-.015 3.286 0 .315.21.69.825.57C20.565 22.092 24 17.592 24 12.297c0-6.627-5.373-12-12-12" />
          </svg>
        </a>
        {/* on phones the button alone, beside the icons */}
        {status && <LinkStatus className={cn(action && 'max-sm:hidden')} />}
        {action && (
          <Link
            to="/manage/"
            // a click: after Disconnect, Manage may look for the OP-XY again (detect.ts)
            onClick={() => useConnection.setState({ held: false })}
            className="border border-input px-4 py-2.5 whitespace-nowrap text-foreground hover:border-primary max-sm:px-3"
          >
            {known ? (
              <>
                <span className="max-sm:hidden">Open my</span>
                <span className="sm:hidden">My</span> OP-XY
              </>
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
function LinkStatus({ className }: { className?: string }) {
  const connected = useConnection((s) => s.client !== null);
  const connecting = useIsMutating({ predicate: (m) => m.meta?.label === CONNECTING }) > 0;
  const working = useIsMutating() > 0;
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

/** The title of a page under this header (Install, Connect), in Home's type. */
export const COLUMN_TITLE =
  'm-0 text-[clamp(38px,4.4vw,64px)] leading-[1.02] font-medium tracking-[-0.05em] text-balance';
