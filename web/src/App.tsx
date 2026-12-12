import { useMemo, useRef, useState } from "react";
import { translateLine, arrowToPipe, type Direction } from "./lib/translator";
import { setPackageTarget } from "./lib/commands";
import { detectSyntax } from "./lib/detect";
import { explain, readShared, shareLink, type Lang } from "./lib/explain";
import { joinBashBlock } from "./lib/block";
import { WORKLOADS } from "./lib/workloads";
import { WorkloadPlayer } from "./WorkloadPlayer";

const EXAMPLES = [
  "ls -la -> grep .txt",
  "find . -name '*.log' && rm -rf build",
  "export API_KEY=abc123",
  "cat $HOME/notes.md -> head -n 5",
  "ps -> grep node; kill -9 1234",
  "curl -o out.json https://api.example.com",
  "tar -xzf release.tar.gz",
  "sort -u names.txt -> uniq",
  "ln -s /opt/app/current app",
  "killall -9 node",
];

const SHOWCASE_COMMANDS = [
  "ls -la",
  "cd /var/log",
  "pwd",
  "mkdir new-folder",
  "rm -rf build",
  "cp -r src dist",
  "mv old.txt new.txt",
  "touch notes.txt",
  "cat notes.txt",
  "head -n 20 notes.txt",
  "tail -f app.log",
  "grep -i error app.log",
  "find . -name '*.log'",
  "echo Hello World",
  "export API_KEY=abc123",
  "ps",
  "kill -9 1234",
  "which node",
  "du notes.txt",
  "df",
];

function CopyButton({ text }: { text: string }) {
  const [copied, setCopied] = useState(false);

  const handleCopy = async () => {
    if (!text) return;
    try {
      await navigator.clipboard.writeText(text);
      setCopied(true);
      setTimeout(() => setCopied(false), 1500);
    } catch {
    }
  };

  return (
    <button
      onClick={handleCopy}
      disabled={!text}
      className="text-xs px-2 py-1 rounded-md border border-slate-700 text-slate-400 hover:text-white hover:border-slate-500 disabled:opacity-40 disabled:hover:text-slate-400 disabled:hover:border-slate-700 transition-colors shrink-0"
    >
      {copied ? "Copied!" : "Copy"}
    </button>
  );
}

function detectInput(text: string): ReturnType<typeof detectSyntax> {
  for (const row of text.split(/\r?\n/)) {
    const s = detectSyntax(arrowToPipe(row));
    if (s !== "neutral") return s;
  }
  return "neutral";
}

function ShareButton({ input, mode }: { input: string; mode: Direction | "auto" }) {
  const [done, setDone] = useState(false);

  const handleShare = async () => {
    const link = shareLink(input, mode);
    try {
      history.replaceState(null, "", link);
      await navigator.clipboard.writeText(link);
      setDone(true);
      setTimeout(() => setDone(false), 1500);
    } catch {
    }
  };

  return (
    <button
      onClick={handleShare}
      disabled={!input}
      className="text-xs px-2 py-1 rounded-md border border-slate-700 text-slate-400 hover:text-white hover:border-slate-500 disabled:opacity-40 transition-colors shrink-0"
    >
      {done ? "Link copied!" : "Share"}
    </button>
  );
}

function TranslatorTab() {
  const shared = useMemo(() => readShared(), []);
  const [mode, setMode] = useState<Direction | "auto">(shared?.dir ?? "auto");
  const [input, setInput] = useState(shared?.input ?? EXAMPLES[0]);
  const [showExplain, setShowExplain] = useState(false);
  const [lang, setLang] = useState<Lang>(() => {
    try {
      return navigator.language.toLowerCase().startsWith("de") ? "de" : "en";
    } catch {
      return "en";
    }
  });
  const [pkg, setPkg] = useState<"apt" | "brew">(() => {
    try {
      return /mac/i.test(navigator.platform) ? "brew" : "apt";
    } catch {
      return "apt";
    }
  });
  const explained = useMemo(() => (showExplain ? explain(input, lang) : []), [showExplain, input, lang]);

  const detected = useMemo(() => detectInput(input), [input]);
  const lastAutoDir = useRef<Direction>("bashToPs");
  if (mode === "auto" && detected !== "neutral") {
    lastAutoDir.current = detected === "bash" ? "bashToPs" : "psToBash";
  }
  const dir: Direction = mode === "auto" ? lastAutoDir.current : mode;
  const setDir = setMode;

  const output = useMemo(() => {
    try {
      setPackageTarget(pkg);
      return input
        .split(/\r?\n/)
        .map((row) => (row.trim() === "" || row.trim().startsWith("#") ? row : translateLine(row.trim(), dir)))
        .join("\n");
    } catch {
      return "";
    }
  }, [input, dir, pkg]);

  const sourceLabel = dir === "bashToPs" ? "Bash" : "PowerShell";
  const targetLabel = dir === "bashToPs" ? "PowerShell" : "Bash";
  const prompt = dir === "bashToPs" ? "$" : "PS>";
  const targetPrompt = dir === "bashToPs" ? "PS>" : "$";

  return (
    <>
      <div className="flex justify-center mb-4">
        <div className="inline-flex flex-wrap justify-center rounded-lg border border-slate-700 bg-slate-900/60 p-1 text-sm">
          <button
            onClick={() => setDir("auto")}
            className={`px-3 py-1.5 rounded-md transition-colors ${
              mode === "auto" ? "bg-emerald-500/20 text-emerald-300" : "text-slate-400 hover:text-slate-200"
            }`}
          >
            Auto{mode === "auto" ? ` (${detected === "neutral" ? "both shells" : detected === "bash" ? "Bash" : "PowerShell"})` : ""}
          </button>
          <button
            onClick={() => setDir("bashToPs")}
            className={`px-3 py-1.5 rounded-md transition-colors ${
              mode === "bashToPs" ? "bg-emerald-500/20 text-emerald-300" : "text-slate-400 hover:text-slate-200"
            }`}
          >
            Bash → PowerShell
          </button>
          <button
            onClick={() => setDir("psToBash")}
            className={`px-3 py-1.5 rounded-md transition-colors ${
              mode === "psToBash" ? "bg-emerald-500/20 text-emerald-300" : "text-slate-400 hover:text-slate-200"
            }`}
          >
            PowerShell → Bash
          </button>
        </div>
      </div>

      <div className="rounded-xl border border-slate-700 bg-[#0f1218] shadow-2xl overflow-hidden">
        <div className="flex items-center gap-1.5 px-4 py-2.5 border-b border-slate-800 bg-slate-900/40">
          <span className="h-3 w-3 rounded-full bg-red-500/70" />
          <span className="h-3 w-3 rounded-full bg-yellow-500/70" />
          <span className="h-3 w-3 rounded-full bg-green-500/70" />
          <span className="ml-3 text-xs text-slate-500 flex-1">{sourceLabel} input</span>
          <button
            onClick={() => setShowExplain((v) => !v)}
            className={`text-xs px-2 py-1 mr-2 rounded-md border transition-colors shrink-0 ${
              showExplain ? "border-emerald-500/50 text-emerald-300" : "border-slate-700 text-slate-400 hover:text-white hover:border-slate-500"
            }`}
          >
            Explain
          </button>
          <ShareButton input={input} mode={mode} />
          <span className="w-2" />
          <CopyButton text={input} />
        </div>
        <div className="flex items-center gap-2 px-4 py-3">
          <span className="text-emerald-400 select-none">{prompt}</span>
          <textarea
            value={input}
            rows={Math.min(12, Math.max(1, input.split("\n").length))}
            onChange={(e) => setInput(e.target.value)}
            spellCheck={false}
            autoCapitalize="off"
            autoCorrect="off"
            className="flex-1 bg-transparent outline-none resize-none text-slate-100 placeholder:text-slate-600"
            placeholder={mode === "auto" ? "Type a Bash or PowerShell command…" : `Type a ${sourceLabel} command…`}
          />
        </div>
      </div>

      <div className="mt-4 rounded-xl border border-slate-700 bg-[#0f1218] shadow-2xl overflow-hidden">
        <div className="flex items-center px-4 py-2.5 border-b border-slate-800 bg-slate-900/40">
          <span className="text-xs text-slate-500 flex-1">{targetLabel} output</span>
          {dir === "psToBash" && (
            <label className="text-xs text-slate-500 mr-3 flex items-center gap-1.5">
              Packages
              <select
                value={pkg}
                onChange={(e) => setPkg(e.target.value as "apt" | "brew")}
                className="bg-slate-900 border border-slate-700 rounded px-1.5 py-0.5 text-slate-300"
              >
                <option value="apt">apt (Linux)</option>
                <option value="brew">brew (macOS)</option>
              </select>
            </label>
          )}
          <CopyButton text={output} />
        </div>
        <div className="flex items-start gap-2 px-4 py-3 min-h-[3rem]">
          <span className="text-sky-400 select-none">{targetPrompt}</span>
          <code className="flex-1 whitespace-pre-wrap break-all text-slate-100">
            {output || <span className="text-slate-600">(empty)</span>}
          </code>
        </div>
      </div>

      {showExplain && (
        <div className="mt-4 rounded-xl border border-slate-700 bg-[#0f1218] shadow-2xl overflow-hidden">
          <div className="flex items-center px-4 py-2.5 border-b border-slate-800 bg-slate-900/40 text-xs text-slate-500">
            <span className="flex-1">{lang === "de" ? "Was jeder Teil bedeutet" : "What each part means"}</span>
            {(["en", "de"] as const).map((l) => (
              <button
                key={l}
                onClick={() => setLang(l)}
                className={`px-2 py-0.5 rounded ${lang === l ? "bg-emerald-500/20 text-emerald-300" : "hover:text-slate-200"}`}
              >
                {l.toUpperCase()}
              </button>
            ))}
          </div>
          <div className="divide-y divide-slate-800">
            {explained.length === 0 && <p className="px-4 py-3 text-sm text-slate-600">(nothing to explain)</p>}
            {explained.map((l, i) => (
              <div key={i} className="grid grid-cols-[minmax(5rem,auto)_1fr] gap-x-4 px-4 py-2 text-sm">
                <code className="text-emerald-300 break-all">{l.part}</code>
                <span className="text-slate-300">{l.text}</span>
              </div>
            ))}
          </div>
        </div>
      )}

      <div className="mt-6">
        <p className="text-xs text-slate-500 mb-2">Try:</p>
        <div className="flex flex-wrap gap-2">
          {EXAMPLES.map((ex) => (
            <button
              key={ex}
              onClick={() => setInput(ex)}
              className="text-xs px-2.5 py-1.5 rounded-md border border-slate-700 bg-slate-900/40 text-slate-300 hover:border-slate-500 hover:text-white transition-colors"
            >
              {ex}
            </button>
          ))}
        </div>
      </div>

      <footer className="mt-12 text-center text-xs text-slate-600">
        Supports pipes (| or the more intuitive -&gt;), redirects (&gt;, &gt;&gt;, &lt;), chaining (&amp;&amp;, ||, ;), and $VAR ⇄ $env:VAR.
      </footer>
    </>
  );
}

function ShowcaseTab() {
  const rows = useMemo(
    () =>
      SHOWCASE_COMMANDS.map((bash) => ({
        bash,
        ps: (() => {
          try {
            return translateLine(bash, "bashToPs");
          } catch {
            return "";
          }
        })(),
      })),
    []
  );

  return (
    <div className="rounded-xl border border-slate-700 bg-[#0f1218] shadow-2xl overflow-hidden">
      <div className="grid grid-cols-[1fr_auto_1fr_auto] gap-x-3 px-4 py-2.5 border-b border-slate-800 bg-slate-900/40 text-xs text-slate-500">
        <span>Bash</span>
        <span />
        <span>PowerShell</span>
        <span />
      </div>
      <div className="divide-y divide-slate-800">
        {rows.map(({ bash, ps }) => (
          <div key={bash} className="grid grid-cols-[1fr_auto_1fr_auto] gap-x-3 items-center px-4 py-2.5">
            <code className="text-emerald-300 truncate" title={bash}>
              {bash}
            </code>
            <CopyButton text={bash} />
            <code className="text-sky-300 truncate" title={ps}>
              {ps}
            </code>
            <CopyButton text={ps} />
          </div>
        ))}
      </div>
    </div>
  );
}

function WorkloadsTab() {
  const [name, setName] = useState(WORKLOADS[0].name);
  const wl = WORKLOADS.find((w) => w.name === name) ?? WORKLOADS[0];
  const rows = useMemo(
    () =>
      wl.steps.map((bash, i) => {
        let ps = "";
        try {
          ps = translateLine(joinBashBlock(bash), "bashToPs");
        } catch {
          ps = "";
        }
        return { bash, ps, out: wl.outputs[i] ?? "" };
      }),
    [wl]
  );
  const allBash = wl.steps.join("\n");
  const allPs = rows.map((r) => r.ps).join("\n");

  return (
    <>
      <div className="flex flex-wrap gap-2 mb-3">
        {WORKLOADS.map((w) => (
          <button
            key={w.name}
            onClick={() => setName(w.name)}
            className={`text-xs px-2.5 py-1.5 rounded-md border transition-colors ${
              w.name === wl.name
                ? "border-sky-500 bg-sky-500/20 text-sky-300"
                : "border-slate-700 bg-slate-900/40 text-slate-300 hover:border-slate-500 hover:text-white"
            }`}
          >
            {w.name}
          </button>
        ))}
      </div>
      <p className="text-sm text-slate-400 mb-3">
        {wl.title} <span className="text-slate-600">· {wl.steps.length} steps</span>
        <span className="ml-3 inline-flex gap-1 align-middle">
          <CopyButton text={allBash} />
          <CopyButton text={allPs} />
        </span>
      </p>
      <p className="text-xs text-slate-500 mb-3">
        Run it yourself in PolyShell: <code className="text-slate-300">demo {wl.name}</code> (runs in a temporary folder and cleans up). Char by char: <code className="text-slate-300">demo {wl.name} play</code>, one Enter per step: <code className="text-slate-300">demo {wl.name} step</code>.
      </p>
      <WorkloadPlayer name={wl.name} rows={rows} />
      <div className="rounded-xl border border-slate-700 bg-[#0f1218] shadow-2xl overflow-hidden">
        <div className="grid grid-cols-[1fr_1fr] gap-x-3 px-4 py-2.5 border-b border-slate-800 bg-slate-900/40 text-xs text-slate-500">
          <span>Bash</span>
          <span>PowerShell</span>
        </div>
        <div className="divide-y divide-slate-800">
          {rows.map(({ bash, ps }, i) => (
            <div key={i} className="grid grid-cols-1 sm:grid-cols-[1fr_1fr] gap-x-3 gap-y-1 px-4 py-2.5">
              <code className="text-emerald-300 whitespace-pre-wrap break-all">{bash}</code>
              <code className="text-sky-300 whitespace-pre-wrap break-all">{ps}</code>
            </div>
          ))}
        </div>
      </div>
    </>
  );
}

const CLONE_CMD = "git clone https://github.com/GilbertZennerDev/PolyShell.git";

const DOWNLOAD_TARGETS = [
  {
    os: "Windows",
    command: `${CLONE_CMD} && cd PolyShell && cmake -B build && cmake --build build --config Release`,
    note: "Produces build\\Release\\polyshell.exe (MSVC). Requires CMake 3.16+ and a C++17 toolchain (Visual Studio Build Tools).",
  },
  {
    os: "Linux",
    command: `${CLONE_CMD} && cd PolyShell && cmake -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build`,
    note: "Produces build/polyshell. Requires CMake 3.16+, a C++17 compiler, and PowerShell (pwsh) on PATH for the PowerShell-backend tests.",
  },
];

function DownloadTab() {
  return (
    <div className="grid sm:grid-cols-2 gap-4">
      <div className="sm:col-span-2 rounded-xl border border-emerald-700/60 bg-[#0f1218] shadow-2xl p-4 flex flex-col sm:flex-row sm:items-center gap-3">
        <div className="flex-1">
          <div className="text-sm font-semibold text-white">Windows — ready-made, nothing to install or compile</div>
          <p className="text-xs text-slate-400 mt-1">
            One file, built from the newest code. Later, type <code className="text-slate-200">update</code> inside PolyShell: it fetches the newest file from this page by itself.
          </p>
        </div>
        <a
          href="/download/polyshell-windows-x64.exe"
          download
          className="text-sm px-4 py-2 rounded-md bg-emerald-600 hover:bg-emerald-500 text-white font-medium text-center"
        >
          Download polyshell.exe
        </a>
      </div>
      {DOWNLOAD_TARGETS.map(({ os, command, note }) => (
        <div key={os} className="rounded-xl border border-slate-700 bg-[#0f1218] shadow-2xl overflow-hidden flex flex-col">
          <div className="px-4 py-2.5 border-b border-slate-800 bg-slate-900/40">
            <span className="text-sm font-semibold text-white">{os}</span>
          </div>
          <div className="p-4 flex flex-col gap-3 flex-1">
            <div className="flex items-center gap-2">
              <code className="flex-1 text-xs text-slate-200 bg-slate-900/60 rounded-md px-2.5 py-1.5 whitespace-pre-wrap break-all" title={command}>
                {command}
              </code>
              <CopyButton text={command} />
            </div>
            <p className="text-xs text-slate-500 mt-auto">{note}</p>
          </div>
        </div>
      ))}
      <p className="sm:col-span-2 text-center text-xs text-slate-500">
        Or build it yourself from source (needed on Linux/macOS, where there is no ready-made file yet).{" "}
        <a
          href="https://github.com/GilbertZennerDev/PolyShell"
          className="underline decoration-dotted hover:text-slate-300"
          target="_blank"
          rel="noreferrer"
        >
          Source on GitHub
        </a>
        .
      </p>
    </div>
  );
}

function App() {
  const [tab, setTab] = useState<"translator" | "showcase" | "workloads" | "download">("translator");

  return (
    <div className="min-h-screen text-slate-100 font-mono flex flex-col items-center px-4 py-10 sm:py-16">
      <div className="w-full max-w-3xl">
        <header className="mb-8 text-center">
          <h1 className="text-2xl sm:text-3xl font-semibold tracking-tight text-white">PolyShell</h1>
          <p className="mt-2 text-sm text-slate-400">
            Rule-based Bash ⇄ PowerShell translator — no LLM, deterministic, offline.
          </p>
          <p className="mt-1 text-xs text-slate-500">
            This page ports the{" "}
            <a
              href="https://github.com/GilbertZennerDev/PolyShell"
              className="underline decoration-dotted hover:text-slate-300"
              target="_blank"
              rel="noreferrer"
            >
              C++ translation engine
            </a>{" "}
            to run live in your browser. It shows the translated command only — nothing here actually executes.
          </p>
          <p className="mt-2 text-sm">
            <a href="/docs.html" className="text-sky-300 underline hover:text-sky-200">
              Read the docs: every feature and how to use it
            </a>
          </p>
        </header>

        <div className="flex justify-center mb-6">
          <div className="inline-flex rounded-lg border border-slate-700 bg-slate-900/60 p-1 text-sm">
            <button
              onClick={() => setTab("translator")}
              className={`px-4 py-1.5 rounded-md transition-colors ${
                tab === "translator" ? "bg-sky-500/20 text-sky-300" : "text-slate-400 hover:text-slate-200"
              }`}
            >
              Translator
            </button>
            <button
              onClick={() => setTab("showcase")}
              className={`px-4 py-1.5 rounded-md transition-colors ${
                tab === "showcase" ? "bg-sky-500/20 text-sky-300" : "text-slate-400 hover:text-slate-200"
              }`}
            >
              Showcase
            </button>
            <button
              onClick={() => setTab("workloads")}
              className={`px-4 py-1.5 rounded-md transition-colors ${
                tab === "workloads" ? "bg-sky-500/20 text-sky-300" : "text-slate-400 hover:text-slate-200"
              }`}
            >
              Workloads
            </button>
            <button
              onClick={() => setTab("download")}
              className={`px-4 py-1.5 rounded-md transition-colors ${
                tab === "download" ? "bg-sky-500/20 text-sky-300" : "text-slate-400 hover:text-slate-200"
              }`}
            >
              Download
            </button>
          </div>
        </div>

        {tab === "translator" && <TranslatorTab />}
        {tab === "showcase" && <ShowcaseTab />}
        {tab === "workloads" && <WorkloadsTab />}
        {tab === "download" && <DownloadTab />}
      </div>
    </div>
  );
}

export default App;
