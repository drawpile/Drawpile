// SPDX-License-Identifier: GPL-3.0-or-later
import { initSync, encode_image } from "./drawpile.js";

self.onmessage = ({ data: { module, pixels, mime, quality } }) => {
  initSync({ module });
  const encoded = encode_image(pixels, mime, quality);
  self.postMessage(encoded, [encoded.buffer]);
};
