// The device's name in running text, and the words more than one page uses for it. "OP-XY" and "Open-XY" never
// break across lines.
import type { ReactNode } from 'react';

/** Words kept on one line (a product name with a hyphen). */
export const NoBreak = ({ children }: { children: ReactNode }) => <span className="whitespace-nowrap">{children}</span>;
/** A text with the device's name, its OS's (OP-XY 1.2.6) or Open-XY's in it: each stays on one line. */
export const kept = (text: string): ReactNode =>
  text.split(/(OP-XY(?: \d+(?:\.\d+)*)?|Open-XY)/).map((part, n) => (n % 2 ? <NoBreak key={n}>{part}</NoBreak> : part));
export const OpXy = () => <NoBreak>OP-XY</NoBreak>;

/** The button that opens the browser's port chooser, and the words that point to it. */
export const FIND_MY_OP_XY = 'Find my OP-XY';

/** Web Serial gives the port to one page or app at a time. */
export const IN_USE = 'Your OP-XY is in use in another tab or app';

/** Another tab or app has the OP-XY: in place of how to connect it. */
export const InUse = () => (
  <p role="status" data-testid="in-use" className="m-0 border-l-2 border-primary pl-4 text-soft">
    {IN_USE}. Close it there: this page then goes on by itself.
  </p>
);
