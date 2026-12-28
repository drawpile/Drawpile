// SPDX-License-Identifier: GPL-3.0-or-later
// Isolate a second page's navigation from WASM, GPU and room startup.
import { chromium } from "playwright-core";
import { spawn } from "node:child_process";
import { once } from "node:events";
import { mkdirSync, mkdtempSync, writeFileSync } from "node:fs";
import { resolve } from "node:path";
import { fileURLToPath } from "node:url";
import { setTimeout as delay } from "node:timers/promises";
import { startJoinProbe } from "./join-probe.mjs";
import { startPresentation } from "./presentation.mjs";

mkdirSync("results", {recursive:true});
const out = resolve(mkdtempSync("results/isolate-"));
console.log(out);
const server = spawn(process.env.DRAWPILE_SERVER ?? "target/release/server", [], {
  cwd: fileURLToPath(new URL("../../src/web/", import.meta.url)),
  env: {...process.env, DRAWPILE_ADDR: "127.0.0.1:0", DRAWPILE_DB: resolve(out,"test.redb")},
  stdio: ["ignore","pipe","inherit"], windowsHide:true,
});
const viewport = {width:1280, height:800};
const diskProfile = process.env.DRAWPILE_DISK_PROFILE === "1";
const modes = process.argv.slice(2);
if (!modes.length) modes.push("blank", "home", "metered", "fetch", "invite", "join", "prepared", "raw");
const results = [];
try {
  const [line] = await once(server.stdout,"data",{signal:AbortSignal.timeout(10000)});
  const url = line.toString().trim();
  for (const mode of modes) {
    const launch = {channel:"chrome",args: mode === "software" ? ["--disable-gpu"] : []};
    const profile = diskProfile ? await chromium.launchPersistentContext("", {...launch, viewport}) : null;
    const browser = profile?.browser() ?? await chromium.launch(launch);
    try {
      const context = profile ?? await browser.newContext({viewport});
      const live = profile?.pages()[0] ?? await context.newPage();
      if (process.env.DRAWPILE_TRACE_JOIN && process.env.DRAWPILE_PRESENT === "1") {
        throw Error("Use one Chrome trace per run");
      }
      const newPage = () => diskProfile || mode === "tab" ? context.newPage() : browser.newPage({viewport});
      const errors = [];
      live.on("pageerror", error => errors.push(error.message));
      // wasm-bindgen can cache WebSocket methods when instantiating the module.
      await live.addInitScript(() => {
        window.WebSocket = class extends WebSocket {
          constructor(...args) {
            super(...args);
            this.addEventListener("message", ({data}) => {
              if (data instanceof ArrayBuffer && data.byteLength > 12 && new DataView(data).getUint8(12) === 1) {
                window.syncReady = true;
              }
            });
          }
          send(data) {
            if (window.stats?.probe) {
              window.stats.probe.socket();
              window.stats.sent.push(performance.now());
            }
            return super.send(data);
          }
        };
      });
      await live.goto(url);
      await live.locator("#new-room").click();
      // A single pointerdown before the first sync loses the entire stroke.
      await live.waitForFunction(() => window.syncReady &&
        document.body.matches("body[data-ready]:not([data-catching-up],[data-draining])"));
      await live.evaluate(() => new Promise(resolve => requestAnimationFrame(() => requestAnimationFrame(resolve))));
      const prepared = mode === "prepared" ? await newPage() : null;
      await live.evaluate(raw => {
        const canvas = document.querySelector("canvas");
        window.stats = {gaps:[], sent:[]};
        let step = 0, last;
        const event = (kind,buttons) => canvas.dispatchEvent(new PointerEvent(kind,{
          pointerType:"pen",pointerId:77,button:kind==="pointerdown"?0:-1,
          clientX:390 + 120*Math.sin(step/27),clientY:350+60*Math.sin(step/17),buttons,pressure:.7,
          bubbles:true, isPrimary:true
        }));
        event("pointerdown",1);
        // Keep a virtual pen moving even while the compositor is blocked.
        setInterval(()=>{
          step++;
          if (raw) event("pointerrawupdate",1);
        },8);
        function draw(now) {
          window.stats.probe?.raf();
          if (last && window.stats.probe) window.stats.gaps.push(now-last);
          last = now;
          event("pointermove",1);
          requestAnimationFrame(draw);
        }
        requestAnimationFrame(draw);
      }, mode === "raw");
      await delay(1500);
      const trace = await browser.newBrowserCDPSession();
      const events = [];
      if (process.env.DRAWPILE_TRACE_JOIN) {
        trace.on("Tracing.dataCollected", e=>events.push(...e.value));
        await trace.send("Tracing.start",{categories:"blink,cc,viz,gpu,toplevel,devtools.timeline,blink.user_timing,loading,benchmark"});
      }
      const finish = await startPresentation(live);
      await live.evaluate(()=>performance.mark("dp-probe"));
      await live.evaluate(startJoinProbe);
      const page = prepared ?? await newPage();
      page.on("pageerror", error => errors.push(error.message));
      if (mode === "metered" || mode === "fetch") await page.addInitScript(() => {
        Object.defineProperty(navigator, "connection", {value:{saveData:true}});
      });
      if (!["blank","tab","software"].includes(mode)) await page.goto(mode === "home" ? url : live.url());
      if (mode === "fetch") await page.evaluate(async () => (await fetch("./drawpile_bg.wasm")).arrayBuffer().then(b=>b.byteLength));
      if (["join","prepared","raw"].includes(mode)) {
        await page.locator("#startup button").first().click();
        await page.waitForSelector("body[data-ready]:not([data-catching-up])");
      }
      await delay(650);
      const report = await live.evaluate(() => {
        const r = window.stats.probe.finish();
        const {fromMs,toMs} = r.maxFrameCallbackGap;
        const start = r.startEpochMs - performance.timeOrigin;
        const sentDuringGap = window.stats.sent.filter(t=>t-start >= fromMs && t-start < toMs).length;
        return {...r, sentDuringGap, sends:window.stats.sent.length,maxGap:Math.max(...window.stats.gaps)};
      });
      if (!report.sends) throw Error("Pen sent no updates");
      if (finish) report.presentation = (await finish())();
      if (process.env.DRAWPILE_TRACE_JOIN) {
        const done = new Promise(r=>trace.once("Tracing.tracingComplete",r));
        await trace.send("Tracing.end");
        await done;
        writeFileSync(resolve(out,mode+".json"),JSON.stringify(events));
      }
      const timing = await page.evaluate(() => ({origin:performance.timeOrigin, paints:performance.getEntriesByType("paint").map(e=>e.startTime),
        resources:performance.getEntriesByType("resource").map(e=>[new URL(e.name).pathname,e.startTime,e.responseEnd])}));
      const navigation = timing.origin-report.startEpochMs;
      const {ms,fromMs,toMs}=report.maxFrameCallbackGap;
      console.log(mode, "gap",report.maxGap.toFixed(1),"wall",ms.toFixed(1),"timer",report.maxTimerGap.ms.toFixed(1),
        "blit",report.maxBlitGap?.ms.toFixed(1),"max send gap",report.maxMessageGap.ms.toFixed(1),"sends in stall",report.sentDuringGap,
        "relative to navigation", Math.round(fromMs-navigation),Math.round(toMs-navigation),"paints",timing.paints.map(Math.round));
      results.push({mode,diskProfile,report,navigation,timing});
      writeFileSync(resolve(out,"report.json"),JSON.stringify(results,null,2));
      if (errors.length) throw Error(errors.join(", "));
    } finally {
      if (profile) await profile.close();
      else await browser.close();
    }
  }
} finally {server.kill();}
