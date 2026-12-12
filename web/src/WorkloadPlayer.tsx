import { useEffect, useMemo, useRef, useState } from "react";

export interface PlayerRow {
  bash: string;
  ps: string;
  out: string;
}

interface Pos {
  step: number;
  phase: 0 | 1 | 2;
  n: number;
}

const START: Pos = { step: 0, phase: 0, n: 0 };
const SPEEDS = [1, 2, 5, 20];

function outLines(out: string): string[] {
  return out === "" ? [] : out.split("\n");
}

export function WorkloadPlayer({ name, rows }: { name: string; rows: PlayerRow[] }) {
  const [pos, setPos] = useState<Pos>(START);
  const [playing, setPlaying] = useState(false);
  const [stepOnly, setStepOnly] = useState(false);
  const [speed, setSpeed] = useState(2);
  const [finished, setFinished] = useState(false);
  const box = useRef<HTMLDivElement>(null);

  useEffect(() => {
    setPos(START);
    setPlaying(false);
    setStepOnly(false);
    setFinished(false);
  }, [name]);

  useEffect(() => {
    if (!playing) return;
    const row = rows[pos.step];
    if (!row) return;
    let delay = 28;
    let next: Pos | null = null;
    if (pos.phase === 0) {
      if (pos.n < row.bash.length) next = { ...pos, n: pos.n + 1 };
      else {
        delay = 450;
        next = { step: pos.step, phase: 1, n: 0 };
      }
    } else if (pos.phase === 1) {
      delay = 16;
      if (pos.n < row.ps.length) next = { ...pos, n: pos.n + 1 };
      else {
        delay = 450;
        next = { step: pos.step, phase: 2, n: 0 };
      }
    } else {
      const lines = outLines(row.out);
      delay = 110;
      if (pos.n < lines.length) next = { ...pos, n: pos.n + 1 };
      else if (stepOnly) {
        setPlaying(false);
        setStepOnly(false);
        return;
      } else if (pos.step + 1 < rows.length) {
        delay = 650;
        next = { step: pos.step + 1, phase: 0, n: 0 };
      } else {
        setPlaying(false);
        setFinished(true);
        return;
      }
    }
    const t = window.setTimeout(() => setPos(next!), Math.max(1, delay / speed));
    return () => window.clearTimeout(t);
  }, [playing, pos, rows, speed, stepOnly]);

  useEffect(() => {
    const el = box.current;
    if (el) el.scrollTop = el.scrollHeight;
  }, [pos]);

  const started = pos.step > 0 || pos.phase > 0 || pos.n > 0;
  const atStepEnd = pos.phase === 2 && pos.n >= outLines(rows[pos.step]?.out ?? "").length;

  const play = () => {
    if (finished) restart(true);
    else {
      setStepOnly(false);
      setPlaying(true);
    }
  };
  const restart = (andPlay: boolean) => {
    setPos(START);
    setFinished(false);
    setStepOnly(false);
    setPlaying(andPlay);
  };
  const nextStep = () => {
    setFinished(false);
    setStepOnly(true);
    if (started && atStepEnd) {
      if (pos.step + 1 >= rows.length) {
        setStepOnly(false);
        setFinished(true);
        return;
      }
      setPos({ step: pos.step + 1, phase: 0, n: 0 });
    }
    setPlaying(true);
  };

  const done = useMemo(() => rows.slice(0, pos.step), [rows, pos.step]);
  const cur = rows[pos.step];

  const Label = ({ children }: { children: string }) => <div className="text-xs text-slate-500 mt-1">{children}</div>;
  const Block = ({ row, bash, ps, lines }: { row: PlayerRow; bash: string; ps: string | null; lines: string[] | null }) => (
    <div className="px-4 py-3">
      <Label>1. you type (Bash)</Label>
      <code className="block text-emerald-300 whitespace-pre-wrap break-all">$ {bash}</code>
      {ps !== null && (
        <>
          <Label>2. PolyShell translates it to PowerShell</Label>
          <code className="block text-sky-300 whitespace-pre-wrap break-all">↳ {ps}</code>
        </>
      )}
      {lines !== null && (
        <>
          <Label>3. the shell runs it (recorded output)</Label>
          {lines.length === 0 && row.out === "" ? (
            <div className="text-slate-600 text-sm">(no output)</div>
          ) : (
            <pre className="text-slate-200 text-sm whitespace-pre-wrap break-all font-mono">{lines.join("\n")}</pre>
          )}
        </>
      )}
    </div>
  );

  const btn = "text-xs px-3 py-1.5 rounded-md border border-slate-700 bg-slate-900/40 text-slate-200 hover:border-slate-500 hover:text-white transition-colors";

  return (
    <div className="mb-5 rounded-xl border border-slate-700 bg-[#0f1218] shadow-2xl overflow-hidden">
      <div className="flex flex-wrap items-center gap-2 px-4 py-2.5 border-b border-slate-800 bg-slate-900/40">
        <button className={btn} onClick={() => (playing ? setPlaying(false) : play())}>
          {playing ? "Pause" : finished ? "Play again" : started ? "Resume" : "Play"}
        </button>
        <button className={btn} onClick={nextStep} disabled={playing}>
          Next step
        </button>
        <button className={btn} onClick={() => restart(false)} disabled={!started && !finished}>
          Restart
        </button>
        <label className="text-xs text-slate-400 ml-auto flex items-center gap-1.5">
          Speed
          <select
            value={speed}
            onChange={(e) => setSpeed(Number(e.target.value))}
            className="bg-slate-900 border border-slate-700 rounded-md px-1.5 py-1 text-slate-200"
          >
            {SPEEDS.map((s) => (
              <option key={s} value={s}>
                {s}x
              </option>
            ))}
          </select>
        </label>
        <span className="text-xs text-slate-500 w-full sm:w-auto">
          Step {Math.min(pos.step + 1, rows.length)}/{rows.length}
        </span>
      </div>
      <div ref={box} className="max-h-[28rem] overflow-y-auto divide-y divide-slate-800" aria-live="off">
        {!started && !playing && (
          <div className="px-4 py-6 text-sm text-slate-500">
            Press <b className="text-slate-300">Play</b> to watch every step typed out char by char, or <b className="text-slate-300">Next step</b> to go one step at a time.
          </div>
        )}
        {done.map((r, i) => (
          <Block key={i} row={r} bash={r.bash} ps={r.ps} lines={outLines(r.out)} />
        ))}
        {(started || playing) && cur && (
          <Block
            row={cur}
            bash={pos.phase === 0 ? cur.bash.slice(0, pos.n) : cur.bash}
            ps={pos.phase === 0 ? null : pos.phase === 1 ? cur.ps.slice(0, pos.n) : cur.ps}
            lines={pos.phase === 2 ? outLines(cur.out).slice(0, pos.n) : null}
          />
        )}
        {finished && <div className="px-4 py-3 text-sm text-emerald-400">Done. {rows.length} steps.</div>}
      </div>
      <div className="px-4 py-2 border-t border-slate-800 text-xs text-slate-600">
        Output was recorded from a real run of the C++ build on Windows (temporary folder shown as ~/demo). Dates and folder listings are in the language of that machine.
      </div>
    </div>
  );
}
