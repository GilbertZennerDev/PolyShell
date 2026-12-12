import { detectSyntax } from "../src/lib/detect.ts";
import fs from "node:fs";
const cases = JSON.parse(fs.readFileSync(new URL("../../tests/detect_corpus.json", import.meta.url)));
let bad = 0;
for (const c of cases) { const got = detectSyntax(c.line); if (got !== c.expected) { bad++; console.log("FAIL", JSON.stringify(c.line), c.expected, got); } }
console.log(bad ? "FAILED" : `all ${cases.length} TS detect cases passed`);
process.exit(bad ? 1 : 0);
