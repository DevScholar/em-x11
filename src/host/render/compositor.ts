/**
 * Compositor: per-window backing → root canvas blender.
 *
 * Walks the window tree DFS, parent-before-children, siblings in
 * stackOrder ascending. For each mapped window paints (a) its
 * server-drawn border ring in parent-clip area, (b) its backing
 * surface clipped to a "composite clip" = window's bounding (∩ shape
 * if shaped) ∩ ancestor chain.
 *
 * Why NOT use `clipList`: clipList has SIBLING-OCCLUDER subtraction
 * baked in (correct for application drawing semantics — a draw inside
 * a window must not paint where higher-z siblings cover). For the
 * compositor we want strict z-order overdraw without subtracting
 * sibling areas: parent paints first, children/higher-z siblings
 * paint over it. Subtracting sibling area would leave gaps wherever
 * a child has bgType='none' (transparent backing) — twm's frames
 * are bgType='none', so the area between xeyes' eyes (frame-clip
 * passes through, shell.shape excludes it from shell) ends up with
 * canvas-clear-colour bleeding through if the frame's clipList
 * subtracted the shell's bounds.
 *
 * SHAPE: a shaped window's compositeClip uses its shape rects (in
 * absolute coords) instead of its bounding rect. Shape-outside is
 * never painted by the shaped window; ancestors painted earlier
 * remain visible. This is what makes xeyes' shape-outside reveal
 * whatever's underneath (frame bg, lower siblings, root).
 *
 * Scheduling: `markDirty()` requests a re-compose at the next frame.
 * Multiple markDirty calls coalesce. The frame comes from
 * src/runtime/scheduler.ts, which uses rAF where the platform exposes
 * it and a timer otherwise; workers outside recent Chromium have no
 * requestAnimationFrame.
 */

import type { RendererState, ManagedWindow } from './types.js';
import { absOrigin } from './window-tree.js';
import { pixelToCssColor, type RootCanvasContext } from '../../runtime/canvas.js';
import { applyXorOverlay } from './draw.js';
import {
  cancelFrame,
  requestFrame,
  type FrameHandle,
} from '../../runtime/scheduler.js';
import {
  EMPTY_REGION,
  intersect as regionIntersect,
  isEmpty as regionIsEmpty,
  type Region,
  type Rect,
} from './region.js';

/** Mutable scheduling state hung off the renderer. */
export interface CompositorState {
  frameHandle: FrameHandle | null;
  composing: boolean;
}

export function createCompositorState(): CompositorState {
  return { frameHandle: null, composing: false };
}

/** Request a fresh compose at next frame. Idempotent within a frame. */
export function markDirty(r: RendererState, cs: CompositorState): void {
  if (cs.composing) return;
  if (cs.frameHandle !== null) return;
  cs.frameHandle = requestFrame(() => {
    cs.frameHandle = null;
    composeNow(r, cs);
  });
}

/** Synchronous compose. Cancels any pending frame. */
export function composeNow(r: RendererState, cs: CompositorState): void {
  if (cs.frameHandle !== null) {
    cancelFrame(cs.frameHandle);
    cs.frameHandle = null;
  }
  cs.composing = true;
  try {
    compose(r);
  } finally {
    cs.composing = false;
  }
}

function compose(r: RendererState): void {
  const ctx = r.canvas.ctx;
  const w = r.canvas.cssWidth;
  const h = r.canvas.cssHeight;
  ctx.save();
  ctx.fillStyle = '#000';
  ctx.fillRect(0, 0, w, h);
  ctx.restore();

  const fullCanvas: Region = [{ ax: 0, ay: 0, w, h }];
  /* parent===0 mapped windows are top-level. The X "root window"
   * itself sits among them; iteration in stackOrder ascending puts
   * lower-z first, higher-z later (over). */
  const roots = sortedMappedChildren(r, 0);
  for (const root of roots) {
    walk(r, ctx, root, fullCanvas);
  }
  /* GXxor lines live above every window (twm's rubber band uses
   * IncludeInferiors precisely so it can cross child windows). Applying
   * them to the finished frame reproduces the screen-space XOR an X11
   * server would perform on the framebuffer. */
  applyXorOverlay(r);
}

function walk(
  r: RendererState,
  ctx: RootCanvasContext,
  win: ManagedWindow,
  parentClip: Region,
): void {
  if (!win.mapped) return;
  const myShape = paintShape(r, win);
  const myCompositeClip = regionIntersect(myShape, parentClip);
  if (win.borderWidth > 0) {
    paintBorderRing(r, ctx, win, parentClip);
  }
  if (!regionIsEmpty(myCompositeClip)) {
    const { ax, ay } = absOrigin(r, win);
    if (win.shapeMask) {
      paintShapedWindow(ctx, win, ax, ay, parentClip);
    } else {
      ctx.save();
      ctx.beginPath();
      for (const rc of myCompositeClip) ctx.rect(rc.ax, rc.ay, rc.w, rc.h);
      ctx.clip();
      ctx.drawImage(win.backingSurface as unknown as CanvasImageSource, ax, ay);
      ctx.restore();
    }
  }
  for (const child of sortedMappedChildren(r, win.id)) {
    walk(r, ctx, child, myCompositeClip);
  }
}

/** Reusable temp canvas for shaped-window pre-composite pass. Resized
 *  on demand; cleared before each use. */
let _tempCanvas: OffscreenCanvas | null = null;
function tempCanvas(w: number, h: number): OffscreenCanvas {
  const tw = Math.max(w, 1), th = Math.max(h, 1);
  if (!_tempCanvas || _tempCanvas.width < tw || _tempCanvas.height < th) {
    _tempCanvas = new OffscreenCanvas(tw, th);
  }
  return _tempCanvas;
}

/** Pre-composite a shaped window: draw its backing onto a temp canvas,
 *  mask with the cached shapeMask (destination-in), then blit the
 *  result through parentClip onto the root canvas. This replaces the
 *  O(N) rect clip-path approach with a single drawImage call, matching
 *  how Mutter/KWin pre-render shape into an alpha-mask texture. */
function paintShapedWindow(
  ctx: RootCanvasContext,
  win: ManagedWindow,
  ax: number,
  ay: number,
  parentClip: Region,
): void {
  const mask = win.shapeMask!;
  const w = win.width, h = win.height;
  const temp = tempCanvas(w, h);
  const tctx = temp.getContext('2d')!;
  tctx.clearRect(0, 0, w, h);
  tctx.drawImage(win.backingSurface as unknown as CanvasImageSource, 0, 0);
  tctx.globalCompositeOperation = 'destination-in';
  tctx.drawImage(mask, 0, 0);
  tctx.globalCompositeOperation = 'source-over';
  ctx.save();
  ctx.beginPath();
  for (const rc of parentClip) ctx.rect(rc.ax, rc.ay, rc.w, rc.h);
  ctx.clip();
  ctx.drawImage(temp as unknown as CanvasImageSource, ax, ay);
  ctx.restore();
}

/** Window's paint area in absolute coords: content rect, shape-clipped
 *  if the window is shaped. Used as the "what pixels can this window
 *  contribute" set, intersected with the ancestor-clip cone at compose
 *  time. */
function paintShape(r: RendererState, win: ManagedWindow): Region {
  const { ax, ay } = absOrigin(r, win);
  const contentRect: Rect = { ax, ay, w: win.width, h: win.height };
  if (!win.shape) return [contentRect];
  const shapeAbs: Region = win.shape.map((s) => ({
    ax: ax + s.x,
    ay: ay + s.y,
    w: s.w,
    h: s.h,
  }));
  return regionIntersect(shapeAbs, [contentRect]);
}

function paintBorderRing(
  r: RendererState,
  ctx: RootCanvasContext,
  win: ManagedWindow,
  parentClip: Region,
): void {
  if (regionIsEmpty(parentClip)) return;
  const { ax, ay } = absOrigin(r, win);
  const bw = win.borderWidth;
  ctx.save();
  /* Clip to parent's clip (ancestor cone). The four-strip math
   * naturally limits the paint to the ring (outside content rect). */
  ctx.beginPath();
  for (const rc of parentClip) ctx.rect(rc.ax, rc.ay, rc.w, rc.h);
  ctx.clip();
  ctx.fillStyle = pixelToCssColor(win.borderPixel);
  ctx.fillRect(ax - bw, ay - bw, win.width + 2 * bw, bw);
  ctx.fillRect(ax - bw, ay + win.height, win.width + 2 * bw, bw);
  ctx.fillRect(ax - bw, ay, bw, win.height);
  ctx.fillRect(ax + win.width, ay, bw, win.height);
  ctx.restore();
}

function sortedMappedChildren(r: RendererState, parentId: number): ManagedWindow[] {
  const out: ManagedWindow[] = [];
  for (const w of r.windows.values()) {
    if (w.parent === parentId && w.mapped) out.push(w);
  }
  out.sort((a, b) => a.stackOrder - b.stackOrder);
  return out;
}

void EMPTY_REGION;
