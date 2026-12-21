// Manage without a connection (pages/manage.tsx), under Home's header: Web Serial, or the simulator with ?sim=PORT. A
// browser that connected before waits for its OP-XY (it connects by itself when one answers); a first visit gets the
// chooser (Find my OP-XY); a browser without Web Serial, the one thing to do. It looks for a granted port that answers
// when it shows and when a port appears (detect.ts); the chooser opens only from the Find click.
import { Link, useSearch } from '@tanstack/react-router';
import { FIND_MY_OP_XY, OpXy } from '@/components/op-xy.tsx';
import { PlayKey } from '@/components/play-key.tsx';
import { COLUMN_TITLE } from '@/components/site-header.tsx';
import { Button } from '@/components/ui/button.tsx';
import { remembered } from '../connection.ts';
import { useDeviceDiscovery } from '../detect.ts';
import { CONNECTING, adopt, canConnect, openDevice, useAction } from '../device.ts';

const CHOOSING = "Choose your OP-XY in the browser's list.";

export default function ConnectPage() {
  const { sim } = useSearch({ strict: false });
  const connect = useAction(async () => {
    adopt(await openDevice());
  }, CONNECTING);
  useDeviceDiscovery();
  if (!canConnect())
    return (
      <section className="flex flex-col gap-5" data-refusal="browser">
        <h1 className={COLUMN_TITLE}>Use Chrome or Edge on a computer</h1>
        <p className="m-0 max-w-[640px] text-lg text-soft">
          XY Forever talks to your <OpXy /> over USB with Web Serial, and this browser doesn't have it.
        </p>
        <InstallLink />
      </section>
    );
  const find = (
    <Button disabled={connect.isPending} onClick={() => connect.mutate()}>
      {FIND_MY_OP_XY}
    </Button>
  );
  // the OP-XY this browser connected to before: it connects by itself once it answers
  if (remembered())
    return (
      <section className="flex flex-col gap-8" data-connect="waiting">
        <h1 className={COLUMN_TITLE}>
          Waiting for your <OpXy />
        </h1>
        <p className="m-0 flex max-w-[640px] items-baseline gap-3 text-lg text-soft">
          <span aria-hidden className="pulse-dot size-2 shrink-0 -translate-y-0.5 rounded-full bg-primary" />
          <span>
            {connect.isPending ? (
              CHOOSING
            ) : (
              <>
                Turn on your <OpXy /> while holding <PlayKey /> and plug it in.
              </>
            )}
          </span>
        </p>
        <div className="flex flex-col gap-4 border-t border-line pt-6 text-muted-foreground">
          <p className="m-0 flex flex-wrap items-center gap-x-4 gap-y-2">
            <span>
              A different <OpXy />, or it isn't found?
            </span>
            {find}
          </p>
          <InstallLink sim={sim} />
        </div>
      </section>
    );
  return (
    <section className="flex flex-col gap-8" data-connect="first">
      <h1 className={COLUMN_TITLE}>
        Connect your <OpXy />
      </h1>
      <div className="flex flex-wrap items-center justify-between gap-x-6 gap-y-4 border border-line px-6 py-5">
        <p className="m-0 flex-[1_1_420px]">
          {connect.isPending ? (
            CHOOSING
          ) : (
            <>
              Switch your <OpXy /> on while holding <PlayKey /> and connect it by USB, then select {FIND_MY_OP_XY}.
            </>
          )}
        </p>
        {find}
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
