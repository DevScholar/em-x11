/**
 * default-host.ts — standalone IIFE entry point for Layer 1 (zero JS).
 *
 * Compiled by Vite into a self-contained IIFE that sets
 * `globalThis.EmX11DefaultHost` before the emscripten wasm starts.
 * The JS library (library_em-x11.js) calls EmX11DefaultHost.create(Module)
 * during $EmX11Host.init().
 *
 * This file is NOT imported by the npm package entry (src/index.ts).
 * It is only used for the --pre-js bundle that the port injects when
 * the user compiles with -sUSE_EM_X11 (no user JS needed).
 */

import { Host } from './host/index.js';
import type { HostOptions } from './host/index.js';

interface DefaultHostModule {
  create(mod: Record<string, unknown>): unknown;
}

function createDefaultHost(Module: Record<string, unknown>): unknown {
  const canvas = resolveCanvas(Module);
  const opts: HostOptions = {};

  if (isElementCanvas(canvas)) {
    opts.element = canvas;
  } else if (isOffscreenCanvas(canvas)) {
    opts.surface = canvas;
  }

  // Read dimensions from Module or canvas
  const w = (Module['emX11Width'] as number) ?? (canvas as HTMLCanvasElement).width ?? 1024;
  const h = (Module['emX11Height'] as number) ?? (canvas as HTMLCanvasElement).height ?? 768;
  if (w) opts.width = w;
  if (h) opts.height = h;

  const host = new Host(opts);
  host.attachToBridge();

  // Mirror the host to Module so DevTools can reach it
  Module['emX11Host'] = host;

  return host;
}

/* A Worker has no HTMLCanvasElement and no document, so every DOM
 * constructor check has to go through a typeof guard. Referencing the
 * bare constructor throws a ReferenceError there and the IIFE would
 * abort before the wasm even starts. */
function isElementCanvas(value: unknown): value is HTMLCanvasElement {
  return typeof HTMLCanvasElement !== 'undefined' && value instanceof HTMLCanvasElement;
}

function isOffscreenCanvas(value: unknown): value is OffscreenCanvas {
  return typeof OffscreenCanvas !== 'undefined' && value instanceof OffscreenCanvas;
}

function resolveCanvas(Module: Record<string, unknown>): HTMLCanvasElement | OffscreenCanvas {
  // 1. Module['emX11Canvas'] (user override)
  const explicit = Module['emX11Canvas'];
  if (isElementCanvas(explicit) || isOffscreenCanvas(explicit)) {
    return explicit;
  }

  // 2. Module.canvas (emscripten convention)
  const mc = Module['canvas'];
  if (isElementCanvas(mc) || isOffscreenCanvas(mc)) {
    return mc;
  }

  // 3. document.querySelector('#canvas') (emscripten shell convention)
  if (typeof document !== 'undefined') {
    const qs = document.querySelector('#canvas');
    if (isElementCanvas(qs)) {
      Module['canvas'] = qs;
      return qs;
    }
  }

  // 4. Auto-create a canvas (DOM only — skip in Worker context)
  if (typeof document === 'undefined') {
    throw new Error('em-x11: no canvas provided and document is not available (running in a Worker?)');
  }
  const c = document.createElement('canvas');
  c.id = 'canvas';
  c.width = (Module['emX11Width'] as number) ?? 1024;
  c.height = (Module['emX11Height'] as number) ?? 768;
  c.style.display = 'block';
  c.tabIndex = 0;
  document.body.appendChild(c);
  Module['canvas'] = c;
  Module['emX11Canvas'] = c;
  return c;
}

// Expose as a global so library_em-x11.js can find it during init.
(globalThis as Record<string, unknown>).EmX11DefaultHost = { create: createDefaultHost } satisfies DefaultHostModule;

// Auto-init for Layer 1: when this IIFE runs inside an emscripten
// MODULARIZE=1 factory, `Module` is a `var` in the enclosing scope.
// We call createDefaultHost directly so the EM_JS bridges (which read
// Module['emX11Host']) work immediately, without depending on the
// library_em-x11.js override (which may not take effect if the EM_JS
// bodies in bridges.c are not overridden).
declare var Module: any;
if (typeof Module !== 'undefined' && !Module['emX11Host'] && !Module['emX11NoAutoStart']) {
  createDefaultHost(Module);
}
