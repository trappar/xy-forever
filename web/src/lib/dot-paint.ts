// Paints a canvas's grid of dots, only those that changed since the last frame: most keep their colour for many frames.
// A dot never reaches its cell's edge, so clearing the cell touches no other dot.
const TAU = Math.PI * 2;

// The renderer lays down one point at half a step and then one per step while inside the canvas.
export const countDots = (span: number, step: number) => Math.ceil(span / step - 0.5);

export class DotPaint {
  private step = 0;
  /** Each dot's colour (0xrrggbb; -1: not drawn yet) and radius on the canvas. */
  private colour = new Int32Array(0);
  private radius = new Float64Array(0);

  constructor(private readonly ctx: CanvasRenderingContext2D) {}

  /** Set the backing size and transform, returning the grid's CSS dimensions if the canvas is visible. */
  resize(dpr: number): [number, number] | null {
    const el = this.ctx.canvas,
      w = el.clientWidth,
      h = el.clientHeight;
    if (!w || !h) return null;
    const width = Math.round(w * dpr),
      height = Math.round(h * dpr);
    if (el.width !== width) el.width = width;
    if (el.height !== height) el.height = height;
    this.ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
    return [w, h];
  }

  /** A grid of count dots, step apart. */
  layout(count: number, step: number): void {
    this.step = step;
    this.colour = new Int32Array(count);
    this.radius = new Float64Array(count);
  }

  /** The whole canvas black, every dot to be drawn again (the canvas was resized, or its content lost). */
  clear(w: number, h: number): void {
    this.ctx.fillStyle = '#000000';
    this.ctx.fillRect(0, 0, w, h);
    this.colour.fill(-1);
  }

  /** Dot i, at x, y, as it looks this frame (r, g, b: 0..255, cut to whole numbers). */
  dot(i: number, x: number, y: number, r: number, g: number, b: number, radius: number): void {
    const colour = ((r | 0) << 16) | ((g | 0) << 8) | (b | 0);
    if (this.colour[i] === colour && this.radius[i] === radius) return;
    const { ctx, step } = this;
    if (this.colour[i] !== -1) {
      ctx.fillStyle = '#000000';
      ctx.fillRect(x - step / 2, y - step / 2, step, step);
    }
    this.colour[i] = colour;
    this.radius[i] = radius;
    ctx.fillStyle = `rgb(${r | 0},${g | 0},${b | 0})`;
    ctx.beginPath();
    ctx.arc(x, y, radius, 0, TAU);
    ctx.fill();
  }
}
