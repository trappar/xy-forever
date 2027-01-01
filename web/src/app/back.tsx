// The way back for a visitor another site sent here (app/from.ts): Continue, and the dialog for an OP-XY that had
// XY Forever already, or was updated for that site; and links there on Home and the Manage pages. Both sites use one USB
// port and Chrome gives it to one page at a time, so this page closes its connection before it leaves, in the same tab.
import { useState, type ReactNode } from 'react';
import { useSearch } from '@tanstack/react-router';
import { useIsMutating } from '@tanstack/react-query';
import { Button } from '@/components/ui/button.tsx';
import { Dialog, DialogContent, DialogTitle } from '@/components/ui/dialog.tsx';
import { OpXy } from '@/components/op-xy.tsx';
import { ExternalLink } from '@/components/external-link.tsx';
import { siteOf } from '@/app/from.ts';
import { forgetInstall, useConnection } from '@/link/connection.ts';
import { openManage } from '@/link/detect.ts';
import { queryClient } from '@/link/device.ts';
import { cn } from '@/lib/utils.ts';

/** The site that sent this visitor, if any. */
export const useFrom = () => siteOf(useSearch({ strict: false }).from);

/** A port that does not close must not keep the visitor here: leaving the page closes it too. */
const CLOSE_MS = 2000;

async function leaveFor(home: string): Promise<void> {
  await queryClient.cancelQueries(); // or each read the close cuts would show as an error
  const closed = useConnection.getState().client?.close();
  await Promise.race([closed?.catch(() => {}), new Promise((resolve) => setTimeout(resolve, CLOSE_MS))]);
  forgetInstall(); // this tab may be sent here again
  // Back may show this page as it was left, its connection closed
  addEventListener('pageshow', (event) => event.persisted && location.reload());
  location.assign(home);
}

/** Leaving for home, once: not while something is written to the OP-XY. */
function useLeave(home: string | undefined) {
  const working = useIsMutating() > 0;
  const [leaving, setLeaving] = useState(false);
  const leave = () => {
    if (!home) return;
    setLeaving(true);
    void leaveFor(home);
  };
  return { waits: working || leaving, leave };
}

/** The way back as a link; the bare words for any other visitor. */
export function OpenXyLink({ children, className = '' }: { children: ReactNode; className?: string }) {
  const home = useFrom()?.home;
  const connected = useConnection((s) => s.client !== null);
  const { waits, leave } = useLeave(home);
  if (!home) return children;
  return (
    <ExternalLink
      href={home}
      className={className}
      disabled={waits}
      onClick={(event) => {
        // (a new tab leaves this page and its connection as they are)
        if (!connected || event.metaKey || event.ctrlKey || event.shiftKey) return;
        event.preventDefault();
        leave();
      }}
    >
      {children}
    </ExternalLink>
  );
}

/** One small line, its words ending in that link; nothing for any other visitor. */
export function OpenXyLine({ children, className }: { children: string; className?: string }) {
  if (!useFrom()) return null;
  return (
    <p className={cn('m-0 text-sm text-muted-foreground', className)}>
      {children} <OpenXyLink className="underline underline-offset-4">open-xy.com</OpenXyLink>
    </p>
  );
}

/** "Configure and install Open-XY", or "Back to Open-XY" beside the Manage pages; nothing for any other visitor. */
export function LeaveButton({ back = false }: { back?: boolean }) {
  const site = useFrom();
  const { waits, leave } = useLeave(site?.home);
  if (!site) return null;
  return (
    <Button variant={back ? 'outline' : 'default'} disabled={waits} onClick={leave}>
      {back ? 'Back to' : 'Configure and install'} {site.name}
    </Button>
  );
}

/** What a visitor from another site does next, there. */
export function NextSite({ name }: { name: string }) {
  const connected = useConnection((s) => s.client !== null);
  return (
    <p className="m-0">
      Next, install {name}.
      {connected && (
        <>
          {' '}
          Leave your <OpXy /> on and connected.
        </>
      )}
    </p>
  );
}

/** For a visitor from another site whose OP-XY had XY Forever already, or has just been updated. */
export function ReadyDialog() {
  const ready = useConnection((s) => s.ready);
  const close = () => {
    useConnection.setState({ ready: null });
    openManage();
  };
  return (
    <Dialog open={ready !== null} onOpenChange={(open) => !open && close()}>
      <DialogContent data-testid="ready" aria-describedby={undefined} className="gap-6 p-8 sm:max-w-[620px]">
        <DialogTitle className="text-[26px]">
          {ready === 'updated' ? 'XY Forever is updated' : 'XY Forever is already installed'}
        </DialogTitle>
        <div className="flex flex-wrap justify-end gap-2 max-sm:flex-col">
          {ready !== 'updated' && <Button onClick={close}>Manage device with XY Forever</Button>}
          <LeaveButton />
        </div>
      </DialogContent>
    </Dialog>
  );
}
