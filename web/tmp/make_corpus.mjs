import fs from "node:fs";
const t = fs.readFileSync("tests/detect_test.cpp", "utf8");
const re = /\{"((?:[^"\\]|\\.)*)",\s*Syntax::(\w+)\}/g;
const m = { Bash: "bash", PowerShell: "powershell", Neutral: "neutral" };
const out = [];
for (const x of t.matchAll(re)) out.push({ line: JSON.parse('"' + x[1] + '"'), expected: m[x[2]] });
fs.writeFileSync("tests/detect_corpus.json", JSON.stringify(out, null, 1));
console.log(out.length);
