// The tutorial: it finds the OP-XY by itself when this browser was given it before (tutorial/page.ts), else with Find my
// OP-XY; then the eight steps (tutorial/lesson.tsx), and where to go after them.
import { useEffect, useState } from 'react';
import type { ReactNode } from 'react';
import { isXyfError, tutorialSupported } from 'xy-forever';
import { useStore } from 'zustand';
import { LeaveButton, NextSite, useFrom } from '@/app/back.tsx';
import { navigatePath, simPort } from '@/app/routing.ts';
import { DeviceButton } from '@/components/device-button.tsx';
import { FIND_MY_OP_XY, InUse, OpXy } from '@/components/op-xy.tsx';
import { Button } from '@/components/ui/button.tsx';
import { remembered, useConnection } from '@/link/connection.ts';
import { CONNECTING, adopt, canConnect, openDevice, useAction } from '@/link/device.ts';
import { AddYourOwn, Lesson } from '@/tutorial/lesson.tsx';
import { OVER } from '@/tutorial/lesson.ts';
import { lesson, lessonView, runLesson } from '@/tutorial/page.ts';

/** A phone can't reach the OP-XY, though its browser may have Web Serial. */
const phone = (): boolean =>
  simPort() === null &&
  (navigator as Navigator & { userAgentData?: { mobile?: boolean } }).userAgentData?.mobile === true;

/** How long a browser that was given the OP-XY before looks for it before the page asks. */
const LOOKING_MS = 2000;

export default function TutorialPage() {
  const able = canConnect() && !phone();
  useEffect(() => (able ? runLesson() : undefined), [able]);
  const v = useStore(lessonView);
  const client = useConnection((s) => s.client);
  const inUse = useConnection((s) => s.inUse);
  const from = useFrom();
  const page = (body: ReactNode, quiet = false) => (
    <section id="page-tutorial" className="flex flex-col gap-4">
      <h1 className={quiet ? 'sr-only' : 'm-0 text-[34px] leading-[1.15] font-medium tracking-[-0.02em]'}>
        Learn XY Forever
      </h1>
      {body}
    </section>
  );
  if (!able)
    return page(
      <Box testid="browser" title="Use Chrome or Edge on a computer">
        This browser can’t connect to your <OpXy />.
      </Box>,
    );
  if (client && !tutorialSupported(client))
    return page(
      <Box
        testid="too-old"
        title="Update XY Forever first"
        action={
          <Button variant="default" onClick={() => navigatePath('/manage')}>
            Update XY Forever
          </Button>
        }
      >
        The version on your <OpXy /> is too old for this tutorial.
      </Box>,
    );
  if (v.step === OVER)
    return page(
      <>
        <p role="status" className="m-0 text-[17px] text-[#d0d0d0]">
          {v.skipped ? 'The tutorial is over.' : 'The tutorial is complete.'}
        </p>
        {from ? <NextSite name={from.name} /> : <AddYourOwn practiced={!v.skipped} />}
        <div className="flex flex-wrap items-center gap-x-5 gap-y-2 pt-1">
          {from ? (
            <LeaveButton />
          ) : (
            <Button variant="default" onClick={() => navigatePath('/manage/settings')}>
              Done
            </Button>
          )}
          <Button onClick={lesson.again}>Start again</Button>
        </div>
      </>,
    );
  if (v.step === 0 && !v.met) return page(inUse ? <InUse /> : <Find />);
  return page(<Lesson v={v} lesson={lesson} inUse={inUse} />, v.step !== 0);
}

const Box = ({
  testid,
  title,
  action,
  children,
}: {
  testid: string;
  title: string;
  action?: ReactNode;
  children: ReactNode;
}) => (
  <section data-testid={testid} className="flex flex-col gap-3.5 border border-line px-6 py-5">
    <h2 className="m-0 text-[19px] font-normal">{title}</h2>
    <p className="m-0 text-[#d0d0d0]">{children}</p>
    {action && <div>{action}</div>}
  </section>
);

/** Before the OP-XY answered here. */
function Find() {
  const find = useAction(async () => {
    try {
      adopt(await openDevice());
    } catch (error) {
      const closed = error instanceof DOMException && error.name === 'NotFoundError'; // the chooser, nothing picked
      if (!closed && !isXyfError(error, 'in_use')) throw error; // the page says so itself
    }
  }, CONNECTING);
  const held = useConnection((s) => s.held);
  const [looking, setLooking] = useState((remembered() || simPort() !== null) && !held);
  useEffect(() => {
    const timer = setTimeout(() => setLooking(false), LOOKING_MS);
    return () => clearTimeout(timer);
  }, []);
  if (looking)
    return (
      <p role="status" className="m-0 text-muted-foreground">
        Looking for your <OpXy />…
      </p>
    );
  return (
    <>
      <p className="m-0 text-[17px] text-[#d0d0d0]">
        Connect your <OpXy /> to this computer by USB. Then click{' '}
        <b className="font-medium text-foreground">{FIND_MY_OP_XY}</b>.
      </p>
      <div>
        <Button variant="default" disabled={find.isPending} onClick={() => find.mutate()}>
          {FIND_MY_OP_XY}
        </Button>
      </div>
      <p className="m-0 text-[15px] text-[#a0a0a0]">
        If your <OpXy /> does not show XY Forever, hold <DeviceButton name="play" named /> while you switch it on.
      </p>
    </>
  );
}
