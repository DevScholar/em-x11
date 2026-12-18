class Yt {
  surface;
  ctx;
  cssWidth;
  cssHeight;
  /** Always 1. */
  dpr = 1;
  /** True when running against an OffscreenCanvas. */
  headless;
  constructor(t = {}) {
    if (t.surface)
      this.surface = t.surface, this.cssWidth = t.width ?? t.surface.width ?? 1024, this.cssHeight = t.height ?? t.surface.height ?? 768, t.surface.width = this.cssWidth, t.surface.height = this.cssHeight, this.headless = !0;
    else if (t.element)
      this.surface = t.element, this.cssWidth = t.width ?? (t.element.width || 1024), this.cssHeight = t.height ?? (t.element.height || 768), this.headless = !1, t.element.width = this.cssWidth, t.element.height = this.cssHeight, t.element.style.width = `${this.cssWidth}px`, t.element.style.height = `${this.cssHeight}px`, t.element.tabIndex = 0;
    else {
      const n = t.parent ?? document.body;
      this.cssWidth = t.width ?? 1024, this.cssHeight = t.height ?? 768;
      const s = document.createElement("canvas");
      s.width = this.cssWidth, s.height = this.cssHeight, s.style.width = `${this.cssWidth}px`, s.style.height = `${this.cssHeight}px`, s.style.display = "block", s.style.margin = "0 auto", s.style.touchAction = "none", s.style.boxShadow = "0 4px 24px rgba(0, 0, 0, 0.5)", s.tabIndex = 0, n.appendChild(s), this.surface = s, this.headless = !1;
    }
    const e = this.surface.getContext("2d", { alpha: !1 });
    if (!e)
      throw new Error("em-x11: 2D canvas context unavailable");
    this.ctx = e;
  }
  /** Back-compat accessor. Throws in headless/worker mode. */
  get element() {
    if (this.headless)
      throw new Error(
        "em-x11: canvas.element unavailable in OffscreenCanvas mode -- use host.devices.push* to feed input"
      );
    return this.surface;
  }
  clear(t = "#000") {
    this.ctx.fillStyle = t, this.ctx.fillRect(0, 0, this.cssWidth, this.cssHeight);
  }
}
function k(i) {
  const t = i >> 16 & 255, e = i >> 8 & 255, n = i & 255;
  return `rgb(${t},${e},${n})`;
}
const Vt = {
  traceHit: !1,
  traceHitNext: !1,
  traceMotion: !1,
  traceButton: !1,
  tracePaint: !1,
  traceCBtn: !1,
  traceCMot: !1,
  traceMove: !1,
  traceQp: !1,
  traceNext: !1,
  traceDispatch: !1
};
let tt;
function L() {
  return tt;
}
function Et() {
  return tt || (tt = { ...Vt }), tt;
}
const X = 4, st = 5, qt = 1, Qt = 16, Jt = 32, pt = 2, mt = 3, j = 1 << 20, Zt = 1 << 17, te = 1 << 19, ee = 21, ut = 1 << ee, gt = ut - 1, z = 1, wt = 2, ne = 32, R = Object.freeze([]);
function K(i) {
  return i.length === 0;
}
function Bt(i, t) {
  const e = Math.max(i.ax, t.ax), n = Math.max(i.ay, t.ay), s = Math.min(i.ax + i.w, t.ax + t.w), o = Math.min(i.ay + i.h, t.ay + t.h);
  return s <= e || o <= n ? null : { ax: e, ay: n, w: s - e, h: o - n };
}
function se(i, t) {
  const e = Bt(i, t);
  if (!e) return [i];
  const n = [];
  e.ay > i.ay && n.push({ ax: i.ax, ay: i.ay, w: i.w, h: e.ay - i.ay });
  const s = i.ay + i.h, o = e.ay + e.h;
  o < s && n.push({ ax: i.ax, ay: o, w: i.w, h: s - o }), e.ax > i.ax && n.push({ ax: i.ax, ay: e.ay, w: e.ax - i.ax, h: e.h });
  const r = i.ax + i.w, a = e.ax + e.w;
  return a < r && n.push({ ax: a, ay: e.ay, w: r - a, h: e.h }), n;
}
function A(i, t) {
  if (i.length === 0 || t.length === 0) return R;
  const e = [];
  for (const n of i)
    for (const s of t) {
      const o = Bt(n, s);
      o && e.push(o);
    }
  return e;
}
function G(i, t) {
  if (i.length === 0) return R;
  if (t.length === 0) return i.slice();
  let e = i.slice();
  for (const n of t) {
    const s = [];
    for (const o of e)
      for (const r of se(o, n)) s.push(r);
    if (e = s, e.length === 0) break;
  }
  return e;
}
function bt(i, t) {
  if (i.length === 0) return t.slice();
  if (t.length === 0) return i.slice();
  const e = G(t, i);
  return e.length === 0 ? i.slice() : [...i, ...e];
}
function oe(i) {
  if (i.length <= 1) return i.slice();
  const t = [...i].sort((n, s) => n.ay - s.ay || n.ax - s.ax), e = [];
  for (const n of t) {
    let s = !1;
    for (let o = 0; o < e.length; o++) {
      const r = e[o];
      if (r.ax === n.ax && r.w === n.w && r.ay + r.h === n.ay) {
        e[o] = { ax: r.ax, ay: r.ay, w: r.w, h: r.h + n.h }, s = !0;
        break;
      }
    }
    s || e.push(n);
  }
  return e;
}
function E(i) {
  const t = /* @__PURE__ */ new Map();
  for (const e of i.windows.values())
    t.set(e.id, { clip: e.clipList, border: e.borderClip });
  return t;
}
function B(i, t) {
  const e = /* @__PURE__ */ new Map();
  let n = !1;
  for (const s of i.windows.values()) {
    const o = t.get(s.id) ?? { clip: R, border: R }, r = G(s.clipList, o.clip);
    if (!K(r)) {
      n = !0;
      const { ax: a, ay: c } = M(i, s), l = K(o.clip), u = l ? [{ ax: a, ay: c, w: s.width, h: s.height }] : r, h = l ? [{ ax: 0, ay: 0, w: s.width, h: s.height }] : s.unpaintedRegion, d = u.map((m) => ({
        ax: m.ax - a,
        ay: m.ay - c,
        w: m.w,
        h: m.h
      })), p = A(h, d);
      if (!K(p)) {
        for (const f of p)
          ht(i, s, f.ax, f.ay, f.w, f.h);
        if (l)
          for (const f of p)
            Q(s, f.ax, f.ay, f.w, f.h);
        const m = p.map((f) => ({
          ax: f.ax + a,
          ay: f.ay + c,
          w: f.w,
          h: f.h
        }));
        e.set(s.id, m);
      }
    }
    s.borderWidth > 0 && G(s.borderClip, o.border).length > 0 && (n = !0);
  }
  return n && i.markDirty(), e;
}
function ht(i, t, e, n, s, o) {
  if (t.bgType === "none") return;
  const r = t.backingCtx;
  if (t.bgType === "parentRelative") {
    ie(i, t, r, e, n, s, o);
    return;
  }
  if (t.bgType === "pixmap" && t.backgroundPixmap !== null) {
    const a = i.pixmapLookup(t.backgroundPixmap);
    if (a) {
      const c = r.createPattern(
        a,
        "repeat"
      );
      if (c) {
        r.save(), r.fillStyle = c, r.fillRect(e, n, s, o), r.restore(), t.backingDirty = !0, Q(t, e, n, s, o), i.markDirty();
        return;
      }
    }
  }
  r.fillStyle = k(t.background), r.fillRect(e, n, s, o), t.backingDirty = !0, Q(t, e, n, s, o), i.markDirty();
}
function Q(i, t, e, n, s) {
  if (K(i.unpaintedRegion)) return;
  const o = Math.max(0, Math.floor(t)), r = Math.max(0, Math.floor(e)), a = Math.min(i.width, Math.ceil(t + n)), c = Math.min(i.height, Math.ceil(e + s));
  a <= o || c <= r || (i.unpaintedRegion = G(
    i.unpaintedRegion,
    [{ ax: o, ay: r, w: a - o, h: c - r }]
  ));
}
function ie(i, t, e, n, s, o, r) {
  let a = i.windows.get(t.parent), c = 0;
  for (; a && (a.bgType === "parentRelative" || a.bgType === "none"); ) {
    if (++c > 64) return;
    a = i.windows.get(a.parent);
  }
  if (a) {
    if (a.bgType === "pixel") {
      e.fillStyle = k(a.background), e.fillRect(n, s, o, r), t.backingDirty = !0, Q(t, n, s, o, r), i.markDirty();
      return;
    }
    if (a.bgType === "pixmap" && a.backgroundPixmap !== null) {
      const l = i.pixmapLookup(a.backgroundPixmap);
      if (!l) return;
      const u = e.createPattern(
        l,
        "repeat"
      );
      if (!u) return;
      const h = M(i, t), d = M(i, a), p = h.ax - d.ax, m = h.ay - d.ay;
      u.setTransform(new DOMMatrix().translate(-p, -m)), e.save(), e.fillStyle = u, e.fillRect(n, s, o, r), e.restore(), t.backingDirty = !0, Q(t, n, s, o, r), i.markDirty();
      return;
    }
  }
}
function Ot(i, t) {
  t.mapped && ht(i, t, 0, 0, t.width, t.height);
  for (const e of re(i, t.id)) Ot(i, e);
}
function re(i, t) {
  const e = [];
  for (const n of i.windows.values())
    n.parent === t && e.push(n);
  return e.sort((n, s) => n.stackOrder - s.stackOrder), e;
}
function ae(i, t, e, n, s, o, r, a, c, l, u) {
  const { surface: h, ctx: d } = $t(o, r);
  i.windows.set(t, {
    id: t,
    parent: e,
    x: n,
    y: s,
    width: o,
    height: r,
    stackOrder: i.stackCounter++,
    borderWidth: a,
    borderPixel: c,
    bgType: l,
    background: u,
    backgroundPixmap: null,
    mapped: !1,
    shape: null,
    shapeMask: null,
    /* Clip lists start empty: an unmapped window has nothing visible.
     * `recomputeClipsAll` populates them when the window (or an
     * ancestor) maps. */
    clipList: R,
    borderClip: R,
    backingSurface: h,
    backingCtx: d,
    backingDirty: !1,
    /* Whole content rect starts unpainted; every bg-fill or draw
     * primitive subtracts its bounds from this region. */
    unpaintedRegion: o > 0 && r > 0 ? [{ ax: 0, ay: 0, w: o, h: r }] : R,
    /* X-correct default. Xt/Xaw widgets leave it here and rely on
     * Expose-driven full repaint; XChangeWindowAttributes(CWBitGravity)
     * lifts to NorthWestGravity for clients that want pixel preservation
     * (Tk wrappers). */
    bitGravity: 0,
    /* ForgetGravity */
    cursor: null
  });
}
function $t(i, t) {
  const e = Math.max(1, Math.floor(i)), n = Math.max(1, Math.floor(t)), s = new OffscreenCanvas(e, n), o = s.getContext("2d");
  if (!o)
    throw new Error(`em-x11: backing 2D context unavailable for ${e}x${n}`);
  return { surface: s, ctx: o };
}
function O(i) {
  for (const e of i.windows.values())
    e.clipList = R, e.borderClip = R;
  const t = [];
  for (const e of i.windows.values())
    e.parent === 0 && e.mapped && t.push(e);
  t.sort((e, n) => e.stackOrder - n.stackOrder);
  for (let e = t.length - 1; e >= 0; e--) {
    const n = t[e], s = Lt(i, n);
    Dt(i, n, [s]);
  }
}
function Dt(i, t, e) {
  t.borderClip = e;
  const n = le(i, t);
  let s = A(e, n);
  const o = ue(i, t.id);
  for (const r of o) {
    const a = ce(i, r), c = A(s, a);
    Dt(i, r, c), r.mapped && (s = G(s, a));
  }
  t.mapped && (t.clipList = s);
}
function ce(i, t) {
  const e = Lt(i, t);
  if (!t.shape) return [e];
  const { ax: n, ay: s } = M(i, t), o = t.shape.map((r) => ({
    ax: n + r.x,
    ay: s + r.y,
    w: r.w,
    h: r.h
  }));
  return A(o, [e]);
}
function le(i, t) {
  const { ax: e, ay: n } = M(i, t), s = { ax: e, ay: n, w: t.width, h: t.height };
  if (!t.shape) return [s];
  const o = t.shape.map((r) => ({
    ax: e + r.x,
    ay: n + r.y,
    w: r.w,
    h: r.h
  }));
  return A(o, [s]);
}
function ue(i, t) {
  const e = [];
  for (const n of i.windows.values())
    n.parent === t && e.push(n);
  return e.sort((n, s) => s.stackOrder - n.stackOrder), e;
}
function Lt(i, t) {
  const { ax: e, ay: n } = M(i, t), s = t.borderWidth;
  return { ax: e - s, ay: n - s, w: t.width + 2 * s, h: t.height + 2 * s };
}
function he(i, t, e, n) {
  const s = i.windows.get(t);
  if (!s) return /* @__PURE__ */ new Map();
  const r = s.borderWidth !== e;
  if (s.borderWidth = e, s.borderPixel = n, !s.mapped) return /* @__PURE__ */ new Map();
  if (L()?.tracePaint && console.log("[paint] setWindowBorder", t, "widthChanged=", r), !r)
    return i.markDirty(), /* @__PURE__ */ new Map();
  const a = E(i);
  return O(i), B(i, a);
}
function de(i, t, e, n) {
  const s = i.windows.get(t);
  s && (s.bgType = e, s.background = n, e !== "pixmap" && (s.backgroundPixmap = null));
}
function fe(i, t, e) {
  const n = i.windows.get(t);
  n && (e > 0 ? (n.backgroundPixmap = e, n.bgType = "pixmap") : (n.backgroundPixmap = null, n.bgType = "pixel"), n.mapped && Ot(i, n));
}
function pe(i, t, e, n, s, o) {
  const r = i.windows.get(t);
  if (!r) return /* @__PURE__ */ new Map();
  if (r.x === e && r.y === n && r.width === s && r.height === o)
    return /* @__PURE__ */ new Map();
  L()?.tracePaint && console.log("[paint] configureWindow", t, "(", e, n, s, o, ")");
  const c = E(i), l = r.width, u = r.height;
  if (r.x = e, r.y = n, l !== s || u !== o) {
    const d = $t(s, o);
    if (r.bitGravity === 1) {
      const m = Math.min(l, s), f = Math.min(u, o);
      m > 0 && f > 0 && d.ctx.drawImage(
        r.backingSurface,
        0,
        0,
        m,
        f,
        0,
        0,
        m,
        f
      ), r.backingSurface = d.surface, r.backingCtx = d.ctx, r.backingDirty = !0, r.unpaintedRegion = A(
        r.unpaintedRegion,
        [{ ax: 0, ay: 0, w: m, h: f }]
      ), s > l && (r.unpaintedRegion = bt(
        r.unpaintedRegion,
        [{ ax: l, ay: 0, w: s - l, h: o }]
      )), o > u && (r.unpaintedRegion = bt(
        r.unpaintedRegion,
        [{ ax: 0, ay: u, w: l, h: o - u }]
      ));
    } else
      r.backingSurface = d.surface, r.backingCtx = d.ctx, r.backingDirty = !0, r.unpaintedRegion = s > 0 && o > 0 ? [{ ax: 0, ay: 0, w: s, h: o }] : R, c.set(t, { clip: R, border: R });
    if (r.width = s, r.height = o, r.shape) {
      (!r.shapeMask || r.shapeMask.width !== s || r.shapeMask.height !== o) && (r.shapeMask = new OffscreenCanvas(Math.max(1, s), Math.max(1, o)));
      const m = r.shapeMask.getContext("2d");
      m.clearRect(0, 0, r.shapeMask.width, r.shapeMask.height), m.fillStyle = "#fff";
      for (const f of r.shape) m.fillRect(f.x, f.y, f.w, f.h);
    }
  }
  return O(i), i.autoSnapshot?.scheduleCapture(i, "configure", t), B(i, c);
}
function me(i, t, e, n, s) {
  const o = i.windows.get(t);
  if (!o) return /* @__PURE__ */ new Map();
  const r = E(i);
  return o.parent = e, o.x = n, o.y = s, O(i), B(i, r);
}
function ge(i, t) {
  return i.windows.get(t)?.parent ?? 0;
}
function we(i, t) {
  const e = i.windows.get(t);
  if (!e) return /* @__PURE__ */ new Map();
  const n = E(i);
  return e.stackOrder = i.stackCounter++, O(i), i.autoSnapshot?.scheduleCapture(i, "raise", t), B(i, n);
}
function be(i, t) {
  const e = i.windows.get(t);
  if (!e) return /* @__PURE__ */ new Map();
  const n = E(i);
  return e.stackOrder = i.stackCounter--, O(i), B(i, n);
}
function xe(i, t) {
  const e = [], n = (s) => {
    for (const o of i.windows.values())
      o.parent === s && (o.mapped && e.push(o.id), n(o.id));
  };
  return n(t), e;
}
function ye(i, t) {
  const e = i.windows.get(t);
  return e ? { width: e.width, height: e.height } : null;
}
function ve(i, t) {
  const e = i.windows.get(t);
  if (!e) return null;
  const { ax: n, ay: s } = M(i, e), o = e.borderWidth;
  return { ax: n - o, ay: s - o, w: e.width + 2 * o, h: e.height + 2 * o };
}
function ke(i, t, e, n, s, o) {
  const r = [];
  for (const a of i.windows.values()) {
    if (a.id === o || !a.mapped) continue;
    const { ax: c, ay: l } = M(i, a), u = a.borderWidth, h = c - u, d = l - u, p = a.width + 2 * u, m = a.height + 2 * u;
    h < t + n && h + p > t && d < e + s && d + m > e && r.push(a.id);
  }
  return r;
}
function _e(i, t) {
  const e = i.windows.get(t);
  return e ? {
    x: e.x,
    y: e.y,
    width: e.width,
    height: e.height,
    mapped: e.mapped,
    parent: e.parent,
    borderWidth: e.borderWidth
  } : null;
}
function M(i, t) {
  let e = t.x, n = t.y, s = t.parent;
  for (let o = 0; s !== 0 && o < ne; o++) {
    const r = i.windows.get(s);
    if (!r) break;
    e += r.x, n += r.y, s = r.parent;
  }
  return { ax: e, ay: n };
}
function Se(i, t, e) {
  const n = i.windows.get(t);
  if (!n) return /* @__PURE__ */ new Map();
  const s = oe(
    e.map((r) => ({ ax: r.x, ay: r.y, w: r.w, h: r.h }))
  );
  if (n.shape = s.length > 0 ? s.map((r) => ({ x: r.ax, y: r.ay, w: r.w, h: r.h })) : null, n.shape) {
    (!n.shapeMask || n.shapeMask.width !== n.width || n.shapeMask.height !== n.height) && (n.shapeMask = new OffscreenCanvas(Math.max(1, n.width), Math.max(1, n.height)));
    const r = n.shapeMask.getContext("2d");
    r.clearRect(0, 0, n.shapeMask.width, n.shapeMask.height), r.fillStyle = "#fff";
    for (const a of n.shape) r.fillRect(a.x, a.y, a.w, a.h);
  } else
    n.shapeMask = null;
  if (i.markDirty(), !n.mapped) return /* @__PURE__ */ new Map();
  const o = E(i);
  return O(i), i.autoSnapshot?.scheduleCapture(i, "shape", t), B(i, o);
}
function Me(i, t) {
  let e = i.windows.get(t);
  for (; e; ) {
    if (!e.mapped) return !1;
    if (e.parent === 0) return !0;
    e = i.windows.get(e.parent);
  }
  return !1;
}
function Ce(i, t) {
  const e = i.windows.get(t);
  if (!e) return /* @__PURE__ */ new Map();
  L()?.tracePaint && console.log("[paint] mapWindow", t, "parent=", e.parent);
  const n = E(i);
  return e.mapped = !0, O(i), i.autoSnapshot?.scheduleCapture(i, "map", t), B(i, n);
}
function We(i, t) {
  const e = i.windows.get(t);
  if (!e) return /* @__PURE__ */ new Map();
  if (!e.mapped) return /* @__PURE__ */ new Map();
  L()?.tracePaint && console.log("[paint] unmapWindow", t, "parent=", e.parent);
  const n = E(i);
  return e.mapped = !1, O(i), B(i, n);
}
function Pe(i, t) {
  if (!i.windows.get(t)) return /* @__PURE__ */ new Map();
  const n = E(i);
  return i.windows.delete(t), O(i), B(i, n);
}
function Re(i, t, e, n, s) {
  if (K(i.unpaintedRegion)) return;
  const o = Math.max(0, Math.floor(t)), r = Math.max(0, Math.floor(e)), a = Math.min(i.width, Math.ceil(t + n)), c = Math.min(i.height, Math.ceil(e + s));
  a <= o || c <= r || (i.unpaintedRegion = G(
    i.unpaintedRegion,
    [{ ax: o, ay: r, w: a - o, h: c - r }]
  ));
}
function D(i, t, e, n, s, o, r) {
  const a = t.backingCtx;
  a.save(), r(a), a.restore(), t.backingDirty = !0, Re(t, e, n, s, o), i.markDirty();
}
function Fe(i, t, e, n, s) {
  const o = s + 1 >> 1, r = Math.min(i, e) - o, a = Math.min(t, n) - o, c = Math.abs(e - i) + 2 * o + 1, l = Math.abs(n - t) + 2 * o + 1;
  return { x: r, y: a, w: c, h: l };
}
function Ee(i, t, e, n, s, o) {
  const r = i.windows.get(t);
  !r || !r.mapped || (L()?.tracePaint && console.log("[paint] clearArea", t, "(", e, n, s, o, ") parent=", r.parent), ht(i, r, e, n, s, o), i.markDirty());
}
function Be(i, t, e, n, s, o, r) {
  const a = i.windows.get(t);
  !a || !a.mapped || D(i, a, e, n, s, o, (c) => {
    c.fillStyle = k(r), c.fillRect(e, n, s, o);
  });
}
function Oe(i, t, e, n, s, o, r, a) {
  const c = i.windows.get(t);
  if (!c || !c.mapped) return;
  const l = a || 1;
  if (e === s || n === o) {
    let u, h, d, p;
    n === o ? (u = Math.min(e, s), d = Math.abs(s - e) + 1, h = n - (l - 1 >> 1), p = l) : (h = Math.min(n, o), p = Math.abs(o - n) + 1, u = e - (l - 1 >> 1), d = l), D(i, c, u, h, d, p, (m) => {
      m.fillStyle = k(r), m.fillRect(u, h, d, p);
    });
  } else {
    const u = Fe(e, n, s, o, l);
    D(i, c, u.x, u.y, u.w, u.h, (h) => {
      h.strokeStyle = k(r), h.lineWidth = l, h.beginPath(), h.moveTo(e, n), h.lineTo(s, o), h.stroke();
    });
  }
}
function $e(i, t, e, n, s, o, r, a, c, l) {
  const u = i.windows.get(t);
  if (!u || !u.mapped) return;
  const h = l || 1, d = h + 1 >> 1;
  D(i, u, e - d, n - d, s + 2 * d, o + 2 * d, (p) => {
    p.strokeStyle = k(c), p.lineWidth = h, dt(p, e, n, s, o, r, a), p.stroke();
  });
}
function De(i, t, e, n, s, o, r, a, c) {
  const l = i.windows.get(t);
  !l || !l.mapped || D(i, l, e, n, s, o, (u) => {
    u.fillStyle = k(c), dt(u, e, n, s, o, r, a), u.fill();
  });
}
function Le(i, t, e, n, s, o) {
  const r = i.windows.get(t);
  if (!r || !r.mapped || e.length < 3) return;
  const a = e[0];
  let c = a.x, l = a.y, u = a.x, h = a.y;
  for (let d = 1; d < e.length; d++) {
    const p = e[d];
    p.x < c ? c = p.x : p.x > u && (u = p.x), p.y < l ? l = p.y : p.y > h && (h = p.y);
  }
  D(i, r, c, l, u - c + 1, h - l + 1, (d) => {
    d.fillStyle = k(o), d.beginPath(), d.moveTo(a.x, a.y);
    for (let p = 1; p < e.length; p++) {
      const m = e[p];
      d.lineTo(m.x, m.y);
    }
    d.closePath(), d.fill();
  });
}
function Ae(i, t, e, n, s) {
  const o = i.windows.get(t);
  if (!o || !o.mapped || e.length === 0) return;
  const r = e[0];
  let a = r.x, c = r.y, l = r.x, u = r.y;
  for (let h = 1; h < e.length; h++) {
    const d = e[h];
    d.x < a ? a = d.x : d.x > l && (l = d.x), d.y < c ? c = d.y : d.y > u && (u = d.y);
  }
  D(i, o, a, c, l - a + 1, u - c + 1, (h) => {
    h.fillStyle = k(s);
    for (const d of e)
      h.fillRect(d.x, d.y, 1, 1);
  });
}
function Te(i, t, e, n, s, o, r, a, c) {
  const l = i.windows.get(t);
  if (!l || !l.mapped || o.length === 0) return;
  const u = l.backingCtx;
  u.save(), u.font = s, u.textBaseline = "alphabetic", u.textAlign = "left";
  const h = u.measureText(o);
  u.restore();
  const d = h.fontBoundingBoxAscent ?? h.actualBoundingBoxAscent ?? 10, p = h.fontBoundingBoxDescent ?? h.actualBoundingBoxDescent ?? 2, m = Math.floor(e), f = Math.floor(n - d), y = Math.ceil(e + h.width), b = Math.ceil(n + p);
  D(i, l, m, f, y - m, b - f, (_) => {
    _.font = s, _.textBaseline = "alphabetic", _.textAlign = "left", c && (_.fillStyle = k(a), _.fillRect(m, f, y - m, b - f)), _.fillStyle = k(r), _.fillText(o, e, n);
  });
}
function Ie(i, t, e, n, s, o, r, a, c) {
  const l = i.windows.get(t);
  !l || !l.mapped || r.drawImage(
    l.backingSurface,
    e,
    n,
    s,
    o,
    a,
    c,
    s,
    o
  );
}
function Ue(i, t, e, n, s, o, r, a, c) {
  const l = i.windows.get(t);
  !l || !l.mapped || D(i, l, e, n, a, c, (u) => {
    u.drawImage(s, o, r, a, c, e, n, a, c);
  });
}
function dt(i, t, e, n, s, o, r) {
  const a = t + n / 2, c = e + s / 2, l = n / 2, u = s / 2, h = Math.PI / (180 * 64), d = -o * h, p = -(o + r) * h;
  i.beginPath(), i.ellipse(a, c, l, u, 0, d, p, r > 0);
}
function Ne(i, t, e) {
  const n = L(), s = !!n?.traceHitNext, o = {
    enabled: !!n?.traceHit || s,
    log: []
  }, r = He(i, t, e, o);
  if (o.enabled) {
    console.log(
      `[hit] (${t.toFixed(1)}, ${e.toFixed(1)}) -> ${r === null ? "null" : r}`
    );
    for (const a of o.log) console.log("  " + a);
  }
  return s && n && (n.traceHitNext = !1), r;
}
function At(i) {
  const t = [...i.windows.values()].sort((e, n) => e.stackOrder - n.stackOrder);
  console.log(`[dump] ${t.length} windows total`);
  for (const e of t) {
    const { ax: n, ay: s } = M(i, e);
    console.log(
      `  #${e.id} parent=${e.parent} stack=${e.stackOrder} mapped=${e.mapped} bbox=(${n},${s},${e.width}x${e.height}+${e.borderWidth}) bg=${e.bgType} shape=${e.shape ? e.shape.length + "rects" : "none"} clipList=${e.clipList.length}rects`
    );
  }
}
function He(i, t, e, n) {
  let s = null;
  const o = xt(i, 0);
  let r = o[0], a = o, c = 0;
  for (; r; )
    if (Ke(i, r, t, e, n).match) {
      s = r.id;
      const u = xt(i, r.id);
      if (u.length === 0) break;
      a = u, c = 0, r = a[0];
    } else
      c += 1, r = a[c];
  return s;
}
function Ke(i, t, e, n, s) {
  const o = [];
  if (!t.mapped)
    return s.enabled && s.log.push(`#${t.id} reject: !mapped`), { match: !1 };
  const { ax: r, ay: a } = M(i, t), c = t.borderWidth;
  if (!(e >= r - c && e < r + t.width + c && n >= a - c && n < a + t.height + c))
    return s.enabled && s.log.push(
      `#${t.id} reject: outside bbox (ax=${r}, ay=${a}, w=${t.width}, h=${t.height}, bw=${c})`
    ), { match: !1 };
  if (o.push(`bbox(${r},${a},${t.width},${t.height}+${c})`), t.shape) {
    const u = e - r, h = n - a;
    let d = !1;
    for (const p of t.shape)
      if (u >= p.x && u < p.x + p.w && h >= p.y && h < p.y + p.h) {
        d = !0;
        break;
      }
    if (!d)
      return s.enabled && s.log.push(`#${t.id} reject: outside boundingShape`), { match: !1 };
    o.push("shape");
  }
  return s.enabled && s.log.push(`#${t.id} match: ${o.join(" & ")} bg=${t.bgType} mapped`), { match: !0 };
}
function xt(i, t) {
  const e = [];
  for (const n of i.windows.values())
    n.parent === t && e.push(n);
  return e.sort((n, s) => s.stackOrder - n.stackOrder), e;
}
const Ge = 16;
function Xe() {
  return typeof requestAnimationFrame == "function" && typeof cancelAnimationFrame == "function";
}
function je(i) {
  return Xe() ? { source: "animation", id: requestAnimationFrame(i) } : { source: "timer", id: setTimeout(i, Ge) };
}
function ze(i) {
  if (i.source === "animation") {
    cancelAnimationFrame(i.id);
    return;
  }
  clearTimeout(i.id);
}
function Ye() {
  return { frameHandle: null, composing: !1 };
}
function Ve(i, t) {
  t.composing || t.frameHandle === null && (t.frameHandle = je(() => {
    t.frameHandle = null, Tt(i, t);
  }));
}
function Tt(i, t) {
  t.frameHandle !== null && (ze(t.frameHandle), t.frameHandle = null), t.composing = !0;
  try {
    qe(i);
  } finally {
    t.composing = !1;
  }
}
function qe(i) {
  const t = i.canvas.ctx, e = i.canvas.cssWidth, n = i.canvas.cssHeight;
  t.save(), t.fillStyle = "#000", t.fillRect(0, 0, e, n), t.restore();
  const s = [{ ax: 0, ay: 0, w: e, h: n }], o = Ut(i, 0);
  for (const r of o)
    It(i, t, r, s);
}
function It(i, t, e, n) {
  if (!e.mapped) return;
  const s = Ze(i, e), o = A(s, n);
  if (e.borderWidth > 0 && tn(i, t, e, n), !K(o)) {
    const { ax: r, ay: a } = M(i, e);
    if (e.shapeMask)
      Je(t, e, r, a, n);
    else {
      t.save(), t.beginPath();
      for (const c of o) t.rect(c.ax, c.ay, c.w, c.h);
      t.clip(), t.drawImage(e.backingSurface, r, a), t.restore();
    }
  }
  for (const r of Ut(i, e.id))
    It(i, t, r, o);
}
let Y = null;
function Qe(i, t) {
  const e = Math.max(i, 1), n = Math.max(t, 1);
  return (!Y || Y.width < e || Y.height < n) && (Y = new OffscreenCanvas(e, n)), Y;
}
function Je(i, t, e, n, s) {
  const o = t.shapeMask, r = t.width, a = t.height, c = Qe(r, a), l = c.getContext("2d");
  l.clearRect(0, 0, r, a), l.drawImage(t.backingSurface, 0, 0), l.globalCompositeOperation = "destination-in", l.drawImage(o, 0, 0), l.globalCompositeOperation = "source-over", i.save(), i.beginPath();
  for (const u of s) i.rect(u.ax, u.ay, u.w, u.h);
  i.clip(), i.drawImage(c, e, n), i.restore();
}
function Ze(i, t) {
  const { ax: e, ay: n } = M(i, t), s = { ax: e, ay: n, w: t.width, h: t.height };
  if (!t.shape) return [s];
  const o = t.shape.map((r) => ({
    ax: e + r.x,
    ay: n + r.y,
    w: r.w,
    h: r.h
  }));
  return A(o, [s]);
}
function tn(i, t, e, n) {
  if (K(n)) return;
  const { ax: s, ay: o } = M(i, e), r = e.borderWidth;
  t.save(), t.beginPath();
  for (const a of n) t.rect(a.ax, a.ay, a.w, a.h);
  t.clip(), t.fillStyle = k(e.borderPixel), t.fillRect(s - r, o - r, e.width + 2 * r, r), t.fillRect(s - r, o + e.height, e.width + 2 * r, r), t.fillRect(s - r, o, r, e.height), t.fillRect(s + e.width, o, r, e.height), t.restore();
}
function Ut(i, t) {
  const e = [];
  for (const n of i.windows.values())
    n.parent === t && n.mapped && e.push(n);
  return e.sort((n, s) => n.stackOrder - s.stackOrder), e;
}
async function F(i) {
  return i.convertToBlob({ type: "image/png" });
}
function q(i, t, e) {
  const n = URL.createObjectURL(i);
  return N(n, t, e), n;
}
function N(i, t, e) {
  if (typeof document < "u") {
    const n = document.createElement("img");
    n.src = i, n.style.maxWidth = "400px", n.style.border = `2px solid ${e}`, console.log(t, n);
  } else
    console.log(`[em-x11] ${t}: ${i}`);
}
async function en(i, t) {
  const e = i.windows.get(t);
  if (!e)
    return console.warn(`[em-x11] dumpWindow: window #${t} not found`), null;
  const [n, s, o] = await Promise.all([
    F(e.backingSurface),
    e.shapeMask ? F(e.shapeMask) : Promise.resolve(null),
    Promise.resolve(nt(i, e))
  ]), r = o ? await F(o) : null, a = Nt(i, e);
  console.group(`Window #${t} dump`), console.table([a]);
  const c = q(n, "backing", "#666"), l = s ? q(s, "shapeMask", "#f0f") : null, u = r ? q(r, "rootCrop", "#0f0") : "";
  return console.groupEnd(), { backingUrl: c, maskUrl: l, rootCropUrl: u, meta: a };
}
async function nn(i) {
  const t = await sn(i);
  return q(t, "root canvas", "#ff0");
}
async function sn(i) {
  const t = i.canvas.surface;
  return typeof OffscreenCanvas < "u" && t instanceof OffscreenCanvas ? t.convertToBlob({ type: "image/png" }) : new Promise((e, n) => {
    t.toBlob((s) => {
      s ? e(s) : n(new Error("canvas.toBlob returned null"));
    }, "image/png");
  });
}
function nt(i, t) {
  const { ax: e, ay: n } = M(i, t), s = i.canvas.dpr, o = new OffscreenCanvas(Math.max(1, t.width), Math.max(1, t.height)), r = o.getContext("2d");
  return r.imageSmoothingEnabled = !1, r.drawImage(
    i.canvas.surface,
    e * s | 0,
    n * s | 0,
    t.width * s | 0,
    t.height * s | 0,
    0,
    0,
    t.width,
    t.height
  ), o;
}
async function on(i, t) {
  const e = i.windows.get(t);
  if (!e)
    return console.warn(`[em-x11] dumpWindowCompare: window #${t} not found`), null;
  const n = nt(i, e);
  if (!n) return null;
  const s = 4, o = 16, r = e.width, a = e.height, c = new OffscreenCanvas(r * 2 + s, a + o), l = c.getContext("2d");
  l.imageSmoothingEnabled = !1, l.font = "12px monospace", l.fillStyle = "#ccc", l.fillText("Backing", 2, 12), l.fillText("Root Canvas", r + s + 2, 12), l.drawImage(e.backingSurface, 0, o), l.fillStyle = "#f00", l.fillRect(r, 0, s, c.height), l.drawImage(n, r + s, o);
  const u = await F(c), h = Nt(i, e);
  return console.group(`Window #${t} compare (backing | root)`), console.table([h]), console.groupEnd(), q(u, `compare #${t}`, "#f00");
}
function Nt(i, t) {
  const { ax: e, ay: n } = M(i, t);
  return {
    id: t.id,
    parent: t.parent,
    ax: e,
    ay: n,
    width: t.width,
    height: t.height,
    borderWidth: t.borderWidth,
    mapped: t.mapped,
    bgType: t.bgType,
    shape: t.shape ? `${t.shape.length} rects` : "none",
    clipList: `${t.clipList.length} rects`
  };
}
const rn = {
  enabled: !1,
  events: ["configure", "shape"],
  maxSnapshots: 20
};
class Ht {
  config = { ...rn };
  ring = [];
  /** Synchronously clone canvases and schedule async blob conversion.
   *  Safe to fire-and-forget from sync hot paths. */
  scheduleCapture(t, e, n) {
    if (!this.config.enabled || !this.config.events.includes(e)) return;
    const s = t.windows.get(n);
    if (!s) return;
    const o = yt(s.backingSurface, s.width, s.height), r = s.shapeMask ? yt(s.shapeMask, s.width, s.height) : null, a = nt(t, s);
    this._convertAndStore(e, n, o, r, a);
  }
  async _convertAndStore(t, e, n, s, o) {
    const [r, a, c] = await Promise.all([
      F(n),
      s ? F(s) : Promise.resolve(null),
      o ? F(o) : Promise.resolve(null)
    ]), l = URL.createObjectURL(r), u = a ? URL.createObjectURL(a) : null, h = c ? URL.createObjectURL(c) : "";
    for (this.ring.push({
      time: Date.now(),
      event: t,
      windowId: e,
      backingUrl: l,
      maskUrl: u,
      rootCropUrl: h
    }), console.group(`[auto] ${t} #${e} @${this.ring.length}`), N(l, "backing", "#666"), u && N(u, "shapeMask", "#f0f"), N(h, "rootCrop", "#0f0"), console.groupEnd(); this.ring.length > this.config.maxSnapshots; ) {
      const d = this.ring.shift();
      URL.revokeObjectURL(d.backingUrl), d.maskUrl && URL.revokeObjectURL(d.maskUrl), URL.revokeObjectURL(d.rootCropUrl);
    }
  }
  get snapshots() {
    return this.ring;
  }
  /** Manual one-shot snapshot. */
  async snapshotNow(t, e) {
    const n = t.windows.get(e);
    if (!n) throw new Error(`window #${e} not found`);
    const [s, o, r] = await Promise.all([
      F(n.backingSurface),
      n.shapeMask ? F(n.shapeMask) : Promise.resolve(null),
      Promise.resolve(nt(t, n))
    ]), a = r ? await F(r) : null, c = {
      time: Date.now(),
      event: "manual",
      windowId: e,
      backingUrl: URL.createObjectURL(s),
      maskUrl: o ? URL.createObjectURL(o) : null,
      rootCropUrl: a ? URL.createObjectURL(a) : ""
    };
    return this.ring.push(c), c;
  }
  /** Re-log all stored snapshots as images to the console. */
  show() {
    const t = this.ring.length;
    if (t === 0) {
      console.log("[auto-snapshot] no snapshots yet");
      return;
    }
    console.group(`[auto-snapshot] ${t} snapshots`);
    for (let e = 0; e < t; e++) {
      const n = this.ring[e];
      console.group(`#${e + 1} ${n.event} window=${n.windowId} @${n.time}`), N(n.backingUrl, "backing", "#666"), n.maskUrl && N(n.maskUrl, "shapeMask", "#f0f"), N(n.rootCropUrl, "rootCrop", "#0f0"), console.groupEnd();
    }
    console.groupEnd();
  }
  clear() {
    for (const t of this.ring)
      URL.revokeObjectURL(t.backingUrl), t.maskUrl && URL.revokeObjectURL(t.maskUrl), URL.revokeObjectURL(t.rootCropUrl);
    this.ring.length = 0;
  }
}
function yt(i, t, e) {
  const n = new OffscreenCanvas(Math.max(1, t), Math.max(1, e)), s = n.getContext("2d");
  return s.imageSmoothingEnabled = !1, s.drawImage(i, 0, 0), n;
}
class an {
  canvas;
  pixmapLookup;
  windows = /* @__PURE__ */ new Map();
  stackCounter = 0;
  /** Compositor scheduling state. Source-of-truth pixels live in each
   *  ManagedWindow.backingSurface; the compositor walks the tree on
   *  rAF and produces the root canvas. Phase B onward: every mutation
   *  that affects visible pixels calls `markDirty` (or, for callers
   *  that need pixels visible immediately, `composeNow`). */
  compState = Ye();
  /** Auto-snapshot ring buffer. Set by DebugNamespace when
   *  em.debug.autoSnapshot.enabled is toggled. Undefined (no-op) by
   *  default so the hot-path check is a single undefined guard. */
  autoSnapshot = void 0;
  constructor(t, e = () => null) {
    this.canvas = t, this.pixmapLookup = e;
  }
  /* -- structural / state ----------------------------------------------- */
  addWindow(t, e, n, s, o, r, a, c, l, u) {
    ae(this, t, e, n, s, o, r, a, c, l, u);
  }
  setWindowBorder(t, e, n) {
    return he(this, t, e, n);
  }
  setWindowBackground(t, e, n) {
    de(this, t, e, n);
  }
  setWindowBackgroundPixmap(t, e) {
    fe(this, t, e);
  }
  configureWindow(t, e, n, s, o) {
    return pe(this, t, e, n, s, o);
  }
  setWindowBitGravity(t, e) {
    const n = this.windows.get(t);
    n && (n.bitGravity = e);
  }
  reparentWindow(t, e, n, s) {
    return me(this, t, e, n, s);
  }
  mapWindow(t) {
    return Ce(this, t);
  }
  unmapWindow(t) {
    return We(this, t);
  }
  destroyWindow(t) {
    return Pe(this, t);
  }
  setWindowShape(t, e) {
    return Se(this, t, e);
  }
  raiseWindow(t) {
    return we(this, t);
  }
  lowerWindow(t) {
    return be(this, t);
  }
  /** Snapshot all clips, recompute from scratch, and return newly-exposed
   *  regions for every mapped window. Use at grab-release boundaries
   *  (resize/move end) to catch shape or clip changes that landed after
   *  the last configure/reconfigure pass — mirroring XRaiseWindow's
   *  paintExposedRegions at the start of the next drag. */
  refreshExposeAll() {
    const t = E(this);
    return O(this), B(this, t);
  }
  parentOf(t) {
    return ge(this, t);
  }
  mappedDescendants(t) {
    return xe(this, t);
  }
  geometryOf(t) {
    return ye(this, t);
  }
  absBoundingRect(t) {
    return ve(this, t);
  }
  mappedWindowsIntersecting(t, e, n, s, o) {
    return ke(this, t, e, n, s, o);
  }
  attrsOf(t) {
    return _e(this, t);
  }
  isViewable(t) {
    return Me(this, t);
  }
  /* -- GC drawing ------------------------------------------------------- */
  clearArea(t, e, n, s, o) {
    Ee(this, t, e, n, s, o);
  }
  fillRect(t, e, n, s, o, r) {
    Be(this, t, e, n, s, o, r);
  }
  drawLine(t, e, n, s, o, r, a) {
    Oe(this, t, e, n, s, o, r, a);
  }
  drawArc(t, e, n, s, o, r, a, c, l) {
    $e(this, t, e, n, s, o, r, a, c, l);
  }
  fillArc(t, e, n, s, o, r, a, c) {
    De(this, t, e, n, s, o, r, a, c);
  }
  fillPolygon(t, e, n, s, o) {
    Le(this, t, e, n, s, o);
  }
  drawPoints(t, e, n, s) {
    Ae(this, t, e, n, s);
  }
  drawString(t, e, n, s, o, r, a, c) {
    Te(this, t, e, n, s, o, r, a, c);
  }
  blitWindowTo(t, e, n, s, o, r, a, c) {
    Ie(this, t, e, n, s, o, r, a, c);
  }
  blitImageToWindow(t, e, n, s, o, r, a, c) {
    Ue(this, t, e, n, s, o, r, a, c);
  }
  /* -- hit test --------------------------------------------------------- */
  findWindowAt(t, e) {
    return Ne(this, t, e);
  }
  /* -- compositor ------------------------------------------------------- */
  /** Mark the canvas as needing a re-compose. Coalesced to one
   *  frame-driven compose regardless of how many calls land. The frame
   *  source is rAF on the main thread and a timer in a Worker. */
  markDirty() {
    Ve(this, this.compState);
  }
  /** Force an immediate compose. Use when pixels must be on the canvas
   *  before the call returns (debug snapshot, integration test). */
  composeNow() {
    Tt(this, this.compState);
  }
  /* -- debug dump ------------------------------------------------------- */
  /** Dump a window's backing + shapeMask + root canvas crop as viewable
   *  images. Opens each in a new tab and logs metadata to console. */
  async dumpWindow(t) {
    return en(this, t);
  }
  /** Dump the full root canvas as a PNG. */
  async dumpComposite() {
    return nn(this);
  }
  /** Side-by-side comparison: backing (left) vs root canvas crop (right). */
  async dumpWindowCompare(t) {
    return on(this, t);
  }
}
class cn {
  atomsByName = /* @__PURE__ */ new Map();
  atomsById = /* @__PURE__ */ new Map();
  nextAtom = 69;
  /** XInternAtom for atoms beyond the predefined 1..68 range (which C
   *  resolves locally). Allocates a fresh id on first sight of a name;
   *  subsequent calls from any connection return the same id. Returns
   *  0 (None) when onlyIfExists is true and the name has never been
   *  seen before. */
  intern(t, e) {
    const n = this.atomsByName.get(t);
    if (n !== void 0) return n;
    if (e) return 0;
    const s = this.nextAtom++;
    return this.atomsByName.set(t, s), this.atomsById.set(s, t), s;
  }
  /** XGetAtomName for Host-allocated atoms (id >= 69). Returns null for
   *  unknown ids; the EM_JS bridge surfaces that as a NULL return from
   *  XGetAtomName, which Xlib docs define as BadAtom. */
  nameOf(t) {
    return this.atomsById.get(t) ?? null;
  }
}
const ln = 0, un = 2, hn = 0;
class dn {
  constructor(t) {
    this.host = t;
  }
  properties = /* @__PURE__ */ new Map();
  /** XChangeProperty -- server-authoritative path (dix/property.c
   *  dixChangeWindowProperty). Stores by (window XID, atom) so any
   *  client can read it back regardless of who wrote it.
   *  @returns true on success, false on BadMatch (format/type mismatch
   *  with existing entry under Append/Prepend). */
  change(t, e, n, s, o, r) {
    if (!this.host.renderer.attrsOf(t))
      return !1;
    let a = this.properties.get(t);
    a || (a = /* @__PURE__ */ new Map(), this.properties.set(t, a));
    const c = a.get(e);
    if (!c || o === ln) {
      const u = {
        type: n,
        format: s,
        nitems: r.length * 8 / s,
        data: new Uint8Array(r)
      };
      return a.set(e, u), !0;
    }
    if (c.format !== s || c.type !== n) return !1;
    if (r.length === 0) return !0;
    const l = new Uint8Array(c.data.length + r.length);
    return o === un ? (l.set(c.data, 0), l.set(r, c.data.length)) : (l.set(r, 0), l.set(c.data, r.length)), c.data = l, c.nitems = l.length * 8 / s, !0;
  }
  /** XGetWindowProperty -- server-authoritative path (dix/property.c
   *  ProcGetProperty). Returns meta + a data slice corresponding to
   *  long_offset / long_length, both in 32-bit units per X protocol.
   *  `null` means BadWindow (unknown XID).
   *  When the atom doesn't exist, returns found=false with other
   *  fields zeroed -- matches Xlib's Success with type=None.
   *  When the stored type doesn't match reqType (and reqType isn't
   *  AnyPropertyType), returns found=false BUT with actualType/format
   *  populated so the caller can report them. */
  peek(t, e, n, s, o, r) {
    if (!this.host.renderer.attrsOf(t)) return null;
    const a = this.properties.get(t), c = a?.get(e);
    if (!c)
      return {
        found: !1,
        type: 0,
        format: 0,
        nitems: 0,
        bytesAfter: 0,
        data: new Uint8Array(0)
      };
    if (n !== hn && n !== c.type)
      return {
        found: !1,
        type: c.type,
        format: c.format,
        nitems: 0,
        bytesAfter: 0,
        data: new Uint8Array(0)
      };
    const l = c.data.length, u = Math.min(Math.max(s, 0) * 4, l), h = Math.max(o, 0) * 4, d = l - u, p = Math.min(d, h), m = c.data.subarray(u, u + p), f = d - p, y = c.format / 8, b = y > 0 ? p / y : 0;
    return r && f === 0 && u === 0 && (a.delete(e), a.size === 0 && this.properties.delete(t)), {
      found: !0,
      type: c.type,
      format: c.format,
      nitems: b,
      bytesAfter: f,
      data: new Uint8Array(m)
    };
  }
  /** XDeleteProperty (dix/property.c DeleteProperty). */
  delete(t, e) {
    const n = this.properties.get(t);
    n && (n.delete(e), n.size === 0 && this.properties.delete(t));
  }
  /** XListProperties (dix/property.c ProcListProperties). */
  list(t) {
    const e = this.properties.get(t);
    return e ? Array.from(e.keys()) : [];
  }
  /** dix/property.c::DeleteAllWindowProperties. Called by WindowManager
   *  on XDestroyWindow and by ConnectionManager on XCloseDisplay for
   *  every window the connection owned. */
  deleteAllForWindow(t) {
    this.properties.delete(t);
  }
}
class fn {
  constructor(t) {
    this.host = t;
  }
  /** Per-window event-mask subscriptions from XSelectInput, keyed by
   *  the subscribing connection. Host consults this for substructure
   *  redirect / notify routing. Empty inner map means "no subscribers". */
  windowSubscriptions = /* @__PURE__ */ new Map();
  /** Pending callers of waitForSubstructureRedirect, keyed by the window
   *  whose redirect holder they're waiting for. Drained by onSelectInput
   *  when a SubstructureRedirect subscription lands on that window.
   *  Used by launchTwm to gate the xeyes launch on twm being ready to
   *  intercept MapRequest -- without this, Emscripten's factory Promise
   *  can resolve before twm's main() reaches its XSelectInput(root,
   *  SubstructureRedirectMask) call, letting xeyes map at (0,0) before
   *  twm ever sees a MapRequest. */
  redirectWaiters = /* @__PURE__ */ new Map();
  /** Per-window ShapeNotify subscriptions, keyed by subscribing
   *  connection. Tracked separately from windowSubscriptions because
   *  ShapeNotifyMask is set via XShapeSelectInput, not XSelectInput. */
  shapeNotifySubs = /* @__PURE__ */ new Map();
  onSelectInput(t, e, n) {
    let s = this.windowSubscriptions.get(e);
    if (s || (s = /* @__PURE__ */ new Map(), this.windowSubscriptions.set(e, s)), n === 0)
      s.delete(t), s.size === 0 && this.windowSubscriptions.delete(e);
    else {
      if (n & j) {
        for (const [o, r] of s)
          if (o !== t && r & j) {
            console.warn(
              `em-x11: conn ${t} requested SubstructureRedirect on win ${e} but conn ${o} already holds it; ignoring`
            ), n &= ~j;
            break;
          }
        if (n & j) {
          const o = this.redirectWaiters.get(e);
          if (o) {
            this.redirectWaiters.delete(e);
            for (const r of o) r(t);
          }
        }
      }
      s.set(t, n);
    }
  }
  /** XShapeSelectInput tracking: record which connections want ShapeNotify
   *  on a window. Called from the em_x11_js_shape_select_input bridge. */
  onShapeSelectInput(t, e, n) {
    if (n === 0) {
      const s = this.shapeNotifySubs.get(e);
      s && (s.delete(t), s.size === 0 && this.shapeNotifySubs.delete(e));
    } else {
      let s = this.shapeNotifySubs.get(e);
      s || (s = /* @__PURE__ */ new Set(), this.shapeNotifySubs.set(e, s)), s.add(t);
    }
  }
  /** Return connIds that selected ShapeNotifyMask on `id`, excluding
   *  `exceptConn` (the connection that just changed the shape --- it
   *  handles its own ShapeNotify via the C-side push_shape_to_js path). */
  shapeNotifySubscribersOf(t, e) {
    const n = this.shapeNotifySubs.get(t);
    if (!n) return [];
    const s = [];
    for (const o of n)
      o !== e && s.push(o);
    return s;
  }
  /** Resolve when some client holds SubstructureRedirectMask on `winId`.
   *  If already held, resolves on the next microtask with the current
   *  holder. Used by launchTwm to block `launchClient(xeyes)` from
   *  running until the WM has armed its MapRequest intercept -- the
   *  Emscripten factory Promise is not a strong enough barrier because
   *  it resolves when main() first yields to JS, which can be before
   *  XSelectInput(root, SubstructureRedirectMask) completes (and even
   *  if it isn't in the current build, this barrier is the right
   *  contract long-term). Rejects after `timeoutMs` so a WM that
   *  never arms its redirect doesn't deadlock the session. */
  waitForSubstructureRedirect(t, e = 5e3) {
    const n = this.redirectHolderFor(t);
    return n !== null ? Promise.resolve(n) : new Promise((s, o) => {
      const r = (l) => {
        clearTimeout(a), s(l);
      }, a = setTimeout(() => {
        const l = this.redirectWaiters.get(t);
        if (l) {
          const u = l.indexOf(r);
          u >= 0 && l.splice(u, 1), l.length === 0 && this.redirectWaiters.delete(t);
        }
        o(new Error(
          `em-x11: timed out waiting for SubstructureRedirect on win ${t}`
        ));
      }, e);
      let c = this.redirectWaiters.get(t);
      c || (c = [], this.redirectWaiters.set(t, c)), c.push(r);
    });
  }
  /** Look up which connection (if any) selected SubstructureRedirectMask
   *  on this window. Returns null if nobody holds it. */
  redirectHolderFor(t) {
    const e = this.windowSubscriptions.get(t);
    if (!e) return null;
    for (const [n, s] of e)
      if (s & j) return n;
    return null;
  }
  /** Resolved module for Expose delivery. Three outcomes:
   *   - {module}: deliver events via ccall on this module
   *   - 'defer': module not bound yet, parked in pendingExposes
   *   - 'skip':  Host-owned window (root) or unknown owner */
  _resolveModuleForWindow(t, e) {
    if (e) return { module: e };
    const n = this.host.connection.connOf(t);
    if (n === void 0 || n === 0) return "skip";
    const s = this.host.connection.get(n);
    return s ? s.module ? { module: s.module } : (this.host.connection.deferExpose(n, t), "defer") : "skip";
  }
  /** Push a full-window Expose to the owner of `id`, via ccall on the
   *  owner's Module. Used by WindowManager.onWindowMap and
   *  onWindowConfigure to keep Expose routing consistent regardless of
   *  which connection initiated the structural change.
   *
   *  When the owner has no Module yet (XOpenDisplay returned but
   *  launchClient hasn't resolved its factory), park the window in
   *  the connection's pending-expose set; ConnectionManager.launchClient
   *  drains it when it binds the Module.
   *  Pass `forceModule` from launchClient itself to bypass the owner
   *  lookup -- at drain time we already have the freshly-bound module
   *  in hand and the conn record reflects it. */
  pushExposeForWindow(t, e) {
    const n = this.host.renderer.geometryOf(t);
    if (!n) return;
    const s = this._resolveModuleForWindow(t, e);
    s === "skip" || s === "defer" || s.module.ccall(
      "em_x11_push_expose_event",
      null,
      ["number", "number", "number", "number", "number"],
      [t, 0, 0, n.width, n.height]
    );
  }
  /** Region-driven Expose synthesis. Mirrors xserver mi/miexpose.c
   *  miSendExposures (around line 419): take the per-window exposed
   *  region computed during ValidateTree and convert each rect into an
   *  Expose event in the window's local coord system. When the region
   *  has more than RECTLIMIT (25) rects, send one extents-Expose
   *  instead -- prevents an event flood for pathological diffs.
   *
   *  Input region is in absolute canvas coords; we translate to local
   *  using the window's absolute origin. Skips Host-owned windows
   *  (root) and unbound owners (queued via deferExpose). */
  pushExposesForRegions(t, e = null) {
    if (t.size !== 0)
      for (const [n, s] of t) {
        if (s.length === 0) continue;
        const o = this.host.getWindowAbsOrigin(n);
        if (!o) continue;
        const r = this._resolveModuleForWindow(n, e);
        if (r === "skip" || r === "defer") continue;
        let a = 1 / 0, c = 1 / 0, l = -1 / 0, u = -1 / 0;
        for (const f of s)
          f.ax < a && (a = f.ax), f.ay < c && (c = f.ay), f.ax + f.w > l && (l = f.ax + f.w), f.ay + f.h > u && (u = f.ay + f.h);
        const h = a - o.ax, d = c - o.ay, p = l - a, m = u - c;
        r.module.ccall(
          "em_x11_push_expose_event",
          null,
          ["number", "number", "number", "number", "number"],
          [n, h, d, p, m]
        );
      }
  }
  /** Push a MapRequest into the holder's event queue via ccall. The
   *  holder is some other wasm Module (typically twm) currently blocked
   *  in XNextEvent; once this returns, its emscripten_sleep loop will
   *  pick up the event on the next yield. */
  dispatchMapRequest(t, e, n) {
    const o = this.host.connection.get(t)?.module;
    if (!o) {
      console.warn(
        `em-x11: MapRequest for win ${n} but redirect holder conn ${t} has no Module yet; dropping`
      );
      return;
    }
    o.ccall(
      "em_x11_push_map_request",
      null,
      ["number", "number"],
      [e, n]
    );
  }
  /** Drop one connection's subscription entries on every window. Called
   *  by ConnectionManager.closeDisplay -- a WM that observed
   *  substructure on root shouldn't keep that claim after disconnect. */
  forgetConnection(t) {
    for (const e of this.windowSubscriptions.values())
      e.delete(t);
    for (const e of this.shapeNotifySubs.values())
      e.delete(t);
  }
  /** Return connIds that selected at least one bit in `mask` on the
   *  given window. Used by ConnectionManager.close() to find where
   *  DestroyNotify must be pushed. */
  getSubscribersForMask(t, e) {
    const n = this.windowSubscriptions.get(t);
    if (!n) return [];
    const s = [];
    for (const [o, r] of n)
      r & e && s.push(o);
    return s;
  }
  /** Drop all subscriptions on a window. Called by WindowManager on
   *  XDestroyWindow + by ConnectionManager when the owning connection
   *  closes. */
  forgetWindow(t) {
    this.windowSubscriptions.delete(t), this.shapeNotifySubs.delete(t);
  }
  /** Find the (window, connId) pair that should receive an event of
   *  the given mask, mirroring xserver/dix/events.c::DeliverEventsToWindow
   *  + DeliverEvents propagation:
   *
   *    pWin = startWin
   *    while pWin:
   *      for each (conn, mask) on pWin:
   *        if mask & filter: return (pWin, conn)
   *      pWin = pWin->parent
   *
   *  Returns null if no ancestor (including startWin itself) has any
   *  client selecting `filter`. The first match wins -- if multiple
   *  clients selected the same window, only the *first* receives the
   *  event for now. (Real xorg delivers to each via OtherClients;
   *  twm is the only "extra subscriber" we need to handle so far,
   *  and it's typically the one creating the frame anyway.)
   *
   *  Used by InputBridge.deliverButton to route ButtonPress to the
   *  right client even when the click lands on a deeper window
   *  belonging to a different connection (xcalc client click
   *  propagates up to twm-created frame -> twm gets it). */
  findSubscriberFor(t, e) {
    let n = t;
    for (; n !== null && n !== 0; ) {
      const o = this.windowSubscriptions.get(n);
      if (o) {
        for (const [a, c] of o)
          if (c & e) return { winId: n, connId: a };
      }
      const r = this.host.renderer.parentOf(n);
      if (r === n) break;
      n = r === 0 ? null : r;
    }
    const s = this.host.renderer.windows.size > 0 ? this.host.window.getRootWindow() : 0;
    if (s && s !== t) {
      const o = this.windowSubscriptions.get(s);
      if (o) {
        for (const [r, a] of o)
          if (a & e) return { winId: s, connId: r };
      }
    }
    return null;
  }
}
const Kt = "em-x11-loader";
function Gt() {
  return typeof caches < "u" && typeof caches.open == "function";
}
async function pn(i, t) {
  if (t === "bypass" || !Gt()) {
    const s = await fetch(i);
    return ot(i, s), new Uint8Array(await s.arrayBuffer());
  }
  const e = await caches.open(Kt);
  if (t === "use") {
    const s = await e.match(i);
    if (s)
      try {
        return ot(i, s), new Uint8Array(await s.arrayBuffer());
      } catch (o) {
        console.warn(
          `em-x11 loader: discarding stale cache entry for ${i}: ${o.message}`
        ), await e.delete(i).catch(() => !1);
      }
  }
  const n = await fetch(i);
  ot(i, n);
  try {
    await e.put(i, n.clone());
  } catch (s) {
    console.warn(`em-x11 loader: cache.put failed for ${i}:`, s);
  }
  return new Uint8Array(await n.arrayBuffer());
}
function ot(i, t) {
  if (!t.ok)
    throw new Error(`em-x11 loader: fetch ${i} (HTTP ${t.status})`);
  const n = (t.headers.get("content-type") ?? "").startsWith("text/html"), s = i.endsWith(".js") || i.endsWith(".wasm") || i.endsWith(".mjs");
  if (n && s)
    throw new Error(
      `em-x11 loader: ${i} returned HTML instead of code. This typically means the server fell back to index.html for an unknown URL — verify the artifact is actually being served at that path (Vite preview, for example, only serves files inside dist/; cmake outputs under build/artifacts/ must be copied into dist/ at build time).`
    );
}
function mn(i, t) {
  return pn(i, t);
}
async function gn() {
  if (!Gt()) return;
  let i;
  try {
    i = await caches.keys();
  } catch {
    return;
  }
  await Promise.all(
    i.filter((t) => t.startsWith("em-x11-loader-") && t !== Kt).map((t) => caches.delete(t).catch(() => !1))
  );
}
async function wn(i) {
  const t = i.cacheMode ?? "use", n = (await import(
    /* @vite-ignore */
    i.glueUrl
  )).default, s = mn(i.wasmUrl, t), o = await n({
    ...i.moduleOverrides ?? {},
    instantiateWasm: (r, a) => (s.then(
      (c) => (
        /* Cast: TS picks the `Module` overload of WebAssembly.instantiate
         * over the `BufferSource` one when the input is `Uint8Array<...>`,
         * giving us back `Instance` instead of `{instance, module}`.
         * Pass the underlying ArrayBuffer to nudge the right overload. */
        WebAssembly.instantiate(c.buffer, r)
      )
    ).then(({ instance: c, module: l }) => a(c, l)).catch((c) => {
      throw console.error("em-x11 loader: instantiateWasm failed:", c), c;
    }), {}),
    locateFile: (r) => r.endsWith(".wasm") ? i.wasmUrl : i.glueUrl.slice(0, i.glueUrl.lastIndexOf("/") + 1) + r,
    arguments: i.arguments,
    thisProgram: i.thisProgram,
    preRun: i.preRun,
    /* Default Emscripten behavior is `noExitRuntime: true`, which makes
     * exit()/main-return a no-op for cleanup hooks (atexit / onExit
     * never fire). xcalc's q action calls exit(0) inside an Xt action
     * callback, and without this flip the host never learns the wasm
     * is gone -- xcalc's frame stays on the compositor as an inert
     * window ("frozen"). With noExitRuntime=false, _proc_exit invokes
     * Module.onExit (set by ConnectionManager.launchClient after binding)
     * which routes to closeDisplay and tears down owned windows. */
    noExitRuntime: !1,
    /* exactOptionalPropertyTypes: passing `undefined` to a non-optional
     * Module field would error. Spread only the keys that are set. */
    ...i.quit !== void 0 ? { quit: i.quit } : {},
    ...i.onExit !== void 0 ? { onExit: i.onExit } : {},
    ...i.print !== void 0 ? { print: i.print } : {},
    ...i.printErr !== void 0 ? { printErr: i.printErr } : {}
  });
  {
    const r = o.ccall.bind(o);
    o.ccall = function(a, c, l, u, h) {
      return r(a, c, l, u, h);
    };
  }
  return o;
}
class bn {
  constructor(t) {
    this.host = t;
  }
  connections = /* @__PURE__ */ new Map();
  windowToConn = /* @__PURE__ */ new Map();
  /** Exposes deferred during the bootstrap window between a connection's
   *  XOpenDisplay and the matching launchClient resolution. While the
   *  client's main() runs (including its first XMapWindow), conn.module
   *  is still null so a Host->C ccall would no-op. We stash the window
   *  IDs here and drain them in launchClient once `conn.module` lands.
   *  Keyed by connId; inner Set holds windows pending an Expose. */
  pendingExposes = /* @__PURE__ */ new Map();
  nextConnId = 0;
  pendingLaunch = null;
  /** When non-null, the next open() call will use this connId instead of
   *  allocating a new one. Set by posixSpawn() before fire-and-forget
   *  launching the child wasm; cleared by open() on consumption. */
  pendingPosixSpawnConnId = null;
  /** Surface auto-bound to every future open() conn. Set by bindModule
   *  when called without an explicit connId — covers the Pyodide case
   *  where one wasm Module hosts multiple Tcl interps and each
   *  tkinter.Tk() opens its own display. Without this, only the first
   *  display gets routed and later widgets paint into the void. */
  defaultModule = null;
  /** Load a wasm client and bind its Module to the connection that
   *  Host.openDisplay allocates during the module's startup path.
   *
   *  Sequencing (the subtle part): wasm main() runs during
   *  `loadWasm`'s awaited factory. main() calls XOpenDisplay very
   *  early, which synchronously re-enters Host.openDisplay. We stash
   *  a PendingLaunch slot before the await so openDisplay can record
   *  the new connId into it; once loadWasm resolves we have the
   *  Module and both sides of the pair, and we stitch them together.
   *
   *  Launches are serialized — if two callers race, the second will
   *  see pendingLaunch and throw. In practice callers await each
   *  launchClient in order. */
  async launchClient(t) {
    if (this.pendingLaunch)
      throw new Error("em-x11: launchClient is not reentrant; await the previous launch first");
    const e = { connId: 0 };
    this.pendingLaunch = e;
    let n = !1;
    const s = () => {
      if (n) return;
      const d = e.connId;
      if (d === 0) {
        n = !0;
        return;
      }
      n = !0, this.close(d);
    }, o = (d, p) => {
      throw s(), p;
    }, r = () => {
      s();
    };
    let a;
    try {
      a = await wn({
        ...t,
        quit: o,
        onExit: r,
        moduleOverrides: {
          emX11Host: this.host,
          emX11NoAutoStart: !0
        }
      });
    } catch (d) {
      throw e.connId !== 0 && (this.pendingExposes.delete(e.connId), this.close(e.connId)), d;
    } finally {
      this.pendingLaunch = null;
    }
    const c = this.connections.get(e.connId);
    if (!c)
      throw new Error(
        `em-x11: wasm at ${t.glueUrl} finished loading without calling XOpenDisplay`
      );
    const l = a.ccall.bind(a), u = {
      ccall(d, p, m, f) {
        try {
          return l(d, p, m, f);
        } catch (y) {
          if (y && y.name === "ExitStatus") {
            s();
            return;
          }
          throw y;
        }
      }
    };
    c.module = u, this.host.keyboardLayout.applyToModule(a);
    const h = this.pendingExposes.get(e.connId);
    if (h) {
      for (const d of h)
        this.host.events.pushExposeForWindow(d, a);
      this.pendingExposes.delete(e.connId);
    }
    return { connId: e.connId, module: a };
  }
  /** Synchronous half of posix_spawn: pre-allocate a connId, create a
   *  stub Connection, fire-and-forget the async wasm load, and return
   *  the pid (= connId) immediately.  The child's XOpenDisplay (called
   *  during loadWasm) finds the pre-allocated connId via
   *  pendingPosixSpawnConnId and reuses it rather than allocating a
   *  fresh one.
   *
   *  Returns -1 if a launch is already in progress (pendingLaunch is
   *  set — launches are serialized). */
  posixSpawn(t, e, n) {
    if (this.pendingLaunch || this.pendingPosixSpawnConnId !== null)
      return -1;
    const s = ++this.nextConnId, o = s * ut;
    this.connections.set(s, {
      connId: s,
      xidBase: o,
      xidMask: gt,
      module: null,
      ownedWindows: /* @__PURE__ */ new Set()
    }), this.pendingPosixSpawnConnId = s;
    const r = e.length > 0 ? e[0] : "", a = e.length > 1 ? e.slice(1) : [], c = t.replace(/\.js$/, ".wasm");
    return this.launchClient({
      glueUrl: t,
      wasmUrl: c,
      arguments: a,
      thisProgram: r
    }).then(() => {
      this.pendingPosixSpawnConnId = null;
    }).catch((u) => {
      this.pendingPosixSpawnConnId = null, this.close(s), console.error("[em-x11] posix_spawn failed:", u);
    }), s;
  }
  open(t) {
    let e;
    this.pendingPosixSpawnConnId !== null ? (e = this.pendingPosixSpawnConnId, this.pendingPosixSpawnConnId = null) : e = ++this.nextConnId;
    const n = e * ut, s = gt;
    return this.connections.set(e, {
      connId: e,
      xidBase: n,
      xidMask: s,
      module: this.defaultModule ?? t,
      ownedWindows: /* @__PURE__ */ new Set()
    }), this.pendingLaunch && (this.pendingLaunch.connId = e), t.emX11Host = this.host, this.host.keyboardLayout.applyToModule(t), { connId: e, xidBase: n, xidMask: s };
  }
  close(t) {
    const e = this.connections.get(t);
    if (!e) return;
    this.host.devices.forgetConnection(e.module);
    for (const o of e.ownedWindows) {
      for (const a of this.host.events.getSubscribersForMask(o, Zt)) {
        if (a === t) continue;
        const c = this.connections.get(a);
        c?.module && c.module.ccall(
          "em_x11_push_destroy_notify",
          null,
          ["number", "number"],
          [o, o]
        );
      }
      const r = this.host.renderer.parentOf(o);
      if (!(r === 0 || r === void 0))
        for (const a of this.host.events.getSubscribersForMask(r, te)) {
          if (a === t) continue;
          const c = this.connections.get(a);
          c?.module && c.module.ccall(
            "em_x11_push_destroy_notify",
            null,
            ["number", "number"],
            [o, r]
          );
        }
    }
    const n = this.host.window.getRootWindow(), s = e.ownedWindows;
    for (const [o, r] of this.host.renderer.windows) {
      if (!s.has(r.parent)) continue;
      const a = this.windowToConn.get(o);
      a === void 0 || a === t || this.host.renderer.reparentWindow(o, n, r.x, r.y);
    }
    for (const o of e.ownedWindows)
      this.host.renderer.destroyWindow(o), this.windowToConn.delete(o), this.host.events.forgetWindow(o), this.host.window.forgetWindow(o), this.host.property.deleteAllForWindow(o);
    this.host.events.forgetConnection(t), this.pendingExposes.delete(t), this.connections.delete(t), this.host.renderer.composeNow();
  }
  /* -- accessors used by sibling managers -------------------------------- */
  get(t) {
    return this.connections.get(t);
  }
  /** Owning connection id for a window, or undefined if untracked. */
  connOf(t) {
    return this.windowToConn.get(t);
  }
  /** Iterator over all live connections. Used by InputBridge to find a
   *  fallback module for events on Host-owned (root) windows. */
  values() {
    return this.connections.values();
  }
  /** WindowManager.onCreate calls this to attach a new XID to its
   *  owning connection. Includes the windowToConn back-pointer used
   *  for routing inbound events / Exposes by ownership. */
  recordOwnership(t, e) {
    const n = this.connections.get(t);
    n && (n.ownedWindows.add(e), this.windowToConn.set(e, t));
  }
  /** WindowManager.onDestroy: remove the (winId -> connId) mapping
   *  and the conn's ownedWindows entry, but DON'T touch render state
   *  here -- the caller handles renderer.destroyWindow. */
  dropOwnership(t) {
    const e = this.windowToConn.get(t);
    e !== void 0 && (this.connections.get(e)?.ownedWindows.delete(t), this.windowToConn.delete(t));
  }
  /** Special-case binding for windows the Host itself owns (root). The
   *  Host conn is `0`, which is reserved -- no real client can ever
   *  open() into that slot since nextConnId starts at 1. */
  bindWindowToConn(t, e) {
    this.windowToConn.set(t, e);
  }
  /** Park an Expose to be sent to the connection's module once
   *  launchClient binds it. Called from EventDispatcher when the
   *  owner's Module isn't installed yet. */
  deferExpose(t, e) {
    let n = this.pendingExposes.get(t);
    n || (n = /* @__PURE__ */ new Set(), this.pendingExposes.set(t, n)), n.add(e);
  }
  /** Pyodide / dlopen path: bind an already-loaded EmscriptenModule to
   *  a connection. Unlike launchClient, the Host did not load this wasm;
   *  Pyodide did, and we just hand its Module over. Caller is expected
   *  to invoke this AFTER libem_x11.so is dlopen'd but BEFORE any code
   *  that calls XOpenDisplay (e.g. _tkinter.create with wantTk=1).
   *
   *  If `connId` is omitted we bind the most-recently-opened connection
   *  (single-client common case). Drains any deferred Exposes the same
   *  way launchClient does, so widgets that mapped before the Module
   *  was bound still receive their first paint. */
  bindModule(t, e) {
    let n = e;
    if (n === void 0) {
      if (this.nextConnId === 0)
        throw new Error("em-x11: bindModule called before any XOpenDisplay");
      n = this.nextConnId, this.defaultModule = t;
    }
    const s = this.connections.get(n);
    if (!s)
      throw new Error(`em-x11: bindModule: no connection with id ${n}`);
    s.module = t, this.host.keyboardLayout.applyToModule(t);
    const o = this.pendingExposes.get(n);
    if (o) {
      for (const r of o)
        this.host.events.pushExposeForWindow(r, t);
      this.pendingExposes.delete(n);
    }
    return n;
  }
  /** Pyodide pre-bind: stash the Module as the default for any future
   *  XOpenDisplay, BEFORE any connection exists. Use this when a single
   *  wasm Module will host the very first XOpenDisplay (e.g. when going
   *  straight to `tkinter.Tk()` rather than calling `_tkinter.create`
   *  manually first). After the first open, future connections from
   *  the same Module also inherit defaultModule. Idempotent.
   *
   *  Without this, you'd need an XOpenDisplay-first-then-bindModule
   *  dance that requires an already-opened display, which forces a
   *  redundant `_tkinter.create` step and produces TWO Tk roots --
   *  one of which (typically tkinter.Tk's 200x200 default) ends up
   *  obscuring the other. */
  setDefaultModule(t) {
    this.defaultModule = t;
  }
}
const xn = 1879048192, vt = 4095, yn = {
  0: "not-allowed",
  // XC_X_cursor   (twm root cursor)
  2: "default",
  // XC_arrow
  12: "sw-resize",
  // XC_bottom_left_corner
  14: "se-resize",
  // XC_bottom_right_corner
  16: "s-resize",
  // XC_bottom_side
  24: "crosshair",
  // XC_circle
  30: "crosshair",
  // XC_cross
  34: "crosshair",
  // XC_crosshair
  38: "crosshair",
  // XC_dot
  42: "ns-resize",
  // XC_double_arrow
  50: "all-scroll",
  // XC_exchange
  52: "move",
  // XC_fleur      (twm move)
  58: "pointer",
  // XC_hand1
  60: "pointer",
  // XC_hand2
  68: "default",
  // XC_left_ptr
  70: "w-resize",
  // XC_left_side
  86: "crosshair",
  // XC_pencil
  88: "not-allowed",
  // XC_pirate
  90: "crosshair",
  // XC_plus
  92: "help",
  // XC_question_arrow
  96: "e-resize",
  // XC_right_side
  106: "s-resize",
  // XC_sb_down_arrow
  108: "ew-resize",
  // XC_sb_h_double_arrow (twm horizontal resize)
  110: "w-resize",
  // XC_sb_left_arrow
  112: "e-resize",
  // XC_sb_right_arrow
  114: "n-resize",
  // XC_sb_up_arrow
  116: "ns-resize",
  // XC_sb_v_double_arrow (twm vertical resize)
  120: "nwse-resize",
  // XC_sizing
  128: "crosshair",
  // XC_target
  132: "default",
  // XC_top_left_arrow
  134: "nw-resize",
  // XC_top_left_corner
  136: "ne-resize",
  // XC_top_right_corner
  138: "n-resize",
  // XC_top_side
  150: "wait",
  // XC_watch
  152: "text"
  // XC_xterm
};
function Xt(i) {
  if (i === 0) return null;
  if ((i & ~vt) === xn) {
    const t = i & vt;
    return yn[t] ?? "default";
  }
  return "default";
}
class vn {
  constructor(t) {
    this.host = t;
  }
  /** override_redirect flag per window (CWOverrideRedirect). True means
   *  "WM stays out" -- Host skips the redirect path for this window. */
  overrideRedirect = /* @__PURE__ */ new Map();
  /** Create the single root window at Host-owned XID `HOST_ROOT_ID` and
   *  attach the classic X weave as its background_pixmap. Called once
   *  from the Host constructor; every client's XOpenDisplay then hands
   *  back this same XID rather than minting a per-connection root
   *  (which caused background clicks to hit the last-loaded wasm's
   *  root in Step 2). The renderer's flat window list still works
   *  because this root inserts first and stays at the bottom of
   *  z-order. */
  installSharedRoot() {
    const t = this.host.canvas.cssWidth, e = this.host.canvas.cssHeight;
    this.host.renderer.addWindow(z, 0, 0, 0, t, e, 0, 0, "pixel", 16777215), this.host.renderer.mapWindow(z), this.host.connection.bindWindowToConn(z, 0);
    const n = new OffscreenCanvas(2, 2), s = n.getContext("2d");
    s && (s.fillStyle = "#000", s.fillRect(0, 0, 2, 2), s.fillStyle = "#FFF", s.fillRect(0, 0, 1, 1), s.fillRect(1, 1, 1, 1)), this.host.gc.installHostPixmap(wt, n, s, 2, 2, 24), this.host.renderer.setWindowBackgroundPixmap(z, wt);
  }
  /** XID of the one shared root window. Queried by every client's
   *  XOpenDisplay through the em_x11_js_get_root_window bridge. */
  getRootWindow() {
    return z;
  }
  /** Cross-connection XGetWindowAttributes fallback. When twm queries
   *  xeyes's shell for geometry, twm's local shadow table has no entry
   *  for it (a WM doesn't mirror other clients' windows). Xlib calls
   *  the em_x11_js_get_window_attrs bridge, which lands here.
   *  dix/window.c treats window state as XID-keyed server state; this
   *  accessor is how we present that to a querying client. */
  getAttrs(t) {
    const e = this.host.renderer.attrsOf(t);
    return e ? {
      x: e.x,
      y: e.y,
      width: e.width,
      height: e.height,
      mapped: e.mapped,
      overrideRedirect: this.overrideRedirect.get(t) ?? !1,
      borderWidth: e.borderWidth
    } : null;
  }
  /** Cross-connection XQueryTree: enumerate mapped child XIDs of `parent`
   *  in bottom-to-top stacking order (xorg semantics — the order Xlib
   *  documents for children_return). twm's RestartPreviousState walks
   *  this on root after F_RESTART respawn so the new wasm reaps the
   *  existing client windows; without it twm sees an empty root and
   *  loses all decorations.
   *
   *  Includes mapped windows only; an unmapped child wouldn't be
   *  MappedNotOverride() anyway. Override-redirect filtering is left to
   *  the caller (twm checks via XGetWindowAttributes). */
  childrenOf(t) {
    const e = [];
    for (const n of this.host.renderer.windows.values())
      n.parent === t && n.mapped && e.push({ id: n.id, stack: n.stackOrder });
    return e.sort((n, s) => n.stack - s.stack), e.map((n) => n.id);
  }
  onCreate(t, e, n, s, o, r, a, c, l, u, h) {
    this.host.connection.recordOwnership(t, e);
    const d = u === 1 ? "pixel" : u === 2 ? "pixmap" : "none";
    this.host.renderer.addWindow(
      e,
      n,
      s,
      o,
      r,
      a,
      c,
      l,
      d,
      h
    );
  }
  onSetBorder(t, e, n) {
    const s = this.host.renderer.setWindowBorder(t, e, n);
    this.host.events.pushExposesForRegions(s, null);
  }
  onSetBg(t, e, n) {
    const s = e === 1 ? "pixel" : e === 2 ? "parentRelative" : "none";
    this.host.renderer.setWindowBackground(t, s, n);
  }
  onSetBgPixmap(t, e) {
    this.host.renderer.setWindowBackgroundPixmap(t, e);
  }
  onConfigure(t, e, n, s, o, r) {
    const a = this.host.connection.connOf(e);
    if (a !== void 0 && a !== 0 && a !== t) {
      const l = this.host.connection.get(a);
      if (l?.module) {
        const h = this.host.renderer.attrsOf(e)?.borderWidth ?? 0;
        l.module.ccall(
          "em_x11_push_configure_notify",
          null,
          ["number", "number", "number", "number", "number", "number"],
          [e, n, s, o, r, h]
        );
      }
    }
    const c = this.host.renderer.configureWindow(e, n, s, o, r);
    this.host.events.pushExposesForRegions(c, null);
  }
  onMap(t, e) {
    const n = this.host.renderer.parentOf(e), s = n !== 0 ? this.host.events.redirectHolderFor(n) : null, o = this.overrideRedirect.get(e) ?? !1;
    if (s !== null && s !== t && !o) {
      this.host.events.dispatchMapRequest(s, n, e);
      return;
    }
    const r = this.host.renderer.mapWindow(e);
    this.host.events.pushExposesForRegions(r, null);
  }
  onUnmap(t, e) {
    const n = this.host.renderer.unmapWindow(e);
    this.host.events.pushExposesForRegions(n, null);
  }
  onDestroy(t) {
    this.host.grabs.forgetWindow(t), this.host.connection.dropOwnership(t), this.host.events.forgetWindow(t), this.overrideRedirect.delete(t), this.host.property.deleteAllForWindow(t);
    const e = this.host.renderer.destroyWindow(t);
    this.host.events.pushExposesForRegions(e, null);
  }
  onSetOverrideRedirect(t, e) {
    e ? this.overrideRedirect.set(t, !0) : this.overrideRedirect.delete(t);
  }
  onSetBitGravity(t, e) {
    this.host.renderer.setWindowBitGravity(t, e);
  }
  onSetCursor(t, e) {
    const n = this.host.renderer.windows.get(t);
    n && (n.cursor = Xt(e), this.host.devices.refreshCanvasCursor());
  }
  onRaise(t) {
    const e = this.host.renderer.raiseWindow(t);
    this.host.events.pushExposesForRegions(e, null);
  }
  onLower(t) {
    const e = this.host.renderer.lowerWindow(t);
    this.host.events.pushExposesForRegions(e, null);
  }
  onReparent(t, e, n, s) {
    const o = this.host.renderer.reparentWindow(t, e, n, s), r = this.host.connection.connOf(t);
    if (r !== void 0 && r !== 0) {
      const a = this.host.connection.get(r);
      a?.module && a.module.ccall(
        "em_x11_push_reparent_notify",
        null,
        ["number", "number", "number", "number"],
        [t, e, n, s]
      );
    }
    this.host.events.pushExposesForRegions(o, null);
  }
  /** Used by ConnectionManager.closeDisplay to drop per-window
   *  override-redirect state without going through onDestroy (which
   *  would also touch the renderer that's being torn down). */
  forgetWindow(t) {
    this.overrideRedirect.delete(t);
  }
}
const it = 4096;
class kn {
  constructor(t) {
    this.host = t;
  }
  pixmaps = /* @__PURE__ */ new Map();
  /** Lookup used by Renderer.pixmapLookup so window backgrounds can
   *  tile a Pixmap. Returns the OffscreenCanvas only, not the ctx. */
  pixmapCanvas(t) {
    return this.pixmaps.get(t)?.canvas ?? null;
  }
  /** Install a pre-built host-owned pixmap (currently just the weave at
   *  HOST_WEAVE_PIXMAP_ID, set up during installSharedRoot). The
   *  caller has already done the OffscreenCanvas + ctx + initial fill
   *  outside the MAX_PIXMAP_EDGE check (the weave is 2x2). */
  installHostPixmap(t, e, n, s, o, r) {
    this.pixmaps.set(t, { canvas: e, ctx: n, width: s, height: o, depth: r });
  }
  /* -- C-side bridge entry points --------------------------------------- */
  onInit(t, e) {
  }
  onClearArea(t, e, n, s, o) {
    this.host.renderer.clearArea(t, e, n, s, o);
  }
  onFillRect(t, e, n, s, o, r) {
    const a = this.pixmaps.get(t);
    if (a) {
      this.paintPixmapFillRect(a, e, n, s, o, r);
      return;
    }
    this.host.renderer.fillRect(t, e, n, s, o, r);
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
  onFillStippledRect(t, e, n, s, o, r, a, c, l, u, h) {
    const d = this.pixmaps.get(c);
    if (!d) return;
    const p = new OffscreenCanvas(s, o), m = p.getContext("2d");
    if (!m) return;
    h && (m.fillStyle = k(a), m.fillRect(0, 0, s, o));
    const f = new OffscreenCanvas(s, o), y = f.getContext("2d");
    if (!y) return;
    y.fillStyle = k(r), y.fillRect(0, 0, s, o);
    const b = y.createPattern(d.canvas, "repeat");
    if (!b) return;
    const _ = new DOMMatrix();
    _.translateSelf(l - e, u - n), b.setTransform(_), y.globalCompositeOperation = "destination-in", y.fillStyle = b, y.fillRect(0, 0, s, o), m.drawImage(f, 0, 0);
    const $ = this.pixmaps.get(t);
    if ($) {
      $.ctx.drawImage(p, 0, 0, s, o, e, n, s, o);
      return;
    }
    this.host.renderer.blitImageToWindow(t, e, n, p, 0, 0, s, o);
  }
  onDrawLine(t, e, n, s, o, r, a) {
    const c = this.pixmaps.get(t);
    if (c) {
      this.paintPixmapLine(c, e, n, s, o, r, a);
      return;
    }
    this.host.renderer.drawLine(t, e, n, s, o, r, a);
  }
  onDrawArc(t, e, n, s, o, r, a, c, l) {
    const u = this.pixmaps.get(t);
    if (u) {
      this.paintPixmapArc(u, e, n, s, o, r, a, c, l);
      return;
    }
    this.host.renderer.drawArc(t, e, n, s, o, r, a, c, l);
  }
  onFillArc(t, e, n, s, o, r, a, c) {
    const l = this.pixmaps.get(t);
    if (l) {
      this.paintPixmapArc(l, e, n, s, o, r, a, c, null);
      return;
    }
    this.host.renderer.fillArc(t, e, n, s, o, r, a, c);
  }
  onFillPolygon(t, e, n, s, o) {
    const r = this.pixmaps.get(t);
    if (r) {
      this.paintPixmapPolygon(r, e, o);
      return;
    }
    this.host.renderer.fillPolygon(t, e, n, s, o);
  }
  onDrawPoints(t, e, n, s) {
    const o = this.pixmaps.get(t);
    if (o) {
      this.paintPixmapPoints(o, e, s);
      return;
    }
    this.host.renderer.drawPoints(t, e, n, s);
  }
  onDrawString(t, e, n, s, o, r, a, c) {
    const l = this.pixmaps.get(t);
    if (l) {
      this.paintPixmapString(l, e, n, s, o, r, a, c !== 0);
      return;
    }
    this.host.renderer.drawString(t, e, n, s, o, r, a, c !== 0);
  }
  onFlush() {
  }
  onWindowShape(t, e) {
    const n = this.host.renderer.setWindowShape(t, e);
    this.host.events.pushExposesForRegions(n, null), this.dispatchShapeNotify(t, e);
  }
  /* -- Pixmap lifecycle --------------------------------------------------- */
  onPixmapCreate(t, e, n, s) {
    if (e <= 0 || n <= 0) return;
    if (e > it || n > it) {
      console.warn(
        `em-x11: refusing pixmap ${t} at ${e}x${n} (cap ${it})`
      );
      return;
    }
    const o = new OffscreenCanvas(e, n), r = o.getContext("2d");
    r && this.pixmaps.set(t, { canvas: o, ctx: r, width: e, height: n, depth: s });
  }
  onPixmapDestroy(t) {
    this.pixmaps.delete(t);
  }
  /* -- SHAPE: decode pixmap bits into a bounding region ------------------ */
  onShapeCombineMask(t, e, n, s, o) {
    const r = this.pixmaps.get(e);
    if (!r) return;
    const c = r.ctx.getImageData(0, 0, r.width, r.height).data, l = [];
    for (let h = 0; h < r.height; h++) {
      let d = -1;
      for (let p = 0; p < r.width; p++) {
        const m = c[(h * r.width + p) * 4 + 3];
        m !== void 0 && m > 0 ? d < 0 && (d = p) : d >= 0 && (l.push({ x: d + n, y: h + s, w: p - d, h: 1 }), d = -1);
      }
      d >= 0 && l.push({
        x: d + n,
        y: h + s,
        w: r.width - d,
        h: 1
      });
    }
    const u = this.host.renderer.setWindowShape(t, l);
    this.host.events.pushExposesForRegions(u, null), this.dispatchShapeNotify(t, l);
  }
  /** Push ShapeNotify events to cross-connection subscribers. The window's
   *  own connection handles ShapeNotify via the C-side path (push_shape_to_js
   *  in shape.c checks shape_event_mask). Cross-connection subscribers (twm
   *  watching xeyes) would miss the change without this dispatch because
   *  XShapeSelectInput's mask is in a different wasm's Display. */
  dispatchShapeNotify(t, e) {
    const n = this.host.connection.connOf(t);
    if (n === void 0 || n === 0) return;
    const s = this.host.events.shapeNotifySubscribersOf(t, n);
    if (s.length === 0) return;
    const o = this.host.renderer.attrsOf(t);
    if (!o) return;
    const r = e.length > 0;
    for (const a of s) {
      const c = this.host.connection.get(a);
      c?.module && c.module.ccall(
        "em_x11_push_shape_notify",
        null,
        ["number", "number", "number", "number", "number", "number", "number"],
        [t, 0, 0, 0, o.width, o.height, r ? 1 : 0]
      );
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
  onCopyArea(t, e, n, s, o, r, a, c) {
    if (o <= 0 || r <= 0) return;
    const l = this.pixmaps.get(t), u = this.pixmaps.get(e);
    if (u) {
      l ? u.ctx.drawImage(l.canvas, n, s, o, r, a, c, o, r) : this.host.renderer.blitWindowTo(t, n, s, o, r, u.ctx, a, c);
      return;
    }
    if (l) {
      this.host.renderer.blitImageToWindow(
        e,
        a,
        c,
        l.canvas,
        n,
        s,
        o,
        r
      );
      return;
    }
    const h = new OffscreenCanvas(o, r), d = h.getContext("2d");
    d && (this.host.renderer.blitWindowTo(t, n, s, o, r, d, 0, 0), this.host.renderer.blitImageToWindow(e, a, c, h, 0, 0, o, r));
  }
  /** XCopyPlane: simplified to the case Tk/Xaw actually use -- a depth-1
   *  source pixmap whose set bits paint with `fg` and unset bits (when
   *  `applyBg` is true) paint with `bg`. `plane` is accepted for signature
   *  fidelity but ignored (the source canvas's alpha IS the only plane).
   *  W→anything CopyPlane is not exercised by our callers. */
  onCopyPlane(t, e, n, s, o, r, a, c, l, u, h, d) {
    if (o <= 0 || r <= 0) return;
    const p = this.pixmaps.get(t);
    if (!p) return;
    const m = new OffscreenCanvas(o, r), f = m.getContext("2d");
    if (!f) return;
    d && (f.fillStyle = k(h), f.fillRect(0, 0, o, r));
    const y = new OffscreenCanvas(o, r).getContext("2d");
    if (!y) return;
    y.drawImage(p.canvas, n, s, o, r, 0, 0, o, r), y.globalCompositeOperation = "source-in", y.fillStyle = k(u), y.fillRect(0, 0, o, r), f.drawImage(y.canvas, 0, 0);
    const b = this.pixmaps.get(e);
    if (b) {
      b.ctx.drawImage(m, 0, 0, o, r, a, c, o, r);
      return;
    }
    this.host.renderer.blitImageToWindow(e, a, c, m, 0, 0, o, r);
  }
  /** XPutImage: blit a raw pixel buffer (ZPixmap, RGBA-ish) or 1-bit
   *  bitmap (XYBitmap) into a Drawable. ZPixmap arrives as 32bpp BGRA in
   *  memory order on little-endian wasm (format0 is LSBFirst, per
   *  display_init.c). We reorder into RGBA for ImageData. XYBitmap treats each
   *  set bit as gc->foreground, unset as gc->background. */
  onPutImage(t, e, n, s, o, r, a, c, l, u, h) {
    if (s <= 0 || o <= 0) return;
    const d = new OffscreenCanvas(s, o), p = d.getContext("2d");
    if (!p) return;
    const m = p.createImageData(s, o), f = m.data;
    if (r === 0 || a === 1) {
      const b = r === 0 && (this.pixmaps.get(t)?.depth ?? 0) === 1, _ = u >> 16 & 255, $ = u >> 8 & 255, g = u & 255, w = h >> 16 & 255, x = h >> 8 & 255, v = h & 255;
      for (let C = 0; C < o; C++)
        for (let S = 0; S < s; S++) {
          const T = (l[C * c + (S >> 3)] ?? 0) >> (S & 7) & 1, P = (C * s + S) * 4;
          b ? (f[P] = 0, f[P + 1] = 0, f[P + 2] = 0, f[P + 3] = T ? 255 : 0) : T ? (f[P] = _, f[P + 1] = $, f[P + 2] = g, f[P + 3] = 255) : (f[P] = w, f[P + 1] = x, f[P + 2] = v, f[P + 3] = 255);
        }
    } else
      for (let b = 0; b < o; b++) {
        const _ = b * c, $ = b * s * 4;
        for (let g = 0; g < s; g++) {
          const w = _ + g * 4, x = $ + g * 4;
          f[x] = l[w + 2] ?? 0, f[x + 1] = l[w + 1] ?? 0, f[x + 2] = l[w] ?? 0, f[x + 3] = l[w + 3] ?? 255;
        }
      }
    p.putImageData(m, 0, 0);
    const y = this.pixmaps.get(t);
    if (y) {
      y.ctx.drawImage(d, 0, 0, s, o, e, n, s, o);
      return;
    }
    this.host.renderer.blitImageToWindow(t, e, n, d, 0, 0, s, o);
  }
  /* -- Pixmap drawing helpers -------------------------------------------- */
  /** Depth-1 pixmaps treat foreground==0 as "bit off" (transparent) and
   *  anything else as "bit on" (opaque). Color pixmaps paint the value
   *  directly as RGB. */
  paintPixmapFillRect(t, e, n, s, o, r) {
    if (t.depth === 1 && r === 0) {
      t.ctx.clearRect(e, n, s, o);
      return;
    }
    t.ctx.fillStyle = k(r), t.ctx.fillRect(e, n, s, o);
  }
  paintPixmapArc(t, e, n, s, o, r, a, c, l) {
    t.ctx.save(), t.depth === 1 && c === 0 ? (t.ctx.globalCompositeOperation = "destination-out", t.ctx.fillStyle = "#000") : l === null ? t.ctx.fillStyle = k(c) : (t.ctx.strokeStyle = k(c), t.ctx.lineWidth = l || 1), dt(t.ctx, e, n, s, o, r, a), l === null ? t.ctx.fill() : t.ctx.stroke(), t.ctx.restore();
  }
  paintPixmapLine(t, e, n, s, o, r, a) {
    t.ctx.save();
    const c = a || 1;
    if (e === s && n === o && c > 1) {
      t.depth === 1 && r === 0 ? (t.ctx.globalCompositeOperation = "destination-out", t.ctx.fillStyle = "#000") : t.ctx.fillStyle = k(r), t.ctx.beginPath(), t.ctx.arc(e, n, c / 2, 0, Math.PI * 2), t.ctx.fill(), t.ctx.restore();
      return;
    }
    if (e === s || n === o) {
      t.depth === 1 && r === 0 ? (t.ctx.globalCompositeOperation = "destination-out", t.ctx.fillStyle = "#000") : t.ctx.fillStyle = k(r);
      let l, u, h, d;
      n === o ? (l = Math.min(e, s), h = Math.abs(s - e) + 1, u = n - (c - 1 >> 1), d = c) : (u = Math.min(n, o), d = Math.abs(o - n) + 1, l = e - (c - 1 >> 1), h = c), t.ctx.fillRect(l, u, h, d);
    } else
      t.depth === 1 && r === 0 ? (t.ctx.globalCompositeOperation = "destination-out", t.ctx.strokeStyle = "#000") : t.ctx.strokeStyle = k(r), t.ctx.lineWidth = c, t.ctx.beginPath(), t.ctx.moveTo(e, n), t.ctx.lineTo(s, o), t.ctx.stroke();
    t.ctx.restore();
  }
  paintPixmapPolygon(t, e, n) {
    if (e.length < 3) return;
    t.ctx.save(), t.depth === 1 && n === 0 ? (t.ctx.globalCompositeOperation = "destination-out", t.ctx.fillStyle = "#000") : t.ctx.fillStyle = k(n), t.ctx.beginPath();
    const s = e[0];
    t.ctx.moveTo(s.x, s.y);
    for (let o = 1; o < e.length; o++) {
      const r = e[o];
      t.ctx.lineTo(r.x, r.y);
    }
    t.ctx.closePath(), t.ctx.fill(), t.ctx.restore();
  }
  paintPixmapPoints(t, e, n) {
    if (e.length !== 0) {
      t.ctx.save(), t.depth === 1 && n === 0 ? (t.ctx.globalCompositeOperation = "destination-out", t.ctx.fillStyle = "#000") : t.ctx.fillStyle = k(n);
      for (const s of e) t.ctx.fillRect(s.x, s.y, 1, 1);
      t.ctx.restore();
    }
  }
  paintPixmapString(t, e, n, s, o, r, a, c) {
    if (o.length !== 0) {
      if (t.ctx.save(), t.ctx.font = s, t.ctx.textBaseline = "alphabetic", t.ctx.textAlign = "left", c) {
        const l = t.ctx.measureText(o), u = l.fontBoundingBoxAscent ?? l.actualBoundingBoxAscent ?? 10, h = l.fontBoundingBoxDescent ?? l.actualBoundingBoxDescent ?? 2;
        t.depth === 1 && a === 0 ? (t.ctx.save(), t.ctx.globalCompositeOperation = "destination-out", t.ctx.fillStyle = "#000", t.ctx.fillRect(e, n - u, l.width, u + h), t.ctx.restore()) : (t.ctx.fillStyle = k(a), t.ctx.fillRect(e, n - u, l.width, u + h));
      }
      t.depth === 1 && r === 0 ? (t.ctx.globalCompositeOperation = "destination-out", t.ctx.fillStyle = "#000") : t.ctx.fillStyle = k(r), t.ctx.fillText(o, e, n), t.ctx.restore();
    }
  }
}
const _n = 0, jt = {
  /* Top row */
  Escape: 9,
  F1: 67,
  F2: 68,
  F3: 69,
  F4: 70,
  F5: 71,
  F6: 72,
  F7: 73,
  F8: 74,
  F9: 75,
  F10: 76,
  F11: 95,
  F12: 96,
  F13: 191,
  F14: 192,
  F15: 193,
  F16: 194,
  F17: 195,
  F18: 196,
  F19: 197,
  F20: 198,
  F21: 199,
  F22: 200,
  F23: 201,
  F24: 202,
  PrintScreen: 107,
  ScrollLock: 78,
  Pause: 127,
  /* Digit row */
  Backquote: 49,
  Digit1: 10,
  Digit2: 11,
  Digit3: 12,
  Digit4: 13,
  Digit5: 14,
  Digit6: 15,
  Digit7: 16,
  Digit8: 17,
  Digit9: 18,
  Digit0: 19,
  Minus: 20,
  Equal: 21,
  Backspace: 22,
  Insert: 118,
  Home: 110,
  PageUp: 112,
  NumLock: 77,
  /* QWERTY row */
  Tab: 23,
  KeyQ: 24,
  KeyW: 25,
  KeyE: 26,
  KeyR: 27,
  KeyT: 28,
  KeyY: 29,
  KeyU: 30,
  KeyI: 31,
  KeyO: 32,
  KeyP: 33,
  BracketLeft: 34,
  BracketRight: 35,
  Backslash: 51,
  Delete: 119,
  End: 115,
  PageDown: 117,
  /* ASDF row */
  CapsLock: 66,
  KeyA: 38,
  KeyS: 39,
  KeyD: 40,
  KeyF: 41,
  KeyG: 42,
  KeyH: 43,
  KeyJ: 44,
  KeyK: 45,
  KeyL: 46,
  Semicolon: 47,
  Quote: 48,
  Enter: 36,
  /* ZXCV row */
  ShiftLeft: 50,
  IntlBackslash: 94,
  /* ISO 105-key extra key, near LShift */
  KeyZ: 52,
  KeyX: 53,
  KeyC: 54,
  KeyV: 55,
  KeyB: 56,
  KeyN: 57,
  KeyM: 58,
  Comma: 59,
  Period: 60,
  Slash: 61,
  IntlRo: 97,
  /* Japanese 109-key extra (\ near RShift) */
  ShiftRight: 62,
  ArrowUp: 111,
  /* Bottom row */
  ControlLeft: 37,
  MetaLeft: 133,
  AltLeft: 64,
  Space: 65,
  AltRight: 108,
  MetaRight: 134,
  ContextMenu: 135,
  ControlRight: 105,
  ArrowLeft: 113,
  ArrowDown: 116,
  ArrowRight: 114,
  /* Numpad */
  NumpadDivide: 106,
  NumpadMultiply: 63,
  NumpadSubtract: 82,
  NumpadAdd: 86,
  NumpadEnter: 104,
  NumpadDecimal: 91,
  Numpad0: 90,
  Numpad1: 87,
  Numpad2: 88,
  Numpad3: 89,
  Numpad4: 83,
  Numpad5: 84,
  Numpad6: 85,
  Numpad7: 79,
  Numpad8: 80,
  Numpad9: 81,
  NumpadEqual: 125,
  /* IME composition keys (Japanese / Korean / Chinese keyboards) */
  Convert: 100,
  NonConvert: 102,
  KanaMode: 101,
  Lang1: 130,
  /* Hangul */
  Lang2: 131,
  /* Hanja */
  Lang3: 132,
  /* Katakana */
  Lang4: 133,
  /* Hiragana */
  IntlYen: 133,
  /* Media / browser keys (when present) */
  VolumeMute: 121,
  VolumeDown: 122,
  VolumeUp: 123,
  MediaPlayPause: 172,
  MediaStop: 174,
  MediaTrackNext: 171,
  MediaTrackPrevious: 173,
  Power: 124
}, Sn = {
  Enter: 65293,
  // XK_Return
  Tab: 65289,
  // XK_Tab
  Backspace: 65288,
  // XK_BackSpace
  Escape: 65307,
  // XK_Escape
  Delete: 65535,
  // XK_Delete
  Insert: 65379,
  // XK_Insert
  Home: 65360,
  // XK_Home
  End: 65367,
  // XK_End
  PageUp: 65365,
  // XK_Page_Up
  PageDown: 65366,
  // XK_Page_Down
  ArrowLeft: 65361,
  // XK_Left
  ArrowUp: 65362,
  // XK_Up
  ArrowRight: 65363,
  // XK_Right
  ArrowDown: 65364,
  // XK_Down
  CapsLock: 65509,
  // XK_Caps_Lock
  NumLock: 65407,
  // XK_Num_Lock
  ScrollLock: 65300,
  // XK_Scroll_Lock
  Pause: 65299,
  // XK_Pause
  PrintScreen: 65301,
  // XK_Sys_Req / Print
  Shift: 65505,
  // XK_Shift_L
  Control: 65507,
  // XK_Control_L
  Alt: 65513,
  // XK_Alt_L
  AltGraph: 65027,
  // XK_ISO_Level3_Shift
  Meta: 65515,
  // XK_Super_L
  ContextMenu: 65383,
  // XK_Menu
  F1: 65470,
  F2: 65471,
  F3: 65472,
  F4: 65473,
  F5: 65474,
  F6: 65475,
  F7: 65476,
  F8: 65477,
  F9: 65478,
  F10: 65479,
  F11: 65480,
  F12: 65481,
  F13: 65482,
  F14: 65483,
  F15: 65484,
  F16: 65485,
  F17: 65486,
  F18: 65487,
  F19: 65488,
  F20: 65489,
  F21: 65490,
  F22: 65491,
  F23: 65492,
  F24: 65493
};
function kt(i) {
  const t = Sn[i.key];
  if (t !== void 0) return t;
  if (i.key.length === 1) {
    const e = i.key.charCodeAt(0);
    return e >= 32 && e <= 255 ? e : 16777216 | e;
  }
  return _n;
}
function _t(i) {
  return jt[i.code] ?? 0;
}
const Mn = 1, Cn = 2, Wn = 4, Pn = 8, Rn = 64, Fn = 256, En = 512, Bn = 1024, On = 2048, $n = 4096;
function I(i) {
  let t = 0;
  if (i.shiftKey && (t |= Mn), i.ctrlKey && (t |= Wn), i.altKey && (t |= Pn), i.metaKey && (t |= Rn), i.getModifierState("CapsLock") && (t |= Cn), i instanceof MouseEvent) {
    const e = i.buttons;
    e & 1 && (t |= Fn), e & 4 && (t |= En), e & 2 && (t |= Bn), e & 8 && (t |= On), e & 16 && (t |= $n);
  }
  return t;
}
class Dn {
  constructor(t) {
    this.host = t, this.pointerX = this.host.canvas.cssWidth / 2 | 0, this.pointerY = this.host.canvas.cssHeight / 2 | 0, this.host.canvas.headless || this.attachDom();
  }
  pointerX;
  pointerY;
  /** Last window that received a ButtonPress, by connection id. Key
   *  events route here until another ButtonPress moves focus. */
  focusedWindow = null;
  /** Bridged from any client's XSetInputFocus call. The WM (twm) issues
   *  XSetInputFocus on the inner client window after click-to-raise to
   *  hand keyboard control off to the app, but that call only updates
   *  the WM's own Display struct; without this hook the host's
   *  focusedWindow stays pointed at the WM's frame and key events keep
   *  going to the WM. None / PointerRoot reset us to "no override".
   *  Whenever this is non-null and resolves to a known window, it wins
   *  over the press-driven focusedWindow. */
  explicitFocus = null;
  /** Module that owns the current implicit pointer grab.  Set by the C side
   *  via onImplicitGrabStart bridge (called from em_x11_push_button_event on
   *  ButtonPress); cleared by onImplicitGrabEnd (called on final
   *  ButtonRelease or grab teardown).  Used by pushMouseMove + deliverButton
   *  to route motion and release events to the grabbing module even when the
   *  pointer is outside all mapped windows. */
  implicitDragModule = null;
  /** XGrabPointer cursor override. While non-null this CSS cursor is
   *  shown everywhere on the canvas, replacing the per-window
   *  XDefineCursor resolution -- twm needs this so MoveCursor /
   *  ResizeCursor stay visible during a drag even as the pointer
   *  crosses other windows. Cleared by XUngrabPointer. */
  grabCursor = null;
  /** Worker-mode callback: when set, applyCursorFor() sends the resolved
   *  CSS cursor here instead of writing el.style.cursor (which doesn't
   *  exist on an OffscreenCanvas). The callback typically posts a
   *  message to the main thread where the visible canvas lives. */
  cursorRemote = null;
  /** Active pointer grab: while non-null, every button + motion event
   *  routes to this module instead of going through passive grab /
   *  subscriber lookup. Mirrors the xserver ActivateGrab path. Set by
   *  the C-side XGrabPointer bridge; cleared by XUngrabPointer. */
  activePointerGrab = null;
  /** DOM listeners attached by attachDom(), recorded so dispose() can
   *  remove them. Without this, recreating a Host (HMR, multi-canvas
   *  test harness) leaks the previous Host through closure refs. */
  domListeners = [];
  getPointerXY() {
    return { x: this.pointerX, y: this.pointerY };
  }
  /** Re-resolve the cursor for the window currently under the pointer.
   *  Called by WindowManager.onSetCursor so XDefineCursor takes effect
   *  even when the pointer is not moving (twm sets several cursors at
   *  startup before the user touches the mouse). */
  refreshCanvasCursor() {
    const t = this.host.renderer.findWindowAt(this.pointerX, this.pointerY);
    this.applyCursorFor(t);
  }
  /** XGrabPointer cursor override. cursorXid=0 clears the grab and
   *  reverts to the per-window cursor under the current pointer
   *  position. Called from XGrabPointer / XUngrabPointer. */
  setGrabCursor(t) {
    this.grabCursor = t === 0 ? null : Xt(t), this.refreshCanvasCursor();
  }
  /** Install a worker→main bridge for cursor changes. In headless mode
   *  (OffscreenCanvas, worker), the resolved CSS cursor is sent to this
   *  callback instead of being written to el.style.cursor. Typically
   *  wired to postMessage a 'cursorChange' to the main thread. */
  setCursorRemote(t) {
    this.cursorRemote = t;
  }
  /** Install an active pointer grab on behalf of the wasm process
   *  identified by `connId`. Until cleared, all button + motion events
   *  route to that connection regardless of which window the pointer
   *  is over. */
  setActivePointerGrab(t, e) {
    const n = this.moduleForConn(t);
    if (!n) {
      console.warn(
        `em-x11: XGrabPointer on window ${e >>> 0} but conn ${t} has no bound Module. Grab silently dropped. This is expected during early bootstrap but indicates a timing bug if seen during interactive use.`
      );
      return;
    }
    this.activePointerGrab = { window: e, module: n };
  }
  clearActivePointerGrab() {
    this.activePointerGrab && (this.implicitDragModule = null), this.activePointerGrab = null, this.grabCursor = null, this.refreshCanvasCursor();
  }
  /** Drop every input-routing slot pointing at the closed connection's
   *  Module. Without this, F_RESTART's kill+respawn leaves the active
   *  pointer grab (twm holds one while a menu is up), the implicit drag
   *  grab from the menu click, or the keyboard focus pointing at the
   *  dead Module -- every subsequent ccall lands in unloaded wasm code
   *  and the canvas appears frozen. Resolution by *Module identity*
   *  rather than connId, because windows owned by the dead conn are
   *  destroyed before this runs so focusedWindow's owner is already
   *  gone. */
  forgetConnection(t) {
    this.activePointerGrab && this.activePointerGrab.module === t && (this.activePointerGrab = null, this.grabCursor = null, this.implicitDragModule = null), this.implicitDragModule === t && (this.implicitDragModule = null), this.focusedWindow !== null && this.host.connection.connOf(this.focusedWindow) === void 0 && (this.focusedWindow = null), this.explicitFocus !== null && this.host.connection.connOf(this.explicitFocus) === void 0 && (this.explicitFocus = null);
  }
  /** Walk `winId`'s parent chain in the renderer tree and pick the
   *  nearest ancestor with a non-null `cursor`. Mirrors X server cursor
   *  inheritance (xserver/dix/cursor.c::CheckCursorConfinement walks
   *  toward root until it finds a window with a cursor set). */
  applyCursorFor(t) {
    let e = "default";
    if (this.grabCursor)
      e = this.grabCursor;
    else if (t !== null) {
      let s = this.host.renderer.windows.get(t);
      for (; s; ) {
        if (s.cursor) {
          e = s.cursor;
          break;
        }
        if (s.parent === 0) break;
        s = this.host.renderer.windows.get(s.parent);
      }
    }
    if (this.host.canvas.headless) {
      this.cursorRemote?.(e);
      return;
    }
    const n = this.host.canvas.element;
    n.style.cursor !== e && (n.style.cursor = e);
  }
  /* -- public input feed (used by both paths) ---------------------------- */
  /** Update cached pointer position. xeyes & friends poll this from
   *  Tcl/Xt timers; XQueryPointer reads it without a hit test. */
  setPointer(t, e) {
    this.pointerX = t | 0, this.pointerY = e | 0;
  }
  pushMouseDown(t) {
    this.deliverButton(X, t);
  }
  pushMouseUp(t) {
    this.deliverButton(st, t);
  }
  /** Translate a browser WheelEvent into paired X11 ButtonPress+ButtonRelease.
   *  Classic X11 maps scroll to Button4 (up) and Button5 (down). Each
   *  wheel "tick" produces one immediate press-then-release pair — no
   *  separate release event, since the wheel has no held state. */
  pushWheel(t) {
    const e = t.deltaY < 0 ? 4 : 5;
    this.pushMouseDown({ x: t.x, y: t.y, button: e, modifiers: t.modifiers }), this.pushMouseUp({ x: t.x, y: t.y, button: e, modifiers: t.modifiers });
  }
  pushMouseMove(t) {
    this.setPointer(t.x, t.y);
    const e = this.host.renderer.findWindowAt(t.x, t.y);
    this.applyCursorFor(e);
    const n = this.activePointerGrab?.module ?? this.implicitDragModule ?? (e !== null ? this.moduleForWindow(e) : null);
    if (L()?.traceMotion) {
      const c = this.activePointerGrab ? "activeGrab" : this.implicitDragModule ? "dragModule" : e !== null ? "win" : "NONE";
      console.log(
        `[mot] (${t.x}, ${t.y}) win=${e} route=${c} module=${n ? "Y" : "N"}`
      );
    }
    if (!n) return;
    const s = e ?? 0, o = s !== 0 ? this.host.getWindowAbsOrigin(s) : null, r = o ? t.x - o.ax : t.x, a = o ? t.y - o.ay : t.y;
    n.ccall(
      "em_x11_push_motion_event",
      null,
      ["number", "number", "number", "number", "number", "number"],
      [s, r, a, t.x, t.y, t.modifiers]
    );
  }
  pushKey(t, e) {
    const n = this.focusedWindow !== null ? this.focusedWindow : this.explicitFocus;
    if (n === null) return;
    const s = this.moduleForWindow(n);
    s && (e.keysym === 0 && e.keycode === 0 && (!e.text || e.text.length === 0) || (s.ccall(
      "em_x11_set_pending_key_text",
      null,
      ["string"],
      [e.text ?? ""]
    ), s.ccall(
      "em_x11_push_key_event_kc",
      null,
      ["number", "number", "number", "number", "number", "number", "number"],
      [t, n, e.keycode, e.keysym, e.modifiers, 0, 0]
    )));
  }
  /** Synthetic text-only KeyPress used by the hidden-textarea overlay
   *  for IME composition results, paste, and other beforeinput sources
   *  that don't have a useful keysym. Sends a paired KeyPress/KeyRelease
   *  carrying the same UTF-8 bytes -- Tk's tkUnixKey.c only acts on
   *  KeyPress, but bindings on <KeyRelease> are still legal so we keep
   *  them paired for symmetry. */
  pushTextKey(t) {
    if (!t) return;
    const e = this.focusedWindow !== null ? this.focusedWindow : this.explicitFocus;
    if (e === null) return;
    const n = this.moduleForWindow(e);
    n && (n.ccall("em_x11_set_pending_key_text", null, ["string"], [t]), n.ccall(
      "em_x11_push_key_event_kc",
      null,
      ["number", "number", "number", "number", "number", "number", "number"],
      [pt, e, 0, 0, 0, 0, 0]
    ), n.ccall("em_x11_set_pending_key_text", null, ["string"], [""]), n.ccall(
      "em_x11_push_key_event_kc",
      null,
      ["number", "number", "number", "number", "number", "number", "number"],
      [mt, e, 0, 0, 0, 0, 0]
    ));
  }
  /* -- Inline preedit bridges (xim_bridge.c) ------------------------------------ */
  /** compositionstart: begin inline preedit on the focused widget. */
  pushPreeditStart(t) {
    const e = this.moduleForWindow(t);
    e && e.ccall("em_x11_xim_preedit_start", null, ["number"], [t]);
  }
  /** compositionupdate: deliver composing text to Tk's preedit draw callback.
   *  caret is the cursor position within the preedit string (character offset).
   *  chgFirst/chgLength indicate the changed range (0/full-length = redraw all). */
  pushPreeditDraw(t, e, n, s, o) {
    const r = this.moduleForWindow(t);
    r && r.ccall(
      "em_x11_xim_preedit_draw",
      null,
      ["number", "string", "number", "number", "number"],
      [t, e, n, s, o]
    );
  }
  /** compositionend: clear inline preedit and fire done callback. */
  pushPreeditDone(t) {
    const e = this.moduleForWindow(t);
    e && e.ccall("em_x11_xim_preedit_done", null, ["number"], [t]);
  }
  /** Bridged from XSetInputFocus on any module. None (0) / PointerRoot (1)
   *  clear the explicit override and let press-driven focus take over.
   *  XSetInputFocus is an intentional focus change (WM hand-off, Motif
   *  menu posting) that must override the press-driven focusedWindow —
   *  without clearing it, arrow keys in posted Motif menus route to the
   *  menu bar RowColumn (which has no arrow-key translations) instead of
   *  the MenuShell/popup RowColumn that does. */
  setExplicitFocus(t) {
    if (t === 0 || t === 1) {
      this.explicitFocus = null;
      return;
    }
    this.explicitFocus = t, this.focusedWindow = null;
  }
  pushKeyDown(t) {
    this.pushKey(pt, t);
  }
  pushKeyUp(t) {
    this.pushKey(mt, t);
  }
  /* -- internal --------------------------------------------------------- */
  deliverButton(t, e) {
    this.setPointer(e.x, e.y);
    const n = this.host.renderer.findWindowAt(e.x, e.y), s = 1 << 7 + e.button, o = t === X ? e.modifiers & ~s : e.modifiers | s, r = !!L()?.traceButton;
    if (r && console.log(
      `[btn] type=${t} (${e.x}, ${e.y}) target=${n} button=${e.button} mods=0x${e.modifiers.toString(16)} x11State=0x${o.toString(16)}`
    ), n === null) {
      if (t !== st) return;
      if (this.activePointerGrab) {
        const m = this.activePointerGrab;
        m.module && m.module.ccall(
          "em_x11_push_button_event",
          null,
          ["number", "number", "number", "number", "number", "number", "number", "number"],
          [t, 0, e.x, e.y, e.x, e.y, e.button, o]
        );
      } else this.implicitDragModule && this.implicitDragModule.ccall(
        "em_x11_push_button_event",
        null,
        ["number", "number", "number", "number", "number", "number", "number", "number"],
        [t, 0, e.x, e.y, e.x, e.y, e.button, o]
      );
      return;
    }
    if (this.activePointerGrab) {
      const m = this.activePointerGrab, f = this.host.getWindowAbsOrigin(n), y = f ? e.x - f.ax : e.x, b = f ? e.y - f.ay : e.y;
      t === X && e.button < 4 && (this.focusedWindow = m.window), m.module.ccall(
        "em_x11_push_button_event",
        null,
        ["number", "number", "number", "number", "number", "number", "number", "number"],
        [t, n, y, b, e.x, e.y, e.button, o]
      );
      return;
    }
    let a, c = null, l = !1;
    if (t === X) {
      const m = this.host.grabs.lookup(n, e.button, o);
      if (m !== null)
        a = m, l = !0;
      else {
        const f = this.host.events.findSubscriberFor(n, Qt);
        r && console.log(
          `  subscriber lookup -> ${f ? `win=${f.winId} conn=${f.connId}` : "null"}`
        ), f ? (a = n, c = f.connId) : (a = n, c = this.host.connection.connOf(n) ?? null);
      }
    } else {
      if (a = n, this.implicitDragModule) {
        const f = this.host.getWindowAbsOrigin(a), y = f ? e.x - f.ax : e.x, b = f ? e.y - f.ay : e.y;
        this.implicitDragModule.ccall(
          "em_x11_push_button_event",
          null,
          ["number", "number", "number", "number", "number", "number", "number", "number"],
          [t, a, y, b, e.x, e.y, e.button, o]
        );
        return;
      }
      const m = this.host.events.findSubscriberFor(n, Jt);
      m ? (a = n, c = m.connId) : c = this.host.connection.connOf(n) ?? null;
    }
    const u = l ? this.moduleForWindow(a) : c !== null ? this.moduleForConn(c) : null;
    if (!u) {
      r && console.log("  no module for delivery, dropping");
      return;
    }
    const h = this.host.getWindowAbsOrigin(a), d = h ? e.x - h.ax : e.x, p = h ? e.y - h.ay : e.y;
    if (t === X && e.button < 4) {
      const m = this.host.events.findSubscriberFor(n, qt);
      this.focusedWindow = m?.winId ?? a, this.explicitFocus = null;
      const f = this.moduleForWindow(this.focusedWindow);
      f && f.ccall("em_x11_set_focus_window", null, ["number"], [this.focusedWindow]);
    }
    u.ccall(
      "em_x11_push_button_event",
      null,
      ["number", "number", "number", "number", "number", "number", "number", "number"],
      [t, a, d, p, e.x, e.y, e.button, o]
    );
  }
  /** Resolve the Module for a connection id directly. Used by the
   *  subscriber-propagation path -- once findSubscriberFor returns a
   *  connId, we already know who to talk to without going through the
   *  window-owner mapping. */
  moduleForConn(t) {
    if (t === 0) {
      for (const n of this.host.connection.values())
        if (n.module) return n.module;
      return null;
    }
    return this.host.connection.get(t)?.module ?? null;
  }
  /** Resolve the Module that owns a window. Returns null if the window
   *  isn't tracked, if the owning connection has no Module (legacy
   *  headless case), or if the connection was closed.
   *
   *  Host-owned windows (conn_id=0, currently just the shared root)
   *  have no "owner" Module. As a temporary fallback we route their
   *  events to the first real connection -- which in the session-demo
   *  launch convention is twm, the window manager. A future step will
   *  replace this with an XSelectInput subscription table on the Host
   *  side so MapRequest / SubstructureRedirect events are dispatched
   *  to the actual holder(s), not a positional heuristic. */
  moduleForWindow(t) {
    const e = this.host.connection.connOf(t);
    if (e === void 0) return null;
    if (e === 0) {
      for (const s of this.host.connection.values())
        if (s.module) return s.module;
      return null;
    }
    return this.host.connection.get(e)?.module ?? null;
  }
  /* -- DOM attachment (legacy / main-thread path) ----------------------- */
  attachDom() {
    const t = this.host.canvas.element, e = (s, o, r) => {
      s.addEventListener(o, r), this.domListeners.push({ target: s, type: o, handler: r });
    };
    e(window, "mousemove", (s) => {
      const o = s, r = t.getBoundingClientRect();
      this.setPointer(o.clientX - r.left, o.clientY - r.top);
    }), e(t, "mousedown", (s) => {
      const o = s, { x: r, y: a } = this.cssPoint(o, t);
      this.pushMouseDown({ x: r, y: a, button: o.button + 1, modifiers: I(o) });
    }), e(window, "mouseup", (s) => {
      const o = s, { x: r, y: a } = this.cssPoint(o, t);
      this.pushMouseUp({ x: r, y: a, button: o.button + 1, modifiers: I(o) });
    }), e(t, "mouseleave", (s) => {
      const o = s, { x: r, y: a } = this.cssPoint(o, t), c = I(o), l = (u, h) => {
        u.ccall(
          "em_x11_push_button_event",
          null,
          ["number", "number", "number", "number", "number", "number", "number", "number"],
          [st, h, r, a, r, a, 1, c]
        );
      };
      this.activePointerGrab?.module && l(this.activePointerGrab.module, this.activePointerGrab.window), this.implicitDragModule && this.implicitDragModule !== this.activePointerGrab?.module && l(this.implicitDragModule, 0);
    }), e(t, "mousemove", (s) => {
      const o = s, { x: r, y: a } = this.cssPoint(o, t);
      this.pushMouseMove({ x: r, y: a, modifiers: I(o) });
    }), e(t, "contextmenu", (s) => s.preventDefault());
    const n = (s) => {
      const o = s;
      if (o.deltaY === 0) return;
      o.preventDefault();
      const { x: r, y: a } = this.cssPoint(o, t);
      this.pushWheel({ x: r, y: a, modifiers: I(o), deltaY: o.deltaY });
    };
    t.addEventListener("wheel", n, { passive: !1 }), this.domListeners.push({ target: t, type: "wheel", handler: n }), e(t, "mousedown", (s) => {
      const o = this.host.textInput.element, r = o !== null;
      if (r && document.activeElement === o)
        s.preventDefault();
      else if (r)
        try {
          o.focus({
            preventScroll: !0
          });
        } catch {
          o.focus();
        }
      else
        t.focus(), setTimeout(() => {
          if (this.host.canvas.headless) return;
          const a = document.activeElement, c = this.host.textInput.element;
          a !== t && (c === null || a !== c) && t.focus();
        }, 0);
    }), e(window, "keydown", (s) => {
      const o = s, r = document.activeElement, a = this.host.textInput.element, c = r === t || a !== null && r === a;
      if (o.isComposing || o.key === "Process") return;
      c && o.preventDefault();
      const l = o.key.length === 1 ? o.key : "", u = {
        keysym: kt(o),
        keycode: _t(o),
        modifiers: I(o),
        hasFocus: c,
        text: l
      };
      this.pushKeyDown(u);
    }), e(window, "keyup", (s) => {
      const o = s, r = document.activeElement, a = this.host.textInput.element, c = r === t || a !== null && r === a;
      o.isComposing || o.key === "Process" || (c && o.preventDefault(), this.pushKeyUp({
        keysym: kt(o),
        keycode: _t(o),
        modifiers: I(o),
        hasFocus: c,
        text: ""
      }));
    });
  }
  /** Detach every DOM listener attachDom() registered. Idempotent;
   *  callers (HMR teardown, multi-Host test harnesses) invoke after
   *  the owning Host is no longer used so the listener closures stop
   *  pinning the previous `this`. */
  dispose() {
    for (const { target: t, type: e, handler: n } of this.domListeners)
      t.removeEventListener(e, n);
    this.domListeners = [];
  }
  cssPoint(t, e) {
    const n = e.getBoundingClientRect();
    return { x: t.clientX - n.left, y: t.clientY - n.top };
  }
}
const rt = 0, U = 32768, at = 255;
class Ln {
  constructor(t) {
    this.host = t;
  }
  /** windowId -> list of passive grabs registered on it. Order doesn't
   *  matter: at most one (button, mod) tuple per window is meaningful;
   *  duplicates from XGrabButton replace earlier entries. */
  byWindow = /* @__PURE__ */ new Map();
  /** XGrabButton -> install passive grab. Replace any existing entry
   *  with the same (button, modifiers) pair on the same window
   *  (xorg's CheckGrabValues-like semantics: re-grab updates). */
  add(t, e, n, s, o, r, a, c, l) {
    const u = n === U ? U : n & at, h = this.byWindow.get(t) ?? [], d = h.findIndex(
      (m) => m.button === e && m.modifiers === u
    ), p = {
      window: t,
      button: e,
      modifiers: u,
      ownerEvents: s,
      eventMask: o,
      pointerMode: r,
      keyboardMode: a,
      confineTo: c,
      cursor: l
    };
    d >= 0 ? h[d] = p : h.push(p), this.byWindow.set(t, h);
  }
  /** XUngrabButton -> remove matching entry. AnyButton/AnyModifier here
   *  also act as wildcards (xorg matches the same way). */
  remove(t, e, n) {
    const s = this.byWindow.get(t);
    if (!s) return;
    const o = n === U ? U : n & at, r = s.filter(
      (a) => !((e === rt || a.button === e) && (o === U || a.modifiers === o))
    );
    r.length === 0 ? this.byWindow.delete(t) : this.byWindow.set(t, r);
  }
  /** Drop every grab a destroyed window held. Called from
   *  WindowManager.onDestroy; xorg cleans up the same way via
   *  FreeAllAttachedGrabs. */
  forgetWindow(t) {
    this.byWindow.delete(t);
  }
  /** Walk from `target` up the parent chain looking for the deepest
   *  matching grab. Mirrors CheckPassiveGrabsOnWindow + the implicit
   *  "first ancestor with a matching grab wins" rule. Returns the grab
   *  window's id, or null when no ancestor has a matching grab.
   *
   *  Why deepest-first: twm grabs both root (for the menu) and every
   *  frame (for click-to-raise). Clicking inside an application -- whose
   *  hit chain is `client < frame < root` -- must give the click to the
   *  frame, not the root. CheckPassiveGrabsOnWindow walks
   *  pWin->parent->parent->... but starts from the original event window,
   *  so the first hit IS the deepest. We replicate that order here. */
  lookup(t, e, n) {
    const s = n & at;
    let o = t;
    for (; o !== null && o !== 0; ) {
      const r = this.byWindow.get(o);
      if (r)
        for (const a of r) {
          const c = a.button === rt || a.button === e, l = a.modifiers === U || a.modifiers === s;
          if (c && l) return o;
        }
      o = this.parentOf(o);
    }
    return null;
  }
  parentOf(t) {
    const e = this.host.renderer.windows.get(t);
    return e ? e.parent === 0 ? null : e.parent : null;
  }
  /** Dump every registered grab. Publish the session to
   *  globalThis and call from DevTools: `app.debug.dumpGrabs()`.
   *  If the table is empty, twm never registered its grabs
   *  (or our XGrabButton stub still wins). */
  dump() {
    const t = [...this.byWindow.values()].reduce((e, n) => e + n.length, 0);
    console.log(`[grabs] ${t} entries on ${this.byWindow.size} windows`);
    for (const [e, n] of this.byWindow)
      for (const s of n) {
        const o = s.button === rt ? "AnyButton" : `b${s.button}`, r = s.modifiers === U ? "AnyModifier" : `0x${s.modifiers.toString(16)}`;
        console.log(
          `  win=${e} ${o} mods=${r} ownerEvents=${s.ownerEvents} mask=0x${s.eventMask.toString(16)}`
        );
      }
  }
}
class An {
  renderer;
  contexts = /* @__PURE__ */ new Map();
  nextId = 1;
  constructor(t) {
    this.renderer = t;
  }
  /** glXCreateContext -> allocate the OffscreenCanvas + target string.
   *  The EM_JS bridge that calls this is responsible for
   *  Module.specialHTMLTargets[targetId] = canvas (so emscripten's
   *  WebGL setup, running in the demo wasm, can find it). */
  createContext(t, e) {
    const n = this.nextId++, s = `!em-x11-glx-${n}`, o = Math.max(1, t | 0), r = Math.max(1, e | 0), a = new OffscreenCanvas(o, r);
    return this.contexts.set(n, { id: n, targetId: s, canvas: a, width: o, height: r }), { id: n, targetId: s, canvas: a };
  }
  /** Lookup used by the destroy bridge to clean up Module.specialHTMLTargets. */
  targetIdOf(t) {
    const e = this.contexts.get(t);
    return e ? e.targetId : null;
  }
  destroyContext(t) {
    this.contexts.delete(t);
  }
  /** glXSwapBuffers -> blit the GL OffscreenCanvas into the X window's
   *  2D backing surface. No-op when the drawable isn't a known mapped
   *  window (Pixmap drawables not yet supported). */
  swapBuffers(t, e) {
    const n = this.contexts.get(t);
    if (!n) return;
    const s = this.renderer.windows.get(e >>> 0);
    if (!s) return;
    const o = s.backingCtx;
    o.save(), o.drawImage(n.canvas, 0, 0), o.restore(), s.backingDirty = !0, this.renderer.markDirty();
  }
  /** glXgears reconfigures viewport on ConfigureNotify; we resize the
   *  destination canvas so emscripten's gl draws at the new size. */
  resize(t, e, n) {
    const s = this.contexts.get(t);
    if (!s) return;
    const o = Math.max(1, e | 0), r = Math.max(1, n | 0);
    o === s.width && r === s.height || (s.canvas.width = o, s.canvas.height = r, s.width = o, s.height = r);
  }
}
class Tn {
  constructor(t) {
    if (this.host = t, t.canvas.headless || typeof document > "u")
      return;
    const e = () => this.applyPosition();
    this.moveHandler = e, window.addEventListener("resize", e), window.addEventListener("scroll", e, !0);
  }
  /** The textarea exists only while a widget has XIM focus. Created on
   *  first setFocus after a clearFocus, removed from DOM on clearFocus. */
  el = null;
  focusedWindow = null;
  /** Most recent caret spot (window-local, X11 px). null until the
   *  client calls XSetICValues(XNSpotLocation) at least once. */
  spot = null;
  remote = null;
  /** Window/scroll listeners attached in direct mode, kept so dispose()
   *  can detach them when the owning Host is torn down. Without this,
   *  the closures pin `this` (and thus the previous Host) past teardown. */
  moveHandler = null;
  /** Public accessor so InputBridge can recognise the overlay as a
   *  legitimate focus surface (document.activeElement === overlay
   *  still counts as "focused on the X canvas" for keyboard routing).
   *  Returns null when no widget has IME focus or in remote mode. */
  get element() {
    return this.el;
  }
  /** Tear down DOM state owned by this overlay: detach the resize/scroll
   *  listeners and remove the hidden textarea from the document if it
   *  happens to be present. Safe to call in remote/headless mode.
   *  Idempotent. */
  dispose() {
    this.moveHandler && (window.removeEventListener("resize", this.moveHandler), window.removeEventListener("scroll", this.moveHandler, !0), this.moveHandler = null), this.removeTextarea();
  }
  /** Remote-mode hook. When set, setFocus/setSpot/clearFocus forward
   *  their commands across the wire INSTEAD of touching a local
   *  textarea (there isn't one in worker mode anyway). The host still
   *  computes window-tree origin → absolute pixel translations so the
   *  remote receives ready-to-position screen coordinates. */
  setRemote(t) {
    this.remote = t;
  }
  /* -- Bridge entry points (called from Host facade) ---------------------- */
  setFocus(t) {
    const e = t || null;
    if (!(e === this.focusedWindow && e !== null)) {
      if (this.focusedWindow = e, this.remote) {
        this.focusedWindow ? (this.remote.setFocus(this.focusedWindow), this.notifyRemoteSpot()) : this.remote.clearFocus();
        return;
      }
      if (!(this.host.canvas.headless || typeof document > "u")) {
        if (!this.focusedWindow) {
          this.removeTextarea();
          return;
        }
        this.ensureTextarea(), this.applyPosition(), this.el.value = "";
        try {
          this.el.focus({ preventScroll: !0 });
        } catch {
          this.el.focus();
        }
      }
    }
  }
  clearFocus() {
    if (this.focusedWindow = null, this.remote) {
      this.remote.clearFocus();
      return;
    }
    this.removeTextarea();
  }
  /** Caret moved inside the focused widget. Tk fires this on every
   *  cursor motion in entries / texts. We ignore spots from windows
   *  that aren't the current focus -- Tk pre-sets XNSpotLocation on
   *  every entry whether it's focused or not. */
  setSpot(t, e, n) {
    if (this.spot = { window: t, x: e, y: n }, t === this.focusedWindow) {
      if (this.remote) {
        this.remote.setSpot(t, e, n), this.notifyRemoteSpot();
        return;
      }
      this.applyPosition();
    }
  }
  /* -- Position computation ---------------------------------------------- */
  applyPosition() {
    if (!this.el || this.focusedWindow === null) return;
    const t = this.absoluteCaret();
    if (!t) return;
    const e = this.host.canvas.element;
    if (!e || !(e instanceof HTMLCanvasElement)) return;
    const n = e.getBoundingClientRect(), s = n.width / this.host.canvas.cssWidth, o = n.height / this.host.canvas.cssHeight, r = n.left + t.x * s, a = n.top + t.y * o;
    this.el.style.left = r + "px", this.el.style.top = a + "px";
  }
  notifyRemoteSpot() {
    if (!this.remote) return;
    const t = this.absoluteCaret();
    t && this.remote.positionHint(t.x, t.y);
  }
  /** Window-local spot → root-relative pixels. Returns null if no focus
   *  or the window has no origin (rare race between setFocus and the
   *  first redraw that materialises the window's tree node). */
  absoluteCaret() {
    if (this.focusedWindow === null) return null;
    const t = this.focusedWindow, e = this.host.getWindowAbsOrigin(t);
    if (!e) return null;
    const n = this.spot && this.spot.window === t ? this.spot.x : 0, s = this.spot && this.spot.window === t ? this.spot.y : 0;
    return { x: e.ax + n, y: e.ay + s };
  }
  /* -- Lazy textarea helpers --------------------------------------------- */
  /** Create the textarea and inject it into the DOM. No-op if already
   *  present (consecutive setFocus calls on the same or different window
   *  without an intervening clearFocus). */
  ensureTextarea() {
    if (this.el) return;
    this.el = In(), document.body.appendChild(this.el);
    const t = this;
    Un(
      this.el,
      /* emit (final committed text via pushTextKey) */
      (e) => {
        t.focusedWindow !== null && t.host.devices.pushTextKey(e);
      },
      /* preedit callbacks (inline composition rendering) */
      {
        onStart() {
          t.focusedWindow !== null && (t.remote ? t.remote.preeditStart(t.focusedWindow) : t.host.devices.pushPreeditStart(t.focusedWindow));
        },
        onDraw(e, n, s, o) {
          t.focusedWindow !== null && (t.remote ? t.remote.preeditDraw(t.focusedWindow, e, n, s, o) : t.host.devices.pushPreeditDraw(t.focusedWindow, e, n, s, o));
        },
        onDone() {
          t.focusedWindow !== null && (t.remote ? t.remote.preeditDone(t.focusedWindow) : t.host.devices.pushPreeditDone(t.focusedWindow));
        }
      }
    );
  }
  /** Blur and remove the textarea from the DOM so no hidden element
   *  lingers while the user is not typing into an X11 text widget. */
  removeTextarea() {
    this.el && (this.el.blur(), this.el.remove(), this.el = null);
  }
}
function In() {
  const i = document.createElement("textarea");
  return i.setAttribute("autocapitalize", "off"), i.setAttribute("autocomplete", "off"), i.setAttribute("autocorrect", "off"), i.setAttribute("spellcheck", "false"), i.tabIndex = -1, i.style.position = "fixed", i.style.left = "-9999px", i.style.top = "0px", i.style.width = "1px", i.style.height = "1em", i.style.padding = "0", i.style.margin = "0", i.style.border = "0", i.style.outline = "none", i.style.opacity = "0", i.style.caretColor = "transparent", i.style.pointerEvents = "none", i.style.background = "transparent", i.style.resize = "none", i.style.zIndex = "2147483647", i;
}
function Un(i, t, e) {
  let n = !1;
  i.addEventListener("compositionstart", () => {
    n = !0, e?.onStart();
  }), i.addEventListener("compositionupdate", () => {
    if (!n) return;
    const s = i.value;
    if (!s) return;
    const o = i.selectionStart;
    e?.onDraw(s, o ?? 0, 0, s.length);
  }), i.addEventListener("compositionend", (s) => {
    n = !1, e?.onDone();
    const o = s.data ?? "";
    setTimeout(() => {
      let r = o;
      !r && i.value && (r = i.value), i.value = "";
      try {
        i.setSelectionRange(0, 0);
      } catch {
      }
      r && t(r);
    }, 0);
  }), i.addEventListener("beforeinput", (s) => {
    if (n || s.inputType === "insertCompositionText" || s.inputType === "insertFromComposition")
      return;
    s.preventDefault();
    const o = s.inputType;
    if (o === "insertText" || o === "insertFromPaste") {
      const r = s.data ?? "";
      r && t(r);
    }
  }), i.addEventListener("keydown", () => {
  }), i.addEventListener("input", () => {
    n || (i.value = "");
  });
}
function Nn(i) {
  if (i.length === 1) {
    const t = i.charCodeAt(0);
    return t >= 32 && t <= 255 ? t : 16777216 | t;
  }
  return 0;
}
class Hn {
  cache = null;
  /** Modules we've already pushed the layout into. The keysym_table is
   *  per-Display state inside each wasm, so a new wasm process needs its
   *  own patch pass; one Set entry per module avoids re-ccalling 100+
   *  em_x11_install_keysym for a module that's already up to date. */
  appliedTo = /* @__PURE__ */ new WeakSet();
  /** Fetch (or return cached) layout. First call kicks off the
   *  getLayoutMap() Promise; subsequent calls return the same Promise
   *  so all connections await the same network request. */
  async resolve() {
    return this.cache ? this.cache : (this.cache = this.fetchAndBuild(), this.cache);
  }
  /** Force a re-fetch on the next resolve(). Call after a layout change
   *  if you somehow detect one -- the Keyboard API doesn't emit events
   *  for layout switches, so this is mostly a manual escape hatch. */
  invalidate() {
    this.cache = null, this.appliedTo = /* @__PURE__ */ new WeakSet();
  }
  /** Push the resolved layout into the given wasm module's
   *  keysym_table. Idempotent per module; safe to call repeatedly.
   *  Must run before the module's first KeyPress event, but after the
   *  module's XOpenDisplay has populated the US QWERTY defaults --
   *  ConnectionManager bindModule / launchClient is the right hook. */
  async applyToModule(t) {
    if (this.appliedTo.has(t)) return;
    this.appliedTo.add(t);
    const e = await this.resolve();
    if (e.entries.size !== 0)
      for (const [n, s] of e.entries)
        t.ccall(
          "em_x11_install_keysym",
          null,
          ["number", "number"],
          [n, s]
        );
  }
  /** Expose the resolved layout to consumers (host.keyboard.getLayoutMap
   *  on the API surface) without re-fetching. The returned map mirrors
   *  the browser's KeyboardLayoutMap shape (KeyboardEvent.code ->
   *  label string) for application-level use; internally we maintain
   *  keycode->keysym for the wasm patch path. */
  async getLabels() {
    return this.fetchLabels();
  }
  /* -- internal -------------------------------------------------------- */
  async fetchAndBuild() {
    const t = await this.fetchLabels(), e = /* @__PURE__ */ new Map();
    for (const [n, s] of t) {
      const o = jt[n];
      if (o === void 0) continue;
      const r = Nn(s);
      r !== 0 && e.set(o, r);
    }
    return { entries: e, fromBrowser: t.size > 0 };
  }
  async fetchLabels() {
    const t = navigator, e = t.keyboard?.getLayoutMap;
    if (typeof e != "function") return /* @__PURE__ */ new Map();
    try {
      return await e.call(t.keyboard);
    } catch {
      return /* @__PURE__ */ new Map();
    }
  }
}
function J() {
  const i = navigator;
  return typeof i.keyboard?.lock != "function" || typeof i.keyboard.unlock != "function" ? null : i.keyboard;
}
class Kn {
  enabled = !1;
  wantedKeys = [];
  /** True while we currently hold the OS lock. Tracked so disable() can
   *  unlock if we're locked, and so we don't double-lock on
   *  fullscreenchange races. */
  locked = !1;
  fsListener = null;
  /** Engage keyboard lock the next time the page enters fullscreen.
   *  If already in fullscreen when enable() is called, the lock kicks
   *  in immediately. */
  enable(t = {}) {
    this.wantedKeys = t.keys ? [...t.keys] : [], this.enabled = !0, this.fsListener || (this.fsListener = () => this.onFullscreenChange(), document.addEventListener("fullscreenchange", this.fsListener), document.addEventListener("webkitfullscreenchange", this.fsListener)), this.isFullscreen() && this.engage();
  }
  /** Stop auto-engaging on fullscreen, and release the lock right now
   *  if we currently hold it. */
  disable() {
    this.enabled = !1, this.fsListener && (document.removeEventListener("fullscreenchange", this.fsListener), document.removeEventListener("webkitfullscreenchange", this.fsListener), this.fsListener = null), this.locked && (J()?.unlock(), this.locked = !1);
  }
  /** True when the browser has the Keyboard Lock API available. Demos
   *  can use this to hide a "fullscreen keyboard lock" toggle in
   *  Firefox / Safari rather than show a broken control. */
  isAvailable() {
    return J() !== null;
  }
  /** Are we currently holding the OS-level lock? */
  isLocked() {
    return this.locked;
  }
  /* -- internal -------------------------------------------------------- */
  onFullscreenChange() {
    this.enabled && (this.isFullscreen() ? this.engage() : this.locked && (J()?.unlock(), this.locked = !1));
  }
  async engage() {
    const t = J();
    if (t)
      try {
        await t.lock(this.wantedKeys), this.locked = !0;
      } catch {
      }
  }
  isFullscreen() {
    const t = document;
    return !!(t.fullscreenElement ?? t.webkitFullscreenElement);
  }
}
class Gn {
  canvas;
  renderer;
  /* Managers. Order in the field declarations doesn't matter; the
   * constructor body below sets them up in dependency order. */
  atom;
  property;
  events;
  connection;
  window;
  gc;
  devices;
  grabs;
  glx;
  textInput;
  /** Layout-aware keymap manager. Fetches navigator.keyboard.getLayoutMap()
   *  once and pushes the layout into each wasm process before its first
   *  KeyPress fires. See keyboard-layout.ts. */
  keyboardLayout;
  /** OS-key capture while fullscreen. Opt-in; off until a demo calls
   *  host.keyboard.lock.enable(). See keyboard-lock.ts. */
  keyboardLock;
  constructor(t = {}) {
    if (this.canvas = new Yt(t), this.atom = new cn(), this.gc = new kn(this), this.renderer = new an(this.canvas, (e) => this.gc.pixmapCanvas(e)), this.property = new dn(this), this.events = new fn(this), this.connection = new bn(this), this.window = new vn(this), this.devices = new Dn(this), this.grabs = new Ln(this), this.glx = new An(this.renderer), this.textInput = new Tn(this), this.keyboardLayout = new Hn(), this.keyboardLock = new Kn(), this.keyboardLayout.resolve(), this.window.installSharedRoot(), typeof Module < "u" && Module.emX11Debug && !this.renderer.windows.get(this.window.getRootWindow()))
      throw new Error(
        "em-x11: Host constructor ordering error — installSharedRoot ran before renderer / gc / connection were initialised"
      );
  }
  /** Tear down DOM state owned by this Host (DOM listeners on
   *  window/document/canvas, the hidden IME textarea). Safe to call
   *  on a headless / remote-mode Host (downstream dispose() are
   *  no-ops there). Idempotent. Use when reloading a Host (HMR,
   *  multi-canvas test harness) so previous-instance closures stop
   *  pinning the prior `this`. */
  dispose() {
    this.devices.dispose(), this.textInput.dispose(), this.keyboardLock.disable();
  }
  /** Install this Host under Module?.['emX11Host'] (flat Module property,
   *  per emscripten convention) so EM_JS bodies in bridges.c can reach
   *  it via `Module?.['emX11Host']`.  Also initialises Module?.['emX11Caches']
   *  and Module?.['emX11Debug'] (internal scratchpads shared by the bridges).
   *
   *  Must be called BEFORE any wasm module starts. createEmX11()
   *  does this for you. */
  attachToBridge() {
    const t = Et(), e = this._buildDebugSurface(t), n = typeof Module < "u" ? Module : null;
    n && (n.emX11Host = this, n.emX11Caches || (n.emX11Caches = {}), n.emX11Debug = e), globalThis.__emX11Debug = e, globalThis.__emX11Host = this;
  }
  /** Build the debug surface exposed as Module['emX11Debug'].
   *  Combines trace flags (from debug-flags.ts) with pixel-dump
   *  methods and auto-snapshot controls. */
  _buildDebugSurface(t) {
    const e = this;
    function n() {
      return e.renderer.autoSnapshot || (e.renderer.autoSnapshot = new Ht()), e.renderer.autoSnapshot;
    }
    function s() {
      const o = n();
      return {
        get enabled() {
          return o.config.enabled;
        },
        set enabled(r) {
          o.config.enabled = r;
        },
        get events() {
          return o.config.events;
        },
        set events(r) {
          o.config.events = r;
        },
        get maxSnapshots() {
          return o.config.maxSnapshots;
        },
        set maxSnapshots(r) {
          o.config.maxSnapshots = r;
        },
        get snapshots() {
          return o.snapshots;
        },
        snapshotNow: (r) => o.snapshotNow(e.renderer, r),
        show: () => o.show(),
        clear: () => o.clear()
      };
    }
    return {
      // trace flags
      get traceHit() {
        return t.traceHit;
      },
      set traceHit(o) {
        t.traceHit = o;
      },
      get traceHitNext() {
        return t.traceHitNext;
      },
      set traceHitNext(o) {
        t.traceHitNext = o;
      },
      get traceMotion() {
        return t.traceMotion;
      },
      set traceMotion(o) {
        t.traceMotion = o;
      },
      get traceButton() {
        return t.traceButton;
      },
      set traceButton(o) {
        t.traceButton = o;
      },
      get tracePaint() {
        return t.tracePaint;
      },
      set tracePaint(o) {
        t.tracePaint = o;
      },
      get traceCBtn() {
        return t.traceCBtn;
      },
      set traceCBtn(o) {
        t.traceCBtn = o;
      },
      get traceCMot() {
        return t.traceCMot;
      },
      set traceCMot(o) {
        t.traceCMot = o;
      },
      get traceMove() {
        return t.traceMove;
      },
      set traceMove(o) {
        t.traceMove = o;
      },
      get traceQp() {
        return t.traceQp;
      },
      set traceQp(o) {
        t.traceQp = o;
      },
      // state dumpers
      dumpWindows: () => At(e.renderer),
      dumpGrabs: () => e.grabs.dump(),
      // pixel dump
      dumpWindow: (o) => e.renderer.dumpWindow(o),
      dumpComposite: () => e.renderer.dumpComposite(),
      dumpWindowCompare: (o) => e.renderer.dumpWindowCompare(o),
      // auto-snapshot (lazy init on first access)
      get autoSnapshot() {
        return s();
      }
    };
  }
  launchClient(t) {
    return this.connection.launchClient(t);
  }
  waitForSubstructureRedirect(t, e) {
    return this.events.waitForSubstructureRedirect(t, e);
  }
  /* -- EmX11Host: lifecycle --------------------------------------------- */
  onInit(t, e) {
    this.gc.onInit(t, e);
  }
  openDisplay(t) {
    return this.connection.open(t);
  }
  closeDisplay(t) {
    this.connection.close(t);
  }
  getRootWindow() {
    return this.window.getRootWindow();
  }
  getWindowChildren(t) {
    return this.window.childrenOf(t);
  }
  getPointerXY() {
    return this.devices.getPointerXY();
  }
  getWindowAttrs(t) {
    return this.window.getAttrs(t);
  }
  /** Authoritative cumulative absolute origin for a window, computed
   *  from Host's full tree. C-side per-display tables only see windows
   *  that connection created, so a reparented client (e.g. xcalc shell
   *  under a twm-owned frame) walks its parent chain into a None and
   *  treats its shell's recorded local position as absolute -- which
   *  loses the frame's offset and lands every Motion/ButtonPress event
   *  at coords offset by `frame.position`. The resulting symptom: hover
   *  highlights the wrong widget, Xt's button text disappears (the
   *  *wrong* widget gets ClearArea+Expose), xeyes' SHAPE clears the
   *  eye sockets to background pixel.
   *
   *  Returning {ax, ay} from the renderer's full tree closes the gap.
   *  C-side window_abs_origin uses this as a fallback when the parent
   *  isn't in its own table. */
  getWindowAbsOrigin(t) {
    const e = this.renderer.windows.get(t);
    return e ? M(this.renderer, e) : null;
  }
  /** Is `ancestor` in the parent chain of `descendant`?  Used by
   *  enterleave.c's win_is_inferior_of for cross-connection windows. */
  isAncestor(t, e) {
    if (t === 0 || e === 0 || t === e) return !1;
    let n = this.renderer.windows.get(e);
    for (let s = 0; n && s < 128; s++) {
      if (n.parent === t) return !0;
      if (n.parent === 0) break;
      const o = this.renderer.windows.get(n.parent);
      if (!o) break;
      n = o;
    }
    return !1;
  }
  /** Parent of a window in the host's full tree.  Returns 0 if unknown
   *  or at root.  Used by enterleave.c's sprite-trace construction. */
  getParent(t) {
    const e = this.renderer.windows.get(t);
    return e ? e.parent : 0;
  }
  /** Nearest common ancestor of two windows in the host's tree.
   *  Returns 0 if none found.  Used by enterleave.c's nonlinear
   *  crossing path. */
  commonAncestor(t, e) {
    if (t === 0 || e === 0) return 0;
    if (t === e) return t;
    const n = /* @__PURE__ */ new Set();
    let s = t;
    for (let o = 0; s && o < 128; o++) {
      n.add(s);
      const r = this.renderer.windows.get(s);
      if (!r || r.parent === 0) break;
      s = r.parent;
    }
    s = e;
    for (let o = 0; s && o < 128; o++) {
      if (n.has(s)) return s;
      const r = this.renderer.windows.get(s);
      if (!r || r.parent === 0) break;
      s = r.parent;
    }
    return 0;
  }
  /** Cross-connection bounding-shape lookup. Returns:
   *    null  -- window unknown to the host
   *    []    -- window known, but no bounding shape (rectangular)
   *    [..]  -- the rects (window-local coords), as last set via XShape*
   *  twm uses this so XShapeQueryExtents on a foreign client (xeyes)
   *  reports boundingShaped=true and XShapeCombineShape can copy the
   *  source rects onto twm's frame. Without this the WM frame stays
   *  rectangular and clicks in the shape's hole hit the frame instead
   *  of passing through to whatever's behind. */
  getWindowShape(t) {
    const e = this.renderer.windows.get(t);
    return e ? e.shape ? e.shape.slice() : [] : null;
  }
  /* -- EmX11Host: window structure -------------------------------------- */
  onWindowCreate(t, e, n, s, o, r, a, c, l, u, h) {
    this.window.onCreate(t, e, n, s, o, r, a, c, l, u, h);
  }
  onWindowSetBorder(t, e, n) {
    this.window.onSetBorder(t, e, n);
  }
  onWindowSetBg(t, e, n) {
    this.window.onSetBg(t, e, n);
  }
  onWindowSetBgPixmap(t, e) {
    this.window.onSetBgPixmap(t, e);
  }
  onWindowConfigure(t, e, n, s, o, r) {
    this.window.onConfigure(t, e, n, s, o, r);
  }
  onWindowMap(t, e) {
    this.window.onMap(t, e);
  }
  onWindowUnmap(t, e) {
    this.window.onUnmap(t, e);
  }
  onWindowDestroy(t) {
    this.window.onDestroy(t);
  }
  onWindowRaise(t) {
    this.window.onRaise(t);
  }
  onWindowLower(t) {
    this.window.onLower(t);
  }
  onSelectInput(t, e, n) {
    this.events.onSelectInput(t, e, n);
  }
  onShapeSelectInput(t, e, n) {
    this.events.onShapeSelectInput(t, e, n);
  }
  onSetOverrideRedirect(t, e) {
    this.window.onSetOverrideRedirect(t, e);
  }
  onWindowSetBitGravity(t, e) {
    this.window.onSetBitGravity(t, e);
  }
  onWindowSetCursor(t, e) {
    this.window.onSetCursor(t, e);
  }
  onSetGrabCursor(t) {
    this.devices.setGrabCursor(t);
  }
  onReparentWindow(t, e, n, s) {
    this.window.onReparent(t, e, n, s);
  }
  /* -- EmX11Host: GC drawing -------------------------------------------- */
  onClearArea(t, e, n, s, o) {
    this.gc.onClearArea(t, e, n, s, o);
  }
  onFillRect(t, e, n, s, o, r) {
    this.gc.onFillRect(t, e, n, s, o, r);
  }
  onFillStippledRect(t, e, n, s, o, r, a, c, l, u, h) {
    this.gc.onFillStippledRect(t, e, n, s, o, r, a, c, l, u, h);
  }
  onDrawLine(t, e, n, s, o, r, a) {
    this.gc.onDrawLine(t, e, n, s, o, r, a);
  }
  onDrawArc(t, e, n, s, o, r, a, c, l) {
    this.gc.onDrawArc(t, e, n, s, o, r, a, c, l);
  }
  onFillArc(t, e, n, s, o, r, a, c) {
    this.gc.onFillArc(t, e, n, s, o, r, a, c);
  }
  onFillPolygon(t, e, n, s, o) {
    this.gc.onFillPolygon(t, e, n, s, o);
  }
  onDrawPoints(t, e, n, s) {
    this.gc.onDrawPoints(t, e, n, s);
  }
  onDrawString(t, e, n, s, o, r, a, c) {
    this.gc.onDrawString(t, e, n, s, o, r, a, c);
  }
  onFlush() {
    this.gc.onFlush();
  }
  onFlushRoundtrip() {
  }
  onWindowShape(t, e) {
    this.gc.onWindowShape(t, e);
  }
  /* -- EmX11Host: passive button grab dispatch -------------------------- */
  onGrabButton(t, e, n, s, o, r, a, c, l) {
    this.grabs.add(
      t,
      e,
      n,
      s,
      o,
      r,
      a,
      c,
      l
    );
  }
  onUngrabButton(t, e, n) {
    this.grabs.remove(t, e, n);
  }
  /** C-side implicit grab started (ButtonPress).  Records which wasm
   *  module holds the implicit grab so subsequent Motion + ButtonRelease
   *  events route to the correct module. */
  onImplicitGrabStart(t, e) {
    const n = this.connection.get(t);
    n?.module && (this.devices.implicitDragModule = n.module);
  }
  /** C-side implicit grab ended (final ButtonRelease or grab teardown). */
  onImplicitGrabEnd(t) {
    this.devices.implicitDragModule = null;
  }
  /** XGrabPointer / XUngrabPointer: install or release an active
   *  pointer grab on behalf of the calling wasm. Forwards to the input
   *  bridge, which redirects subsequent button + motion delivery. */
  onGrabPointer(t, e, n) {
    this.devices.setActivePointerGrab(t, e);
  }
  onUngrabPointer() {
    this.devices.clearActivePointerGrab();
    const t = this.renderer.refreshExposeAll();
    this.events.pushExposesForRegions(t, null);
  }
  /** Defer-and-coalesce pointer-window repoll, scheduled by C-side
   *  XMapWindow / XUnmapWindow on state change. Bouncing through a
   *  microtask breaks the synchronous map → crossing → handle → map
   *  chain that wedged twm: the actual repoll runs only after the
   *  caller's wasm dispatch has unwound, so any logic chained off the
   *  new crossing happens on a fresh dispatch frame. Microtask (vs
   *  setTimeout(0)) fires before the next macrotask -- sooner than
   *  browser-clamped setTimeout minimum -- so twm's menu pop-up case
   *  (XMapWindow(menu) immediately followed by entering the menu loop
   *  that gates UpdateMenu on `mr->entered`) still gets its EnterNotify
   *  before the first UpdateMenu pass. Per-conn coalescing collapses a
   *  Tk widget-realize burst (N maps in one frame) into a single repoll.
   *
   *  We resolve the window-under-pointer here on the host side and pass
   *  it as a hint to the C side, instead of letting C re-run hit-test
   *  via dpy->windows[]. The C-side hit_test in event.c walks by tree
   *  depth + first-found and ignores stack order, so it picks the wrong
   *  sibling when twm raises a decoration above its primary window
   *  (root menu's shadow is XRaiseWindow'd before menu->w is mapped:
   *  shadow created earlier → first-found returns shadow even though
   *  host's stack-order-aware findWindowAt correctly puts menu on top).
   *  emit_crossing's mask check then drops the Enter on shadow because
   *  shadow doesn't select EnterWindowMask, twm's ActiveMenu->entered
   *  never flips, UpdateMenu's gate at menus.c:512 spins, no item ever
   *  highlights. Trusting the host's hit-test closes the gap. */
  repollScheduled = /* @__PURE__ */ new Set();
  onScheduleRepoll(t) {
    this.repollScheduled.has(t) || (this.repollScheduled.add(t), queueMicrotask(() => {
      this.repollScheduled.delete(t);
      const n = this.connection.get(t)?.module;
      if (!n) return;
      const { x: s, y: o } = this.devices.getPointerXY(), r = this.renderer.findWindowAt(s, o) ?? 0;
      try {
        n.ccall(
          "em_x11_repoll_pointer_window_hint_now",
          null,
          ["number"],
          [r]
        );
      } catch {
      }
    }));
  }
  /** XSetInputFocus from any module. The WM uses this to hand keyboard
   *  control off to a client whose own window did NOT subscribe to
   *  ButtonPressMask -- without this, our press-driven focus tracker
   *  would still point at the WM frame and keys would never reach the
   *  app. */
  onSetInputFocus(t) {
    this.devices.setExplicitFocus(t);
  }
  /* -- exec-self (twm F_RESTART) ---------------------------------------- */
  /** Per-connection respawn handlers, populated by ProcessImpl when its
   *  connection lands and consumed when the wasm calls execvp via the
   *  process.c override. The handler tears down + re-launches into the
   *  same Process handle so callers that hold a `Process` reference
   *  (launchTwm's awaiter) keep their handle valid across the restart. */
  execHandlers = /* @__PURE__ */ new Map();
  registerExecHandler(t, e) {
    this.execHandlers.set(t, e);
  }
  unregisterExecHandler(t) {
    this.execHandlers.delete(t);
  }
  onExecSelf(t, e) {
    const n = this.execHandlers.get(t);
    if (!n) {
      console.warn(`[em-x11] onExecSelf: no handler for conn ${t}`);
      return;
    }
    setTimeout(() => {
      try {
        n(e);
      } catch (s) {
        console.error("[em-x11] exec-self respawn failed:", s);
      }
    }, 0);
  }
  /* -- EmX11Host: cross-process signals (signal.c) ---------------------- */
  /** Cross-process kill(): find the target wasm module by pid (=connId)
   *  and ccall em_x11_signal_set_pending on it. The signal is delivered
   *  at the target's next cooperative yield point (emscripten_sleep,
   *  XNextEvent, poll, etc.). No-op for unknown pids or exited modules. */
  onSignalDeliver(t, e) {
    const n = this.connection.get(t);
    if (!(!n || !n.module))
      try {
        n.module.ccall(
          "em_x11_signal_set_pending",
          null,
          ["number"],
          [e]
        );
      } catch {
      }
  }
  /* -- EmX11Host: posix_spawn (fork.c) ---------------------------------- */
  /** posix_spawn bridge. Delegates to ConnectionManager.posixSpawn which
   *  pre-allocates a connId, fires off async wasm loading, and returns
   *  the child's pid synchronously. */
  onPosixSpawn(t, e, n) {
    return this.connection.posixSpawn(t, e, n);
  }
  /* -- EmX11Host: XIM (xim_bridge.c) ------------------------------------------- */
  /** XSetICFocus on any module. Tk fires this when its focus moves
   *  between entries / texts. The hidden textarea overlay grabs DOM
   *  focus and starts following the caret. */
  onXimSetFocus(t) {
    this.textInput.setFocus(t);
  }
  onXimClearFocus() {
    this.textInput.clearFocus();
  }
  /** XSetICValues(XNSpotLocation): caret moved inside the focused widget.
   *  (window-local pixels). Overlay translates to viewport coords and
   *  repositions itself so the OS IME candidate window stays anchored. */
  onXimSetSpot(t, e, n) {
    this.textInput.setSpot(t, e, n);
  }
  /* -- EmX11Host: Tcl notifier wake signals ---------------------------- */
  /** Wake target for the Tcl notifier. Hosts register their pump's
   *  scheduler here (typically via emX11.display.installEventLoopWake).
   *  When unset, setTimer/alert bridges from libem_x11 are no-ops --
   *  callers without a pump (test harnesses, demos that never enter
   *  Tk's event loop) don't need to install anything. */
  eventLoopWake = null;
  installEventLoopWake(t) {
    this.eventLoopWake = t;
  }
  /** Bridge target for libem_x11/notifier.c real_SetTimer. ms < 0 means
   *  "no timer scheduled" (Tcl passed timePtr == NULL); otherwise
   *  schedule a pump wake at +ms relative. The host pump translates
   *  this to a real setTimeout / Atomics.wait timeout as appropriate. */
  onTclSetTimer(t) {
    this.eventLoopWake?.onTimer(t);
  }
  /** Bridge target for libem_x11/notifier.c real_AlertNotifier. Tcl's
   *  cross-thread "break out of waitForEvent" primitive. Hosts use
   *  this to drive an immediate drain regardless of the current timer
   *  schedule. */
  onTclAlertNotifier() {
    this.eventLoopWake?.onAlert();
  }
  /* -- EmX11Host: pixmaps + drawable copies + Shape --------------------- */
  onPixmapCreate(t, e, n, s) {
    this.gc.onPixmapCreate(t, e, n, s);
  }
  onPixmapDestroy(t) {
    this.gc.onPixmapDestroy(t);
  }
  onShapeCombineMask(t, e, n, s, o) {
    this.gc.onShapeCombineMask(t, e, n, s, o);
  }
  onCopyArea(t, e, n, s, o, r, a, c) {
    this.gc.onCopyArea(t, e, n, s, o, r, a, c);
  }
  onCopyPlane(t, e, n, s, o, r, a, c, l, u, h, d) {
    this.gc.onCopyPlane(t, e, n, s, o, r, a, c, l, u, h, d);
  }
  onPutImage(t, e, n, s, o, r, a, c, l, u, h) {
    this.gc.onPutImage(t, e, n, s, o, r, a, c, l, u, h);
  }
  /** Read pixel data from a drawable (window backing or pixmap canvas).
   *  Used by XGetImage. Transparent pixels (alpha == 0) are filled with
   *  the window's effective background colour so Tk's BlendComplexAlpha
   *  gets a fully-opaque source and its alpha-compositing math doesn't
   *  produce black for semi-transparent areas of photo images. */
  readDrawablePixels(t, e, n, s, o) {
    let r = null, a = 14277081;
    const c = this.renderer.windows.get(t);
    if (c ? (r = c.backingSurface, c.bgType === "pixel" ? a = c.background : a = this.findEffectiveBg(c)) : r = this.gc.pixmapCanvas(t), !r) return null;
    const l = r.getContext("2d");
    if (!l) return null;
    const h = l.getImageData(e, n, s, o).data, d = s * o * 4, p = new Uint8Array(d), m = a >> 16 & 255, f = a >> 8 & 255, y = a & 255;
    for (let b = 0; b < d; b += 4)
      h[b + 3] === 0 ? (p[b] = y, p[b + 1] = f, p[b + 2] = m, p[b + 3] = 255) : (p[b] = h[b + 2], p[b + 1] = h[b + 1], p[b + 2] = h[b], p[b + 3] = h[b + 3]);
    return p;
  }
  findEffectiveBg(t) {
    let e = t.parent;
    for (let n = 0; n < 128 && e !== 0; n++) {
      const s = this.renderer.windows.get(e);
      if (!s) break;
      if (s.bgType === "pixel") return s.background;
      e = s.parent;
    }
    return console.warn(
      `em-x11: findEffectiveBg hit guard limit for window ${t.id}, falling back to default background`
    ), 14277081;
  }
  /* -- EmX11Host: atoms + properties ------------------------------------ */
  internAtom(t, e) {
    return this.atom.intern(t, e);
  }
  getAtomName(t) {
    return this.atom.nameOf(t);
  }
  changeProperty(t, e, n, s, o, r) {
    return this.property.change(t, e, n, s, o, r);
  }
  peekProperty(t, e, n, s, o, r) {
    return this.property.peek(t, e, n, s, o, r);
  }
  deleteProperty(t, e) {
    this.property.delete(t, e);
  }
  listProperties(t) {
    return this.property.list(t);
  }
}
class Xn {
  constructor(t) {
    this.host = t;
  }
  get state() {
    return Et();
  }
  get traceHit() {
    return this.state.traceHit;
  }
  set traceHit(t) {
    this.state.traceHit = t;
  }
  get traceHitNext() {
    return this.state.traceHitNext;
  }
  set traceHitNext(t) {
    this.state.traceHitNext = t;
  }
  get traceMotion() {
    return this.state.traceMotion;
  }
  set traceMotion(t) {
    this.state.traceMotion = t;
  }
  get traceButton() {
    return this.state.traceButton;
  }
  set traceButton(t) {
    this.state.traceButton = t;
  }
  get tracePaint() {
    return this.state.tracePaint;
  }
  set tracePaint(t) {
    this.state.tracePaint = t;
  }
  get traceCBtn() {
    return this.state.traceCBtn;
  }
  set traceCBtn(t) {
    this.state.traceCBtn = t;
  }
  get traceCMot() {
    return this.state.traceCMot;
  }
  set traceCMot(t) {
    this.state.traceCMot = t;
  }
  get traceMove() {
    return this.state.traceMove;
  }
  set traceMove(t) {
    this.state.traceMove = t;
  }
  get traceQp() {
    return this.state.traceQp;
  }
  set traceQp(t) {
    this.state.traceQp = t;
  }
  dumpWindows() {
    At(this.host.renderer);
  }
  dumpGrabs() {
    this.host.grabs.dump();
  }
  dumpWindow(t) {
    return this.host.renderer.dumpWindow(t);
  }
  dumpComposite() {
    return this.host.renderer.dumpComposite();
  }
  dumpWindowCompare(t) {
    return this.host.renderer.dumpWindowCompare(t);
  }
  /** Auto-snapshot. Single source of truth is host.renderer.autoSnapshot;
   *  both Module['emX11Debug'] and em.debug share the same ring buffer. */
  get autoSnapshot() {
    const t = this.host.renderer;
    t.autoSnapshot || (t.autoSnapshot = new Ht());
    const e = t.autoSnapshot;
    return {
      get enabled() {
        return e.config.enabled;
      },
      set enabled(n) {
        e.config.enabled = n;
      },
      get events() {
        return e.config.events;
      },
      set events(n) {
        e.config.events = n;
      },
      get maxSnapshots() {
        return e.config.maxSnapshots;
      },
      set maxSnapshots(n) {
        e.config.maxSnapshots = n;
      },
      get snapshots() {
        return e.snapshots;
      },
      snapshotNow: (n) => e.snapshotNow(t, n),
      show: () => e.show(),
      clear: () => e.clear()
    };
  }
}
function St() {
  return new Promise((i) => setTimeout(i, 1));
}
class jn {
  constructor(t) {
    this.host = t, this.lock = {
      enable: (e) => this.host.keyboardLock.enable(e ?? {}),
      disable: () => this.host.keyboardLock.disable(),
      isAvailable: () => this.host.keyboardLock.isAvailable(),
      isLocked: () => this.host.keyboardLock.isLocked()
    };
  }
  lock;
  async getLayoutMap(t) {
    return t && this.host.keyboardLayout.invalidate(), this.host.keyboardLayout.getLabels();
  }
}
class zn {
  constructor(t) {
    this.host = t, this.keyboard = new jn(t);
  }
  keyboard;
  inject = {
    mouseDown: (t) => this.host.devices.pushMouseDown(t),
    mouseUp: (t) => this.host.devices.pushMouseUp(t),
    mouseMove: (t) => this.host.devices.pushMouseMove(t),
    keyDown: (t) => this.host.devices.pushKeyDown({ ...t, hasFocus: t.hasFocus ?? !0 }),
    keyUp: (t) => this.host.devices.pushKeyUp({ ...t, hasFocus: t.hasFocus ?? !0 }),
    setPointer: (t, e) => this.host.devices.setPointer(t, e),
    textKey: (t) => this.host.devices.pushTextKey(t),
    wheel: (t) => this.host.devices.pushWheel(t)
  };
  installEventLoopWake(t) {
    this.host.installEventLoopWake(t);
  }
  get canvas() {
    return this.host.canvas.surface;
  }
  get width() {
    return this.host.canvas.cssWidth;
  }
  get height() {
    return this.host.canvas.cssHeight;
  }
  get rootWindowId() {
    return this.host.getRootWindow();
  }
  waitForSubstructureRedirect(t, e) {
    return this.host.waitForSubstructureRedirect(t, e);
  }
  /** Poll em_x11_pump_step until an event is queued. See EmX11Display
   *  for the contract. The first connection with a bound Module is the
   *  target unless connId names one; single-client hosts have exactly
   *  one candidate. */
  async waitForEvents(t = 0, e) {
    const n = this.moduleFor(e);
    if (!n) return !1;
    const s = t > 0 ? Date.now() + t : null;
    for (; ; ) {
      const o = n.ccall("em_x11_pump_step", "number", [], []);
      if (Number(o) > 0) return !0;
      if (s !== null && Date.now() >= s) return !1;
      await St();
    }
  }
  moduleFor(t) {
    if (t !== void 0)
      return this.host.connection.get(t)?.module ?? null;
    for (const e of this.host.connection.values())
      if (e.module) return e.module;
    return null;
  }
  /** Await a dialog window's destruction. See EmX11Display.
   *
   *  A zero-timeout call is used first because it never suspends. Its
   *  return shape tells us whether the module wrapped the entry with
   *  WebAssembly.promising: a wrapped export always hands back a
   *  Promise, an unwrapped one a number. Without that check a blocking
   *  call in an unwrapped build would trap instead of falling back. */
  async waitForDialog(t, e = 0, n) {
    const s = this.moduleFor(n);
    if (!s) return !1;
    const o = () => s.ccall(
      "em_x11_wait_for_window_gone",
      "number",
      ["number", "number"],
      [t, 0]
    ), r = o(), a = typeof r?.then == "function";
    if (Number(await r) === 1) return !0;
    if (a) {
      const l = e > 0 ? e : -1, u = await s.ccall(
        "em_x11_wait_for_window_gone",
        "number",
        ["number", "number"],
        [t, l]
      );
      return Number(u) === 1;
    }
    const c = e > 0 ? Date.now() + e : null;
    for (; ; ) {
      if (Number(await o()) === 1) return !0;
      if (c !== null && Date.now() >= c) return !1;
      await St();
    }
  }
}
const Mt = ["/tmp", "/usr", "/etc", "/opt", "/var", "/home"];
class Yn {
  /** Ordered insertion. Replay walks this in order so directory
   *  creation precedes any file under it. Map preserves insertion
   *  order, which is what we want. */
  entries = /* @__PURE__ */ new Map();
  constructor() {
    for (const t of Mt)
      this.entries.set(t, { path: t, data: null });
  }
  writeFileSync(t, e) {
    const n = H(t);
    this.ensureParents(n);
    const s = typeof e == "string" ? new TextEncoder().encode(e) : e;
    this.entries.set(n, { path: n, data: s });
  }
  readFileSync(t) {
    const e = H(t);
    return this.entries.get(e)?.data ?? null;
  }
  mkdirSync(t, e) {
    const n = H(t);
    e?.recursive && this.ensureParents(n), this.entries.has(n) || this.entries.set(n, { path: n, data: null });
  }
  readdirSync(t) {
    const e = H(t), n = e === "/" ? "/" : e + "/", s = [];
    for (const o of this.entries.keys()) {
      if (o === e || !o.startsWith(n)) continue;
      const r = o.slice(n.length);
      r.includes("/") || s.push(r);
    }
    return s;
  }
  existsSync(t) {
    return this.entries.has(H(t));
  }
  rmSync(t, e) {
    const n = H(t);
    if (e?.recursive) {
      const s = n + "/";
      for (const o of [...this.entries.keys()])
        (o === n || o.startsWith(s)) && this.entries.delete(o);
    } else
      this.entries.delete(n);
  }
  async mount(t) {
    switch (t.type) {
      case "memfs":
      case "idbfs":
        this.mkdirSync(t.target, { recursive: !0 });
        return;
      case "tar": {
        const e = await Vn(t.source);
        qn(e, t.target, this);
        return;
      }
    }
  }
  /** Build a preRun hook that replays the manifest into the spawned
   *  Module's MEMFS. Called by Process during spawn — not part of the
   *  public EmX11FS interface.
   *
   *  The manifest is best-effort: when the spawned wasm has no FS
   *  runtime (Emscripten's auto-pruner drops it for programs that
   *  never touch the filesystem, e.g. xeyes), the replay silently
   *  skips. Files staged by other processes shouldn't crash a wasm
   *  that doesn't care about them. We log a one-shot warning if the
   *  manifest has user content so the case is at least visible —
   *  helpful when a developer EXPECTED their program to read the
   *  staged files but built it without `-s FORCE_FILESYSTEM=1`. */
  buildPreRun() {
    const t = [...this.entries.values()], e = t.some(
      (n) => n.data !== null || !Mt.includes(n.path)
    );
    return (n) => {
      if (!e) return;
      const s = Object.getOwnPropertyDescriptor(n, "FS");
      if (!s || !s.value) {
        this.warnedNoFs || (this.warnedNoFs = !0, console.warn(
          "em-x11: spawned wasm has no FS runtime; skipping em.fs replay. If this program needs the staged files, rebuild it with `-s FORCE_FILESYSTEM=1` so Emscripten keeps the FS runtime."
        ));
        return;
      }
      const o = s.value;
      for (const r of t)
        r.data === null ? Ct(o, r.path) : (this.ensureFsParents(o, r.path), o.writeFile(r.path, r.data));
    };
  }
  warnedNoFs = !1;
  ensureParents(t) {
    const e = t.split("/").filter((n) => n.length > 0);
    for (let n = 1; n < e.length; n++) {
      const s = "/" + e.slice(0, n).join("/");
      this.entries.has(s) || this.entries.set(s, { path: s, data: null });
    }
  }
  ensureFsParents(t, e) {
    const n = e.split("/").filter((s) => s.length > 0);
    for (let s = 1; s < n.length; s++)
      Ct(t, "/" + n.slice(0, s).join("/"));
  }
}
function H(i) {
  if (!i.startsWith("/"))
    throw new Error(`em-x11: em.fs paths must be absolute, got "${i}"`);
  return i.length > 1 && i.endsWith("/") ? i.slice(0, -1) : i;
}
function Ct(i, t) {
  try {
    i.mkdir(t);
  } catch (e) {
    if (e.errno === 20) return;
    const s = e.message ?? "";
    if (s.includes("exist") || s.includes("EEXIST")) return;
    throw e;
  }
}
async function Vn(i) {
  if (typeof i == "string") {
    const t = await fetch(i);
    if (!t.ok)
      throw new Error(`em-x11: tar fetch failed: ${i} (HTTP ${t.status})`);
    return new Uint8Array(await t.arrayBuffer());
  }
  return i instanceof Uint8Array ? i : new Uint8Array(i);
}
function qn(i, t, e) {
  const n = new TextDecoder("utf-8");
  let s = 0;
  const o = H(t);
  for (; s + 512 <= i.length; ) {
    const r = i.subarray(s, s + 512);
    if (r[0] === 0) break;
    const a = ct(r, 0, 100, n), c = ct(r, 124, 12, n), l = String.fromCharCode(r[156] || 48), u = ct(r, 345, 155, n), h = parseInt(c.trim() || "0", 8), d = u ? `${u}/${a}` : a, p = Qn(o, d);
    if (s += 512, l === "5")
      e.mkdirSync(p, { recursive: !0 });
    else if (l === "0" || l === "\0") {
      const m = i.slice(s, s + h);
      e.writeFileSync(p, m);
    }
    s += Math.ceil(h / 512) * 512;
  }
}
function ct(i, t, e, n) {
  let s = t;
  const o = t + e;
  for (; s < o && i[s] !== 0; ) s++;
  return n.decode(i.subarray(t, s));
}
function Qn(i, t) {
  const e = t.replace(/^\.\/+/, "").replace(/^\/+/, "");
  return e.length === 0 ? i : i === "/" ? "/" + e : i + "/" + e;
}
class Jn {
  constructor(t, e, n, s, o, r, a) {
    this.host = t, this.connection = t.connection, this.argv = s.argv ?? [], this.thisProgram = s.thisProgram ?? Zn(n);
    const { glueUrl: c, wasmUrl: l } = ts(
      n,
      s.wasmUrl
    ), u = s.stdout ?? o, h = s.stderr ?? r, d = e.buildPreRun(), p = s.preRun ?? [], m = s.cacheMode ?? a;
    this.launchOpts = {
      glueUrl: c,
      wasmUrl: l,
      arguments: this.argv,
      thisProgram: this.thisProgram,
      cacheMode: m,
      print: u,
      printErr: h,
      preRun: [d, ...p]
    }, s.factory !== void 0 && (this.launchOpts.factory = s.factory), this.bootPromise = Wt(this.connection, this.launchOpts), this.ready = this.attachBoot(this.bootPromise);
  }
  argv;
  thisProgram;
  ready;
  _pid = 0;
  _module = null;
  bootPromise;
  exitCode = null;
  exitError = null;
  exitListeners = [];
  errorListeners = [];
  waiters = [];
  /* Captured launch parameters, reused for execvp-driven respawn.
   * The argv slot inside is rewritten with the exec()-supplied argv;
   * everything else (cache mode, stdio, preRun) carries over. */
  launchOpts;
  connection;
  /** Wire up bookkeeping for a (re-)launch: pid, module ref, exec
   *  handler, error routing. Returns the ready promise. Shared between
   *  the initial constructor launch and the execvp-driven respawn. */
  attachBoot(t) {
    return t.then(
      ({ connId: e, module: n }) => {
        this._pid = e, this._module = n, this.host.registerExecHandler(e, (s) => this.respawn(s));
      },
      (e) => {
        this.exitError = es(e);
        for (const n of this.errorListeners) n(this.exitError);
        throw this.exitError;
      }
    );
  }
  /** execvp-driven respawn: tear down the old connection (Module.quit
   *  may already have done so by the time we land here, but close() is
   *  idempotent), then boot a fresh Module instance through the same
   *  launchOpts with the new argv. Updates `this._pid` / `this._module`
   *  in place so callers holding a Process reference (launchTwm) keep
   *  their handle valid across the restart. */
  respawn(t) {
    if (this.exitCode !== null) return;
    const e = this._pid;
    e !== 0 && (this.host.unregisterExecHandler(e), this.host.connection.close(e)), this._module = null, this._pid = 0;
    const n = t.slice(1), s = t[0] ?? this.thisProgram;
    this.argv = n, this.thisProgram = s, this.launchOpts.arguments = n, this.launchOpts.thisProgram = s, this.bootPromise = Wt(this.connection, this.launchOpts), this.ready = this.attachBoot(this.bootPromise), this.ready.catch((o) => {
      console.error("[em-x11] respawn failed:", o);
    });
  }
  get pid() {
    return this._pid;
  }
  get module() {
    return this.bootPromise.then(({ module: t }) => t);
  }
  get fs() {
    return {
      writeFileSync: (t, e) => {
        this.assertModule().FS.writeFile(t, e);
      },
      readFileSync: (t) => this.assertModule().FS.readFile(t, { encoding: "binary" }),
      mkdirSync: (t) => {
        this.assertModule().FS.mkdir(t);
      }
    };
  }
  wait() {
    return this.exitCode !== null ? Promise.resolve({ code: this.exitCode }) : new Promise((t) => {
      this.waiters.push((e) => t({ code: e }));
    });
  }
  kill() {
    this.exitCode === null && (this._pid !== 0 && (this.host.unregisterExecHandler(this._pid), this.host.connection.close(this._pid)), this.signalExit(0));
  }
  on(t, e) {
    t === "exit" ? (this.exitListeners.push(e), this.exitCode !== null && e(this.exitCode)) : (this.errorListeners.push(e), this.exitError && e(this.exitError));
  }
  off(t, e) {
    const n = t === "exit" ? this.exitListeners : this.errorListeners, s = n.indexOf(e);
    s >= 0 && n.splice(s, 1);
  }
  assertModule() {
    if (!this._module)
      throw new Error("em-x11: process.fs / process.module accessed before await ready");
    return this._module;
  }
  signalExit(t) {
    if (this.exitCode === null) {
      this.exitCode = t;
      for (const e of this.exitListeners) e(t);
      for (const e of this.waiters) e(t);
      this.waiters.length = 0;
    }
  }
}
function Zn(i) {
  const t = i.lastIndexOf("/");
  return (t >= 0 ? i.slice(t + 1) : i).replace(/\.(js|wasm)$/, "");
}
function ts(i, t) {
  let e, n;
  return i.endsWith(".js") ? (e = i, n = i.slice(0, -3) + ".wasm") : i.endsWith(".wasm") ? (e = i.slice(0, -5) + ".js", n = i) : (e = i + ".js", n = i + ".wasm"), t !== void 0 && (n = t), { glueUrl: e, wasmUrl: n };
}
function es(i) {
  if (i instanceof Error) return i;
  if (i && typeof i == "object") {
    const t = i;
    if (typeof t.errno == "number")
      return new Error(`Emscripten FS errno=${t.errno} (${t.message ?? "FS error"})`);
    try {
      return new Error(JSON.stringify(i));
    } catch {
      return new Error(Object.prototype.toString.call(i));
    }
  }
  return new Error(String(i));
}
async function Wt(i, t) {
  if (!t.factory)
    return i.launchClient({
      glueUrl: t.glueUrl,
      wasmUrl: t.wasmUrl,
      arguments: t.arguments,
      thisProgram: t.thisProgram,
      preRun: [...t.preRun],
      cacheMode: t.cacheMode,
      print: t.print,
      printErr: t.printErr
    });
  throw new Error("em-x11: SpawnOptions.factory is not implemented yet");
}
class ns {
  constructor(t, e, n, s, o) {
    this.host = t, this.fs = e, this.defaultStdout = n, this.defaultStderr = s, this.defaultCacheMode = o;
  }
  spawn(t, e = {}) {
    return new Jn(
      this.host,
      this.fs,
      t,
      e,
      this.defaultStdout,
      this.defaultStderr,
      this.defaultCacheMode
    );
  }
  async exec(t, e = {}) {
    const n = this.spawn(t, e);
    return await n.ready, n.wait();
  }
}
const ss = (i) => Promise.reject(
  new Error(
    `em-x11: em.dlopen('${i}') called but no dlopen adapter was supplied to createEmX11(). Pass { dlopen } in CreateEmX11Options. Pyodide consumers should wrap py._api.loadDynlib.`
  )
), os = { DEV: !1 }, is = "0.0.1";
function rs() {
  return os?.DEV ? "bypass" : "use";
}
class as {
  fs;
  display;
  debug;
  child_process;
  version = is;
  /** Module overrides to spread into the Emscripten factory call for
   *  single-instance mode. Passes the Host to Module['emX11Host'] and
   *  suppresses the default Host auto-start.
   *
   *    const factory = (await import('./myapp.js')).default;
   *    await factory({ ...x11.moduleOverrides, ...otherOverrides });
   *
   *  For multi-instance mode, use x11.child_process.spawn() instead. */
  moduleOverrides;
  /** @internal Escape hatch onto the internal Host. Surface unstable;
   *  consumers should migrate every reach-through to a public API as
   *  it becomes available. */
  _host;
  _fs;
  _dlopen;
  defaultStdout;
  defaultStderr;
  defaultCacheMode;
  constructor(t = {}) {
    const e = ls(t);
    this._host = new Gn(e), this._host.attachToBridge(), t.textInputRemote && this._host.textInput.setRemote(t.textInputRemote), this._fs = new Yn(), this.fs = this._fs, this.display = new zn(this._host), this.debug = new Xn(this._host), this.moduleOverrides = {
      emX11Host: this._host,
      emX11NoAutoStart: !0
    }, this._dlopen = t.dlopen ?? ss, this.defaultStdout = t.stdout ?? ((n) => console.log(n)), this.defaultStderr = t.stderr ?? ((n) => console.warn(n)), this.defaultCacheMode = t.loaderCache ?? rs(), this.child_process = new ns(
      this._host,
      this._fs,
      this.defaultStdout,
      this.defaultStderr,
      this.defaultCacheMode
    ), gn();
  }
  /** Load a side module via the configured DlopenAdapter. Throws if
   *  no adapter was supplied to createEmX11. */
  dlopen(t, e) {
    return this._dlopen(t, e);
  }
}
function cs(i = {}) {
  return Promise.resolve(new as(i));
}
function ls(i) {
  const t = {};
  i.parent !== void 0 && (t.parent = i.parent), i.width !== void 0 && (t.width = i.width), i.height !== void 0 && (t.height = i.height);
  const e = i.canvas ?? i.resolveCanvas?.();
  return e instanceof OffscreenCanvas ? t.surface = e : e && (t.element = e), t;
}
const lt = "/apps/tcldide/build/artifacts/tcldide-runtime-tk/tcldide-runtime-tk.js", us = 4, hs = 5, Pt = 128;
function et(i) {
  return new Promise((t) => setTimeout(t, i));
}
function V(i, t, e) {
  return Promise.race([
    i,
    et(t).then(() => {
      throw new Error(`${e} did not finish within ${t}ms`);
    })
  ]);
}
function ds(i) {
  if (!i) return null;
  const t = i.trim().split(/\s+/).map(Number);
  return t.length !== 5 || t.some((e) => !Number.isFinite(e)) ? null : { id: t[0], width: t[1], height: t[2], rootX: t[3], rootY: t[4] };
}
async function fs(i = {}) {
  const t = i.prefix ? `${i.prefix}: ` : "", e = [], n = [], s = (g) => {
    e.push(g), i.onLine && i.onLine(g);
  }, o = (g, w, x) => {
    const v = t + g;
    n.push({ name: v, ok: w, detail: x }), s(`${w ? "PASS" : "FAIL"} ${v} -- ${x}`);
  };
  if (typeof WebAssembly.promising != "function" || typeof WebAssembly.Suspending != "function")
    return o("JSPI available", !1, "WebAssembly.promising missing, no suspension possible"), { results: n, lines: e };
  let r;
  if (i.boot)
    ({ Module: r } = await i.boot({ log: s }));
  else {
    const g = (await import(lt)).default, w = lt.slice(0, lt.lastIndexOf("/")), x = {
      /* The page lives outside the artifact directory, so the preload
       * bundle and wasm have to be located next to the glue JS. */
      locateFile: (v) => `${w}/${v}`,
      print: (v) => s(`[stdout] ${v}`),
      printErr: (v) => s(`[stderr] ${v}`)
    };
    i.canvas && (x.canvas = i.canvas), r = await g(x);
  }
  const a = r.cwrap("tcldide_eval", "number", ["string"], { async: !0 }), c = r.cwrap("tcldide_result", "string", []), l = r.cwrap("tcldide_get_var", "string", ["string"]), u = r.cwrap("tcldide_pump_ticks", "number", []), h = r.cwrap("tcldide_pump_refusals", "number", []), d = r.cwrap("tcldide_pump_events", "number", []), p = r.cwrap("tcldide_pump_max_batch", "number", []), m = (g, w) => r.ccall(g, null, w.map(() => "number"), w), f = async (g, w, x = 8e3) => {
    const v = performance.now();
    return { rc: await V(a(g), x, w), text: c(), elapsed: performance.now() - v };
  }, y = (g, w = 0) => {
    const x = Math.round(g.width / 2), v = Math.round(g.height / 2), C = g.rootX + x, S = g.rootY + v;
    m("em_x11_push_motion_event", [g.id, x, v, C, S, w]), m("em_x11_push_button_event", [us, g.id, x, v, C, S, 1, w]), m("em_x11_push_button_event", [hs, g.id, x, v, C, S, 1, w]);
  }, b = async (g, w) => {
    const x = performance.now() + w;
    for (; performance.now() < x; ) {
      const v = ds(l(g));
      if (v) return v;
      await et(20);
    }
    return null;
  }, _ = l("tcl_version") ?? "", $ = l("tk_version") ?? "";
  o(
    "runtime boots with Tk",
    _ !== "" && $ !== "",
    `tcl=${_} tk=${$}`
  );
  {
    const { rc: g, text: w } = await f("expr {6 * 7}", "plain eval");
    o("plain eval runs", g === 0 && w === "42", `rc=${g} result=${w}`);
  }
  {
    const g = [
      "proc probe_timer {} {",
      "  set ::probe_timer_done 0",
      "  after 60 {set ::probe_timer_done 1}",
      "  vwait ::probe_timer_done",
      "  return $::probe_timer_done",
      "}",
      "probe_timer"
    ].join(`
`), { rc: w, text: x, elapsed: v } = await f(g, "vwait timer");
    o(
      "vwait returns after a timer",
      w === 0 && x === "1" && v >= 45,
      `rc=${w} result=${x} elapsed=${v.toFixed(0)}ms`
    );
  }
  {
    const g = [
      "proc probe_tkwait {} {",
      "  toplevel .probe_tkwait",
      "  wm geometry .probe_tkwait +400+320",
      "  label .probe_tkwait.l -text waiting",
      "  pack .probe_tkwait.l -padx 20 -pady 20",
      "  update idletasks",
      "  after 60 {destroy .probe_tkwait}",
      "  tkwait window .probe_tkwait",
      "  return gone",
      "}",
      "probe_tkwait"
    ].join(`
`), { rc: w, text: x } = await f(g, "tkwait window");
    o(
      "tkwait window returns when the window is destroyed",
      w === 0 && x === "gone",
      `rc=${w} result=${x}`
    );
  }
  {
    const g = [
      "proc probe_dialog {} {",
      "  catch {destroy .probe_dialog}",
      "  toplevel .probe_dialog -bg #ffffff",
      "  wm geometry .probe_dialog +40+60",
      "  button .probe_dialog.ok -text OK -padx 60 -pady 30 \\",
      "    -command {set ::probe_dialog_pressed 1}",
      "  pack .probe_dialog.ok -padx 30 -pady 30",
      "  update idletasks",
      "  set ::probe_dialog_pressed 0",
      "  set ::probe_dialog_geom [list [winfo id .probe_dialog.ok] \\",
      "    [winfo width .probe_dialog.ok] [winfo height .probe_dialog.ok] \\",
      "    [winfo rootx .probe_dialog.ok] [winfo rooty .probe_dialog.ok]]",
      "  tkwait variable ::probe_dialog_pressed",
      "  destroy .probe_dialog",
      "  return pressed",
      "}",
      "probe_dialog"
    ].join(`
`), w = u(), x = h(), v = d(), C = a(g).then((W) => ({ rc: W, text: c() })), S = await b("probe_dialog_geom", 5e3);
    if (S) {
      await et(150), o(
        "outer pump is refused while the dialog owns the loop",
        u() > w && h() > x && d() === v,
        `ticks ${w}->${u()} refusals ${x}->${h()} events ${v}->${d()}`
      ), y(S);
      try {
        const W = await V(C, 5e3, "dialog tkwait");
        o(
          "tkwait sees a click on the dialog button",
          W.text === "pressed",
          `result=${W.text} rc=${W.rc} button=${S.width}x${S.height} at +${S.rootX}+${S.rootY}`
        );
      } catch (W) {
        o("tkwait sees a click on the dialog button", !1, String(W));
      }
    } else {
      let W = "dialog geometry never appeared";
      try {
        const T = await V(C, 1500, "dialog");
        W += `; eval rc=${T.rc} result=${JSON.stringify(T.text)}`;
      } catch (T) {
        W += `; eval still running (${String(T)})`;
      }
      o("tkwait sees a click on the dialog button", !1, W);
    }
  }
  {
    const g = [
      "proc probe_msgbox {} {",
      '  set ::probe_msg_geom ""',
      "  after 120 {",
      "    if {[winfo exists .__tk__messagebox.ok]} {",
      "      set ::probe_msg_geom [list [winfo id .__tk__messagebox.ok] \\",
      "        [winfo width .__tk__messagebox.ok] [winfo height .__tk__messagebox.ok] \\",
      "        [winfo rootx .__tk__messagebox.ok] [winfo rooty .__tk__messagebox.ok]]",
      "    }",
      "  }",
      '  set answer [tk_messageBox -type okcancel -message "probe" -default ok]',
      "  return $answer",
      "}",
      "probe_msgbox"
    ].join(`
`), w = a(g).then((v) => ({ rc: v, text: c() })), x = await b("probe_msg_geom", 6e3);
    if (!x)
      o("tk_messageBox returns the clicked button", !1, "message box geometry never appeared"), await V(w.catch(() => {
      }), 3e3, "message box").catch(() => {
      });
    else {
      await et(80), y(x);
      try {
        const v = await V(w, 6e3, "tk_messageBox");
        o(
          "tk_messageBox returns the clicked button",
          v.text === "ok",
          `result=${v.text} button=${x.width}x${x.height} at +${x.rootX}+${x.rootY}`
        );
      } catch (v) {
        o("tk_messageBox returns the clicked button", !1, String(v));
      }
    }
  }
  {
    const g = [
      "proc probe_flood_step {} {",
      "  incr ::probe_flood_count",
      "  if {$::probe_flood_count < 4000} {",
      "    after 0 probe_flood_step",
      "  }",
      "}",
      "proc probe_flood {} {",
      "  set ::probe_flood_count 0",
      "  set ::probe_flood_done 0",
      "  after 0 probe_flood_step",
      "  after 300 {set ::probe_flood_done 1}",
      "  vwait ::probe_flood_done",
      "  return $::probe_flood_count",
      "}",
      "probe_flood"
    ].join(`
`), { rc: w, text: x, elapsed: v } = await f(g, "timer flood", 15e3), C = Number(x);
    o(
      "timer flood still returns from vwait",
      w === 0 && C > 0 && v < 12e3,
      `rc=${w} fired=${x} elapsed=${v.toFixed(0)}ms`
    ), o(
      "one drain never exceeds the batch budget",
      p() <= Pt,
      `max batch=${p()} budget=${Pt}`
    );
  }
  {
    const { rc: g, text: w } = await f("set probe_after 5", "post-dialog eval");
    o(
      "evaluation still works after the dialogs",
      g === 0 && w === "5",
      `rc=${g} result=${w}`
    );
  }
  return { results: n, lines: e };
}
const zt = "/apps/tcldide/build/artifacts/tcldide-runtime-tk", ps = `${zt}/tcldide-runtime-tk.js`, ms = `${zt}/tcldide-runtime-tk.wasm`, Rt = 800, Ft = 600, ft = [], Z = (i) => {
  ft.push(i);
};
async function gs() {
  const i = new OffscreenCanvas(Rt, Ft), e = (await cs({
    /* createEmX11 types the option as HTMLCanvasElement. The Host reads
     * an OffscreenCanvas through the same branch at runtime. */
    canvas: i,
    width: Rt,
    height: Ft,
    stdout: (o) => Z(`[stdout] ${o}`),
    stderr: (o) => Z(`[stderr] ${o}`),
    loaderCache: "bypass"
  })).child_process.spawn(ps, { wasmUrl: ms });
  await e.ready;
  const n = await e.module;
  Z(`spawned pid=${e.pid} program=${e.thisProgram}`);
  const { results: s } = await fs({
    prefix: "child_process",
    boot: async () => ({ Module: n }),
    onLine: Z
  });
  self.postMessage({
    ok: s.every((o) => o.ok) && s.length > 0,
    results: s,
    lines: ft
  });
}
gs().catch((i) => {
  const t = String(i && i.stack ? i.stack : i);
  self.postMessage({
    ok: !1,
    results: [{ name: "child_process: suite boots", ok: !1, detail: t }],
    lines: [...ft, `FAIL child_process: suite boots -- ${t}`]
  });
});
//# sourceMappingURL=app-path.js.map
