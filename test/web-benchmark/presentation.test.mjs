// SPDX-License-Identifier: GPL-3.0-or-later
import assert from "node:assert/strict";
import test from "node:test";
import { serial, presentation } from "./presentation.mjs";

test("decode scaled WebGL frame tags and reject unrelated pixels", () => {
  const image = {width:320, height:200, data:Buffer.alloc(320*200*4, 42)};
  assert.equal(serial(image), 0);
  for (const id of [1, 65, 1234, 4095]) {
    for (let i=0; i<6; i++) {
      const offset = 4*(320*3 + (i<3 ? 3 : 9));
      image.data[offset+i%3] = ((id >> (2*i)) & 3)*85;
    }
    assert.equal(serial(image), id);
  }
});

test("charge skipped inputs to the next tagged image and ignore duplicates and stale images", () => {
  const report = presentation({start:100, trailing:1, samples:[
    {copy:5,pens:[1,2]}, {copy:15,pens:[11]}, {copy:24,pens:[20]}, {copy:30,pens:[29]}]},
    [{time:142,id:3}, {time:104,id:1}, {time:110,id:1}, {time:111,id:1}, {time:150,id:2}], []);
  assert.equal(report.tagged, 2);
  assert.equal(report.gapMs.max, 32);
  assert.equal(report.allPenToCaptureMs.max, 31);
  assert.equal(report.penToCaptureMs.max, 22);
  assert.equal(report.unobservedPens, 2);
  assert.equal(presentation({start:100, samples:[], trailing:1},[],[]).gapMs,null);
});
