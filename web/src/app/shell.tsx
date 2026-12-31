// The app's frame. Manage while an OP-XY is connected: a sidebar with the logo (to Home), the pages (Device,
// Firmware with how many there are, Content with its packs on, Mods with those on while the startup firmware loads them,
// Files, Settings) and the OP-XY's status (the battery, free
// space, the link and Disconnect, which leads Home). An OP-XY whose XY Forever is older than this site: Device alone
// (its update), nothing read. Install: Home's header over one centred column. Manage without a
// connection sends the visitor Home (pages/manage.tsx). Home has its own page. Every page has the
// connect dialog, the dialog after an install, the notices and questions.
import type { ReactNode } from 'react';
import { PlayKey } from '@/components/play-key.tsx';
import { Link, Outlet, useMatch, useSearch } from '@tanstack/react-router';
import { useIsMutating, useQuery } from '@tanstack/react-query';
import { checkRecovery, recoverySupported } from 'xy-forever';
import type { Battery } from 'xy-forever';
import { Toaster } from '@/components/ui/sonner.tsx';
import { Button } from '@/components/ui/button.tsx';
import { Dialog, DialogContent, DialogTitle } from '@/components/ui/dialog.tsx';
import { FIND_MY_OP_XY, OpXy } from '@/components/op-xy.tsx';
import { Logo } from '@/components/logo.tsx';
import { bytesText } from '@/lib/size.ts';
import { cn } from '@/lib/utils.ts';
import { AskDialog } from '@/app/ask.tsx';
import { LeaveButton, ReadyDialog, useFrom } from '@/app/back.tsx';
import { useConnection } from '@/link/connection.ts';
import { RecoveryOffer } from '@/manage/recovery.tsx';
import { useBattery, useDeviceCheck, useFreeSpace, useLibrary, usePacksOn } from '@/manage/data.ts';
import { modsOn, useMods, useModsPage } from '@/manage/mods.ts';
import { disconnect, useAction } from '@/link/device.ts';
import { openManage } from '@/link/detect.ts';
import { navigatePath } from '@/app/routing.ts';
import { ConnectDialog } from '@/components/connect-dialog.tsx';
import { SiteFooter } from '@/components/site-footer.tsx';
import { Dot, SiteHeader } from '@/components/site-header.tsx';

const PAGES = [
  ['/manage/', 'Device', 'manage/device'],
  ['/manage/firmware/', 'Firmware', 'manage/firmware'],
  ['/manage/content/', 'Content', 'manage/content'],
  ['/manage/mods/', 'Mods', 'manage/mods'],
  ['/manage/files/', 'Files', 'manage/files'],
  ['/manage/settings/', 'Settings', 'manage/settings'],
] as const;
/** The pages now (an outdated OP-XY: Device alone). mods: the startup firmware loads mods. */
const pages = (outdated: boolean, mods: boolean) =>
  PAGES.filter(([to]) => (outdated ? to === '/manage/' : mods || to !== '/manage/mods/'));

export function AppShell() {
  const connected = useConnection((s) => s.client !== null);
  const outdated = useConnection((s) => s.outdated);
  const home = useMatch({ from: '/', shouldThrow: false });
  const manage = useMatch({ from: '/manage', shouldThrow: false });
  useDeviceCheck(connected && !outdated);
  const page = home ? (
    <Outlet />
  ) : manage ? (
    connected ? (
      <Sidebar>
        <Outlet />
      </Sidebar>
    ) : (
      <Outlet /> // on its way Home, or an uninstall's end (pages/manage.tsx)
    )
  ) : (
    <Column>
      <Outlet />
    </Column>
  );
  return (
    <>
      {page}
      <ConnectDialog />
      <InstalledDialog />
      <ReadyDialog />
      <Toaster />
      <AskDialog />
    </>
  );
}

/** Install (and the pages the site does not have): Home's header over one centred column. */
function Column({ children }: { children: ReactNode }) {
  return (
    <div className="flex min-h-screen flex-col">
      <SiteHeader />
      <main className="relative mx-auto flex w-full max-w-[880px] min-w-0 flex-1 flex-col px-[6vw] pt-[clamp(8px,2vw,24px)] pb-20 md:px-0">
        {children}
      </main>
      <SiteFooter />
    </div>
  );
}

function Sidebar({ children }: { children: ReactNode }) {
  const from = useFrom();
  return (
    <div className="flex min-h-screen flex-col md:flex-row">
      <aside className="relative z-10 flex shrink-0 flex-col border-b bg-background px-5 pt-7 pb-6 md:sticky md:top-0 md:h-screen md:w-[248px] md:border-r md:border-b-0">
        <Link to="/" className="mb-9 ml-2.5 w-fit">
          <Logo />
        </Link>
        <Pages />
        <div className="grow" />
        {from && (
          <div className="mb-6 flex flex-col px-2.5">
            <LeaveButton back />
          </div>
        )}
        <Status />
      </aside>
      <div className="flex min-w-0 flex-1 flex-col">
        {/* tall enough for the Device page, which fills it (a phone scrolls to the footer) */}
        <main className="relative flex min-h-[440px] flex-1 flex-col px-[clamp(20px,5vw,64px)] pt-14 pb-16">
          {children}
        </main>
        <SiteFooter className="px-[clamp(20px,5vw,64px)]" />
      </div>
    </div>
  );
}

/** A page's count in the sidebar, once read: how many there are, or how many are on of them. */
function Count({ on, total, label }: { on?: number; total: number; label: string }) {
  return (
    <span aria-label={label} className="text-muted-foreground tabular-nums">
      {on !== undefined && (
        <>
          <span className="text-primary">{on}</span>/
        </>
      )}
      {total}
    </span>
  );
}

function Pages() {
  const outdated = useConnection((s) => s.outdated);
  const firmware = useLibrary(!outdated).data?.entries.length;
  const packs = usePacksOn(!outdated);
  const loadsMods = useModsPage(!outdated) === true;
  const installed = useMods(loadsMods).data;
  const mods = installed && modsOn(installed);
  return (
    <nav aria-label="Pages" className="flex flex-col gap-1 text-lg max-md:mb-4">
      {pages(outdated, loadsMods).map(([to, name, page]) => (
        <Link
          key={to}
          to={to}
          data-page={page}
          activeOptions={{ exact: true, includeSearch: false }}
          className="flex justify-between border border-transparent px-2.5 py-1.5 text-foreground no-underline hover:text-foreground data-[status=active]:border-foreground"
        >
          <span>{name}</span>
          {to === '/manage/firmware/' && firmware !== undefined && (
            <Count total={firmware} label={firmware === 1 ? '1 firmware' : `${firmware} firmwares`} />
          )}
          {to === '/manage/content/' && packs && <Count {...packs} label={`${packs.on} of ${packs.total} packs on`} />}
          {to === '/manage/mods/' && mods && <Count {...mods} label={`${mods.on} of ${mods.total} mods on`} />}
        </Link>
      ))}
    </nav>
  );
}

/** The battery's state in words; while the OP-XY powers the computer, BatteryRow says so instead. */
const chargeText = ({ percent, currentMa }: Battery) =>
  currentMa > 0 ? 'charging' : percent === 100 ? 'full' : 'not charging';

function BatteryRow({ battery }: { battery: Battery }) {
  return (
    <div className="flex flex-col gap-1.5" data-testid="battery">
      <div className="flex justify-between gap-2">
        <span className="text-muted-foreground">Battery</span>
        <span>
          {battery.percent}%{!battery.powersComputer && ` ${chargeText(battery)}`}
        </span>
      </div>
      {battery.powersComputer && (
        <p role="status" className="m-0 pl-3 text-primary">
          Powering your computer: replug USB
        </p>
      )}
    </div>
  );
}

/** The OP-XY's status: its battery, its free space, and the link (working while a device action runs) with Disconnect. */
function Status() {
  const { sim } = useSearch({ strict: false });
  const working = useIsMutating() > 0;
  const outdated = useConnection((s) => s.outdated);
  const free = useFreeSpace(!outdated);
  const battery = useBattery(!outdated);
  return (
    <section aria-label="OP-XY status" className="flex flex-col gap-[18px] border-t px-2.5 pt-[18px] text-sm">
      {battery && <BatteryRow battery={battery} />}
      {free !== null && (
        <div className="flex flex-col gap-1.5" data-testid="free-space">
          <span className="text-muted-foreground">Free space</span>
          <dl className="m-0 flex flex-col gap-1.5">
            {(['system', 'user'] as const).map((name) => (
              <div key={name} className="flex justify-between gap-2" data-testid={`free-space-${name}`}>
                <dt className="pl-3 text-muted-foreground">{name}</dt>
                <dd className="m-0">{bytesText(free[name])}</dd>
              </div>
            ))}
          </dl>
        </div>
      )}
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
    </section>
  );
}

/** Disconnect leads Home; nothing reconnects without a click until a reload (held). */
function DisconnectButton() {
  const close = useAction(async () => {
    await disconnect();
    navigatePath('/');
  });
  return (
    <Button size="sm" disabled={close.isPending} onClick={() => close.mutate()}>
      Disconnect
    </Button>
  );
}

/** Once, after the Install page hands over: how to open the menu later, and how to manage it from here, or for a visitor
 * from another site the way back there. Also once the OP-XY went away. */
function InstalledDialog() {
  const installed = useConnection((s) => s.installed);
  const client = useConnection((s) => s.client);
  const from = useFrom();
  const uploading = useIsMutating() > 0;
  const check = useQuery({
    queryKey: ['recovery'],
    enabled: installed && !!client && recoverySupported(client),
    queryFn: () => checkRecovery(client!),
  });
  const missing = check.data && !(check.data.os && check.data.content) ? check.data : null;
  const close = () => {
    useConnection.setState({ installed: false });
    openManage();
  };
  return (
    <Dialog open={installed} onOpenChange={(open) => !open && !uploading && close()}>
      <DialogContent
        data-testid="installed"
        aria-describedby={undefined}
        className={cn('max-h-[92dvh] gap-6 overflow-y-auto p-8', from ? 'sm:max-w-[620px]' : 'sm:max-w-[540px]')}
      >
        <DialogTitle className="text-[26px]">XY Forever is installed</DialogTitle>
        <div className="flex flex-col gap-3">
          <p className="m-0">
            {from ? `Next, install ${from.name}.` : 'You’re all set.'}
            {client && (
              <>
                {' '}
                Leave your <OpXy /> on and connected.
              </>
            )}
          </p>
          <p className="m-0 text-muted-foreground">
            Next time you want the XY Forever menu, hold <PlayKey /> while you switch it on.
            {!from && ` Then connect USB and select ${FIND_MY_OP_XY} on this site to manage it.`}
          </p>
        </div>
        {client && missing ? (
          <div className="border-t border-line pt-5">
            <RecoveryOffer setup client={client} status={missing} close={close} leave={from && <LeaveButton />} />
          </div>
        ) : (
          <div className={cn('flex flex-wrap justify-end gap-2', from && 'max-sm:flex-col')}>
            <Button variant={from ? 'outline' : 'default'} onClick={close}>
              {!client
                ? 'Close'
                : from
                  ? 'Manage device with XY Forever'
                  : check.isFetching
                    ? 'Skip for now'
                    : 'Manage device'}
            </Button>
            <LeaveButton />
          </div>
        )}
      </DialogContent>
    </Dialog>
  );
}
