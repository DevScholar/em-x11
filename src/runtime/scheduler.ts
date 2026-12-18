/**
 * Frame scheduler for the compositor.
 *
 * `requestAnimationFrame` is a document API. Chrome 157 also exposes it
 * in dedicated workers, but that is recent and not guaranteed across
 * browsers, so a Worker host cannot rely on it. The compositor used to
 * call rAF directly, so a Worker without it threw on the first repaint.
 *
 * The choice is made per call rather than at import time, so a host that
 * installs a rAF polyfill after loading em-x11 is still honoured. The
 * handle records which mechanism scheduled it; cancelling never guesses,
 * because a stray clearTimeout on a rAF id could cancel an unrelated
 * Tcl timer.
 */

/** Fallback frame pace, in milliseconds. */
export const FRAME_INTERVAL_MS = 16;

export type FrameHandle =
  | { source: 'animation'; id: number }
  | { source: 'timer'; id: ReturnType<typeof setTimeout> };

function hasAnimationFrame(): boolean {
  return (
    typeof requestAnimationFrame === 'function' &&
    typeof cancelAnimationFrame === 'function'
  );
}

export function requestFrame(callback: () => void): FrameHandle {
  if (hasAnimationFrame()) {
    return { source: 'animation', id: requestAnimationFrame(callback) };
  }
  return { source: 'timer', id: setTimeout(callback, FRAME_INTERVAL_MS) };
}

export function cancelFrame(handle: FrameHandle): void {
  if (handle.source === 'animation') {
    cancelAnimationFrame(handle.id);
    return;
  }
  clearTimeout(handle.id);
}
