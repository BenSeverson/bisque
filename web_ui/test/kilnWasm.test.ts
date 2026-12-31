/**
 * The simulated kiln behind the demo and the mock server is the firmware's own
 * code, compiled ahead of time and committed. This fails when that code has
 * changed since, so the demo cannot go on running older firmware.
 */
import { createHash } from "node:crypto";
import { readFileSync } from "node:fs";
import { join } from "node:path";
import { expect, it } from "vitest";
import { KILN_WASM_SOURCES } from "../mock-server/kilnWasm.generated";

const ROOT = join(__dirname, "../..");

it("the kiln WebAssembly module was built from the current sources", () => {
  const listed = readFileSync(join(ROOT, "simulator/kiln/sources.txt"), "utf8")
    .split("\n")
    .map((line) => line.trim())
    .filter((line) => line && !line.startsWith("#"));
  const current = Object.fromEntries(
    listed.map((path) => [
      path,
      createHash("sha256")
        .update(readFileSync(join(ROOT, path)))
        .digest("hex"),
    ]),
  );
  expect(KILN_WASM_SOURCES, "stale: run `make sim-wasm` and commit the result").toEqual(current);
});
