// SPDX-License-Identifier: GPL-3.0-or-later
// Read completed 6 s windows without opening the live room database.
import assert from "node:assert/strict";
import { existsSync, readFileSync } from "node:fs";
import { join } from "node:path";
import { pauseSummary } from "./frame-pauses.mjs";
import { gpuCpuRate, steadyWindows } from "./gpu-cpu.mjs";

const dirs = process.argv.slice(2);
assert(dirs.length, "Usage: node soak-report.mjs results/load-… [results/load-…]");
const mb = bytes => (bytes / 1e6).toFixed(1);
function browserReport(group, midJoin) {
  const first = group.find(w => w.chrome?.privateBytes || w.chrome?.pssBytes);
  if (!first) return;
  const key = first.chrome.privateBytes ? "privateBytes" : "pssBytes";
  const label = key === "privateBytes" ? "Private Bytes" : "PSS";
  const id = first.chrome.processes.filter(p => p.type === "renderer")
    .sort((a, b) => b.cpuTime - a.cpuTime)[0]?.id;
  const format = n => n == null ? "—" : mb(n);
  console.log(`Chrome の ${label}。既存画面は初回の累積 CPU 時間が最大の renderer（PID ${id}）で推定。単位 MB。\n`);
  console.log("GPU プロセスの CPU 時間は直前の表示行からの差を経過秒で割った値。単位は CPU ミリ秒/秒。\n");
  console.log("| 経過秒 | プロセス数 | 全体 | 親 | 既存画面 | GPU プロセス | GPU プロセスの CPU ms/s | RSS 単純合計 | V8 ヒープ使用 | V8 外部 | 履歴メモリ | 退避中 |");
  console.log("|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|");
  const rateText = windows => {
    const rate = gpuCpuRate(windows);
    return rate == null ? "—" : (1000 * rate).toFixed(1);
  };
  let previous = 0;
  for (const [index, w] of group.entries()) {
    if (index && (index + 1) % 10 && index !== group.length - 1) continue;
    const c = w.chrome;
    const renderer = c?.processes.find(p => p.id === id);
    const gpu = c?.processes.find(p => p.type === "GPU");
    const parent = c?.processes.find(p => p.type === "browser");
    const rate = rateText(group.slice(previous, index + 1));
    previous = index;
    const columns = [c?.[key], parent?.[key], renderer?.[key], gpu?.[key]].map(format);
    const rest = [c?.rssBytes, w.v8?.usedSize, w.v8?.backingStorageSize,
      w.historyAllocatedBytes, w.historyOffloadedBytes];
    console.log(`| ${Math.round(w.elapsedMs/1000)} | ${c?.processes.length ?? "—"} | ${[...columns, rate, ...rest.map(format)].join(" | ")} |`);
  }
  console.log();
  if (midJoin) {
    const {before, after} = steadyWindows(group, midJoin);
    console.log(`参加処理を除いた GPU プロセスの CPU 時間は参加前 ${rateText(before)} ms/s、参加後 ${rateText(after)} ms/s。\n`);
  }
}
function printCounts(label, counts) {
  if (!counts) return;
  console.log(`${label}のフレーム間隔${counts.total}件中、`
    + `25 ms以上${counts.over25}件、50 ms以上${counts.over50}件、100 ms以上${counts.over100}件。\n`);
}
for (const dir of dirs) {
  // The last line may still be in the process of being appended.
  const lines = readFileSync(join(dir, "windows.jsonl"), "utf8").split("\n").slice(0, -1);
  const report = join(dir, "report.json");
  const done = existsSync(report) ? JSON.parse(readFileSync(report, "utf8")).runs : [];
  console.log("### " + dir + "\n");
  const groups = new Map();
  for (const line of lines) {
    const r = JSON.parse(line);
    if (!groups.has(r.writers)) groups.set(r.writers, []);
    groups.get(r.writers).push(r);
  }
  for (const group of groups.values()) {
    const {writers, pattern, interval = 100} = group[0];
    assert(group.every((r,i) => r.pattern === pattern && (r.interval ?? 100) === interval
      && (!i || r.elapsedMs > group[i-1].elapsedMs)),
      "Expected a single drawing run per writer count");
    const complete = done.find(run => run.writers === writers && run.pattern === pattern);
    console.log(`${writers}人 / ${pattern} / 6点ごとに${interval} ms / ${complete ? "完了" : "最終結果なし"}\n`);
    console.log("| 経過秒 | WASM MB | WASM 増分 MB | 外部履歴 MB | WASM＋履歴 MB | サーバー常駐 / ピーク MB | 最大フレーム間隔 ms | 長いタスク | 最大未反映バッチ数 |");
    console.log("|---:|---:|---:|---:|---:|---:|---:|---:|---:|");
    for (let i = 0; i < group.length; i += 10) {
      const part = group.slice(i, i + 10);
      const end = part.at(-1);
      const delta = i ? mb(end.wasmBytes - group[i-1].wasmBytes) : "—";
      const gap = part.every(r => r.frameGapMs) ? Math.max(...part.map(r => r.frameGapMs.max)) : "欠測";
      const tasks = part.reduce((sum, r) => sum + r.tasks, 0);
      const lag = Math.max(0, ...part.map(r => r.target - r.offset));
      const history = end.historyBufferBytes;
      const buffers = history == null ? "— | —" : mb(history) + " | " + mb(end.wasmBytes + history);
      const mem = end.serverMemory;
      const server = mem ? mb(mem.rssBytes) + " / " + mb(mem.peakBytes) : "—";
      console.log(`| ${Math.round(end.elapsedMs/1000)} | ${mb(end.wasmBytes)} | ${delta} | ${buffers} | ${server} | ${gap} | ${tasks} | ${lag} |`);
    }
    console.log();
    browserReport(group, complete?.midJoin);
    const { sampled, affected, missing, worst, counts, fullRun } = pauseSummary(group, complete);
    console.log(`フレーム間隔が25 ms以上の区間は観測${sampled}区間中${affected}区間、欠測${missing}区間。\n`);
    if (worst) {
      const ack = worst.ackMs?.p95 == null ? "欠測" : worst.ackMs.p95 + " ms";
      console.log(`区間最大は開始${(worst.elapsedMs / 1000).toFixed(1)}秒までの${worst.frameGapMs.max} ms。`
        + `同じ区間の ACK p95 は${ack}、長いタスクは${worst.tasks}件。\n`);
    }
    // The sender stops sampling before the browser has settled. A pause
    // during the final catch-up can be absent from every periodic sample.
    const all = complete?.browser?.frameGapMs;
    if (all) {
      const outside = worst && all.max > worst.frameGapMs.max
        ? "定期観測だけではこの最大値を捉えられません。" : "";
      console.log(`最終同期を含む全体のフレーム間隔は p95 ${all.p95} ms、最大${all.max} ms。${outside}\n`);
    }
    printCounts(fullRun ? "終了処理まで" : "観測区間内", counts);
    // Compare samples 100 six-second windows apart. Use the observed time
    // difference for the rate, not the nominal sender schedule.
    if (group.length > 100) {
      const end = group.at(-1);
      const start = group.at(-101);
      const minutes = (end.elapsedMs - start.elapsedMs) / 60000;
      const growth = delta => `${mb(delta)} MB（${(delta / 1e6 / minutes).toFixed(2)} MB/分）`;
      let text = `直近${minutes.toFixed(2)}分の増減は WASM ${growth(end.wasmBytes - start.wasmBytes)}`;
      if (start.historyBufferBytes != null && end.historyBufferBytes != null) {
        text += `、履歴の論理サイズ ${growth(end.historyBufferBytes - start.historyBufferBytes)}`;
      }
      if (start.historyAllocatedBytes != null && end.historyAllocatedBytes != null) {
        text += `、履歴メモリ ${growth(end.historyAllocatedBytes - start.historyAllocatedBytes)}`;
      }
      if (start.serverMemory && end.serverMemory) {
        text += `、サーバー常駐 ${growth(end.serverMemory.rssBytes - start.serverMemory.rssBytes)}`;
      }
      console.log(text + "。\n");
    }
    if (complete?.totalAcks) {
      console.log(`100 ms以上の ACK は全${complete.totalAcks}件中${complete.slowAcks}件、最大${complete.ackMs.max} ms。\n`);
    }
    for (const row of group.filter(r => r.slowAcks)) {
      console.log(`- 約${Math.round(row.elapsedMs / 1000)}秒までの計測区間で ACK 100 ms以上が${row.slowAcks}件、最大${row.ackMs.max} ms`);
    }
    if (group.some(r => r.slowAcks)) console.log();
    const captures = [...(complete?.presentation ?? [])];
    const joinCapture = complete?.midJoin?.incumbent?.presentation;
    if (joinCapture) captures.push({...joinCapture, seconds: complete.midJoin.beganMs/1000, join:true});
    for (const p of captures.sort((a,b) => a.seconds-b.seconds)) {
      const label = p.join ? "途中参加" : `${p.seconds.toFixed(1)}秒`;
      const fmt = s => s ? [s.median,s.p95,s.max].join(" / ") : "計測なし";
      console.log(`${label}の合成画像で転送${p.copies}件中${p.tagged}件の番号を確認。中央値 / p95 / 最大（ms）。\n`
        + `- 合成画像の間隔 ${fmt(p.gapMs)}\n`
        + `- 最後のペン入力から合成画像まで ${fmt(p.penToCaptureMs)}\n`
        + `- 転送から合成画像まで ${fmt(p.blitToCaptureMs)}\n`
        + `- 全入力から次に確認した合成画像まで ${fmt(p.allPenToCaptureMs)}（末尾の未確認入力${p.unobservedPens}件）\n`
        + `- Chrome のラスタライズ終了時の Flush ${fmt(p.rasterFlushMs)}\n`);
    }
    if (complete?.midJoin) {
      const { beganMs, joinMs, firstReady, wasmBytes, incumbent, finalOffset, png } = complete.midJoin;
      assert.equal(complete.batches, finalOffset);
      assert.equal(complete.replay.png, png);
      const mode = { separate: "別の Chrome", shared: "同じ Chrome の別コンテキスト", tab: "同じ Chrome の別タブ" }[complete.midJoin.joinProcess];
      if (complete.midJoin.renderer) {
        console.log(`描画方式は既存ページ ${incumbent.renderer}、追加ページ ${complete.midJoin.renderer}。\n`);
      }
      console.log(`描画開始${(beganMs / 1000).toFixed(1)}秒後に${mode}から参加。表示まで${(joinMs / 1000).toFixed(2)}秒、`
        + `初回同期までの受信量${mb(firstReady.bytes)} MB、表示時の WASM ${mb(wasmBytes)} MB。\n`);
      console.log(`参加中の既存画面は最大フレーム間隔${incumbent.frameGapMs?.max ?? "欠測"} ms、`
        + `長いタスク${incumbent.longTasks}件、ACK p95 ${incumbent.ackMs.p95} ms。終了時の PNG 一致。\n`);
      printCounts("追加参加中の既存画面", incumbent.frameCounts);
      const t = incumbent.timeline;
      if (t) {
        if (t.beforeClickMaxMs != null && t.afterClickMaxMs != null) {
          console.log(`既存画面の rAF 呼び出し最大間隔は参加クリック前 ${t.beforeClickMaxMs.toFixed(2)} ms、クリック後 ${t.afterClickMaxMs.toFixed(2)} ms。\n`);
        }
        const gap = g => `${g.ms.toFixed(1)} ms（${g.fromMs.toFixed(1)}〜${g.toMs.toFixed(1)}）`;
        const visibility = t.visibility.map(v => `${v.state} @ ${v.ms.toFixed(1)}`).join(" → ");
        console.log(`既存ページの観測開始からの時刻（ms）。表示状態 ${visibility}。`
          + `追加ページの遷移 ${t.navigationMs.toFixed(1)}、開始クリック ${t.startClickMs.toFixed(1)}、初回同期 ${t.firstReadyMs.toFixed(1)}。\n`);
        if (t.maxBlitGap) {
          console.log(`既存画面の WebGL 転送 ${t.copies} 回、最大間隔 ${gap(t.maxBlitGap)}。画面への表示時刻は含まない。\n`);
        }
        console.log(`最大間隔と発生区間は rAF 呼び出し ${gap(t.maxFrameCallbackGap)}、`
          + `20 ms タイマー ${gap(t.maxTimerGap)}、バイナリ受信 ${gap(t.maxMessageGap)}。\n`);
      }
    }
  }
}
