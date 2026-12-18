// Connect, in Manage without a connection (pages/manage.tsx): Web Serial, or the simulator with ?sim=PORT; in browsers
// without Web Serial, the one thing to do. It looks for a granted port that answers when it shows and when a port
// appears (detect.ts); the chooser opens only from the Find click.
import { useEffect } from 'react';
import { Link, useSearch } from '@tanstack/react-router';
import { Button } from '@/components/ui/button.tsx';
import { Key } from '@/components/checklist.tsx';
import { watchForDevice } from '../detect.ts';
import { CONNECTING, adopt, canConnect, openDevice, useAction } from '../device.ts';

export default function ConnectPage() {
  const { sim } = useSearch({ strict: false });
  const connect = useAction(async () => {
    adopt(await openDevice());
  }, CONNECTING);
  useEffect(() => watchForDevice((navigator as Navigator & { serial?: EventTarget }).serial), []);
  if (!canConnect())
    return (
      <section className="flex max-w-[820px] flex-col gap-3.5" data-refusal="browser">
        <h1 className="m-0 text-[56px] leading-[1.05] font-normal tracking-[-0.03em]">
          Use Chrome or Edge on a computer
        </h1>
        <p className="m-0 max-w-[640px] text-lg text-soft">
          XY Forever talks to your OP-XY over USB with Web Serial, and this browser doesn't have it.
        </p>
        <InstallLink />
      </section>
    );
  return (
    <section className="flex max-w-[820px] flex-col gap-8">
      <h1 className="m-0 text-4xl font-normal tracking-[-0.02em]">Connect your OP-XY</h1>
      <div className="flex flex-wrap items-center justify-between gap-x-6 gap-y-4 border border-line px-6 py-5">
        <p className="m-0 flex-[1_1_420px]">
          {connect.isPending ? (
            "Choose your OP-XY in the browser's list."
          ) : (
            <>
              Switch your OP-XY on while holding <Key>PLAY</Key> and connect it by USB, then select Find my OP-XY.
            </>
          )}
        </p>
        <Button disabled={connect.isPending} onClick={() => connect.mutate()}>
          Find my OP-XY
        </Button>
      </div>
      <InstallLink sim={sim} />
    </section>
  );
}

const InstallLink = ({ sim }: { sim?: unknown }) => (
  <p className="m-0 text-muted-foreground">
    {sim ? `Simulator on 127.0.0.1:${String(sim)}. ` : ''}Not installed yet?{' '}
    <Link to="/install/" className="text-primary underline">
      Install XY Forever
    </Link>
  </p>
);
