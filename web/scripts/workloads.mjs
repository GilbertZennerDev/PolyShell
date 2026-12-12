import fs from "node:fs";
import os from "node:os";
import path from "node:path";
import { spawnSync } from "node:child_process";
import { fileURLToPath, pathToFileURL } from "node:url";
import { build } from "esbuild";

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "..");
const out = path.join(fs.mkdtempSync(path.join(os.tmpdir(), "polyshell-web-")), "wl.mjs");
const entry = path.join(path.dirname(out), "entry.ts");
fs.writeFileSync(
  entry,
  `export { translateLine } from ${JSON.stringify(path.join(root, "src/lib/translator.ts").replace(/\\/g, "/"))};
export { joinBashBlock } from ${JSON.stringify(path.join(root, "src/lib/block.ts").replace(/\\/g, "/"))};
export { WORKLOADS } from ${JSON.stringify(path.join(root, "src/lib/workloads.ts").replace(/\\/g, "/"))};`
);
await build({ entryPoints: [entry], bundle: true, format: "esm", outfile: out, logLevel: "silent" });
const { translateLine, joinBashBlock, WORKLOADS } = await import(pathToFileURL(out).href);

const exe = path.resolve(root, "..", "out", "vs", "Release", process.platform === "win32" ? "polyshell.exe" : "polyshell");
const haveExe = fs.existsSync(exe);
let steps = 0;
const fails = [];
for (const w of WORKLOADS) {
  const mine = w.steps.map((s) => translateLine(joinBashBlock(s), "bashToPs"));
  steps += mine.length;
  mine.forEach((t, i) => {
    if (!t || /not supported by PolyShell/.test(t)) fails.push(`${w.name} step ${i + 1}: bad translation: ${t}`);
  });
  if (!haveExe) continue;
  const r = spawnSync(exe, ["--dry-run"], { input: `demo ${w.name}\nexit\n`, encoding: "utf8", env: { ...process.env, POLYSHELL_NO_ANIM: "1" } });
  const theirs = r.stdout.split(/\r?\n/).filter((l) => l.startsWith("  ↳ ")).map((l) => l.slice(4));
  if (theirs.length !== mine.length) {
    fails.push(`${w.name}: C++ printed ${theirs.length} steps, web has ${mine.length}`);
    continue;
  }
  mine.forEach((t, i) => {
    if (t !== theirs[i]) fails.push(`${w.name} step ${i + 1}:\n  web: ${t}\n  c++: ${theirs[i]}`);
  });
}
for (const f of fails) console.log("FAIL " + f);
console.log(`${steps - fails.length}/${steps} workload steps ok${haveExe ? " (compared with C++)" : " (C++ exe not found, no comparison)"}`);
process.exit(fails.length ? 1 : 0);
