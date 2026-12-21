// The steps scripts/device-browser-test.ts runs on the site's pages: the Device page once connected, the Files page in
// system/xy-forever, a file uploaded, downloaded and deleted there, then Disconnect. e2e/app.e2e.ts runs them against
// the simulator too, so a page change that breaks them fails there and not only on the OP-XY.
import type { Download, Page } from '@playwright/test';

/** The folder the steps work in, and its path as the Files page's crumbs show it. */
export const DIR = '/yaffs2/xy-forever';
const CRUMBS = 'OP-XY/system/xy-forever';
/** The longest a step waits for the page. */
export const STEP_MS = 30_000;

const nav = (page: Page, name: string): Promise<void> =>
  page
    .getByRole('navigation', { name: 'Pages' })
    .getByRole('link', { name: new RegExp(`^${name}\\b`) })
    .click();

/** Waits until done() holds; throws with the app's error notice when one shows first. */
export async function settled(page: Page, done: () => Promise<boolean>): Promise<void> {
  for (const until = Date.now() + STEP_MS; Date.now() < until; await new Promise((r) => setTimeout(r, 100))) {
    const error = await page
      .locator('[data-testid=notice][data-type=error]')
      .textContent({ timeout: 100 })
      .catch(() => null);
    if (error) throw new Error(error);
    if (await done()) return;
  }
  throw new Error(`no result in ${STEP_MS / 1000} s`);
}

/** The Files page's rows: name, kind, size. */
export const rows = (page: Page): Promise<{ name: string; kind: string; size: number }[]> =>
  page.$$eval('#files-body tr[data-name]', (trs) =>
    trs.map((tr) => ({
      name: (tr as HTMLElement).dataset['name'] ?? '',
      kind: (tr as HTMLElement).dataset['kind'] ?? '',
      size: Number((tr as HTMLElement).dataset['size']),
    })),
  );

/** Whether the site holds a connection (the Manage sidebar's line: Connected, or Working while a command runs). */
export const connected = async (page: Page): Promise<boolean> =>
  /^(Connected|Working)/.test((await page.getByTestId('link').first().textContent()) ?? '');

/** The Files page's folder as its crumbs show it, or '' on another page. */
async function folder(page: Page): Promise<string> {
  const crumbs = page.getByRole('navigation', { name: 'Folder' });
  return (await crumbs.count()) ? ((await crumbs.textContent()) ?? '').replace(/\s/g, '') : '';
}
export const inDir = async (page: Page): Promise<boolean> => (await folder(page)) === CRUMBS;

/** The Device page's facts, once the site found the OP-XY by itself (a granted port or the simulator answers). */
export async function connect(page: Page): Promise<string> {
  await settled(page, async () => (await page.locator('[data-fact=version]').count()) > 0);
  return (await page.locator('#device-facts').innerText()).replace(/\s*\n\s*/g, '; ');
}

/** The Files page, opened down to DIR by its folder buttons (it opens on system/ and user/); DIR's names. */
export async function openDir(page: Page): Promise<string> {
  await nav(page, 'Files');
  for (const name of ['system', 'xy-forever']) {
    await settled(page, async () => (await rows(page)).some((r) => r.name === name));
    await page
      .locator(`#files-body tr[data-name="${name}"]`)
      .getByRole('button', { name: `${name}/` })
      .click();
  }
  await settled(page, () => inDir(page));
  return (await rows(page)).map((r) => (r.kind === 'folder' ? `${r.name}/` : r.name)).join(' ') || '(empty)';
}

/** Uploads name into the open folder; its size as listed once it shows. */
export async function upload(page: Page, name: string, data: Buffer): Promise<number> {
  await page.locator('input[type=file]').setInputFiles({ name, mimeType: 'text/plain', buffer: data });
  await settled(page, async () => (await rows(page)).some((r) => r.name === name));
  const size = (await rows(page)).find((r) => r.name === name)!.size;
  if (size !== data.length) throw new Error(`listed with ${size} bytes, sent ${data.length}`);
  return size;
}

async function rowButton(page: Page, name: string, label: string): Promise<void> {
  await page
    .locator(`#files-body tr[data-name="${name}"]`)
    .getByRole('button', { name: `${label} ${name}`, exact: true })
    .click();
}

/** The open folder's file name, downloaded by its row's button. */
export async function download(page: Page, name: string): Promise<Download> {
  const [file] = await Promise.all([
    page.waitForEvent('download', { timeout: STEP_MS }),
    rowButton(page, name, 'Download'),
  ]);
  return file;
}

/** Deletes the open folder's name by its row's button and the dialog's Delete, until its row is gone. */
export async function remove(page: Page, name: string): Promise<void> {
  await rowButton(page, name, 'Delete');
  await page.getByRole('alertdialog').getByRole('button', { name: 'Delete', exact: true }).click();
  await settled(page, async () => !(await rows(page)).some((r) => r.name === name));
}

/** Disconnect; the line the site shows then. */
export async function disconnect(page: Page): Promise<string> {
  await page.getByRole('button', { name: 'Disconnect', exact: true }).click();
  await settled(page, async () => !(await connected(page)));
  return (await page.getByTestId('link').first().textContent()) ?? '';
}
