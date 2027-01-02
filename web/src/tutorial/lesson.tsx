// What the browser tutorial shows (lesson.ts has its state): the introduction and the eight steps, on its own page and in
// the Install page's last step, and where to go after it.
import { useEffect, useRef } from 'react';
import type { ReactNode } from 'react';
import { Link } from '@tanstack/react-router';
import { TUTORIAL_STEP } from 'xy-forever';
import type { Tutorial, TutorialControl, TutorialStep } from 'xy-forever';
import { Skip, Task, Tasks } from '@/components/checklist.tsx';
import { DeviceButton } from '@/components/device-button.tsx';
import type { DeviceButtonName } from '@/components/device-button.tsx';
import { ExternalLink } from '@/components/external-link.tsx';
import { Check } from '@/components/icons.tsx';
import { OpXyPicture } from '@/components/op-xy-picture.tsx';
import { InUse, OpXy, kept } from '@/components/op-xy.tsx';
import { Button } from '@/components/ui/button.tsx';
import { cn } from '@/lib/utils.ts';
import { OVER } from '@/tutorial/lesson.ts';
import type { LessonFlow, LessonView } from '@/tutorial/lesson.ts';

const S = TUTORIAL_STEP;
const COUNT = 8;
const STOCK = 'OP-XY 1.2.1',
  MOD = 'Tape Loop';
const ORDER = ['first', 'second', 'third', 'fourth'];
const NAME = { firmware: 'firmware', packs: 'sound packs', settings: 'settings', device: 'device' } as const;

/** The buttons under the screen by what they do in the tutorial, and the reason a text gives to press one. */
const TO = {
  back: ['m1', 'go back'],
  review: ['m1', 'review your changes'],
  boot: ['m4', 'boot'],
} as const satisfies Record<string, readonly [DeviceButtonName, string]>;
const Press = ({ to }: { to: keyof typeof TO }) => (
  <>
    Press the <DeviceButton name={TO[to][0]} /> button to {TO[to][1]}.
  </>
);
const Play = () => <DeviceButton name="play" named />;

/** What the OP-XY shows as a step begins: until it has answered in it. */
const BEGINS: Record<TutorialStep, Pick<Tutorial, 'page' | 'line'>> = {
  0: { page: 'waiting', line: null },
  1: { page: 'home', line: 'firmware' },
  2: { page: 'home', line: 'firmware' },
  3: { page: 'firmware', line: 'OP-XY 1.2.1' },
  4: { page: 'firmware', line: 'Open-XY' },
  5: { page: 'mods', line: 'Euclid' },
  6: { page: 'mods', line: 'Tape Loop' },
  7: { page: 'review', line: 'Open-XY' },
  8: { page: 'waiting', line: null },
};
type Shown = Pick<Tutorial, 'page' | 'line' | 'seen' | 'changes' | 'tapeLoop'>;
const shownIn = ({ now }: LessonView, step: TutorialStep): Shown =>
  now ?? { ...BEGINS[step], seen: [], changes: ['Open-XY', MOD], tapeLoop: true };

/** What to do, in order, each with whether it is done: one row for each thing that the page can tell by itself. */
const todo = (...rows: readonly (readonly [done: boolean, what: ReactNode])[]) => {
  const next = rows.findIndex(([done]) => !done);
  return (
    <Tasks className="text-lg">
      {rows.map(([done, what], n) => (
        <Task key={n} state={done ? 'done' : n === next ? 'next' : 'later'}>
          {what}
        </Task>
      ))}
    </Tasks>
  );
};
const Strong = ({ children }: { children: string }) => <b className="font-medium text-foreground">{children}</b>;
const Note = ({ children }: { children: ReactNode }) => <p className="m-0 text-[15px] text-[#a0a0a0]">{children}</p>;
const Soft = ({ children }: { children: ReactNode }) => (
  <p className="m-0 text-[17px] text-pretty text-[#d0d0d0]">{children}</p>
);
/** What went wrong, or what has to wait. */
const Trouble = ({ children }: { children: ReactNode }) => (
  <p data-testid="trouble" className="m-0 border-l-2 border-primary py-0.5 pl-4 text-[17px]">
    {children}
  </p>
);

/** The lines of step 1, and what each one is for. */
const LINES = [
  [NAME.firmware, 'The software that runs your OP-XY. You can keep more than one.'],
  [NAME.packs, 'Official packs from teenage engineering. You can turn each one on or off.'],
  [NAME.device, 'The Bluetooth version, this tutorial, and uninstall.'],
  [NAME.settings, 'When XY Forever opens, and the screen saver.'],
] as const;
// (Not device: the first canaries with this tutorial have no such line, and the step must still end there.)
const sawAll = ({ seen }: Shown): boolean => LINES.every(([name]) => name === NAME.device || seen.includes(name));
const Lines = ({ line, seen }: Shown) => (
  <ul className="m-0 list-none p-0">
    {LINES.map(([name, what]) => {
      const here = seen.length > 0 && line === name;
      return (
        <li
          key={name}
          data-line={name}
          aria-current={here || undefined}
          className={cn(
            'grid min-h-[50px] grid-cols-[20px_minmax(0,1fr)] items-center gap-3 border border-transparent border-b-border px-3 py-2.5 text-[17px] sm:grid-cols-[20px_110px_minmax(0,1fr)]',
            here ? 'border-primary text-foreground' : 'text-soft',
          )}
        >
          <span>{seen.includes(name) && <Check role="img" aria-label="check mark" size={18} className="block" />}</span>
          <span>{name}</span>
          <span className="max-sm:col-start-2">{kept(what)}</span>
        </li>
      );
    })}
  </ul>
);

interface StepText {
  readonly title: string;
  readonly why: ReactNode;
  readonly picture?: ReactNode;
  readonly rows: ReactNode;
}
/** waits: OP-XY 1.2.6 is still being added. */
function stepText(v: LessonView, step: TutorialStep, waits: boolean): StepText {
  const now = shownIn(v, step),
    home = now.page === 'home';
  switch (step) {
    case S.lookAround:
      return {
        title: 'Turn the dark grey knob',
        why: (
          <>
            The knob moves through the list on your <OpXy />. Move to each line.
          </>
        ),
        picture: <OpXyPicture what="turn" />,
        rows: <Lines {...now} />,
      };
    case S.openFirmware: {
      const there = now.line === NAME.firmware;
      return {
        title: 'Push the same knob',
        why: 'The knob is also a button. Push it to open the selected line.',
        picture: <OpXyPicture what={there ? 'push' : 'turn'} />,
        rows: todo(
          [
            there,
            <>
              Move to <Strong>firmware</Strong>.
            </>,
          ],
          [false, 'Push the knob.'],
        ),
      };
    }
    case S.choose: {
      const there = now.line === 'Open-XY';
      return {
        title: 'Choose Open-XY',
        why: kept(
          `${STOCK} is the official firmware. Open-XY is a custom firmware that enables mods. XY Forever keeps both, and you can switch at any time. The filled circle shows which one starts.`,
        ),
        picture: <OpXyPicture what={there ? 'push' : 'turn'} />,
        rows: todo(
          [
            there,
            <>
              Move to <Strong>Open-XY</Strong>.
            </>,
          ],
          [false, 'Push the knob to choose it.'],
        ),
      };
    }
    case S.openMods: {
      const there = home && now.line === 'mods';
      return {
        title: 'Open mods',
        why: home ? (
          <>
            {kept('Mods add instruments, effects, and more to Open-XY. That is why the list shows ')}
            <Strong>mods</Strong>
            {kept(' only when you choose Open-XY.')}
          </>
        ) : (
          'The words at the bottom of the screen show what the four buttons below it do.'
        ),
        picture: home ? <OpXyPicture what={there ? 'push' : 'turn'} /> : <OpXyPicture what="button" />,
        rows: todo(
          [home, <Press key="back" to="back" />],
          [
            there,
            <>
              Move to <Strong>mods</Strong>.
            </>,
          ],
          [false, 'Push the knob.'],
        ),
      };
    }
    case S.turnMod: {
      const there = now.line === MOD;
      return {
        title: 'Turn on a mod',
        why: 'On this page, the second knob moves through the mods.',
        picture: <OpXyPicture what={there ? 'push' : 'turn'} n={2} />,
        rows: (
          <>
            {todo(
              [
                there,
                <>
                  Move to <Strong>{MOD}</Strong> with the second knob.
                </>,
              ],
              [false, 'Push the second knob to turn on the mod.'],
            )}
            <Note>On the sound packs page, you do the same with the first knob.</Note>
          </>
        ),
      };
    }
    case S.openReview:
      return {
        title: 'Check your changes',
        why: home
          ? 'The number next to “review” shows that you made two changes. You can check them before you boot.'
          : kept(
              'You chose Open-XY and turned on a mod. XY Forever did not apply these changes yet. It keeps a list of your changes, and applies them when you boot your OP-XY.',
            ),
        picture: <OpXyPicture what="button" />,
        rows: todo([home, <Press key="back" to="back" />], [false, <Press key="review" to="review" />]),
      };
    case S.boot: {
      const left = now.changes.length;
      return {
        title: left ? 'Boot to apply the changes' : 'Boot your OP-XY',
        why: kept(
          left > 1
            ? 'These are the changes you made. When you boot, XY Forever applies all of them, then starts Open-XY. If you delete something, that also waits until you boot.'
            : left
              ? 'This is the change that is left. When you boot, XY Forever applies it, then starts Open-XY.'
              : // Open-XY undone: its mod left the list with it
                `${now.tapeLoop ? `${MOD} works only with Open-XY, so it is not in the list now.` : 'No changes are left.'} When you boot, ${STOCK} starts.`,
        ),
        picture: <OpXyPicture what="button" n={4} />,
        rows: (
          <>
            {todo([
              false,
              <>
                <Press to="boot" /> This is only practice.
              </>,
            ])}
            {left > 0 && (
              <Note>
                To undo a change, select it. Then press the <DeviceButton name="m2" /> button.
              </Note>
            )}
          </>
        ),
      };
    }
    default:
      return {
        title: 'Open XY Forever again',
        why: (
          <>
            Usually, your <OpXy /> starts your firmware and you do not see XY Forever.{' '}
            {waits ? (
              <>
                To open XY Forever, hold <Play /> while you switch on your <OpXy />.
              </>
            ) : (
              'This is how to open it.'
            )}
          </>
        ),
        picture: !waits && <OpXyPicture what="power" />,
        rows: waits ? (
          <Trouble>
            {kept('You will try this when OP-XY 1.2.6 is added. Do not switch off your OP-XY before that.')}
          </Trouble>
        ) : (
          todo(
            [v.linked === false, kept('Switch off your OP-XY.')],
            [
              false,
              <>
                Hold <Play /> while you switch on your <OpXy />. Release PLAY when you see the XY Forever boot menu.
              </>,
            ],
          )
        ),
      };
  }
}

/** What ended the step before this one. */
const ENDED: Partial<Record<TutorialStep, string>> = {
  [S.openFirmware]: 'You looked around.',
  [S.choose]: 'You opened firmware.',
  [S.openMods]: 'You chose Open-XY.',
  [S.turnMod]: 'You opened mods.',
  [S.openReview]: `You turned on ${MOD}.`,
  [S.boot]: 'You opened the review page.',
  [S.power]: 'That was only practice. Nothing changed on your OP-XY.',
};
const didText = ({ did }: LessonView, step: TutorialStep): string =>
  did === 'step'
    ? (ENDED[step] ?? '')
    : did === 'undid all'
      ? 'You undid all your changes.'
      : did
        ? `You undid the change to ${did}.`
        : '';

/** That control by name: the step has no use for it. */
function Named({ kind, number }: TutorialControl) {
  if (kind === 'turn') return `That was the ${ORDER[number - 1]} knob.`;
  if (kind === 'push') return `You pushed the ${ORDER[number - 1]} knob.`;
  if (kind === 'button')
    return (
      <>
        That was the <DeviceButton name={`m${number}` as DeviceButtonName} /> button.
      </>
    );
  return (
    <>
      That was <DeviceButton name={kind} named />.
    </>
  );
}
function wrongText(step: TutorialStep, control: TutorialControl, { page, line }: Shown): ReactNode {
  const knob = page === 'mods' ? 2 : 1,
    { kind, number } = control;
  const pushed = kind === 'push' && number === knob,
    button = kind === 'button' ? number : 0;
  const named = (then: ReactNode) => (
    <>
      <Named {...control} /> {then}
    </>
  );
  if (button === 4 && step !== S.boot) return named('You will use it later.');
  const first = (place: string) => `Move to ${place} first.`;
  if (pushed && step === S.lookAround) return 'You will push the knob later. Now, turn it.';
  if (pushed && step === S.openFirmware) return `You are on ${line}. ${first('firmware')}`;
  if (step === S.choose && (pushed || button === 3))
    return (
      <>
        {kept(STOCK)} is your firmware now. {first('Open-XY')}
      </>
    );
  if (step === S.openMods) {
    if (page === 'firmware') return named(<Press to="back" />);
    if (pushed) return `You are on ${line}. ${first('mods')}`;
    if (button === 1) return named('You will use it later.');
  }
  if (step === S.turnMod && (pushed || button === 3)) return `You are on ${line}. ${first(MOD)}`;
  if (step === S.openReview) return named(<Press to={page === 'mods' ? 'back' : 'review'} />);
  if (step === S.boot) return named(<Press to="boot" />);
  return named(`Use the ${ORDER[knob - 1]} knob.`);
}

/** The one message of a step: STOP's question, no OP-XY, or the wrong control. */
function trouble(v: LessonView, step: TutorialStep): ReactNode {
  if (v.linked && v.now?.state === 'stopping')
    return (
      <>
        You pressed <DeviceButton name="stop" named />. To end the tutorial, press STOP again. To continue, use a
        different control.
      </>
    );
  if (step === S.power)
    return (
      v.late && (
        <>
          XY Forever did not open. Switch off your <OpXy /> and try again.
        </>
      )
    );
  if (v.linked === false)
    return (
      <>
        Your <OpXy /> does not answer. Connect the USB cable. If your <OpXy /> is off, hold <Play /> while you switch it
        on. Then the tutorial continues here.
      </>
    );
  if (step === S.start) return null; // nothing to do there but start, here
  return v.wrong && wrongText(step, v.wrong, shownIn(v, step));
}

/** The introduction, or the step. install: in the Install page's last step; waits: OP-XY 1.2.6 is still being added;
 * inUse: another tab or app has the OP-XY. */
export function Lesson({
  v,
  lesson,
  install = false,
  waits = false,
  inUse = false,
}: {
  v: LessonView;
  lesson: Pick<LessonFlow, 'start' | 'next' | 'skip' | 'later'>;
  install?: boolean;
  waits?: boolean;
  inUse?: boolean;
}) {
  const { step } = v;
  const title = useRef<HTMLHeadingElement>(null);
  /** The button just used goes: the next title takes the focus. */
  const clicked = useRef(false);
  const last = useRef(step);
  useEffect(() => {
    if (last.current === step) return;
    last.current = step;
    title.current?.scrollIntoView({ block: 'nearest' });
    if (clicked.current) title.current?.focus({ preventScroll: true });
    clicked.current = false;
  }, [step]);
  const click = (action: () => void) => () => {
    clicked.current = true;
    action();
  };
  if (step === OVER) return null;
  const wrong = inUse && !v.linked ? null : trouble(v, step);
  const message = (
    <div role="status" className={wrong ? '' : 'sr-only'}>
      {wrong && <Trouble>{wrong}</Trouble>}
    </div>
  );
  const taken = inUse && !v.linked && <InUse />;
  if (step === S.start)
    return (
      <div data-testid="lesson" data-lesson={step} className="flex flex-col gap-4">
        <Soft>
          XY Forever keeps more than one firmware on your <OpXy />. You choose which one starts.
        </Soft>
        <Soft>
          You add firmware, sound packs and mods on your computer. On your <OpXy />, you choose what to use.
        </Soft>
        <Soft>
          Now you will practice. The instructions are on this page. Your <OpXy /> shows example firmware, sound packs
          and mods.
        </Soft>
        <Soft>
          <Strong>This is only practice. Nothing you do here changes your OP-XY.</Strong>
        </Soft>
        {message}
        {taken}
        <div className="flex flex-wrap items-center gap-x-5 gap-y-1.5">
          {v.linked && (
            <Button variant="default" onClick={click(lesson.start)}>
              Start
            </Button>
          )}
          {install && <Skip onClick={lesson.skip}>Skip the tutorial</Skip>}
        </div>
      </div>
    );
  const text = stepText(v, step, waits),
    did = didText(v, step);
  const Title = install ? 'h3' : 'h2';
  return (
    <div data-testid="lesson" data-lesson={step} className="flex flex-col gap-4">
      <p
        role="status"
        data-testid="did"
        className="m-0 flex min-h-6 items-center gap-2.5 text-[15px] text-muted-foreground"
      >
        {did && (
          <>
            <Check aria-hidden size={15} className="shrink-0" />
            <span>{kept(did)}</span>
          </>
        )}
      </p>
      <div className="flex items-baseline justify-between gap-4">
        <Title
          ref={title}
          tabIndex={-1}
          className="m-0 scroll-mt-12 text-[26px] leading-tight font-medium text-balance outline-none"
        >
          {kept(text.title)}
        </Title>
        <span className="text-sm whitespace-nowrap text-muted-foreground">
          {step} of {COUNT}
        </span>
      </div>
      <Soft>{text.why}</Soft>
      {text.picture}
      {text.rows}
      {message}
      {taken}
      <div className="flex flex-wrap items-center gap-x-5 gap-y-1.5">
        {step === S.lookAround && v.linked && sawAll(shownIn(v, step)) && (
          <Button variant="default" onClick={click(lesson.next)}>
            Next
          </Button>
        )}
        {step === S.power ? (
          <Skip onClick={lesson.later}>Do this later</Skip>
        ) : (
          <Skip onClick={lesson.skip}>{install ? 'Skip the tutorial' : 'End the tutorial'}</Skip>
        )}
      </div>
    </div>
  );
}

/** After the tutorial: where to add what it showed with examples. practiced: the person did it. onLeave: one of this
 * site's pages was chosen. */
export function AddYourOwn({ practiced, onLeave }: { practiced: boolean; onLeave?: () => void }) {
  const row = 'flex flex-wrap justify-between gap-x-4 border-t py-2.5';
  const link = 'text-primary underline underline-offset-4';
  const here = <span className="text-muted-foreground">on this website</span>;
  return (
    <>
      <p className="m-0">
        {practiced ? 'You practiced with examples. To add the real ones:' : kept('To add more to your OP-XY:')}
      </p>
      <ul data-testid="add-your-own" className="m-0 w-full list-none border-b p-0">
        <li className={row}>
          <Link to="/manage/firmware/" onClick={onLeave} className={link}>
            Firmware
          </Link>
          {here}
        </li>
        <li className={row}>
          <Link to="/manage/sound-packs/" onClick={onLeave} className={link}>
            Sound packs
          </Link>
          {here}
        </li>
        <li className={row}>
          <ExternalLink href="https://open-xy.com/" newTab className="flex-1 flex-wrap text-muted-foreground">
            <span className={cn(link, 'mr-auto')}>Open-XY and mods</span>
            <span>open-xy.com</span>
          </ExternalLink>
        </li>
      </ul>
    </>
  );
}
