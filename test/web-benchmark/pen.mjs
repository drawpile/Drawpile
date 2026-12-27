// SPDX-License-Identifier: GPL-3.0-or-later
import assert from "node:assert/strict";
import { writeFileSync } from "node:fs";
import { dirname, join } from "node:path";

// Send a whole pen contact, including any coalesced samples, in one task.
// Capture the values from the observer's independent WebSocket decoder.
async function stroke(sender, observer, waitFor, points, {cancel = false, group = false, raw = false} = {}) {
  const cursor = observer.received.length;
  const tx = sender.tx;
  const frames = sender.sent.length;
  const dispatchMs = await sender.page.evaluate(({ points, cancel, group, raw }) => {
    const canvas = document.querySelector("canvas");
    function contact(type, [clientX, clientY, pressure]) {
      const up = type === "pointerup" || type === "pointercancel";
      return new PointerEvent(type, {
        bubbles: true, cancelable: true, pointerId: 81, pointerType: "pen",
        isPrimary: true, button: up || type === "pointerdown" ? 0 : -1,
        buttons: up ? 0 : 1, pressure: up ? 0 : pressure, clientX, clientY,
      });
    }
    const start = performance.now();
    canvas.dispatchEvent(contact("pointerdown", points[0]));
    if (group) {
      for (const kind of raw ? ["pointerrawupdate", "pointermove"] : ["pointermove"]) {
        const samples = points.slice(1).map(p => contact(kind, p));
        const event = contact(kind, points.at(-1));
        Object.defineProperty(event, "getCoalescedEvents", {value: () => samples});
        canvas.dispatchEvent(event);
      }
    } else {
      for (let i = 1; i < points.length; ++i)
        canvas.dispatchEvent(contact("pointermove", points[i]));
    }
    canvas.dispatchEvent(contact(cancel ? "pointercancel" : "pointerup", points.at(-1)));
    return performance.now() - start;
  }, { points, cancel, group, raw });
  const commands = () => observer.received.slice(cursor).flatMap(frame =>
    frame.batches.flatMap(batch => batch.commands));
  await waitFor(() => commands().at(-1) === "End", "pen release");
  const all = commands();
  assert.equal(all.filter(command => command === "End").length, 1);
  const samples = all.flatMap(cmd => cmd.LayerPoint ? [cmd.LayerPoint[2]] : []);
  return {
    samples, stats: { inputs: points.length, samples: samples.length, tx: sender.tx - tx,
      frames: sender.sent.length - frames, dispatchMs },
  };
}

// Mouse automation can legitimately run slower than the 16 ms flush timer.
// Send this burst in one browser task to exercise the batching contract.
export async function checkBatchedStroke(sender, observer, waitFor) {
  const points = Array.from({length: 21}, (_, i) => [250 + 19 * i, 220, .75]);
  const start = sender.sent.length;
  const {samples} = await stroke(sender, observer, waitFor, points);
  await waitFor(() => sender.sent.slice(start).at(-1)?.commands.at(-1) === "End", "outgoing pen release");
  const frames = sender.sent.slice(start);
  assert.equal(samples.length, points.length, "all burst samples arrived");
  assert(frames.some(frame => frame.commands.filter(cmd => cmd.LayerPoint).length > 1),
    "a burst must pack multiple points into a single WebSocket frame");
  assert.deepEqual(frames.flatMap(f => f.commands.flatMap(c => c.LayerPoint ? [c.LayerPoint[2]] : [])), samples);
  console.log("Cross-client burst:", samples.length, "samples in", frames.length, "frames");
}

export async function exercisePen(sender, observer, waitFor, sameCanvas, database, trafficOnly) {
  const {page} = sender;
  await page.keyboard.press("b");
  const results = {};
  for (const [name, duplicates] of [["moving", 1], ["repeated", 4], ["stationary", 128]]) {
    const points = Array.from({length: 128}, (_, i) =>
      [250 + Math.floor(i / duplicates) * 2, {moving: 170, repeated: 210, stationary: 250}[name], .75]);
    const result = await stroke(sender, observer, waitFor, points);
    if (!trafficOnly) assert.equal(result.samples.length, 128 / duplicates);
    results[name] = result.stats;
    await sameCanvas(sender, observer, name);
  }
  const report = join(dirname(database), "pen.json");
  writeFileSync(report, JSON.stringify(results, null, 2));
  console.log(report, results);
  if (trafficOnly) return;

  const close = (v, expected) => assert(Math.abs(v - expected) < .001, v + " vs " + expected);
  const path = [[270.125, 310, .25], [270.75, 310, .25], [270.75, 310, .75], [385, 330, 1]];
  const original = (await stroke(sender, observer, waitFor, path)).samples;
  assert.equal(original.length, 4, "fractional and pressure-only changes survive");
  close(original[1].x - original[0].x, .625 * 2048 / 708);
  assert.equal(original[1].x, original[2].x);
  assert.equal(original[2].pressure, .75);
  const bundled = [path[0], path[1], path[1], path[2], path[3]];
  const raw = await stroke(sender, observer, waitFor, bundled, {group: true, raw: true});
  assert.deepEqual(raw.samples, original, "the frame-aligned copy must not replay raw ink");
  const grouped = await stroke(sender, observer, waitFor, bundled, {group: true});
  assert.deepEqual(grouped.samples, original, "coalesced samples preserve order and pressure");
  await sameCanvas(sender, observer, "coalesced pen input");
  const trace = [[270.125, 385, .25], [385, 405, 1]];
  await page.mouse.click(913, 486); // moving average, four samples
  await page.screenshot({path: "results/pen-average.png"});
  const average = (await stroke(sender, observer, waitFor, trace)).samples;
  assert.equal(average.length, 5);
  for (let i = 0; i <= 4; i++) {
    close(average[i].x, original[0].x + (original[3].x - original[0].x) * i / 4);
    close(average[i].pressure, .25 + .75 * i / 4);
  }
  await sameCanvas(sender, observer, "smoothed stroke");
  const cancelled = (await stroke(sender, observer, waitFor, trace, {cancel: true})).samples;
  assert.equal(cancelled.length, 2, "cancel must not paint a tail");
  await page.mouse.click(983, 486); // timed
  await page.screenshot({path: "results/pen-timed.png"});
  const timed = (await stroke(sender, observer, waitFor, [[330,490,.25],[480,510,1]])).samples;
  assert.equal(timed.length, 3);
  assert(timed[0].x < timed[1].x && timed[1].x < timed[2].x);
  close(timed[2].x, (480 - 86) * 2048 / 708);
  await sameCanvas(sender, observer, "timed stroke");
  await page.keyboard.press("Control+z");
  await waitFor(() => observer.received.at(-1).batches.at(-1)?.commands.includes("Undo"), "undo timed stroke");
  await sameCanvas(sender, observer, "undo timed stroke");
  await page.keyboard.press("Control+y");
  await waitFor(() => observer.received.at(-1).batches.at(-1)?.commands.includes("Redo"), "redo timed stroke");
  await sameCanvas(sender, observer, "redo timed stroke");
  await page.mouse.click(919, 562); // adjust for speed
  await page.mouse.click(919, 598); // disable finishing
  await page.mouse.click(919, 633); // disable pressure
  const fast = (await stroke(sender, observer, waitFor, [[330,535,.25],[480,555,1]])).samples;
  assert.equal(fast.length, 2);
  assert(fast.every(p => p.pressure === 1));
  assert(fast[0].x < fast[1].x && fast[1].x < timed[2].x);
  await sameCanvas(sender, observer, "timed stroke without finish or pressure");
  console.log("Fractional pen input, pressure changes, smoothing, cancellation and remote undo passed");
}
