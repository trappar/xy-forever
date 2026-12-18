// XY Forever's wordmark (#457): an orange infinity, XY in white and FOREVER in orange, drawn here so it needs no file.
import { cn } from '@/lib/utils.ts';

export const Logo = ({ className }: { className?: string }) => (
  <svg
    role="img"
    aria-label="XY Forever"
    viewBox="0 0 176 28"
    width="176"
    height="28"
    className={cn('block shrink-0', className)}
  >
    <path
      d="M26 14c-5-7-9-10.5-14-10.5S2.5 8 2.5 14 7 24.5 12 24.5 21 21 26 14s9-10.5 14-10.5 9.5 4.5 9.5 10.5-4.5 10.5-9.5 10.5S31 21 26 14z"
      fill="none"
      stroke="#ffa500"
      strokeWidth="5"
    />
    <text x="60" y="22" fill="#ffffff" fontSize="22" fontWeight="500" letterSpacing="-0.5">
      XY
    </text>
    <text x="92" y="22" fill="#ffa500" fontSize="15" fontWeight="500" letterSpacing="1.5">
      FOREVER
    </text>
  </svg>
);
