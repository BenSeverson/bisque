/**
 * The simulated kiln controller: the firmware's own firing engine, PID, safety
 * watchdog and JSON builders, compiled to WebAssembly (simulator/kiln/).
 *
 * This file only crosses the language boundary. What the kiln does is decided
 * in C; change it there and run `make sim-wasm`.
 */
import { KILN_WASM_BASE64 } from "./kilnWasm.generated";

interface KilnExports {
  memory: WebAssembly.Memory;
  _initialize(): void;
  malloc(size: number): number;
  free(ptr: number): void;
  kiln_sim_init(): void;
  kiln_sim_advance(seconds: number): void;
  kiln_sim_uptime_ms(): number;
  kiln_sim_start(profileJson: number, delayMinutes: number): number;
  kiln_sim_autotune_start(setpoint: number, hysteresis: number): number;
  kiln_sim_relay_test(durationS: number): number;
  kiln_sim_stop(): void;
  kiln_sim_autotune_stop(): void;
  kiln_sim_toggle_pause(): void;
  kiln_sim_skip_segment(): void;
  kiln_sim_set_pid(kp: number, ki: number, kd: number): number;
  kiln_sim_configure(maxSafeTemp: number, tcOffsetC: number, lidMode: number): void;
  kiln_sim_max_safe_temp(): number;
  kiln_sim_set_lid(open: number): void;
  kiln_sim_set_temp(tempC: number): void;
  kiln_sim_fault(code: number): void;
  kiln_sim_status_json(): number;
  kiln_sim_ws_json(): number;
  kiln_sim_autotune_json(): number;
  kiln_sim_pid_json(): number;
  kiln_sim_thermocouple_json(): number;
  kiln_sim_is_active(): number;
  kiln_sim_is_emergency(): number;
  kiln_sim_error_code(): number;
  kiln_sim_element_seconds(): number;
}

/** What the firmware reports outward while it runs. */
export interface KilnHost {
  log(level: string, tag: string, message: string, uptimeMs: number): void;
  historyStart(profileId: string, profileName: string): void;
  historySample(tempC: number): void;
  historyEnd(outcome: string, peakTemp: number, durationS: number, errorCode: number): void;
}

/** `lid_mode_t`, in order. */
const LID_MODES = ["warn", "pause", "interlock"];

const ESP_ERR_INVALID_STATE = 0x103;

const decoder = new TextDecoder();
const encoder = new TextEncoder();

const bytes = Uint8Array.from(atob(KILN_WASM_BASE64), (c) => c.charCodeAt(0));
// Asynchronous because browsers may refuse to compile a module this size
// synchronously on the main thread.
const compiled = await WebAssembly.compile(bytes);

function boot(host: KilnHost): KilnExports {
  let booted: KilnExports | null = null;
  const str = (ptr: number) => readString(exports, ptr);
  const { exports: raw } = new WebAssembly.Instance(compiled, {
    host: {
      log: (level: number, tag: number, message: number) =>
        host.log(
          String.fromCharCode(level),
          str(tag),
          str(message),
          booted?.kiln_sim_uptime_ms() ?? 0,
        ),
      history_start: (id: number, name: number) => host.historyStart(str(id), str(name)),
      history_sample: (temp: number) => host.historySample(temp),
      history_end: (outcome: number, peak: number, duration: number, code: number) =>
        host.historyEnd(str(outcome), peak, duration, code),
    },
    wasi_snapshot_preview1: {
      // malloc seeds its hardening with this. Leaving the buffer zeroed is a
      // valid answer and keeps runs repeatable.
      random_get: () => 0,
    },
  });
  const exports = raw as unknown as KilnExports;
  exports._initialize();
  exports.kiln_sim_init();
  booted = exports;
  return exports;
}

function readString(exports: KilnExports, ptr: number): string {
  const memory = new Uint8Array(exports.memory.buffer);
  return decoder.decode(memory.slice(ptr, memory.indexOf(0, ptr)));
}

export class Kiln {
  private c: KilnExports;

  constructor(host: KilnHost) {
    this.c = boot(host);
  }

  private json(ptr: number): unknown {
    return JSON.parse(readString(this.c, ptr));
  }

  /** The API's error message, or null when the command was accepted. */
  private refusal(ptr: number): string | null {
    return ptr === 0 ? null : readString(this.c, ptr);
  }

  advance(seconds: number): void {
    this.c.kiln_sim_advance(seconds);
  }

  start(profile: unknown, delayMinutes: number): string | null {
    const text = encoder.encode(JSON.stringify(profile) + "\0");
    const ptr = this.c.malloc(text.length);
    try {
      new Uint8Array(this.c.memory.buffer).set(text, ptr);
      return this.refusal(this.c.kiln_sim_start(ptr, delayMinutes));
    } finally {
      this.c.free(ptr);
    }
  }

  startAutotune(setpoint: number, hysteresis: number): string | null {
    return this.refusal(this.c.kiln_sim_autotune_start(setpoint, hysteresis));
  }

  testRelay(seconds: number): string | null {
    return this.refusal(this.c.kiln_sim_relay_test(seconds));
  }

  stop(): void {
    this.c.kiln_sim_stop();
  }

  stopAutotune(): void {
    this.c.kiln_sim_autotune_stop();
  }

  togglePause(): void {
    this.c.kiln_sim_toggle_pause();
  }

  skipSegment(): void {
    this.c.kiln_sim_skip_segment();
  }

  setPid(kp: number, ki: number, kd: number): "ok" | "invalid" | "busy" {
    const err = this.c.kiln_sim_set_pid(kp, ki, kd);
    if (err === 0) return "ok";
    return err === ESP_ERR_INVALID_STATE ? "busy" : "invalid";
  }

  configure(settings: { maxSafeTemp: number; tcOffsetC?: number; lidMode?: string }): void {
    this.c.kiln_sim_configure(
      settings.maxSafeTemp,
      settings.tcOffsetC ?? 0,
      Math.max(0, LID_MODES.indexOf(settings.lidMode ?? "pause")),
    );
  }

  /** The limit in force, after the firmware's own clamping. */
  get maxSafeTemp(): number {
    return this.c.kiln_sim_max_safe_temp();
  }

  setLid(open: boolean): void {
    this.c.kiln_sim_set_lid(open ? 1 : 0);
  }

  setTemp(tempC: number): void {
    this.c.kiln_sim_set_temp(tempC);
  }

  /** Break the kiln so that the firmware trips; see kiln_sim_fault(). */
  fault(code: number): void {
    this.c.kiln_sim_fault(code);
  }

  status(): unknown {
    return this.json(this.c.kiln_sim_status_json());
  }

  /** A `temp_update` WebSocket frame, already serialized. */
  wsFrame(): string {
    return readString(this.c, this.c.kiln_sim_ws_json());
  }

  autotuneStatus(): unknown {
    return this.json(this.c.kiln_sim_autotune_json());
  }

  pid(): unknown {
    return this.json(this.c.kiln_sim_pid_json());
  }

  thermocouple(): unknown {
    return this.json(this.c.kiln_sim_thermocouple_json());
  }

  /** `is_active`: firing, armed for a delayed start, or auto-tuning. */
  get isActive(): boolean {
    return this.c.kiln_sim_is_active() !== 0;
  }

  get isEmergency(): boolean {
    return this.c.kiln_sim_is_emergency() !== 0;
  }

  get errorCode(): number {
    return this.c.kiln_sim_error_code();
  }

  get elementSeconds(): number {
    return this.c.kiln_sim_element_seconds();
  }
}
