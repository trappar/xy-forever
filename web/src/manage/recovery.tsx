// Offer originals only when setup or an uninstall preview found something missing. No file choice
// confirms uninstall. After any upload the old preview is discarded, including its confirmation token.
import { useRef, useState } from 'react';
import type { ReactNode } from 'react';
import { supplyRecovery } from 'xy-forever';
import type { Client, RecoveryStatus, RestoreChoice } from 'xy-forever';
import { ExternalLink } from '@/components/external-link.tsx';
import { OFFICIAL_121_TFW } from '@/install/checks.ts';
import { DialogTitle } from '@/components/ui/dialog.tsx';
import { Button } from '@/components/ui/button.tsx';
import { Progress, progressPercent } from '@/components/ui/progress.tsx';
import { cn } from '@/lib/utils.ts';
import { useSending } from '@/lib/use-sending.ts';
import { errorText, useAction } from '@/link/device.ts';
import { uploadSender } from '@/link/fast-upload.ts';
import { reread } from './shown.ts';

type Originals = Pick<RecoveryStatus, 'os' | 'content'>;
export type RestoreOffer = Originals & { client: Client; choice: RestoreChoice | null };

type Props = { client: Client; status: Originals; close: () => void } &
  /** leave: Continue for a visitor from another site, in place of Skip for now. */
  (
    | { setup: true; leave?: ReactNode }
    | { setup: false; choice: RestoreChoice | null; review: (choice: RestoreChoice | null) => void }
  );

export function RecoveryOffer(props: Props) {
  const { client, setup, close } = props;
  const leave = props.setup && props.leave;
  const input = useRef<HTMLInputElement>(null);
  const { sending, sendingAt, sent } = useSending();
  const [error, setError] = useState('');
  const [queued, setQueued] = useState(false);
  const [saved, setSaved] = useState<RecoveryStatus | null>(null);
  const status = saved ?? props.status;
  const send = useAction(async (file: File) => {
    setError('');
    sendingAt('Checking firmware', null);
    try {
      const result = await supplyRecovery(client, new Uint8Array(await file.arrayBuffer()), {
        sender: await uploadSender(),
        archiveOnly: status.os,
        onProgress: (done, total) => sendingAt('Sending firmware', total ? done / total : null),
        onCheck: () => sendingAt('Checking firmware', null),
      });
      if (result.queued) setQueued(true);
      else if (result.status.os) setSaved(result.status);
      else setError('Your OP-XY could not keep this backup. Try the original 1.2.1 .tfw.');
      await reread('space', 'firmware', 'files');
    } catch (cause) {
      if (!client.connected) throw cause;
      setError(errorText(cause));
    } finally {
      sent();
    }
  });
  const busy = send.isPending;
  const done = queued || (saved?.os && saved.content);
  const heading = queued
    ? 'Restart your OP-XY'
    : done
      ? 'Ready to restore'
      : setup
        ? 'Want to be able to go back to stock?'
        : 'Restore your OP-XY to stock?';
  return (
    <section data-testid="recovery" className="flex flex-col gap-4">
      {setup ? <h3 className="m-0 text-xl">{heading}</h3> : <DialogTitle>{heading}</DialogTitle>}
      {done ? (
        <p className="m-0 text-soft" role="status">
          {queued ? (
            <>
              Switch your OP-XY off and back on to unpack firmware 1.2.1. Your startup choice stays the same.{' '}
              {!setup &&
                'Then reconnect to XY Forever and choose Device → Uninstall again. Nothing is uninstalled automatically.'}
            </>
          ) : (
            'Your OP-XY now has OS 1.2.1 and its factory files. Your startup choice stays the same.'
          )}
        </p>
      ) : (
        <>
          <p className="m-0 text-soft">
            {saved
              ? 'OS 1.2.1 saved. You still need the original factory files for a full stock restore.'
              : setup
                ? 'If you uninstall XY Forever later, you’ll need a copy of the official 1.2.1 firmware to restore your OP-XY to stock. You can add it now or when you uninstall.'
                : 'To restore your OP-XY to stock, XY Forever needs a copy of the official 1.2.1 firmware.'}
            {!setup && !props.choice && !saved && ' You’ll need to provide it before you can uninstall XY Forever.'}
          </p>
          <ExternalLink
            className="self-start text-primary underline underline-offset-4 hover:text-foreground"
            href={OFFICIAL_121_TFW}
            newTab
          >
            Download 1.2.1 from teenage engineering
          </ExternalLink>
          <input
            ref={input}
            type="file"
            hidden
            accept={status.os ? '.tfw' : '.tfw,.ldr'}
            aria-label="Official firmware file"
            onChange={(e) => {
              const file = e.target.files?.[0];
              e.target.value = '';
              if (file) send.mutate(file);
            }}
          />
          {busy && (
            <div role="status" className="flex flex-col gap-2 text-sm">
              Checking and sending your file…
              {sending && <Progress label={sending.title} value={progressPercent(sending.fraction)} className="h-1" />}
            </div>
          )}
          {error && (
            <p role="alert" className="m-0 text-destructive">
              {error}
            </p>
          )}
        </>
      )}
      <div className={cn('flex flex-wrap justify-end gap-2', leave ? 'max-sm:flex-col' : 'items-center')}>
        {!leave && (
          <Button variant={done && (setup || queued) ? 'default' : 'ghost'} disabled={busy} onClick={close}>
            {setup ? (done ? 'Manage device' : 'Skip for now') : queued ? 'Done' : 'Cancel'}
          </Button>
        )}
        {!setup && saved && !queued && (
          <Button disabled={busy} onClick={() => props.review(null)}>
            Review uninstall
          </Button>
        )}
        {!done && (
          <Button variant={leave ? 'outline' : 'default'} disabled={busy} onClick={() => input.current?.click()}>
            Choose firmware file
          </Button>
        )}
        {leave}
      </div>
      {!setup && props.choice && !saved && !queued && !error && (
        <Button
          variant="link"
          className="self-end whitespace-normal text-sm text-soft"
          disabled={busy}
          onClick={() => props.review(props.choice)}
        >
          Continue without restoring to stock
        </Button>
      )}
    </section>
  );
}
