// SPDX-License-Identifier: GPL-3.0-or-later
import { initSync, encode_image } from "./drawpile.js";

self.onmessage = ({ data: { module, pixels, mime, quality, width, height } }) => {
  initSync({ module });
  const encoded = encode_image(pixels, mime, quality, width, height);
  self.postMessage(encoded, [encoded.buffer]);
};
