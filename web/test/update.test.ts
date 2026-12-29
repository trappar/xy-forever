import { describe, expect, it, vi } from 'vitest';
import { protocol, XyfError } from 'xy-forever';
import type { DeviceInfo } from 'xy-forever';
import { sha256Hex } from '@/install/checks.ts';
import type { ReleasePin } from '@/install/release.ts';
import { NOT_BACK, NOT_CHECKED, UPDATE_STEPS, updateOffer, updateXyf, upToDateNote } from '@/manage/update.ts';
import type { UpdateStep } from '@/manage/update.ts';

const image = new Uint8Array(1024).fill(17);
const sha256 = await sha256Hex(image);
const release: ReleasePin = { schema: 1, version: '0.2.0', image: sha256.slice(0, 8), sha256, bytes: image.length };
const canary = (n: number, version = '0.2.0'): ReleasePin => ({
  schema: 1,
  version,
  image: `${n}`.repeat(8),
  sha256: `${n}`.repeat(64),
  bytes: 1024,
  channel: 'canary',
  commit: `${n}`.repeat(40),
  date: '2026-11-23T10:00:00Z',
});
const commands = protocol.parseHello('XYF1;service=usb;role=b;proto=1.15;install=stock-88a06a7e');

function device(version: string | null, imageId = 'abcde123'): DeviceInfo {
  return {
    hello: commands,
    version,
    image: imageId,
    proto: '1.15',
    mode: 'product',
    limits: { stage: 512 * 1024, payload: 4160, read: 1024 },
    dev: false,
    ask: false,
    trust: null,
    serial: true,
    outdated: false,
  };
}

function fixture() {
  const running = device(release.version, release.image);
  const events: string[] = [];
  const progress = new Set<(e: { phase: 'written' | 'read back'; done: number; total: number }) => void>();
  const digest = Uint8Array.from(sha256.match(/../g)!, (part) => parseInt(part, 16));
  const client = {
    info: device('0.1.0'),
    stage: vi.fn(async () => {
      events.push('stage');
      return { size: image.length, crc32: 0, sha256: digest };
    }),
    bootInstall: vi.fn(async () => {
      events.push('install');
      for (const [phase, done] of [
        ['written', 0],
        ['written', 3],
        ['read back', 3],
      ] as const)
        for (const listener of progress) listener({ phase, done, total: 3 });
      return { written: image.length, partition: 2, sectors: 3 };
    }),
    onLog: vi.fn(() => () => {}),
    onProgress: vi.fn((listener: (e: { phase: 'written' | 'read back'; done: number; total: number }) => void) => {
      progress.add(listener);
      return () => progress.delete(listener);
    }),
    reboot: vi.fn(async () => {
      events.push('reboot');
    }),
    reconnect: vi.fn(async () => {
      events.push('reconnect');
      return running;
    }),
  };
  const get = vi.fn(async () => new Response(image.slice()));
  return { client, events, running, digest, get };
}

describe('web update', () => {
  it('offers a newer release', () => {
    expect(updateOffer(device('0.1.12'), release, release)).toBe('update');
    expect(updateOffer(device('191'), release, release)).toBe(null); // not a release version
    expect(updateOffer(device('0.10.0'), release, release)).toBe(null);
    expect(updateOffer(device(release.version, release.image), release, release)).toBe(null);
    // nothing offered: plain "Up to date", for the same image, an equal version or a newer candidate
    expect(upToDateNote(device(release.version, release.image), release, release)).toBe('Up to date');
    expect(upToDateNote(device('0.4.0'), release, release)).toBe('Up to date');
    expect(upToDateNote(device('0.1.12'), release, release)).toBe(null);
    expect(updateOffer(device(null), release, release)).toBe(null);
    expect(updateOffer({ ...device('0.1.12'), serial: false }, release, release)).toBe(null);
    // an OP-XY older than the site with nothing newer to offer: no "Up to date"
    expect(upToDateNote({ ...device('0.4.0'), outdated: true }, release, release)).toBe('No update is available');
  });

  it('tells canaries and previews of one version apart by image, and names channel switches', () => {
    const [first, second] = [canary(1), canary(2)];
    const preview: ReleasePin = { ...canary(5), channel: 'preview' };
    expect(updateOffer(device('0.2.0', first.image), second, release)).toBe('update'); // a newer canary
    expect(updateOffer(device('0.2.0', second.image), second, release)).toBe(null);
    expect(updateOffer(device('0.1.0'), second, release)).toBe('update');
    expect(updateOffer(device('0.2.0', release.image), second, release)).toBe('switch'); // Stable to Canary
    expect(updateOffer(device('0.2.0', first.image), release, release)).toBe('switch'); // Canary back to Stable
    expect(updateOffer(device('0.3.0', first.image), canary(3, '0.2.0'), release)).toBe(null);
    // Preview behaves the same as Canary for updateOffer
    expect(updateOffer(device('0.2.0', release.image), preview, release)).toBe('switch');
    expect(updateOffer(device('0.2.0', first.image), preview, release)).toBe('update');
    expect(updateOffer(device('0.2.0', preview.image), preview, release)).toBe(null);
    expect(updateOffer(device('0.2.0', preview.image), release, release)).toBe('switch');
  });

  it('stages verified bytes, verifies the installation, and restarts straight into the menu', async () => {
    const { client, events, running, digest, get } = fixture();
    await expect(updateXyf(client, release, release, () => {}, get)).resolves.toBe(running);
    expect(client.stage).toHaveBeenCalledWith(image, { onProgress: expect.any(Function) });
    expect(client.bootInstall).toHaveBeenCalledWith(digest);
    expect(client.reboot).toHaveBeenCalledWith('menu');
    expect(events).toEqual(['stage', 'install', 'reboot', 'reconnect']);
  });

  it("reports five steps, the bar from the device's write and read-back progress, and every sign of life", async () => {
    const { client, get } = fixture();
    const steps: UpdateStep[] = [];
    let signs = 0;
    await updateXyf(client, release, release, (s) => steps.push(s), get, { alive: () => signs++ });
    expect([...new Set(steps.map((s) => s.step))]).toEqual([0, 1, 2, 3, 4]);
    expect(UPDATE_STEPS).toHaveLength(5);
    expect(steps.filter((s) => s.step === 2 && s.fraction !== null).map((s) => [s.fraction, s.detail])).toEqual([
      [0, 'Written 0 of 3 sectors'],
      [0.5, 'Written 3 of 3 sectors'],
      [1, 'Checked 3 of 3 sectors'],
    ]);
    expect(signs).toBeGreaterThanOrEqual(4);
  });

  it('not back by itself: asks for PLAY at power-on and reconnects once the OP-XY answers', async () => {
    const { client, get } = fixture();
    client.reconnect
      .mockRejectedValueOnce(new Error('no port within 20 s'))
      .mockRejectedValueOnce(new Error('no port within 20 s'));
    const steps: UpdateStep[] = [];
    // the page's clock is faked from the PLAY prompt on: the download's hash before it runs in real time
    let notBack = () => {};
    const waiting = new Promise<void>((resolve) => (notBack = resolve));
    const report = (s: UpdateStep) => {
      steps.push(s);
      if (s.waiting === NOT_BACK) {
        vi.useFakeTimers();
        notBack();
      }
    };
    let done = false;
    const run = updateXyf(client, release, release, report, get).finally(() => (done = true));
    await waiting;
    // the failed tries end at once here: each waits a moment (the page's clock) before the next
    while (!done) await vi.advanceTimersByTimeAsync(1000);
    await expect(run).resolves.toMatchObject({ image: release.image });
    vi.useRealTimers();
    expect(steps).toContainEqual({ step: 3, fraction: null, detail: '', waiting: NOT_BACK });
    expect(client.reconnect).toHaveBeenCalledTimes(3);
  });

  it('stops before staging when the download differs from the pin', async () => {
    const { client } = fixture();
    await expect(
      updateXyf(
        client,
        release,
        release,
        () => {},
        async () => new Response(new Uint8Array(image.length)),
      ),
    ).rejects.toThrow(/SHA-256/);
    expect(client.stage).not.toHaveBeenCalled();
  });

  it('stops before restarting if read-back was incomplete', async () => {
    const { client, get } = fixture();
    client.bootInstall.mockResolvedValueOnce({ written: image.length, partition: 1, sectors: 0 });
    await expect(updateXyf(client, release, release, () => {}, get)).rejects.toThrow(/finish the check of the update/);
    expect(client.reboot).not.toHaveBeenCalled();
  });

  it('says to install again only when the whole image was written and its check failed', async () => {
    for (const [code, written, late] of [
      ['install', image.length, true],
      ['install', 0, false], // refused before the old version was gone
      ['install', 1, false], // an older menu's raw select error: nothing written
      ['image', image.length, false],
    ] as const) {
      const { client, get } = fixture();
      const error = new XyfError(code, 'the general text', { fields: { written, partition: 0, sectors: 0 } });
      client.bootInstall.mockRejectedValueOnce(error);
      await expect(updateXyf(client, release, release, () => {}, get)).rejects.toThrow(
        late ? NOT_CHECKED : 'the general text',
      );
      expect(client.reboot).not.toHaveBeenCalled();
    }
  });

  it('installs a canary of the running version and requires its image after reconnecting', async () => {
    const { client, get } = fixture();
    const target = { ...canary(4), image: release.image, sha256 }; // same bytes as the fixture's download
    client.info = device('0.2.0', canary(1).image);
    client.reconnect.mockResolvedValueOnce(device('0.2.0', canary(1).image));
    await expect(updateXyf(client, target, release, () => {}, get)).rejects.toThrow(/didn't report Canary/);
    client.info = device('0.2.0', canary(1).image);
    await expect(updateXyf(client, target, null, () => {}, get)).resolves.toBeTruthy();
  });

  it('requires the pinned image after reconnecting', async () => {
    const { client, get } = fixture();
    client.reconnect.mockResolvedValueOnce(device(release.version, 'bad00000'));
    await expect(updateXyf(client, release, release, () => {}, get)).rejects.toThrow(/didn't report/);
  });
});
