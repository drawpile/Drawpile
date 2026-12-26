// SPDX-License-Identifier: GPL-3.0-or-later
import { PNG } from "pngjs";
import { setTimeout as delay } from "node:timers/promises";

// Keep the entire stroke inside both clients' workspaces at 1280 × 800.
export const startX = 370;
const steps = 32;
const step = 12;
export const strokeLength = steps * step;
const rows = Array.from({ length: 20 }, (_, i) => 160 + i * 24);

function hasInk(image, y) {
  // A thin stroke can straddle two pixel rows at fit-to-window zoom.
  // Count the equivalent ink of eight pixels at 55/255 opacity.
  let ink = 0;
  for (let x = startX + 8; x < startX + 80; x++) {
    for (let dy = -2; dy <= 2; dy++) {
      const offset = ((y + dy) * image.width + x) * 4;
      ink += 255 - image.data[offset];
    }
  }
  return ink >= 8 * 55;
}

async function pen(cdp, type, x, y, force) {
  await cdp.send("Input.dispatchMouseEvent", {
    type, x, y, force, pointerType: "pen",
    button: type === "mouseMoved" ? "none" : "left",
    buttons: force ? 1 : 0,
  });
}

export async function draw(page, cdp, before, observer = cdp) {
  const initial = PNG.sync.read(before);
  if (rows.some(y => hasInk(initial, y) || initial.data[(y * initial.width + startX) * 4] < 245)) {
    throw new Error("Expected an empty white canvas in the stroke area");
  }
  await page.evaluate(() => {
    window.penInputs = [];
    for (const type of ["pointerdown", "pointermove", "pointerup"]) {
      document.addEventListener(type, event => {
        if (event.pointerType !== "pen" || (!event.buttons && type !== "pointerup")) return;
        window.penInputs.push({
          type, x: event.clientX, y: event.clientY, pressure: event.pressure,
          time: performance.timeOrigin + event.timeStamp,
        });
      }, true);
    }
  });

  const samples = [];
  let active;
  function frame({ data, sessionId, metadata }) {
    observer.send("Page.screencastFrameAck", { sessionId }).catch(() => {});
    if (!active || active.frameTime || !metadata.timestamp) return;
    const image = PNG.sync.read(Buffer.from(data, "base64"));
    if (hasInk(image, active.y)) active.frameTime = metadata.timestamp * 1000;
  }
  observer.on("Page.screencastFrame", frame);
  await observer.send("Page.startScreencast", { format: "png", everyNthFrame: 1 });
  try {
    for (const y of rows) {
      await pen(cdp, "mouseMoved", startX, y, 0);
      active = { y };
      await pen(cdp, "mousePressed", startX, y, 0.5);
      for (let n = 1; n <= steps; n++) {
        await delay(8);
        await pen(cdp, "mouseMoved", startX + n * step, y, 0.5 + 0.4 * Math.sin(n * Math.PI / steps));
      }
      await pen(cdp, "mouseReleased", startX + steps * step, y, 0);
      for (let attempts = 0; !active.frameTime && attempts < 50; attempts++) await delay(20);
      if (!active.frameTime) throw new Error("No visible stroke at y=" + y);
      samples.push(active);
    }
  } finally {
    observer.off("Page.screencastFrame", frame);
    await observer.send("Page.stopScreencast");
  }
  const inputs = await page.evaluate(() => window.penInputs);
  return samples.map(({ y, frameTime }) => {
    const events = inputs.filter(event => event.y === y);
    const start = events[0];
    const end = events.at(-1);
    if (start?.type !== "pointerdown" || start.pressure !== 0.5 ||
        end.type !== "pointerup" || end.x !== startX + steps * step ||
        !events.some(event => event.pressure > 0.8)) {
      throw new Error("Incomplete pen input at y=" + y);
    }
    const latencyMs = frameTime - start.time;
    if (latencyMs < 0) throw new Error("Invalid frame timestamp");
    return { y, latencyMs, durationMs: end.time - start.time, inputEvents: events.length,
      ...(observer !== cdp && { inputTime: start.time }) };
  });
}
