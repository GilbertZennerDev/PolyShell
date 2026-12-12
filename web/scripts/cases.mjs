import fs from "node:fs";
import os from "node:os";
import path from "node:path";
import { fileURLToPath, pathToFileURL } from "node:url";
import { build } from "esbuild";

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "..");
const casesFile = path.resolve(root, "..", "tests", "translate_cases.txt");
const out = path.join(fs.mkdtempSync(path.join(os.tmpdir(), "polyshell-web-")), "translator.mjs");

await build({
  entryPoints: [path.join(root, "src", "lib", "translator.ts")],
  bundle: true,
  format: "esm",
  outfile: out,
  logLevel: "silent",
});
const { translateLine } = await import(pathToFileURL(out).href);

let total = 0;
const fails = [];
for (const line of fs.readFileSync(casesFile, "utf8").split(/\r?\n/)) {
  if (!line || line[0] === "#") continue;
  const p = line.split("\t");
  if (p.length < 3 || p[0] === "ph") continue;
  total++;
  const got = translateLine(p[1], p[0] === "b2p" ? "bashToPs" : "psToBash");
  if (got !== p[2]) fails.push({ kind: p[0], input: p[1], expected: p[2], got });
}
for (const f of fails) console.log(`FAIL ${f.kind}: ${f.input}\n  expected: ${f.expected}\n  got     : ${f.got}`);
console.log(`${total - fails.length}/${total} cases match the C++ translator`);
process.exit(fails.length ? 1 : 0);
