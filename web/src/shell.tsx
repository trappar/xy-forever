// The app's frame (#457): a sidebar with the logo, the pages while an OP-XY is connected (Device, Firmware, Content with
// its packs on, Files; Mods while mods are on) and the OP-XY's status (free space, the link and Disconnect); then the
// page, with the dialog after an install, the notices and questions.
import type { ReactNode } from 'react';
import { Link, Outlet, useMatch, useSearch } from '@tanstack/react-router';
import { useIsMutating } from '@tanstack/react-query';
import { packOn } from 'xy-forever-client';
import { Toaster } from '@/components/ui/sonner.tsx';
import { Button } from '@/components/ui/button.tsx';
import { Dialog, DialogContent, DialogTitle } from '@/components/ui/dialog.tsx';
import { Logo } from '@/components/logo.tsx';
import { bytesText } from '@/lib/size.ts';
import { cn } from '@/lib/utils.ts';
import { AskDialog } from './ask.tsx';
import { useConnection } from './connection.ts';
import { useDeviceCheck, useFreeSpace, usePacks } from './data.ts';
import { modsOn } from './flags.ts';
import { CONNECTING, disconnect, useAction } from './device.ts';
import { openManage } from './detect.ts';

const PAGES = [
  ['/manage/', 'Device', 'manage/device'],
  ['/manage/firmware/', 'Firmware', 'manage/firmware'],
  ['/manage/content/', 'Content', 'manage/content'],
  ['/manage/files/', 'Files', 'manage/files'],
  ['/manage/mods/', 'Mods', 'manage/mods'],
] as const;
/** The pages now (#393: no Mods with mods off). */
const pages = () => PAGES.filter(([to]) => modsOn() || to !== '/manage/mods/');

export function AppShell() {
  const home = useMatch({ from: '/', shouldThrow: false });
  return home ? (
    <Outlet />
  ) : (
    <Shell>
      <Outlet />
    </Shell>
  );
}

export function Shell({ children }: { children: ReactNode }) {
  const connected = useConnection((s) => s.client !== null);
  useDeviceCheck(connected);
  return (
    <div className="flex min-h-screen flex-col md:flex-row">
      <aside className="relative z-10 flex shrink-0 flex-col border-b bg-background px-5 pt-7 pb-6 md:sticky md:top-0 md:h-screen md:w-[248px] md:border-r md:border-b-0">
        {connected ? (
          <Logo className="mb-9 ml-2.5" />
        ) : (
          <Link to="/" className="mb-9 ml-2.5 w-fit">
            <Logo />
          </Link>
        )}
        {connected && <Pages />}
        <div className="grow" />
        <StockRestoredNotice />
        <Status connected={connected} />
      </aside>
      <main className="relative flex min-w-0 flex-1 flex-col px-[clamp(20px,5vw,64px)] pt-14 pb-16">
        {children}
        <InstalledDialog />
      </main>
      <Toaster />
      <AskDialog />
    </div>
  );
}

function Pages() {
  const packs = usePacks().data;
  const on = packs?.packs.filter((p) => packOn(p, packs.saved.packs)).length;
  return (
    <nav aria-label="Pages" className="flex flex-col gap-1 text-lg max-md:mb-4">
      {pages().map(([to, name, page]) => (
        <Link
          key={to}
          to={to}
          data-page={page}
          activeOptions={{ exact: true, includeSearch: false }}
          className="flex justify-between border border-transparent px-2.5 py-1.5 text-foreground no-underline hover:text-foreground data-[status=active]:border-foreground"
        >
          <span>{name}</span>
          {to === '/manage/content/' && packs && (
            <span aria-label={`${on} of ${packs.packs.length} packs on`} className="text-muted-foreground tabular-nums">
              <span className="text-primary">{on}</span>/{packs.packs.length}
            </span>
          )}
        </Link>
      ))}
    </nav>
  );
}

const Dot = ({ className }: { className: string }) => (
  <span aria-hidden className={cn('size-2 shrink-0 rounded-full', className)} />
);

/** The OP-XY's status: its free space, and the link (working while a device action runs) with Disconnect. */
function Status({ connected }: { connected: boolean }) {
  const { sim } = useSearch({ strict: false });
  const working = useIsMutating() > 0;
  const connecting = useIsMutating({ predicate: (m) => m.meta?.label === CONNECTING }) > 0;
  const free = useFreeSpace(connected);
  return (
    <section aria-label="OP-XY status" className="flex flex-col gap-[18px] border-t px-2.5 pt-[18px] text-sm">
      {connected && free !== null && (
        <div className="flex justify-between gap-2" data-testid="free-space">
          <span className="text-muted-foreground">Free space</span>
          <span>{bytesText(free)}</span>
        </div>
      )}
      {connected ? (
        <div className="flex min-h-8 items-center justify-between gap-2">
          <span
            className="flex items-center gap-2"
            data-testid="link"
            title={sim ? `Simulator on 127.0.0.1:${sim}` : undefined}
          >
            <Dot className={working ? 'pulse-dot bg-primary' : 'bg-connected'} />
            {working ? 'Working' : 'Connected'}
          </span>
          <DisconnectButton />
        </div>
      ) : (
        <div className="flex min-h-8 items-center gap-2 text-muted-foreground" data-testid="link">
          <Dot className={connecting ? 'pulse-dot bg-primary' : 'bg-input'} />
          {connecting ? 'Connecting' : 'Not connected'}
        </div>
      )}
    </section>
  );
}

function DisconnectButton() {
  const close = useAction(disconnect);
  return (
    <Button size="sm" disabled={close.isPending} onClick={() => close.mutate()}>
      Disconnect
    </Button>
  );
}

/** After an uninstall, until the next connection: a small line over the status. */
function StockRestoredNotice() {
  const restored = useConnection((s) => s.restoredOs);
  if (restored === null) return null;
  return (
    <p data-testid="stock-restored" role="status" className="m-0 mb-4 px-2.5 text-sm text-soft">
      Your OP-XY is running {restored}.
    </p>
  );
}

const PlayKey = () => (
  <kbd className="grid size-8 place-items-center rounded-full border border-b-[3px] border-input">
    <svg role="img" aria-label="PLAY" width="12" height="12" viewBox="0 0 10 10" fill="currentColor">
      <path d="M3 1l6 4-6 4z" />
    </svg>
  </kbd>
);
const UsbMark = () => (
  <svg
    role="img"
    aria-label="USB"
    width="32"
    height="32"
    viewBox="0 0 24 24"
    fill="none"
    stroke="currentColor"
    strokeWidth="1.5"
    strokeLinecap="round"
    strokeLinejoin="round"
  >
    <path d="M12 5v12M12 14.5L7 11.5V9M12 12.5l5-3V7.5" />
    <path d="M12 2l-2.2 3.5h4.4z" fill="currentColor" />
    <circle cx="12" cy="19" r="2.2" fill="currentColor" />
    <circle cx="7" cy="7.6" r="1.5" fill="currentColor" />
    <rect x="15.6" y="4.6" width="2.8" height="2.8" fill="currentColor" />
  </svg>
);

/** Once, after the Install page hands over: how to open the menu later, and how to manage it from here. */
function InstalledDialog() {
  const installed = useConnection((s) => s.installed);
  const close = () => {
    useConnection.setState({ installed: false });
    openManage();
  };
  return (
    <Dialog open={installed} onOpenChange={(open) => !open && close()}>
      <DialogContent data-testid="installed" aria-describedby={undefined} className="gap-6 p-8 sm:max-w-[540px]">
        <DialogTitle className="text-[26px]">XY Forever is installed</DialogTitle>
        <ol className="m-0 flex list-none flex-col gap-[18px] p-0">
          <li className="grid grid-cols-[64px_minmax(0,1fr)] items-start gap-4">
            <PlayKey />
            <span>
              <span className="block">Hold PLAY while switching your OP–XY on to open the XY Forever menu.</span>
              <span className="block text-muted-foreground">Without it, your OP-XY starts as usual.</span>
            </span>
          </li>
          <li className="grid grid-cols-[64px_minmax(0,1fr)] items-start gap-4">
            <UsbMark />
            <span>
              <span className="block">
                To manage it from this site, open the menu, connect USB and select Find my OP-XY.
              </span>
              <span className="block text-muted-foreground">It's connected now, so you can start right away.</span>
            </span>
          </li>
        </ol>
        <div className="flex justify-end">
          <Button variant="default" onClick={close}>
            Open Device
          </Button>
        </div>
      </DialogContent>
    </Dialog>
  );
}
