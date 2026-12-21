// Faster uploads (#470): on a Mac, firmware and sound packs go over the OP-XY's own MTP (WebUSB) beside the serial
// link, about four times as fast; the client checks each by hash and sends it over serial when MTP fails. The browser's
// one-time USB permission needs a click: Firmware asks within its Add/Replace click, Content offers one small link.
import { useEffect, useState } from 'react';
import { protocol } from 'xy-forever';
import type { FileSender } from 'xy-forever';
import { simPort } from '@/app/routing.ts';
import { Device, XY_FOREVER, supported } from '@/vendor/open-xy/mtp.mjs';

const VENDOR = protocol.TRANSPORT.usbVendorId.value;

interface UsbLike {
  getDevices(): Promise<{ vendorId: number }[]>;
}
interface Nav {
  usb?: unknown;
  userAgentData?: { platform?: string };
  platform?: string;
}

/** MTP over WebUSB works where the computer leaves the interface free: a Mac (Windows binds its own MTP driver); not
 * with the simulator, which has no USB. */
export const fastUploads = (nav: Nav = navigator): boolean =>
  simPort() === null &&
  supported() &&
  !!nav.usb &&
  (nav.userAgentData?.platform || nav.platform || '').toLowerCase().includes('mac');

/** The OP-XY this browser may use over WebUSB (granted before: at install, or here), connected now; else undefined. */
async function granted(nav: Nav): Promise<unknown> {
  if (!fastUploads(nav)) return undefined;
  return (await (nav.usb as UsbLike).getDevices().catch(() => [])).find((d) => d.vendorId === VENDOR);
}

/** Asked once a load at most: a closed chooser is not asked again (uploads go over serial). */
let declined = false;

/** The chooser for the USB permission (in a click); true when granted. */
export async function askUsb(nav: Nav = navigator): Promise<boolean> {
  if (!fastUploads(nav)) return false;
  try {
    await Device.request(nav.usb, XY_FOREVER);
    return true;
  } catch {
    declined = true;
    return false;
  }
}

/**
 * The sender for an upload: MTP on the granted OP-XY, else undefined (serial). ask (inside a click): without the
 * permission, the chooser first, unless it was closed before.
 */
export async function uploadSender(ask = false, nav: Nav = navigator): Promise<FileSender | undefined> {
  if (!fastUploads(nav)) return undefined;
  let found = await granted(nav);
  if (!found && ask && !declined && (await askUsb(nav))) found = await granted(nav);
  if (!found) return undefined;
  return {
    async send(path, data, onProgress) {
      const device = new Device(found);
      try {
        await device.open();
        if (!(await device.send(path.replace(/^\/yaffs2\//, ''), data, onProgress ? { onProgress } : {})))
          throw new Error(`${path} is there already`);
      } finally {
        await device.close();
      }
    },
  };
}

/** Content's link: true while a Mac browser has no permission yet (null: not known yet); ask() is the link's click. */
export function useUsbGrant(): { missing: boolean; ask: () => void } {
  const [has, setHas] = useState<boolean | null>(null);
  useEffect(() => {
    let live = true;
    void granted(navigator).then((found) => live && setHas(!!found));
    return () => {
      live = false;
    };
  }, []);
  return {
    missing: fastUploads() && has === false,
    ask: () => void askUsb().then((ok) => setHas(ok)),
  };
}
