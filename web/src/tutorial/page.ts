// The tutorial's own page (pages/tutorial.tsx): its lesson, one for the document, and the loop that finds the OP-XY and asks
// it while the page shows. It uses the app's connection. The step is kept in sessionStorage: in step 8 the OP-XY is
// switched off, and can't tell it after a reload.
import { lookTutorial, tutorialSupported } from 'xy-forever';
import type { Client } from 'xy-forever';
import { navigatePath, router } from '@/app/routing.ts';
import { TUTORIAL_KEPT, useConnection } from '@/link/connection.ts';
import { findDevice, watchPorts } from '@/link/detect.ts';
import { adopt, queryClient } from '@/link/device.ts';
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

/** How often the OP-XY had opened the tutorial, as this connection last told. */
let known: { client: Client; opened: number } | null = null;

/** How often the app's other pages look whether it was opened on the OP-XY. */
const OPENED_MS = 500;
/** What the page would lose: work with the OP-XY, a question or a dialog, a name being typed, a file about to be installed. */
const working = (): boolean =>
  queryClient.isMutating() > 0 ||
  document.querySelector(
    '[role=dialog], [role=alertdialog], [data-unsaved], main input:not([type=radio], [type=checkbox], [type=file])',
  ) !== null;
/** Whether this page goes to the tutorial when the OP-XY opens it: not the Install page, whose last step it is, nor the
 * tutorial's own while its lesson runs. */
const goes = (): boolean => {
  const { pathname } = router.state.location;
  return !/\/install\/?$/.test(pathname) && (flow.told() || !/\/tutorial\/?$/.test(pathname)) && !working();
};
const looks = pacer();

/** While the app is connected: a tutorial opened on the OP-XY, or open there as it connects, brings its page here, once.
 * Returns the stop. */
export function watchTutorial(): () => void {
  let live = true;
  const look = async (): Promise<void> => {
    const { client } = useConnection.getState();
    if (!client?.connected || !tutorialSupported(client) || !goes()) return;
    const now = await lookTutorial(client, { timeoutMs: 1000 }).catch(() => null);
    if (!now || !live || useConnection.getState().client !== client || !goes()) return;
    const news = known?.client !== client || known.opened !== now.opened;
    known = { client, opened: now.opened };
    if (!news || (now.state !== 'open' && now.state !== 'stopping')) return;
    flow.reset(); // as a page that was just opened
    pace.wake();
    navigatePath('/tutorial');
  };
  void (async () => {
    while (live) {
      await look();
      await looks.pause(OPENED_MS);
    }
  })();
  return () => {
    live = false;
    looks.wake();
  };
}

/** Runs the lesson while the page shows. Returns the stop. */
export function runLesson(): () => void {
  let live = true;
  const unwatch = watchPorts(pace.wake);
  const unfollow = useConnection.subscribe(({ client }, before) => {
    if (client && client !== before.client) pace.wake(); // Find my OP-XY
  });
  const turn = async (): Promise<number | null> => {
    const { client } = useConnection.getState();
    if (client?.connected) {
      if (flow.told()) return null; // nothing to ask until a choice here
      if (!tutorialSupported(client)) return LOOK_MS;
      const now = await flow.ask(client);
      if (now) known = { client, opened: now.opened };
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
    unfollow();
    pace.wake();
    flow.leave(useConnection.getState().client); // over: the next visit starts at the introduction
  };
}
