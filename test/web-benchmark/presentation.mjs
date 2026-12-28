// SPDX-License-Identifier: GPL-3.0-or-later
import assert from "node:assert/strict";
import { once } from "node:events";
import { setTimeout as delay } from "node:timers/promises";
import { PNG } from "pngjs";

function stats(values) {
  if (!values.length) return null;
  const sorted = values.toSorted((a,b) => a-b);
  const q = p => +sorted[Math.ceil(p * sorted.length) - 1].toFixed(3);
  return {count: values.length, median: q(.5), p95: q(.95), max: q(1)};
}

export function serial({width, height, data}) {
  let code = 0;
  for (let i=0; i<2; i++) {
    const offset = (Math.floor(height*12/800)*width + Math.floor(width*(12+24*i)/1280))*4;
    for (let c=0; c<3; c++) {
      const n = Math.round(data[offset+c]/85);
      if (Math.abs(data[offset+c]-n*85) > 16) return 0;
      code |= n << (6*i + 2*c);
    }
  }
  return code;
}

export function presentation({start,samples,trailing}, frames, events) {
  const seen = new Map();
  for (const {id,time} of frames.toSorted((a,b)=>a.time-b.time)) {
    if (id > 0 && id <= samples.length && time-start >= samples[id-1].copy && !seen.has(id)) {
      seen.set(id,time-start);
    }
  }
  const gaps = [], pen = [], toCopy = [], toCapture = [], times = [], all = [];
  let next = 0;
  for (const [id,time] of seen) {
    if (id <= next) continue;
    const s = samples[id-1];
    if (times.length) gaps.push(time-times.at(-1));
    times.push(time);
    toCapture.push(time-s.copy);
    for (; next < id; next++) {
      for (const input of samples[next].pens) all.push(time-input);
    }
    if (s.pens.length) {
      pen.push(time-s.pens.at(-1));
      toCopy.push(s.copy-s.pens.at(-1));
    }
  }
  const marker = events.find(e=>e.name==="dp-present-start");
  const gpu = events.filter(e=>e.name.endsWith("::Flush") && Number.isFinite(e.dur));
  const worst = gaps.indexOf(Math.max(...gaps));
  return {copies:samples.length, frames:frames.length, tagged:times.length, gapMs:stats(gaps),
    worstGapAtMs:worst < 0 ? null : times.slice(worst,worst+2),
    allPenToCaptureMs:stats(all), unobservedPens:trailing+samples.slice(next).reduce((n,s)=>n+s.pens.length,0),
    penToBlitMs:stats(toCopy), blitToCaptureMs:stats(toCapture), penToCaptureMs:stats(pen),
    rasterFlushMs:stats(gpu.map(e=>e.dur/1000)),
    rasterStartMs:marker && gpu.filter(e=>e.dur>16000).map(e=>(e.ts-marker.ts)/1000)};
}

export async function startPresentation(page) {
  if (process.env.DRAWPILE_PRESENT !== "1") return;
  const session = await page.context().newCDPSession(page);
  const events = [], frames = [];
  session.on("Tracing.dataCollected", ({value}) => {
    for (const e of value) {
      if (e.name.startsWith("dp-present") || e.name === "RasterDecoderImpl::DoEndRasterCHROMIUM::Flush") events.push(e);
    }
  });
  session.on("Page.screencastFrame", ({data,metadata,sessionId}) => {
    session.send("Page.screencastFrameAck",{sessionId}).catch(()=>{});
    frames.push({data,time:metadata.timestamp*1000});
  });
  await session.send("Tracing.start", {categories:"-*,blink.user_timing,gpu"});
  await session.send("Page.startScreencast",{format:"png",maxWidth:320,maxHeight:200,everyNthFrame:1});
  await page.evaluate(() => { window.stats.present = true; });
  return async () => {
    await delay(120);
    await session.send("Page.stopScreencast");
    const done = once(session, "Tracing.tracingComplete", {signal: AbortSignal.timeout(10000)});
    await session.send("Tracing.end");
    const [result] = await done;
    await session.detach();
    assert(!result.dataLossOccurred, "Chrome trace buffer overflowed");
    const samples = await page.evaluate(() => {
      const data = window.stats.presentationSamples;
      delete window.stats.presentationSamples;
      return data;
    });
    // Defer decoding until after the final sender and memory samples.
    return () => presentation(samples, frames.map(f=>({time:f.time,id:serial(PNG.sync.read(Buffer.from(f.data,"base64")))})),events);
  };
}
