// The way back for a visitor another site sent here (app/from.ts): Continue, and the dialog for an OP-XY that had
// XY Forever already, or was updated for that site; and every visitor's links to Open-XY. Both sites use one USB port
// and Chrome gives it to one page at a time, so this page closes its connection before it leaves, in the same tab.
import { useState, type ReactNode } from 'react';
import { useSearch } from '@tanstack/react-router';
import { useIsMutating } from '@tanstack/react-query';
import { Button } from '@/components/ui/button.tsx';
import { Dialog, DialogContent, DialogTitle } from '@/components/ui/dialog.tsx';
import { ExternalLink } from '@/components/external-link.tsx';
import { OPEN_XY, siteOf } from '@/app/from.ts';
import { INSTALL_KEPT, useConnection } from '@/link/connection.ts';
import { openManage } from '@/link/detect.ts';
import { queryClient } from '@/link/device.ts';

/** The site that sent this visitor, if any. */
export const useFrom = () => siteOf(useSearch({ strict: false }).from);

/** A port that does not close must not keep the visitor here: leaving the page closes it too. */
const CLOSE_MS = 2000;

async function leaveFor(home: string): Promise<void> {
  await queryClient.cancelQueries(); // or each read the close cuts would show as an error
  const closed = useConnection.getState().client?.close();
  await Promise.race([closed?.catch(() => {}), new Promise((resolve) => setTimeout(resolve, CLOSE_MS))]);
  try {
    sessionStorage.removeItem(INSTALL_KEPT); // the install is over: this tab may be sent here again
  } catch {
    /* private mode: nothing kept */
  }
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

/** A link to Open-XY (to its beta, for a visitor that sent): its front page, or its connect step while an OP-XY is
 * connected here. */
export function OpenXyLink({ children, className = '' }: { children: ReactNode; className?: string }) {
  const { home } = useFrom() ?? OPEN_XY;
  const connected = useConnection((s) => s.client !== null);
  const { waits, leave } = useLeave(home);
  return (
    <ExternalLink
      href={connected ? home : new URL('/', home).href}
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
