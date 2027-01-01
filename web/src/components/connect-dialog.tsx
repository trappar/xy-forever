// The header's way to an OP-XY that did not answer by itself (site-header.tsx): what to do at the device, and Find my
// OP-XY, which opens the browser's chooser (only from that click). While it shows it looks for the OP-XY too
// (link/detect.ts), so switching it on into the menu is enough. A browser without Web Serial gets the one thing to do.
import { useEffect } from 'react';
import { isXyfError } from 'xy-forever';
import { Link } from '@tanstack/react-router';
import { FIND_MY_OP_XY, IN_USE, OpXy } from '@/components/op-xy.tsx';
import { DeviceButton } from '@/components/device-button.tsx';
import { Button } from '@/components/ui/button.tsx';
import { Dialog, DialogContent, DialogDescription, DialogTitle } from '@/components/ui/dialog.tsx';
import { useConnection } from '@/link/connection.ts';
import { enterManage, useDeviceDiscovery } from '@/link/detect.ts';
import { CONNECTING, adopt, canConnect, openDevice, useAction } from '@/link/device.ts';

const onClose = () => useConnection.setState({ connecting: null });

/** In the app's shell: it stays while one page replaces another. */
export function ConnectDialog() {
  const open = useConnection((s) => s.connecting === 'asking');
  return (
    <Dialog open={open} onOpenChange={(now) => !now && onClose()}>
      <DialogContent data-testid="connect" className="gap-6 p-8 sm:max-w-[480px]">
        {open && <Connect />}
      </DialogContent>
    </Dialog>
  );
}

function Connect() {
  const find = useAction(async () => {
    try {
      adopt(await openDevice());
    } catch (error) {
      const closed = error instanceof DOMException && error.name === 'NotFoundError'; // the chooser, nothing picked
      if (!closed && !isXyfError(error, 'in_use')) throw error; // the dialog says so itself
    }
  }, CONNECTING);
  useDeviceDiscovery(true);
  const inUse = useConnection((s) => s.inUse);
  // connected, by the click or by itself: on to Manage
  useEffect(
    () =>
      useConnection.subscribe((now, before) => {
        if (!now.client || before.client) return;
        onClose();
        enterManage();
      }),
    [],
  );
  if (!canConnect())
    return (
      <>
        <DialogTitle className="text-[26px]">Use Chrome or Edge on a computer</DialogTitle>
        <DialogDescription className="m-0 text-soft" data-refusal="browser">
          XY Forever talks to your <OpXy /> over USB with Web Serial, and this browser doesn't have it.
        </DialogDescription>
        <div className="flex justify-end">
          <Button onClick={onClose}>Close</Button>
        </div>
      </>
    );
  if (inUse)
    return (
      <>
        <DialogTitle className="text-[26px]">{IN_USE}</DialogTitle>
        <DialogDescription className="m-0 text-soft" data-testid="in-use">
          Close it there. This page then connects by itself.
        </DialogDescription>
      </>
    );
  return (
    <>
      <DialogTitle className="text-[26px]">
        Connect your <OpXy />
      </DialogTitle>
      <DialogDescription className="m-0 text-soft">
        {find.isPending ? (
          "Choose your OP-XY in the browser's list."
        ) : (
          <>
            Hold <DeviceButton name="play" named /> and switch your <OpXy /> on. Connect it by USB, then select{' '}
            {FIND_MY_OP_XY}.
          </>
        )}
      </DialogDescription>
      <div className="flex flex-wrap items-center justify-between gap-x-6 gap-y-4">
        <span className="text-muted-foreground">
          Not installed yet?{' '}
          <Link to="/install/" onClick={onClose} className="text-primary underline">
            Install XY Forever
          </Link>
        </span>
        <Button variant="default" disabled={find.isPending} onClick={() => find.mutate()}>
          {FIND_MY_OP_XY}
        </Button>
      </div>
    </>
  );
}
