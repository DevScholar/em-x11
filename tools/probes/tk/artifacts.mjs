#!/usr/bin/env node
/*
 * Staleness gate and rebuild for the two probe artifacts.
 *
 *   host  build/artifacts/em-x11-default-host.js
 *         Vite IIFE that the Tk runtime inlines with --pre-js.
 *   app   tools/probes/tk/app-build/app-path.js
 *         Vite bundle of the application-path probe entry plus the
 *         TypeScript API under src/.
 *
 * Both artifacts sit behind a source tree they do not import at build
 * time, so a forgotten rebuild leaves an old copy in place and the probe
 * still passes. This script owns the dependency list for both and gives
 * CI one command to verify them.
 *
 * Usage:
 *   node tools/probes/tk/artifacts.mjs --check [host|app] [--quiet]
 *   node tools/probes/tk/artifacts.mjs --build [host|app]
 *
 * Without a target both are handled, host first. --check exits 1 when an
 * artifact is missing or older than its newest input. --build rebuilds
 * only the stale ones and exits with the Vite status on failure.
 * No network access is involved, Vite comes from node_modules.
 */

import { spawnSync } from 'node:child_process';
import { readdirSync, statSync } from 'node:fs';
import { dirname, join, relative, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';

const HERE = dirname(fileURLToPath(import.meta.url));
const REPO_ROOT = resolve(HERE, '../../..');
const VITE = join(REPO_ROOT, 'node_modules/vite/bin/vite.js');

function collectTypeScript(directory, out) {
  for (const entry of readdirSync(directory, { withFileTypes: true })) {
    const path = join(directory, entry.name);
    if (entry.isDirectory()) collectTypeScript(path, out);
    else if (entry.name.endsWith('.ts')) out.push(path);
  }
  return out;
}

function mtimeOf(path) {
  try {
    return statSync(path).mtimeMs;
  } catch {
    return null;
  }
}

/* Every TypeScript source can land in either bundle, so both share this
 * base list. package.json covers dependency changes that alter the Vite
 * output. */
const sharedInputs = collectTypeScript(join(REPO_ROOT, 'src'), [
  join(REPO_ROOT, 'package.json'),
]);

const ARTIFACTS = {
  host: {
    label: 'host bundle',
    output: join(REPO_ROOT, 'build/artifacts/em-x11-default-host.js'),
    inputs: [...sharedInputs, join(REPO_ROOT, 'vite.host.config.ts')],
    config: 'vite.host.config.ts',
  },
  app: {
    label: 'app bundle',
    output: join(HERE, 'app-build/app-path.js'),
    inputs: [
      ...sharedInputs,
      join(HERE, 'app-path.ts'),
      join(HERE, 'suite-tk.js'),
      join(HERE, 'vite.app.config.ts'),
    ],
    config: 'tools/probes/tk/vite.app.config.ts',
  },
};

const ORDER = ['host', 'app'];

function inspect(artifact) {
  let newest = { path: '', time: -Infinity };
  for (const input of artifact.inputs) {
    const time = mtimeOf(input);
    if (time !== null && time > newest.time) newest = { path: input, time };
  }
  const outputTime = mtimeOf(artifact.output);
  return {
    outputTime,
    newest,
    fresh: outputTime !== null && outputTime >= newest.time,
    sources: artifact.inputs.length,
  };
}

function describeStale(artifact, state) {
  if (state.outputTime === null) {
    return `${relative(REPO_ROOT, artifact.output)} is missing`;
  }
  return `${relative(REPO_ROOT, artifact.output)} is older than ${relative(REPO_ROOT, state.newest.path)}`;
}

function usage(message) {
  if (message) console.error(message);
  console.error('usage: node tools/probes/tk/artifacts.mjs (--check|--build) [host|app] [--quiet]');
  process.exit(2);
}

const argv = process.argv.slice(2);
let mode = null;
let quiet = false;
let target = null;

for (const argument of argv) {
  if (argument === '--check' || argument === '--build') {
    if (mode !== null) usage(`two modes given: ${mode} and ${argument}`);
    mode = argument;
  } else if (argument === '--quiet') {
    quiet = true;
  } else if (argument in ARTIFACTS) {
    if (target !== null) usage(`two artifacts given: ${target} and ${argument}`);
    target = argument;
  } else {
    usage(`unknown argument: ${argument}`);
  }
}

if (mode === null) usage('missing mode');
const targets = target === null ? ORDER : [target];

let failed = 0;

/* --quiet keeps the success lines out of CI logs. Failures and rebuild
 * notices still print, because both change what the caller should do. */
function reportFresh(artifact, state) {
  if (quiet) return;
  console.log(`${artifact.label}: up to date (${state.sources} inputs, newest ${relative(REPO_ROOT, state.newest.path)})`);
}

for (const name of targets) {
  const artifact = ARTIFACTS[name];
  const state = inspect(artifact);

  if (mode === '--check') {
    if (state.fresh) {
      reportFresh(artifact, state);
    } else {
      console.error(`${artifact.label}: ${describeStale(artifact, state)}`);
      failed = 1;
    }
    continue;
  }

  if (state.fresh) {
    reportFresh(artifact, state);
    continue;
  }

  if (mtimeOf(VITE) === null) {
    console.error('artifact build: node_modules/vite is missing, run pnpm install');
    process.exit(1);
  }

  console.log(`${artifact.label}: ${describeStale(artifact, state)}, rebuilding`);
  const result = spawnSync(
    process.execPath,
    [VITE, 'build', '-c', artifact.config],
    { cwd: REPO_ROOT, stdio: 'inherit' },
  );
  if (result.error) {
    console.error(`artifact build: ${String(result.error)}`);
    process.exit(1);
  }
  if (result.status !== 0) process.exit(result.status ?? 1);
}

process.exit(failed);
