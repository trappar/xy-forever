// The browser tutorial's state, for its page (pages/tutorial.tsx) and the Install page's last step (install/checklist.ts);
// lesson.tsx shows it. The OP-XY has the lesson (menu.tutorial): it ends steps 2 to 7 by itself, and each answer says
// where it is. The page begins step 1, step 2 after looking around, and a step again once the OP-XY was off. Whoever holds
// the connection calls ask about every ASK_MS, and lost when there is none.
import { TUTORIAL_STEP, beginTutorial, endTutorial, followTutorial } from 'xy-forever';
import type { Client, Tutorial, TutorialChange, TutorialControl, TutorialStep } from 'xy-forever';
import { create } from 'zustand';

/** How often the OP-XY is asked. */
export const ASK_MS = 100;
/** How long it may give no answer, though connected, before the page says so; how long XY Forever may take to open in step
 * 8. */
export const GONE_MS = 5000,
  LATE_MS = 20_000;
/** Step 8 asks to switch it off: there, two requests without an answer in ANSWER_MS (it takes milliseconds) say that it is
 * off, also when its USB connection is still up. */
const ANSWER_MS = 250,
  OFF_MS = 300;
/** From here on the OP-XY shows the page's address (tutorial.hpp follow_ms): what was pressed meanwhile is no news. */
const ALONE_MS = 10_000;

const { start: INTRO, lookAround, openFirmware, boot, power } = TUTORIAL_STEP;
/** After the last step: the end. */
export const OVER = 9;

export interface LessonView {
  /** 0: the introduction; 1 to 8; OVER. */
  readonly step: TutorialStep | typeof OVER;
  /** The OP-XY answers; null: not looked for yet. */
  readonly linked: boolean | null;
  /** It did since this page was loaded. */
  readonly met: boolean;
  /** Its last answer in this step (null: none yet). */
  readonly now: Tutorial | null;
  /** What the person did last: ended the step before, or undid changes. */
  readonly did: 'step' | 'undid all' | TutorialChange | null;
  /** The last control, when the step has no use for it. */
  readonly wrong: TutorialControl | null;
  /** Step 8: XY Forever has not opened in LATE_MS. */
  readonly late: boolean;
  /** Ended before its last step. */
  readonly skipped: boolean;
  /** Step 8 was done: XY Forever was opened with PLAY. */
  readonly reopened: boolean;
}
const FRESH: LessonView = {
  step: INTRO,
  linked: null,
  met: false,
  now: null,
  did: null,
  wrong: null,
  late: false,
  skipped: false,
  reopened: false,
};

/** What was undone between two answers in step 7. Without Open-XY the mod is no change, but stays on. */
function undone(before: Tutorial, now: Tutorial): LessonView['did'] {
  const openXy = before.openXy && !now.openXy,
    tapeLoop = before.tapeLoop && !now.tapeLoop;
  if (!openXy && !tapeLoop) return null;
  const all = (openXy && tapeLoop) || (now.control?.kind === 'button' && now.control.number === 3);
  return all ? 'undid all' : openXy ? 'Open-XY' : 'Tape Loop';
}

/** kept: the step of this page before a reload. reopens: a tutorial that was ended on the OP-XY before this page came
 * starts again (the tutorial's own page), else it is over. */
export function lessonFlow({ kept, reopens }: { kept: unknown; reopens: boolean }) {
  const first = typeof kept === 'number' && Number.isInteger(kept) && kept > INTRO && kept <= OVER ? kept : INTRO;
  const view = create<LessonView>(() => ({
    ...FRESH,
    step: first as LessonView['step'],
    skipped: first === OVER, // or not: that is not kept
  }));
  const get = view.getState;
  const set = (next: Partial<LessonView>): void => {
    const now = get();
    if (JSON.stringify({ ...now, ...next }) !== JSON.stringify(now)) view.setState(next);
  };
  /** What to tell the OP-XY next, in place of a question: begin that step, or end. */
  let want: TutorialStep | 'end' | null = null;
  /** No answer yet: it says where the lesson is. */
  let arriving = true;
  /** The OP-XY's count of controls used, as last told (null: the next answer only says where it stands). */
  let uses: number | null = null;
  let heardAt = 0;
  let silentSince: number | null = null;
  /** Requests of before are no news: the page was left, or starts anew. */
  let visit = 0;
  let lateTimer: ReturnType<typeof setTimeout> | undefined;

  const forget = (): void => {
    ++visit;
    uses = silentSince = null;
    heardAt = 0;
  };
  /** As a page that was just loaded. */
  const fresh = (): void => {
    forget();
    arriving = true;
    end(true, false);
    set(FRESH);
  };
  const answers = (): void => {
    clearTimeout(lateTimer);
    lateTimer = undefined;
    silentSince = null;
    set({ linked: true, met: true, late: false });
  };
  /** tell: it may be open on the OP-XY still. */
  const end = (skipped: boolean, tell: boolean, reopened = false): void => {
    want = tell ? 'end' : null;
    clearTimeout(lateTimer);
    lateTimer = undefined;
    set({ step: OVER, skipped, reopened, now: null, did: null, wrong: null, late: false });
  };

  function heard(reply: Tutorial): void {
    const { step, now: before } = get();
    if (step === OVER) return;
    const open = reply.state === 'open' || reply.state === 'stopping';
    const came = arriving;
    arriving = false;
    if (!open) {
      if (reply.state !== 'none' && !(came && reopens && step === INTRO)) return end(true, false);
      if (step === power) return end(false, false, true); // off and on: XY Forever is open again
      want ??= step;
      return;
    }
    if (reply.step === INTRO && step !== INTRO) {
      // opened anew on the OP-XY, which was off
      if (step !== power) want ??= step;
      else if (came) set({ step: INTRO, now: reply });
      else end(false, true, true);
      return;
    }
    const at = Date.now();
    const news = uses !== null && reply.uses !== uses && at - heardAt < ALONE_MS;
    uses = reply.uses;
    heardAt = at;
    const moved = reply.step !== step;
    const undid = !moved && step === boot && before ? undone(before, reply) : null;
    set({
      step: reply.step,
      now: reply,
      ...(moved && { did: !came && reply.step > step && reply.step > lookAround ? 'step' : null, wrong: null }),
      ...(undid && { did: undid }),
      ...(news && { wrong: reply.control && !reply.control.worked ? reply.control : null }),
    });
  }

  /** The OP-XY is gone: switched off, its cable out, or another firmware runs. */
  function lost(): void {
    uses = null;
    set({ linked: false, wrong: null });
    if (get().step === power) lateTimer ??= setTimeout(() => set({ late: true }), LATE_MS);
  }

  return {
    view,
    lost,
    /** One request: what the person chose here, else how far the OP-XY is. Its answer, if it gave one. */
    async ask(client: Client): Promise<Tutorial | null> {
      const wanted = want,
        asked = visit,
        ends = get().step === power,
        options = { timeoutMs: ends ? ANSWER_MS : 1000 };
      try {
        if (wanted === 'end') await endTutorial(client, options);
        const reply =
          wanted === 'end'
            ? null
            : await (wanted === null ? followTutorial(client, options) : beginTutorial(client, wanted, options));
        if (asked !== visit) return null;
        if (want === wanted) want = null;
        answers();
        if (reply) heard(reply);
        return reply;
      } catch {
        if (asked !== visit) return null;
        silentSince ??= Date.now();
        if (!client.connected || Date.now() - silentSince >= (ends ? OFF_MS : GONE_MS)) lost();
        return null;
      }
    },
    start: (): void => void (want = lookAround),
    next: (): void => void (want = openFirmware),
    skip: (): void => end(true, true),
    /** Step 8, at another time. */
    later: (): void => end(false, true),
    /** From the introduction, whatever the OP-XY shows. */
    again(): void {
      forget();
      arriving = false;
      want = INTRO;
      set({ ...FRESH, linked: get().linked, met: get().met });
    },
    reset: fresh,
    /** An XY Forever without the tutorial. */
    none: (): void => end(true, false),
    /** The page goes. What ended here and the OP-XY was not told yet, it is told now; a step under way stays, here and on
     * the OP-XY, for when the page comes back. */
    leave(client: Client | null): void {
      if (want === 'end' && client?.connected) void endTutorial(client, { timeoutMs: 1000 }).catch(() => {});
      if (get().step === OVER || get().step === INTRO) return fresh();
      forget();
      set({ linked: null, wrong: null });
    },
    /** Over, and the OP-XY knows, or can't be told. */
    done: (): boolean => get().step === OVER && (want === null || !get().linked),
    /** Over, and the OP-XY knows. */
    told: (): boolean => get().step === OVER && want === null,
  };
}
export type LessonFlow = ReturnType<typeof lessonFlow>;

/** A loop's pauses. wake ends one at once, or the next; so does coming back to this tab: browsers slow down the timers of
 * a hidden one. */
export function pacer() {
  let goOn = (): void => {},
    woken = false;
  const wake = (): void => {
    woken = true;
    goOn();
  };
  globalThis.document?.addEventListener('visibilitychange', wake);
  return {
    wake,
    /** ms null: until woken. */
    async pause(ms: number | null): Promise<void> {
      if (!woken)
        await new Promise<void>((resolve) => {
          const timer = ms === null ? undefined : setTimeout(resolve, ms);
          goOn = () => {
            clearTimeout(timer);
            resolve();
          };
        });
      woken = false;
    },
  };
}
