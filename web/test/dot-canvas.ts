// A canvas for the dot figures' tests (dot-field, dot-motif): keeps what each dot looks like, as a real canvas does.
export function dotCanvas(size: { clientWidth: number; clientHeight: number }) {
  const key = (x: number, y: number) => y * 10_000 + x;
  const colour = new Map<number, string>();
  const radius = new Map<number, number>();
  const canvas = { ...size, width: 0, height: 0, getBoundingClientRect: () => ({ left: 10, top: 10 }) };
  let at = 0;
  const ctx = {
    canvas,
    fillStyle: '',
    /** Dots drawn so far, in all. */
    drawn: 0,
    setTransform() {},
    /** The whole canvas, or one dot's cell. */
    fillRect(x: number, y: number, w: number, h: number) {
      if (w === canvas.clientWidth) colour.clear();
      else if (!colour.delete(key(x + w / 2, y + h / 2))) throw new Error('cleared a cell with no dot');
    },
    beginPath() {},
    arc(x: number, y: number, r: number) {
      at = key(x, y);
      radius.set(at, r);
    },
    fill() {
      colour.set(at, this.fillStyle);
      this.drawn++;
    },
  };
  const places = () => [...colour.keys()].sort((a, b) => a - b);
  return {
    canvas,
    ctx: ctx as unknown as CanvasRenderingContext2D & { drawn: number },
    /** Where the top row's dots are. */
    columns: () => places().flatMap((p, _, all) => (p - all[0]! < 10_000 - 100 ? [p % 10_000] : [])),
    /** Every dot's colour, row by row. */
    colours: () => places().map((p) => colour.get(p)!),
    /** Every dot, row by row: its place, colour and radius. */
    dots: () => places().map((p) => `${p} ${colour.get(p)} ${radius.get(p)}`),
  };
}
