// The tutorial: the OP-XY shows XY Forever's own pages with example data, the website explains them (menu.tutorial).
import type { CallOptions, Client } from './client.ts';
import * as v1 from './v1.ts';

/** The steps, as beginTutorial takes them. start: the OP-XY waits for the page; power: switched off, and on with PLAY held. */
export const TUTORIAL_STEP = {
  start: 0,
  lookAround: 1,
  openFirmware: 2,
  choose: 3,
  openMods: 4,
  turnMod: 5,
  openReview: 6,
  boot: 7,
  power: 8,
} as const;
export type TutorialStep = (typeof TUTORIAL_STEP)[keyof typeof TUTORIAL_STEP];

const STATES = ['none', 'open', 'stopping', 'stopped', 'over'] as const;
const PAGES = ['waiting', 'home', 'firmware', 'mods', 'review'] as const;
const HOME = ['firmware', 'sound packs', 'mods', 'settings', 'device'] as const;
const LINES = {
  waiting: [],
  home: HOME,
  firmware: ['OP-XY 1.2.1', 'Open-XY'],
  mods: ['Euclid', 'Tape Loop', 'Tide Organ'],
  review: ['Open-XY', 'Tape Loop'],
} as const;
const KINDS = ['turn', 'push', 'button'] as const;

export type TutorialLine = (typeof LINES)[keyof typeof LINES][number];
export type TutorialChange = (typeof LINES.review)[number];

/** kind and number (1 to 4 from the left; 1 for PLAY and STOP). worked: the step has a use for it; else nothing happened. */
export interface TutorialControl {
  readonly kind: (typeof KINDS)[number] | 'play' | 'stop';
  readonly number: number;
  readonly worked: boolean;
}

export interface Tutorial {
  /**
   * none: not open since XY Forever opened (so also after the OP-XY was switched off), or ended by endTutorial. stopping:
   * open, and STOP was pressed: STOP again ends it, any other control goes on. stopped: ended on the OP-XY. over: ended by XY
   * Forever, which had something to say.
   */
  readonly state: (typeof STATES)[number];
  readonly step: TutorialStep;
  /** The page on the OP-XY's screen, and the line selected on it (null: none). */
  readonly page: (typeof PAGES)[number];
  readonly line: TutorialLine | null;
  /** Open-XY starts next; Tape Loop is on. */
  readonly openXy: boolean;
  readonly tapeLoop: boolean;
  /** What review lists: without Open-XY, Tape Loop is no change. */
  readonly changes: readonly TutorialChange[];
  /** Step 1: the lines of Home that were selected since the knob was first turned (before that: none). */
  readonly seen: readonly (typeof HOME)[number][];
  /** The last control used (null: none yet), and how many were: another number than in the last answer is news. */
  readonly control: TutorialControl | null;
  readonly uses: number;
  /** How often the tutorial was opened since XY Forever opened. */
  readonly opened: number;
}

/** The protocol with this tutorial: an older XY Forever has none, or one that a page can't follow. */
const SINCE = 62;
/** Whether the OP-XY's XY Forever has the tutorial; if not, it has to be updated first. */
export const tutorialSupported = (client: Client): boolean =>
  client.info.hello.answers(v1.TYPE['menu.tutorial']) && Number(client.info.proto.split('.')[1]) >= SINCE;

function control(code: number, worked: boolean): TutorialControl | null {
  if (code < 1 || code > 14) return null;
  if (code > 12) return { kind: code === 13 ? 'play' : 'stop', number: 1, worked };
  return { kind: KINDS[(code - 1) >> 2]!, number: ((code - 1) & 3) + 1, worked };
}

async function ask(client: Client, action: number, step: number, options?: CallOptions): Promise<Tutorial> {
  const request = { version: 2, action, step };
  const r = await client.call('menu.tutorial', request, { ...options, beside: true });
  const page = PAGES[r.page] ?? 'waiting';
  const openXy = (r.chosen & 1) !== 0,
    tapeLoop = (r.chosen & 2) !== 0;
  const changes: Tutorial['changes'] = openXy ? (tapeLoop ? LINES.review : ['Open-XY']) : [];
  return {
    state: STATES[r.state] ?? 'none',
    step: r.step as TutorialStep,
    page,
    line: (page === 'review' ? changes : LINES[page])[r.line] ?? null,
    openXy,
    tapeLoop,
    changes,
    seen: HOME.filter((_, i) => r.seen & (1 << i)),
    control: control(r.control, r.worked === 1),
    uses: r.uses,
    opened: r.opened,
  };
}

/** How far it is. It tells the OP-XY that a page is there: 10 s without it, and the OP-XY shows the page's address. Also
 * during an upload, which it doesn't hold up. */
export const followTutorial = (client: Client, options?: CallOptions): Promise<Tutorial> => ask(client, 0, 0, options);

/** As followTutorial, for a page that does not explain the tutorial: the OP-XY does not take it for one that does. */
export const lookTutorial = (client: Client, options?: CallOptions): Promise<Tutorial> => ask(client, 3, 0, options);

/** Begins step, opening the tutorial if it is not open; the step that runs already stays as it is. */
export const beginTutorial = (client: Client, step: TutorialStep, options?: CallOptions): Promise<Tutorial> =>
  ask(client, 2, step, options);

/** Ends it on the OP-XY, without its question. Without one: nothing happens. */
export async function endTutorial(client: Client, options?: CallOptions): Promise<void> {
  await ask(client, 1, 0, options);
}
