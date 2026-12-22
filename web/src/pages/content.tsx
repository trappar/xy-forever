// Content: the OP-XY's sound packs, whatever firmware boots (content is global): the ones in content/dlc, the
// ones kept off in xy-forever/packs and .tfw packs waiting in the inbox. Each change (on, off, delete, keep) is saved
// at once as the OP-XY's own Content page saves it, and the next start carries it out; a pack sent here goes into the
// inbox, on, and is imported at the next start; one the OP-XY has already, its own check removes (sentPack says so).
import { useState } from 'react';
import { useQuery } from '@tanstack/react-query';
import { Link } from '@tanstack/react-router';
import { MAX_PACKS, TFW_HEAD, packMarked, packOn, packRefusal, packsFullText, sendPack, sentPack } from 'xy-forever';
import type { ContentPack, PackChange } from 'xy-forever';
import { Button } from '@/components/ui/button.tsx';
import {
  ChooseFile,
  DropZone,
  IconButton,
  PageTitle,
  ProgressPanel,
  Reading,
  Refused,
  Switch,
  useFileDrop,
} from '@/components/kit.tsx';
import { OpXy } from '@/components/op-xy.tsx';
import { bytesText } from '@/lib/size.ts';
import { useSending } from '@/lib/use-sending.ts';
import { cn } from '@/lib/utils.ts';
import { reread, savePack, stopFoundSizes, useFoundSizes, usePacks } from '@/manage/data.ts';
import { device, linkLost, useAction } from '@/link/device.ts';
import { uploadSender, useUsbGrant } from '@/link/fast-upload.ts';

/** What runs now: a pack in content/dlc is on now; the rest are off until the next start imports or moves them. */
const onNow = (pack: ContentPack): boolean => pack.where === 'enabled' || pack.where === 'found';

export default function ContentPage() {
  const packsQuery = usePacks();
  const { data } = packsQuery;
  // what the panel says: the bytes going out, then (no measure) the OP-XY reading the stored file back to check it
  const { sending, sendingAt, sent } = useSending();
  const [refused, setRefused] = useState<{ file: string; why: string } | null>(null);

  const send = useAction(async (file: File) => {
    setRefused(null);
    const bytes = new Uint8Array(await file.arrayBuffer());
    const why = packRefusal(bytes.subarray(0, TFW_HEAD));
    if (why) {
      setRefused({ file: file.name, why: why[0]!.toUpperCase() + why.slice(1) });
      return;
    }
    const progress = (fraction: number | null) =>
      sendingAt(`${fraction === null ? 'Checking' : 'Sending'} ${file.name}`, fraction);
    const client = device();
    progress(0);
    await stopFoundSizes();
    try {
      await sendPack(client, bytes, file.name, data?.packs ?? [], {
        sender: await uploadSender(),
        untilWritten: false, // as a switch: the OP-XY writes it at its quiet moment, nothing waits for that
        onProgress: (n) => progress(n / bytes.length),
        onCheck: () => progress(null),
      });
      return { name: file.name, head: bytes.slice(0, TFW_HEAD), size: bytes.length, packs: data?.packs ?? [] };
    } catch (error) {
      const lost = linkLost(client, error, `sending ${file.name}`);
      if (lost) throw lost; // the notice: Manage leads Home without a connection
      setRefused({ file: file.name, why: error instanceof Error ? error.message : String(error) });
    } finally {
      sent();
      if (client.connected) await reread('packs', 'space');
    }
  });
  const change = (pack: ContentPack, to: PackChange): void => {
    send.reset();
    savePack(pack, to);
  };

  // The stored file is verified and its switch saved. The menu can take another 20 s to identify
  // a duplicate. Let the owner keep working while it does. A new upload or leaving cancels the reads.
  const upload = send.data;
  const { data: made } = useQuery({
    queryKey: ['sent-pack', upload?.name, send.submittedAt],
    enabled: !!upload,
    gcTime: 0,
    queryFn: async ({ signal }) => {
      if (!upload) return null;
      const client = device();
      const result = await sentPack(client, upload, upload.name, upload.packs, { signal }).catch((error: unknown) => {
        const lost = linkLost(client, error, `checking ${upload.name}`);
        if (lost) throw lost;
        return { outcome: 'unknown' } as const;
      });
      if (!signal.aborted && result.outcome !== 'unknown') void reread('packs', 'space');
      return result;
    },
  });
  const done = !upload
    ? ''
    : made?.outcome === 'already'
      ? `${upload.name} is ${made.name ? `${made.name}, ` : 'a sound pack '}on your OP-XY already.`
      : made?.outcome === 'new'
        ? `${upload.name} is on your OP-XY: it is imported the next time your OP-XY starts.`
        : `${upload.name} was uploaded and verified.`;
  const usb = useUsbGrant();
  const working = send.isPending;
  const foundSizes = useFoundSizes(data?.packs ?? [], !working);
  const drop = useFileDrop((file) => send.mutate(file), !working);
  if (!data)
    return (
      <>
        <PageTitle>Content</PageTitle>
        <Reading query={packsQuery} what="the content packs" />
      </>
    );
  const { packs, held, saved } = data;
  const inputs = saved.packs;
  const on = packs.filter((p) => packOn(p, inputs)).length;
  const full = on >= MAX_PACKS; // none other turns on (the OP-XY is full then too: packsFullText)
  // the OP-XY holds MAX_PACKS, on, off and in the inbox: past it, its boot plan refuses, every start fails
  const over = held > MAX_PACKS;
  const pending = packs.some((p) => packMarked(p, inputs) || packOn(p, inputs) !== onNow(p));

  return (
    <div {...drop.handlers} className="relative flex-1" data-testid="content">
      <PageTitle>Content</PageTitle>
      <div className="flex max-w-[920px] flex-col gap-8">
        {packs.length > 0 && (
          <table className="t w-full">
            <thead>
              <tr>
                <th scope="col" className="w-24">
                  On
                </th>
                <th scope="col" className="w-[52%]">
                  Sound pack
                </th>
                <th scope="col" className="w-[14%]">
                  Size
                </th>
                <th scope="col">
                  <span className="sr-only">Actions</span>
                </th>
              </tr>
            </thead>
            <tbody>
              {packs.map((pack) => {
                const bytes = pack.bytes ?? foundSizes.get(pack.id) ?? null;
                const isOn = packOn(pack, inputs);
                const marked = packMarked(pack, inputs);
                const changed = isOn !== onNow(pack);
                return (
                  <tr key={`${pack.where}:${pack.id}`} data-pack={pack.id}>
                    <td className="py-2.5">
                      <Switch
                        on={isOn}
                        changed={changed}
                        label={`${pack.name} on`}
                        disabled={working || marked || inputs === null || (!isOn && full)}
                        onChange={(next) => change(pack, next ? 'on' : 'off')}
                      />
                    </td>
                    <th scope="row" className="py-2.5 text-left font-normal">
                      <span
                        className={cn(
                          'text-xl',
                          marked ? 'text-muted-foreground line-through decoration-primary' : 'text-soft',
                        )}
                      >
                        {pack.name}
                      </span>
                      {pack.where === 'inbox' && (
                        <span className="ml-3 text-sm text-muted-foreground">
                          {upload?.name === pack.id && made?.outcome !== 'new'
                            ? 'in the inbox'
                            : 'imported at the next start'}
                        </span>
                      )}
                    </th>
                    <td className="py-2.5 text-muted-foreground tabular-nums">
                      {bytes === null ? '' : bytesText(bytes)}
                    </td>
                    <td className="py-2.5">
                      <div className="flex justify-end gap-1">
                        {marked ? (
                          <IconButton
                            icon="keep"
                            label={`Keep ${pack.name}`}
                            disabled={working}
                            onClick={() => change(pack, 'keep')}
                          />
                        ) : (
                          !working &&
                          inputs !== null && (
                            <IconButton
                              icon="remove"
                              tone="del"
                              label={`Delete ${pack.name}`}
                              onClick={() => change(pack, 'delete')}
                            />
                          )
                        )}
                      </div>
                    </td>
                  </tr>
                );
              })}
            </tbody>
          </table>
        )}
        {inputs === null && packs.length > 0 && (
          <p className="-mt-4 m-0 text-muted-foreground">Update XY Forever to change content packs from here.</p>
        )}
        {pending && (
          <p className="-mt-4 m-0 text-muted-foreground">
            Changes in <span className="text-primary">orange</span> are saved and happen the next time your <OpXy />{' '}
            starts.
          </p>
        )}

        {over ? (
          <Refused
            title="Too many sound packs"
            actions={
              <Button variant="ghost" onClick={() => void reread('packs', 'space')}>
                Check again
              </Button>
            }
          >
            {held} sound packs are on your <OpXy />, more than the {MAX_PACKS} it holds, so it starts no firmware.
            Remove some on the{' '}
            <Link
              to="/manage/files/"
              search={(prev) => ({ ...prev, dir: 'system/xy-forever/inbox' })}
              className="text-primary underline"
            >
              Files
            </Link>{' '}
            page: packs waiting to be imported are in xy-forever/inbox.
          </Refused>
        ) : sending ? (
          <ProgressPanel title={sending.title} fraction={sending.fraction} />
        ) : refused ? (
          <Refused
            title={`${refused.file} can't be added`}
            actions={
              <>
                <ChooseFile label="Choose another file" accept=".tfw" onFile={(f) => send.mutate(f)} />
                <Button variant="ghost" onClick={() => setRefused(null)}>
                  Cancel
                </Button>
              </>
            }
          >
            {refused.why}
          </Refused>
        ) : held >= MAX_PACKS ? (
          <p data-testid="content-full" className="m-0 text-muted-foreground">
            {packsFullText}
          </p>
        ) : (
          <DropZone
            over={drop.over}
            label="Add a sound pack"
            accept=".tfw"
            onFile={(f) => send.mutate(f)}
            disabled={working || inputs === null}
            extra={
              usb.missing && (
                <button type="button" onClick={usb.ask} className="text-sm text-muted-foreground underline">
                  Allow faster uploads
                </button>
              )
            }
            text={
              packs.length
                ? 'Drop a sound pack (.tfw) here to add it'
                : 'No sound packs yet. Drop one (.tfw) here to add it.'
            }
          />
        )}
        <p role="status" data-testid="content-status" className="m-0 empty:hidden">
          {done}
        </p>
      </div>
    </div>
  );
}
