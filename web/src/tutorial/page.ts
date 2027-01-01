// The tutorial's own page (pages/tutorial.tsx): its lesson, one for the document, and the loop that finds the OP-XY and asks
// it while the page shows. It uses the app's connection. The step is kept in sessionStorage: in step 8 the OP-XY is
// switched off, and can't tell it after a reload.
import { tutorialSupported } from 'xy-forever';
import { navigatePath } from '@/app/routing.ts';
import { TUTORIAL_KEPT, useConnection } from '@/link/connection.ts';
import { findDevice, watchPorts } from '@/link/detect.ts';
import { adopt } from '@/link/device.ts';
import { ASK_MS, OVER, lessonFlow, pacer } from '@/tutorial/lesson.ts';

/** How often it looks for the OP-XY, besides when a port appears. */
const LOOK_MS = 1000;

const kept = ((): number | null => {
  try {
    return Number(sessionStorage.getItem(TUTORIAL_KEPT));
  } catch {
    return null; // private mode
  }
})();
const flow = lessonFlow({ kept, reopens: true });
export const lessonView = flow.view;
lessonView.subscribe(({ step }, before) => {
  if (step === before.step) return;
  try {
    if (step === OVER) sessionStorage.removeItem(TUTORIAL_KEPT);
    else sessionStorage.setItem(TUTORIAL_KEPT, String(step));
  } catch {
    /* private mode: kept in this page only */
  }
});
const pace = pacer();
const acting = (action: () => void) => (): void => {
  action();
  pace.wake();
};
export const lesson = {
  start: acting(flow.start),
  next: acting(flow.next),
  skip: acting(flow.skip),
  later: acting(flow.later),
  again: acting(flow.again),
};

/** Manage's button: from the start, also when one is open on the OP-XY. */
export function startTutorial(): void {
  flow.again();
  navigatePath('/tutorial');
}

/** Runs the lesson while the page shows. Returns the stop. */
export function runLesson(): () => void {
  let live = true;
  const unwatch = watchPorts(pace.wake);
  const turn = async (): Promise<number | null> => {
    const { client } = useConnection.getState();
    if (client?.connected) {
      if (flow.told()) return null; // nothing to ask until a choice here
      if (!tutorialSupported(client)) return LOOK_MS;
      await flow.ask(client);
      return ASK_MS;
    }
    if (client) {
      useConnection.setState({ client: null }); // switched off, or the cable
      flow.lost();
    }
    if (flow.told()) return null;
    const found = await findDevice();
    if (!found) {
      flow.lost();
      return LOOK_MS;
    }
    if (live && !useConnection.getState().client) adopt(found);
    else await found.close().catch(() => {});
    return 0;
  };
  void (async () => {
    while (live) await pace.pause(await turn());
  })();
  return () => {
    live = false;
    unwatch();
    pace.wake();
    if (lessonView.getState().step === OVER) flow.reset(); // the next visit starts at the introduction
  };
}
