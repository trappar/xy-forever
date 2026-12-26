// @ts-check
// An Open-XY installer page's device side, from Connect to a started Open-XY, with the public entry alone. Copy what you
// need. open-xy.md says when to call what; test/open-xy-page.spec.ts runs this file against the device simulator.
import {
  addOpenXyFirmware,
  checkMods,
  configGet,
  connectWebSerial,
  defaultOpenXyName,
  fileReason,
  findOpenXy,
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
  updateMods,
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
  const mods = await installedMods(client);
  return {
    library: await libraryBases(client),
    /** The Open-XY that a new build updates in place. */
    openXy: await findOpenXy(client),
    startup: (await configGet(client)).base,
    mods,
    problems: modProblems(mods),
    /** Open-XY's own file; the client only reads and writes it. */
    numbers: await readOrNull(client, '/yaffs2/open-xy/state.json'),
  };
}

/**
 * Puts a build on the OP-XY: its firmware, and its mods, turned on. The first one is added as "Open-XY" and becomes the
 * startup firmware. A later or an earlier one takes its place: the library keeps one Open-XY that loads mods, with its
 * name, and the startup firmware, the machine numbers, the options and every mod that isn't in the build stay as they are.
 * When only mods differ, only mods are sent. A mod in the build that its owner turned off stays off, unless `chosen` names
 * it. False: the OP-XY has no original OS 1.2.1 to build from, and nothing was written.
 * @param {Client} client
 * @param {Device} device
 * @param {(stockOs: Uint8Array, device: Device) => Promise<Uint8Array>} build gives the Open-XY .zip
 * @param {(stage: import('xy-forever').FirmwareStage) => void} onStage
 * @param {Iterable<string>} [chosen] the IDs of the mods chosen on the page this time
 */
export async function install(client, device, build, onStage, chosen = []) {
  const stockOs = await readStockOs(client);
  if (!stockOs) return false;
  const bundle = await parseOpenXyZip(await build(stockOs, device));
  const { openXy } = device;
  if (openXy && settled(device, bundle) && (await sameFirmware(client, openXy.id, bundle))) {
    /** @param {number} done @param {number} total */
    const onProgress = (done, total) => onStage({ kind: 'mods', done, total });
    if (!(await updateMods(client, bundle.mods, { turnOn: chosen, onProgress }))) throw new Error(NEWER);
    return true;
  }
  const names = device.library.map((entry) => entry.name);
  const added = await addOpenXyFirmware(
    client,
    bundle,
    { name: defaultOpenXyName(bundle, names) },
    { onStage, turnOn: chosen },
  );
  if (!added.replaced) await setStartup(client, added.id);
  return true;
}

/**
 * Whether nothing but mods is left to do for this build: not after a cut update, which addOpenXyFirmware finishes, nor
 * while Open-XY keeps mods off after a crash.
 * @param {Device} device
 * @param {import('xy-forever').OpenXyBundle} bundle
 */
function settled({ mods, numbers }, bundle) {
  if (mods.held || mods.settings.state === 'newer') return false;
  try {
    const state = JSON.parse(new TextDecoder().decode(numbers ?? new Uint8Array()));
    return !Object.keys(state.skipped ?? {}).length && [...bundle.numbers.keys()].every((id) => id in state.numbers);
  } catch {
    return !bundle.numbers.size;
  }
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
