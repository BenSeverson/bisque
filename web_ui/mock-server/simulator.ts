/**
 * Runs the simulated controller (./kiln) against the wall clock, broadcasts its
 * telemetry, and keeps the firing history it reports — the parts of the device
 * outside the firing engine.
 */
import { Kiln, type KilnHost } from "./kiln";
import { state, mockLog, HISTORY_MAX_RECORDS } from "./state";
import type { HistoryRecord } from "../src/app/types/kiln";

/**
 * How much faster still time runs while nothing is firing. A kiln takes most of
 * a day to cool, and the firmware rightly refuses to start a profile whose
 * first target is below the current temperature; at the demo's 60x alone, a
 * visitor who stopped a hot firing would wait many minutes to start another.
 */
const IDLE_SPEEDUP = 10;

/** The firing being recorded, between history_firing_start() and _end(). */
let open: { id: string; name: string; startedAtS: number; trace: string[] } | null = null;

const host: KilnHost = {
  log: (level, tag, message, uptimeMs) => mockLog(level as "I" | "W" | "E", tag, message, uptimeMs),
  historyStart: (id, name) => {
    open = { id, name, startedAtS: Math.floor(Date.now() / 1000), trace: ["time_s,temp_c"] };
  },
  historySample: (temp) => {
    open?.trace.push(`${(open.trace.length - 1) * 60},${temp.toFixed(1)}`);
  },
  historyEnd: (outcome, peakTemp, durationS, errorCode) => {
    // As firing_history.c: nothing is open during an armed delay or a tune.
    if (!open) return;
    const id = state.nextHistoryId++;
    state.history.unshift({
      id,
      startTime: open.startedAtS,
      profileName: open.name,
      profileId: open.id,
      peakTemp,
      durationS,
      outcome: outcome as HistoryRecord["outcome"],
      errorCode,
    });
    state.traces.set(id, open.trace.join("\n"));
    for (const evicted of state.history.splice(HISTORY_MAX_RECORDS)) {
      state.traces.delete(evicted.id);
    }
    open = null;
  },
};

export let kiln = createKiln();

function createKiln(): Kiln {
  const k = new Kiln(host);
  k.configure(state.settings);
  return k;
}

/** Hand the stored settings to the firmware, and keep what it made of them. */
export function applySettings(): void {
  kiln.configure(state.settings);
  state.settings.maxSafeTemp = kiln.maxSafeTemp;
}

/**
 * Start the 1 Hz telemetry ticker.
 *
 * The firmware broadcasts a temp_update every second unconditionally, including
 * while idle — which is how the UI tells "idle" from "device gone".
 */
export function ensureTicking(): void {
  state.interval ??= setInterval(tick, 1000);
}

function tick(): void {
  kiln.advance(kiln.isActive ? state.speed : state.speed * IDLE_SPEEDUP);
  broadcast();
}

export function broadcast(): void {
  if (state.subscribers.size === 0) return;
  const frame = kiln.wsFrame();
  for (const send of state.subscribers) {
    send(frame);
  }
}

/** Test hook: stop the clock and boot a cold controller. */
export function resetKiln(): void {
  if (state.interval) {
    clearInterval(state.interval);
    state.interval = null;
  }
  open = null;
  kiln = createKiln();
}
