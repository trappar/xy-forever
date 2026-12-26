// @ts-check
// An Open-XY installer page's device side, from Connect to a started Open-XY, with the public entry alone. Copy what you
// need. open-xy.md says when to call what; test/open-xy-page.spec.ts runs this file against the device simulator.
import {
  addOpenXyFirmware,
  checkMods,
  configGet,
  connectWebSerial,
  fileReason,
  hex,
  installedMods,
  isXyfError,
  libraryBases,
  modProblems,
  parseOpenXyZip,
  readStockOs,
  readXymod,
  sendMods,
  setMods,
  setStartup,
  sha256,
  startFirmware,
} from 'xy-forever';

/** @typedef {import('xy-forever').Client} Client */
/** @typedef {Awaited<ReturnType<typeof readDevice>>} Device */

const NEWER = 'Your OP-XY has mod settings from a newer Open-XY.';

/**
 * Connects to an OP-XY in the XY Forever menu. From a click it opens the browser's chooser when no OP-XY this site was
 * allowed before answers; without one (`clicked` false: when the page opens) it only looks, and gives null.
 * @param {boolean} clicked
 * @param {(asking: boolean) => void} onAsk true while the OP-XY asks its owner to allow this computer
 */
export async function connect(clicked, onAsk) {
  try {
    const client = await connectWebSerial({ choose: clicked });
    client.onAsk(onAsk);
    return client;
  } catch (error) {
    if (!clicked && isXyfError(error, 'disconnected')) return null;
    throw error;
  }
}

/**
 * What is on the OP-XY. Writes nothing.
 * @param {Client} client
 */
export async function readDevice(client) {
  const library = await libraryBases(client);
  const startup = (await configGet(client)).base;
  const mods = await installedMods(client);
  return {
    library,
    /** The Open-XY to replace; its `loader` is 'yes' when it loads mods from files. */
    openXy: findOpenXy(library, startup),
    startup,
    mods,
    problems: modProblems(mods),
    /** Open-XY's own file; the client only reads and writes it. */
    numbers: await readOrNull(client, '/yaffs2/open-xy/state.json'),
  };
}

/**
 * The Open-XY in the library: the startup firmware when it is one, else one that loads mods from files, else an older
 * all-in-one build. Not a slot of a developer's `xyf dev --persist`.
 * @param {import('xy-forever').BaseEntry[]} library
 * @param {string} startup
 */
function findOpenXy(library, startup) {
  const found = library.filter((entry) => entry.kind === 'open-xy' && !entry.source);
  return found.find(({ id }) => id === startup) ?? found.find(({ loader }) => loader === 'yes') ?? found[0];
}

/**
 * Puts a build on the OP-XY: its firmware, and its mods, turned on. The first one is added as "Open-XY" and becomes the
 * startup firmware. A later one takes its place: the library keeps one Open-XY, with its name, and the startup firmware,
 * the machine numbers, the options and every mod that isn't in the build stay as they are. When only mods differ, only
 * mods are sent. False: the OP-XY has no original OS 1.2.1 to build from, and nothing was written.
 * @param {Client} client
 * @param {Device} device
 * @param {(stockOs: Uint8Array, device: Device) => Promise<Uint8Array>} build gives the Open-XY .zip
 * @param {(stage: import('xy-forever').FirmwareStage) => void} onStage
 */
export async function install(client, device, build, onStage) {
  const stockOs = await readStockOs(client);
  if (!stockOs) return false;
  const bundle = await parseOpenXyZip(await build(stockOs, device));
  const { openXy } = device;
  if (openXy && (await sameFirmware(client, openXy.id, bundle))) {
    await update(client, { mods: [...bundle.mods.values()] }, (done, total) => onStage({ kind: 'mods', done, total }));
    return true;
  }
  const target = openXy ? { replace: openXy.id } : { name: 'Open-XY' };
  const added = await addOpenXyFirmware(client, bundle, target, { onStage });
  // replacing the firmware that ran last makes it the startup firmware; another choice is put back
  const startup = (openXy && device.startup) || added.id;
  if ((await configGet(client)).base !== startup) await setStartup(client, startup);
  if (added.mods === 'kept') throw new Error(NEWER);
  return true;
}

/**
 * Whether the library entry holds this very build, its mods aside: the same os.ldr and content files.
 * @param {Client} client
 * @param {string} id
 * @param {import('xy-forever').OpenXyBundle} bundle
 */
async function sameFirmware(client, id, bundle) {
  const list = await readOrNull(client, `/yaffs2/xy-forever/firmware/${id}/files.sha256`);
  if (!list) return false;
  const held = new TextDecoder().decode(list).split('\n');
  const files = [['os.ldr', bundle.osLdr], ...[...bundle.content].map(([path, data]) => [`content/${path}`, data])];
  const lines = await Promise.all(
    /** @type {[string, Uint8Array][]} */ (files).map(async ([path, data]) => `${hex(await sha256(data))}  ${path}`),
  );
  const own = held.filter((line) => line && !line.endsWith('  manifest.json'));
  return own.length === lines.length && lines.every((line) => own.includes(line));
}

/**
 * Adds, updates and switches mods; the firmware stays. No original OS is needed for it.
 * @param {Client} client
 * @param {{ mods?: Uint8Array[], on?: Record<string, boolean> }} changes .xymod files, turned on, and mods to switch
 * @param {(done: number, total: number) => void} [onProgress] the files' bytes
 */
export async function update(client, { mods = [], on = {} }, onProgress) {
  /** @type {Map<string, Uint8Array>} */
  const files = new Map();
  for (const data of mods) {
    const read = readXymod(data);
    if ('why' in read) throw new Error(`A mod can't be added: ${read.why}.`);
    files.set(read.id, data);
  }
  const switches = new Map([
    ...[...files.keys()].map((id) => /** @type {const} */ ([id, true])),
    ...Object.entries(on),
  ]);
  await checkMods(
    client,
    [...switches].flatMap(([id, enabled]) => (enabled ? [id] : [])),
  );
  await sendMods(client, files, { onProgress });
  if (!(await setMods(client, switches))) throw new Error(NEWER);
}

/**
 * Starts Open-XY. The OP-XY leaves the menu, so the client is closed after it.
 * @param {Client} client
 * @param {(fraction: number | null) => void} [onProgress]
 */
export const start = (client, onProgress) => startFirmware(client, { onProgress });

/**
 * What to say of an error from any of these.
 * @param {unknown} error
 */
export function errorText(error) {
  if (!isXyfError(error)) return error instanceof Error ? error.message : String(error); // a refusal, in plain words
  switch (error.code) {
    case 'timeout':
      return 'No answer. Is your OP-XY in the XY Forever menu?';
    case 'disconnected':
      return 'Connection lost. Reconnect the cable, with your OP-XY in the XY Forever menu.';
    case 'in_use':
      return 'Your OP-XY is in use in another tab or app. Close it there.';
    case 'declined':
      return 'You chose not to allow this computer. Unplug and reconnect the cable to be asked again.';
    case 'update_required':
      return 'Update XY Forever first.';
    default:
      return fileReason(error);
  }
}

/**
 * @param {Client} client
 * @param {string} path
 */
async function readOrNull(client, path) {
  try {
    return await client.readFile(path);
  } catch (error) {
    if (isXyfError(error, 'not_found')) return null;
    throw error;
  }
}
