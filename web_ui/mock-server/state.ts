import type { WebSocketServer } from "ws";
import type { FiringProfile, HistoryRecord, KilnSettings } from "../src/app/types/kiln";
import { mockProfiles } from "../src/app/data/mockProfiles";

/** Mirrors HISTORY_MAX_RECORDS in components/history/include/firing_history.h. */
export const HISTORY_MAX_RECORDS = 20;

/** Mirrors `firing_error_code_t` (components/firing_engine/include/firing_types.h). */
export const FIRING_ERR = {
  NONE: 0,
  TC_FAULT: 1,
  OVER_TEMP: 2,
  NOT_RISING: 3,
  RUNAWAY: 4,
  EMERGENCY_STOP: 5,
  INVALID_PROFILE: 6,
} as const;

const nowS = () => Math.floor(Date.now() / 1000);

/**
 * Seeded history, newest first — the order `history_get_records()` returns,
 * since `history_firing_end()` prepends. The mock used to list them oldest
 * first, which is not what a device shows.
 *
 * One record is a real failure. Every seeded record used to carry
 * `errorCode: 0`, so the history detail's cause line (#235) was dead code in
 * dev, in the tests, and in the published demo (#239).
 */
const seedHistory = (): HistoryRecord[] => [
  {
    id: 4,
    startTime: nowS() - 3600 * 2,
    profileName: "Custom Test",
    profileId: "custom-test",
    peakTemp: 850,
    durationS: 5400,
    outcome: "aborted",
    errorCode: FIRING_ERR.NONE,
  },
  {
    id: 3,
    startTime: nowS() - 3600 * 8,
    profileName: "Glaze Cone 6",
    profileId: "glaze-6",
    peakTemp: 1043,
    durationS: 12600,
    outcome: "error",
    errorCode: FIRING_ERR.TC_FAULT,
  },
  {
    id: 2,
    startTime: nowS() - 86400,
    profileName: "Glaze Cone 6",
    profileId: "glaze-6",
    peakTemp: 1222,
    durationS: 21600,
    outcome: "complete",
    errorCode: FIRING_ERR.NONE,
  },
  {
    id: 1,
    startTime: nowS() - 86400 * 3,
    profileName: "Bisque Cone 04",
    profileId: "bisque-04",
    peakTemp: 1063,
    durationS: 14400,
    outcome: "complete",
    errorCode: FIRING_ERR.NONE,
  },
];

export const state = {
  profiles: JSON.parse(JSON.stringify(mockProfiles)) as FiringProfile[],

  settings: {
    tempUnit: "C",
    maxSafeTemp: 1400,
    alarmEnabled: true,
    autoShutdown: true,
    notificationsEnabled: true,
    elementWatts: 5000,
    electricityCostKwh: 0.15,
    lidMode: "pause",
  } as KilnSettings,

  /** Newest first, like history_get_records(). */
  history: seedHistory(),
  nextHistoryId: 5,

  /** CSV traces of the firings run since startup, by history id. */
  traces: new Map<number, string>(),

  /**
   * The two app slots, as GET /ota/status reports them (#177).
   *
   * `pendingVerify` starts false because ota_confirm.c has, by the time any
   * client asks, normally already marked the running image valid; POST
   * /ota/rollback flips the boot slot rather than pretending to reboot, so the
   * Firmware Partitions card shows a real state change in the dev server.
   */
  ota: {
    running: "ota_0",
    /** Version of the image in the running slot; changes when a rollback swaps it. */
    runningVersion: "2.0.0-mock",
    bootPartition: "ota_0",
    nextUpdate: "ota_1",
    pendingVerify: false,
    rollbackAvailable: true,
  },

  wifi: {
    connected: true,
    apMode: false,
    ip: "192.168.1.50",
    savedSsid: "HomeNetwork" as string | undefined,
  },

  wss: null as WebSocketServer | null,
  interval: null as ReturnType<typeof setInterval> | null,
  startupTime: Date.now(),

  // Simulation speed multiplier (real-seconds per tick). Node adapters set this
  // from VITE_MOCK_SPEED/MOCK_SPEED; the browser demo sets it in installDemo().
  speed: 60,

  // Transport-agnostic broadcast fan-out. Each subscriber receives the
  // already-serialized WS message string. The Node adapters register a
  // subscriber that forwards to wss.clients; the browser demo registers one
  // that feeds its in-page fake WebSocket. This is what lets a single
  // simulator core drive the dev server, the iOS standalone mock, and the
  // serverless GitHub Pages demo.
  subscribers: new Set<(msg: string) => void>(),

  // Device log (#189). The firmware keeps a byte ring; counting lines is close
  // enough for a mock, and the counters the API publishes are what the UI
  // renders — `droppedLines` in particular, which is how a diagnostics bundle
  // admits it only holds a window onto the firing.
  log: [] as string[],
  logDropped: 0,
  logTotal: 0,
};

/** Mirrors CONFIG_KILN_LOG_BUFFER_BYTES's default (main/Kconfig.projbuild). */
export const MOCK_LOG_CAPACITY_BYTES = 6144;

/** Lines the mock retains. The device bounds by bytes; this bounds by count. */
export const MOCK_LOG_MAX_LINES = 200;

/**
 * Append a line in the firmware's own console format — `I (12345) tag: message`
 * — since that is exactly what device_log captures off the UART stream and what
 * anyone reading a bundle from a real kiln will see next to it.
 */
export function mockLog(
  level: "I" | "W" | "E",
  tag: string,
  message: string,
  uptimeMs = Date.now() - state.startupTime,
): void {
  state.log.push(`${level} (${uptimeMs}) ${tag}: ${message}`);
  state.logTotal++;
  while (state.log.length > MOCK_LOG_MAX_LINES) {
    state.log.shift();
    state.logDropped++;
  }
}

mockLog("I", "main", "=== Bisque 2.0.0-mock ===");
mockLog("I", "wifi", `connected, ip=${state.wifi.ip}`);
mockLog("I", "web_server", "HTTP server started");
