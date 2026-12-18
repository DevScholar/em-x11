/**
 * GC drawing dispatch + pixmap lifecycle. Each X drawing call from the
 * C side lands here; we route to either the renderer (when the target
 * id is a window) or to a pixmap's OffscreenCanvas ctx (when the id
 * is a Pixmap). Mirrors xserver/dix/gc.c + dix/dispatch.c request
 * handlers (PolyFillRectangle, PolyLine, PolyArc, PolyFillArc, FillPoly,
 * PolyPoint, PolyText / ImageText, ClearArea, CopyArea, CopyPlane,
 * PutImage) plus xserver/dix/pixmap.c (CreatePixmap, FreePixmap) and
 * the Shape extension's ShapeMask combine.
 *
 * Pixmap drawing duplicates the renderer's logic because pixmaps don't
 * live in the renderer (they're not in the window tree, they have no
 * clip stack, no tile background). The duplication is deliberate: a
 * pixmap is a flat OffscreenCanvas, and the helpers below paint
 * directly into its ctx without absOrigin / applyWindowClip.
 */

import type { Host } from './index.js';
import type { Point, ShapeRect } from '../types/emscripten.js';
import { pixelToCssColor } from '../runtime/canvas.js';
import { arcPath } from './render/index.js';

const MAX_PIXMAP_EDGE = 4096;

/** X11 GC function value for src XOR dst. Only the line family
 *  implements it; every other primitive still short-circuits on the C
 *  side. */
const GC_FUNCTION_XOR = 0x6;
/** X11 IncludeInferiors subwindow mode. */
const SUBWINDOW_MODE_INCLUDE_INFERIORS = 1;

interface Pixmap {
  canvas: OffscreenCanvas;
  ctx: OffscreenCanvasRenderingContext2D;
  width: number;
  height: number;
  depth: number;
}

export class GcManager {
  private readonly pixmaps = new Map<number, Pixmap>();

  constructor(private readonly host: Host) {}

  /** Lookup used by Renderer.pixmapLookup so window backgrounds can
   *  tile a Pixmap. Returns the OffscreenCanvas only, not the ctx. */
  pixmapCanvas(id: number): OffscreenCanvas | null {
    return this.pixmaps.get(id)?.canvas ?? null;
  }

  /* -- C-side bridge entry points --------------------------------------- */

  onInit(_screenWidth: number, _screenHeight: number): void {
    /* C tells us its compile-time default screen size, but the browser
     * canvas is the authority. We discard the hint; the C side reads the
     * real dimensions back through XDisplayWidth/Height when it needs
     * them, which routes via em_x11_js_get_window_attrs(root). */
  }

  onClearArea(id: number, x: number, y: number, w: number, h: number): void {
    this.host.renderer.clearArea(id, x, y, w, h);
  }

  onFillRect(id: number, x: number, y: number, w: number, h: number, color: number): void {
    const pm = this.pixmaps.get(id);
    if (pm) {
      this.paintPixmapFillRect(pm, x, y, w, h, color);
      return;
    }
    this.host.renderer.fillRect(id, x, y, w, h, color);
  }

  /** FillStippled / FillOpaqueStippled: the stipple pixmap (always depth-1)
   *  is a monochrome mask. bit=1 paints fg; bit=0 is transparent (stippled)
   *  or paints bg (opaque-stippled). Built via a staging canvas:
   *  1. Fill stage with fg
   *  2. destination-in mask with the tiled stipple pattern to clip fg to
   *     the 1-bit shape
   *  3. For opaque, pre-fill with bg so 0-bit areas show bg instead of
   *     remaining transparent
   *  The result is then blitted to the destination drawable. */
  onFillStippledRect(
    dstId: number,
    x: number,
    y: number,
    w: number,
    h: number,
    fg: number,
    bg: number,
    stippleId: number,
    tsX: number,
    tsY: number,
    opaque: boolean,
  ): void {
    const stipplePm = this.pixmaps.get(stippleId);
    if (!stipplePm) return;

    const stage = new OffscreenCanvas(w, h);
    const sctx = stage.getContext('2d');
    if (!sctx) return;

    if (opaque) {
      sctx.fillStyle = pixelToCssColor(bg);
      sctx.fillRect(0, 0, w, h);
    }

    const mask = new OffscreenCanvas(w, h);
    const mctx = mask.getContext('2d');
    if (!mctx) return;
    mctx.fillStyle = pixelToCssColor(fg);
    mctx.fillRect(0, 0, w, h);

    const pattern = mctx.createPattern(stipplePm.canvas, 'repeat');
    if (!pattern) return;
    const matrix = new DOMMatrix();
    matrix.translateSelf(tsX - x, tsY - y);
    pattern.setTransform(matrix);

    mctx.globalCompositeOperation = 'destination-in';
    mctx.fillStyle = pattern;
    mctx.fillRect(0, 0, w, h);

    sctx.drawImage(mask, 0, 0);

    const dstPm = this.pixmaps.get(dstId);
    if (dstPm) {
      dstPm.ctx.drawImage(stage, 0, 0, w, h, x, y, w, h);
      return;
    }
    this.host.renderer.blitImageToWindow(dstId, x, y, stage, 0, 0, w, h);
  }

  onDrawLine(
    id: number,
    x1: number,
    y1: number,
    x2: number,
    y2: number,
    color: number,
    lineWidth: number,
    gcFunction: number,
    subwindowMode: number,
  ): void {
    const pm = this.pixmaps.get(id);
    if (pm) {
      if (gcFunction !== GC_FUNCTION_XOR) {
        this.paintPixmapLine(pm, x1, y1, x2, y2, color, lineWidth);
      }
      return;
    }
    if (gcFunction === GC_FUNCTION_XOR) {
      this.host.renderer.xorLine(
        id,
        x1,
        y1,
        x2,
        y2,
        color,
        lineWidth,
        subwindowMode === SUBWINDOW_MODE_INCLUDE_INFERIORS,
      );
      return;
    }
    this.host.renderer.drawLine(id, x1, y1, x2, y2, color, lineWidth);
  }

  onDrawXorRect(
    id: number,
    x1: number,
    y1: number,
    x2: number,
    y2: number,
    color: number,
    lineWidth: number,
    subwindowMode: number,
  ): void {
    /* XOR into a pixmap was already a no-op before the host overlay
     * existed, so keep that behaviour instead of painting a solid
     * rectangle. */
    if (this.pixmaps.has(id)) return;
    this.host.renderer.xorRect(
      id,
      x1,
      y1,
      x2,
      y2,
      color,
      lineWidth,
      subwindowMode === SUBWINDOW_MODE_INCLUDE_INFERIORS,
    );
  }

  onDrawArc(
    id: number,
    x: number,
    y: number,
    w: number,
    h: number,
    angle1: number,
    angle2: number,
    color: number,
    lineWidth: number,
  ): void {
    const pm = this.pixmaps.get(id);
    if (pm) {
      this.paintPixmapArc(pm, x, y, w, h, angle1, angle2, color, lineWidth);
      return;
    }
    this.host.renderer.drawArc(id, x, y, w, h, angle1, angle2, color, lineWidth);
  }

  onFillArc(
    id: number,
    x: number,
    y: number,
    w: number,
    h: number,
    angle1: number,
    angle2: number,
    color: number,
  ): void {
    const pm = this.pixmaps.get(id);
    if (pm) {
      this.paintPixmapArc(pm, x, y, w, h, angle1, angle2, color, null);
      return;
    }
    this.host.renderer.fillArc(id, x, y, w, h, angle1, angle2, color);
  }

  onFillPolygon(id: number, points: Point[], shape: number, mode: number, color: number): void {
    const pm = this.pixmaps.get(id);
    if (pm) {
      this.paintPixmapPolygon(pm, points, color);
      return;
    }
    this.host.renderer.fillPolygon(id, points, shape, mode, color);
  }

  onDrawPoints(id: number, points: Point[], mode: number, color: number): void {
    const pm = this.pixmaps.get(id);
    if (pm) {
      this.paintPixmapPoints(pm, points, color);
      return;
    }
    this.host.renderer.drawPoints(id, points, mode, color);
  }

  onDrawString(
    id: number,
    x: number,
    y: number,
    font: string,
    text: string,
    fgColor: number,
    bgColor: number,
    imageMode: number,
  ): void {
    const pm = this.pixmaps.get(id);
    if (pm) {
      this.paintPixmapString(pm, x, y, font, text, fgColor, bgColor, imageMode !== 0);
      return;
    }
    this.host.renderer.drawString(id, x, y, font, text, fgColor, bgColor, imageMode !== 0);
  }

  onFlush(): void {
    /* No-op: the renderer paints synchronously at the moment of each
     * C-side request, so there's nothing to flush. Kept as a hook for
     * future scenarios where we batch and need an explicit boundary. */
  }

  onWindowShape(id: number, rects: ShapeRect[]): void {
    /* Shape change rebuilds clipLists for the shaped window AND every
     * lower-z sibling whose visibility through the shape just changed
     * (the see-through-xeyes case). Region-driven Expose so each
     * affected window gets one Expose per rect. */
    const exposed = this.host.renderer.setWindowShape(id, rects);
    this.host.events.pushExposesForRegions(exposed, null);
    this.dispatchShapeNotify(id, rects);
  }

  /* -- Pixmap lifecycle --------------------------------------------------- */

  onPixmapCreate(id: number, width: number, height: number, depth: number): void {
    if (width <= 0 || height <= 0) return;
    if (width > MAX_PIXMAP_EDGE || height > MAX_PIXMAP_EDGE) {
      console.warn(
        `em-x11: refusing pixmap ${id} at ${width}x${height} (cap ${MAX_PIXMAP_EDGE})`,
      );
      return;
    }
    const oc = new OffscreenCanvas(width, height);
    const ctx = oc.getContext('2d');
    if (!ctx) return;
    this.pixmaps.set(id, { canvas: oc, ctx, width, height, depth });
  }

  onPixmapDestroy(id: number): void {
    this.pixmaps.delete(id);
  }

  /* -- SHAPE: decode pixmap bits into a bounding region ------------------ */

  onShapeCombineMask(
    destId: number,
    srcId: number,
    xOff: number,
    yOff: number,
    _op: number,
  ): void {
    const pm = this.pixmaps.get(srcId);
    if (!pm) return;

    const image = pm.ctx.getImageData(0, 0, pm.width, pm.height);
    const data = image.data;
    const rects: ShapeRect[] = [];

    /* Row-wise RLE: each horizontal run becomes one 1-pixel-tall rect.
     * setWindowShape coalesces adjacent column-runs before caching the
     * shape mask, and the compositor uses that mask (not the raw rects)
     * for clipping — so the O(height) rects here are harmless. */
    for (let y = 0; y < pm.height; y++) {
      let runStart = -1;
      for (let x = 0; x < pm.width; x++) {
        const alpha = data[(y * pm.width + x) * 4 + 3];
        if (alpha !== undefined && alpha > 0) {
          if (runStart < 0) runStart = x;
        } else if (runStart >= 0) {
          rects.push({ x: runStart + xOff, y: y + yOff, w: x - runStart, h: 1 });
          runStart = -1;
        }
      }
      if (runStart >= 0) {
        rects.push({
          x: runStart + xOff,
          y: y + yOff,
          w: pm.width - runStart,
          h: 1,
        });
      }
    }

    const exposed = this.host.renderer.setWindowShape(destId, rects);
    this.host.events.pushExposesForRegions(exposed, null);
    this.dispatchShapeNotify(destId, rects);
  }

  /** Push ShapeNotify events to cross-connection subscribers. The window's
   *  own connection handles ShapeNotify via the C-side path (push_shape_to_js
   *  in shape.c checks shape_event_mask). Cross-connection subscribers (twm
   *  watching xeyes) would miss the change without this dispatch because
   *  XShapeSelectInput's mask is in a different wasm's Display. */
  private dispatchShapeNotify(destId: number, rects: ShapeRect[]): void {
    const ownerConn = this.host.connection.connOf(destId);
    if (ownerConn === undefined || ownerConn === 0) return;
    const subscribers = this.host.events.shapeNotifySubscribersOf(destId, ownerConn);
    if (subscribers.length === 0) return;
    const attrs = this.host.renderer.attrsOf(destId);
    if (!attrs) return;
    const shaped = rects.length > 0;
    for (const connId of subscribers) {
      const conn = this.host.connection.get(connId);
      if (conn?.module) {
        conn.module.ccall(
          'em_x11_push_shape_notify',
          null,
          ['number', 'number', 'number', 'number', 'number', 'number', 'number'],
          [destId, 0 /* ShapeBounding */, 0, 0, attrs.width, attrs.height, shaped ? 1 : 0],
        );
      }
    }
  }

  /* -- Drawable-to-drawable copy ---------------------------------------- */

  /** XCopyArea: blit a rectangle from src drawable to dst drawable. Either
   *  endpoint may be a Window or a Pixmap; any combination is legal per
   *  xorg/xserver's ProcCopyArea. W→W can't use same-canvas drawImage
   *  safely (spec says overlap is impl-defined), so we stage through an
   *  OffscreenCanvas. Also the reason clipped-to-visible-root bytes
   *  satisfy Tk's double-buffering path: the source window's pixels on
   *  the root canvas ARE the current contents. */
  onCopyArea(
    srcId: number,
    dstId: number,
    srcX: number,
    srcY: number,
    w: number,
    h: number,
    dstX: number,
    dstY: number,
  ): void {
    if (w <= 0 || h <= 0) return;
    const srcPm = this.pixmaps.get(srcId);
    const dstPm = this.pixmaps.get(dstId);
    if (dstPm) {
      if (srcPm) {
        dstPm.ctx.drawImage(srcPm.canvas, srcX, srcY, w, h, dstX, dstY, w, h);
      } else {
        this.host.renderer.blitWindowTo(srcId, srcX, srcY, w, h, dstPm.ctx, dstX, dstY);
      }
      return;
    }
    if (srcPm) {
      this.host.renderer.blitImageToWindow(
        dstId,
        dstX,
        dstY,
        srcPm.canvas,
        srcX,
        srcY,
        w,
        h,
      );
      return;
    }
    /* W→W: capture through an intermediate so drawImage doesn't overlap
     * the root canvas with itself. */
    const stage = new OffscreenCanvas(w, h);
    const sctx = stage.getContext('2d');
    if (!sctx) return;
    this.host.renderer.blitWindowTo(srcId, srcX, srcY, w, h, sctx, 0, 0);
    this.host.renderer.blitImageToWindow(dstId, dstX, dstY, stage, 0, 0, w, h);
  }

  /** XCopyPlane: simplified to the case Tk/Xaw actually use -- a depth-1
   *  source pixmap whose set bits paint with `fg` and unset bits (when
   *  `applyBg` is true) paint with `bg`. `plane` is accepted for signature
   *  fidelity but ignored (the source canvas's alpha IS the only plane).
   *  W→anything CopyPlane is not exercised by our callers. */
  onCopyPlane(
    srcId: number,
    dstId: number,
    srcX: number,
    srcY: number,
    w: number,
    h: number,
    dstX: number,
    dstY: number,
    _plane: number,
    fg: number,
    bg: number,
    applyBg: boolean,
  ): void {
    if (w <= 0 || h <= 0) return;
    const srcPm = this.pixmaps.get(srcId);
    if (!srcPm) return;
    /* Build a coloured stencil: fg where src alpha>0, bg where alpha==0
     * (if applyBg), transparent otherwise. Then blit to dst. */
    const stage = new OffscreenCanvas(w, h);
    const sctx = stage.getContext('2d');
    if (!sctx) return;
    if (applyBg) {
      sctx.fillStyle = pixelToCssColor(bg);
      sctx.fillRect(0, 0, w, h);
    }
    /* Paint the src canvas clipped to (srcX, srcY, w, h) into a mask,
     * then use source-in to colour the mask with fg. */
    const maskCtx = new OffscreenCanvas(w, h).getContext('2d');
    if (!maskCtx) return;
    maskCtx.drawImage(srcPm.canvas, srcX, srcY, w, h, 0, 0, w, h);
    maskCtx.globalCompositeOperation = 'source-in';
    maskCtx.fillStyle = pixelToCssColor(fg);
    maskCtx.fillRect(0, 0, w, h);
    sctx.drawImage(maskCtx.canvas, 0, 0);

    const dstPm = this.pixmaps.get(dstId);
    if (dstPm) {
      dstPm.ctx.drawImage(stage, 0, 0, w, h, dstX, dstY, w, h);
      return;
    }
    this.host.renderer.blitImageToWindow(dstId, dstX, dstY, stage, 0, 0, w, h);
  }

  /** XPutImage: blit a raw pixel buffer (ZPixmap, RGBA-ish) or 1-bit
   *  bitmap (XYBitmap) into a Drawable. ZPixmap arrives as 32bpp BGRA in
   *  memory order on little-endian wasm (format0 is LSBFirst, per
   *  display_init.c). We reorder into RGBA for ImageData. XYBitmap treats each
   *  set bit as gc->foreground, unset as gc->background. */
  onPutImage(
    dstId: number,
    dstX: number,
    dstY: number,
    w: number,
    h: number,
    format: number,
    depth: number,
    bytesPerLine: number,
    data: Uint8Array,
    fg: number,
    bg: number,
  ): void {
    if (w <= 0 || h <= 0) return;
    const stage = new OffscreenCanvas(w, h);
    const sctx = stage.getContext('2d');
    if (!sctx) return;
    const img = sctx.createImageData(w, h);
    const out = img.data;
    /* format: 0=XYBitmap (depth must be 1), 2=ZPixmap. */
    if (format === 0 || depth === 1) {
      /* Depth-1 pixmaps in this codebase store bit-as-alpha (XCopyPlane
       * and SHAPE both read alpha to recover the bit -- see onCopyPlane
       * and onShapeCombineMask). When the destination is a depth-1
       * pixmap, ignore fg/bg and write 1->opaque, 0->transparent so
       * downstream readers see the right plane. fg/bg colour expansion
       * is for the colour-destination case (XYBitmap put directly to a
       * window or depth-N pixmap, e.g. Xaw Label glyphs). */
      const dstIsBitmap =
        format === 0 && (this.pixmaps.get(dstId)?.depth ?? 0) === 1;
      const fgR = (fg >> 16) & 0xff;
      const fgG = (fg >> 8) & 0xff;
      const fgB = fg & 0xff;
      const bgR = (bg >> 16) & 0xff;
      const bgG = (bg >> 8) & 0xff;
      const bgB = bg & 0xff;
      for (let y = 0; y < h; y++) {
        for (let x = 0; x < w; x++) {
          const byte = data[y * bytesPerLine + (x >> 3)] ?? 0;
          /* bitmap_bit_order LSBFirst (display_init.c). */
          const bit = (byte >> (x & 7)) & 1;
          const o = (y * w + x) * 4;
          if (dstIsBitmap) {
            out[o] = 0;
            out[o + 1] = 0;
            out[o + 2] = 0;
            out[o + 3] = bit ? 0xff : 0;
          } else if (bit) {
            out[o] = fgR;
            out[o + 1] = fgG;
            out[o + 2] = fgB;
            out[o + 3] = 0xff;
          } else {
            out[o] = bgR;
            out[o + 1] = bgG;
            out[o + 2] = bgB;
            out[o + 3] = 0xff;
          }
        }
      }
    } else {
      /* ZPixmap 32bpp. display.c advertises LSBFirst + 32-bit unit, so
       * pixel layout in bytes is B,G,R,A. Convert to canvas ImageData
       * (R,G,B,A). */
      for (let y = 0; y < h; y++) {
        const src = y * bytesPerLine;
        const dst = y * w * 4;
        for (let x = 0; x < w; x++) {
          const si = src + x * 4;
          const di = dst + x * 4;
          out[di] = data[si + 2] ?? 0;
          out[di + 1] = data[si + 1] ?? 0;
          out[di + 2] = data[si] ?? 0;
          out[di + 3] = data[si + 3] ?? 0xff;
        }
      }
    }
    sctx.putImageData(img, 0, 0);

    const dstPm = this.pixmaps.get(dstId);
    if (dstPm) {
      dstPm.ctx.drawImage(stage, 0, 0, w, h, dstX, dstY, w, h);
      return;
    }
    this.host.renderer.blitImageToWindow(dstId, dstX, dstY, stage, 0, 0, w, h);
  }

  /* -- Pixmap drawing helpers -------------------------------------------- */

  /** Depth-1 pixmaps treat foreground==0 as "bit off" (transparent) and
   *  anything else as "bit on" (opaque). Color pixmaps paint the value
   *  directly as RGB. */
  private paintPixmapFillRect(
    pm: Pixmap,
    x: number,
    y: number,
    w: number,
    h: number,
    color: number,
  ): void {
    if (pm.depth === 1 && color === 0) {
      pm.ctx.clearRect(x, y, w, h);
      return;
    }
    pm.ctx.fillStyle = pixelToCssColor(color);
    pm.ctx.fillRect(x, y, w, h);
  }

  private paintPixmapArc(
    pm: Pixmap,
    x: number,
    y: number,
    w: number,
    h: number,
    angle1: number,
    angle2: number,
    color: number,
    lineWidth: number | null,
  ): void {
    pm.ctx.save();
    if (pm.depth === 1 && color === 0) {
      /* "Erase" -- paint the arc with destination-out so any previously
       * set bits inside the ellipse become unset. */
      pm.ctx.globalCompositeOperation = 'destination-out';
      pm.ctx.fillStyle = '#000';
    } else if (lineWidth === null) {
      pm.ctx.fillStyle = pixelToCssColor(color);
    } else {
      pm.ctx.strokeStyle = pixelToCssColor(color);
      pm.ctx.lineWidth = lineWidth || 1;
    }
    arcPath(pm.ctx, x, y, w, h, angle1, angle2);
    if (lineWidth === null) pm.ctx.fill();
    else pm.ctx.stroke();
    pm.ctx.restore();
  }

  private paintPixmapLine(
    pm: Pixmap,
    x1: number,
    y1: number,
    x2: number,
    y2: number,
    color: number,
    lineWidth: number,
  ): void {
    pm.ctx.save();
    const lw = lineWidth || 1;
    /* Degenerate single-point line with width > 1: real X with CapRound
     * draws a filled disk of diameter lw centered on the point (and that
     * is twm's CreateDotPixmap path -- XDrawLine(p,p) with line_width=h,
     * CapRound, expects a round dot). Falling through to the axis-aligned
     * branch below would paint a 1×lw vertical strip instead. */
    if (x1 === x2 && y1 === y2 && lw > 1) {
      if (pm.depth === 1 && color === 0) {
        pm.ctx.globalCompositeOperation = 'destination-out';
        pm.ctx.fillStyle = '#000';
      } else {
        pm.ctx.fillStyle = pixelToCssColor(color);
      }
      pm.ctx.beginPath();
      pm.ctx.arc(x1, y1, lw / 2, 0, Math.PI * 2);
      pm.ctx.fill();
      pm.ctx.restore();
      return;
    }
    /* Axis-aligned via fillRect (sharp, no AA); diagonals fall back to
     * stroke. Mirrors Renderer.drawLine -- see notes there. */
    if (x1 === x2 || y1 === y2) {
      if (pm.depth === 1 && color === 0) {
        pm.ctx.globalCompositeOperation = 'destination-out';
        pm.ctx.fillStyle = '#000';
      } else {
        pm.ctx.fillStyle = pixelToCssColor(color);
      }
      let rx: number, ry: number, rw: number, rh: number;
      if (y1 === y2) {
        rx = Math.min(x1, x2);
        rw = Math.abs(x2 - x1) + 1;
        ry = y1 - ((lw - 1) >> 1);
        rh = lw;
      } else {
        ry = Math.min(y1, y2);
        rh = Math.abs(y2 - y1) + 1;
        rx = x1 - ((lw - 1) >> 1);
        rw = lw;
      }
      pm.ctx.fillRect(rx, ry, rw, rh);
    } else {
      if (pm.depth === 1 && color === 0) {
        pm.ctx.globalCompositeOperation = 'destination-out';
        pm.ctx.strokeStyle = '#000';
      } else {
        pm.ctx.strokeStyle = pixelToCssColor(color);
      }
      pm.ctx.lineWidth = lw;
      pm.ctx.beginPath();
      pm.ctx.moveTo(x1, y1);
      pm.ctx.lineTo(x2, y2);
      pm.ctx.stroke();
    }
    pm.ctx.restore();
  }

  private paintPixmapPolygon(pm: Pixmap, points: Point[], color: number): void {
    if (points.length < 3) return;
    pm.ctx.save();
    if (pm.depth === 1 && color === 0) {
      pm.ctx.globalCompositeOperation = 'destination-out';
      pm.ctx.fillStyle = '#000';
    } else {
      pm.ctx.fillStyle = pixelToCssColor(color);
    }
    pm.ctx.beginPath();
    const first = points[0]!;
    pm.ctx.moveTo(first.x, first.y);
    for (let i = 1; i < points.length; i++) {
      const p = points[i]!;
      pm.ctx.lineTo(p.x, p.y);
    }
    pm.ctx.closePath();
    pm.ctx.fill();
    pm.ctx.restore();
  }

  private paintPixmapPoints(pm: Pixmap, points: Point[], color: number): void {
    if (points.length === 0) return;
    pm.ctx.save();
    if (pm.depth === 1 && color === 0) {
      pm.ctx.globalCompositeOperation = 'destination-out';
      pm.ctx.fillStyle = '#000';
    } else {
      pm.ctx.fillStyle = pixelToCssColor(color);
    }
    for (const p of points) pm.ctx.fillRect(p.x, p.y, 1, 1);
    pm.ctx.restore();
  }

  private paintPixmapString(
    pm: Pixmap,
    x: number,
    y: number,
    font: string,
    text: string,
    fgColor: number,
    bgColor: number,
    imageMode: boolean,
  ): void {
    if (text.length === 0) return;
    pm.ctx.save();
    pm.ctx.font = font;
    pm.ctx.textBaseline = 'alphabetic';
    pm.ctx.textAlign = 'left';
    if (imageMode) {
      const metrics = pm.ctx.measureText(text);
      const ascent =
        metrics.fontBoundingBoxAscent ?? metrics.actualBoundingBoxAscent ?? 10;
      const descent =
        metrics.fontBoundingBoxDescent ?? metrics.actualBoundingBoxDescent ?? 2;
      if (pm.depth === 1 && bgColor === 0) {
        pm.ctx.save();
        pm.ctx.globalCompositeOperation = 'destination-out';
        pm.ctx.fillStyle = '#000';
        pm.ctx.fillRect(x, y - ascent, metrics.width, ascent + descent);
        pm.ctx.restore();
      } else {
        pm.ctx.fillStyle = pixelToCssColor(bgColor);
        pm.ctx.fillRect(x, y - ascent, metrics.width, ascent + descent);
      }
    }
    if (pm.depth === 1 && fgColor === 0) {
      pm.ctx.globalCompositeOperation = 'destination-out';
      pm.ctx.fillStyle = '#000';
    } else {
      pm.ctx.fillStyle = pixelToCssColor(fgColor);
    }
    pm.ctx.fillText(text, x, y);
    pm.ctx.restore();
  }
}
