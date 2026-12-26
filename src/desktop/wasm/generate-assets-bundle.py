#!/usr/bin/env python
# SPDX-License-Identifier: MIT
# Packs Drawpile's web assets into a single gzip-compressed bundle.
# Code formatted with Black.
import gzip
import os
import shutil
import struct
import sys

assets_dir = os.path.abspath(sys.argv[1])
output_path = os.path.abspath(sys.argv[2])
rel_dir = os.path.dirname(assets_dir)


with open(output_path, "wb") as output, gzip.GzipFile(
    filename="", mode="wb", compresslevel=6, fileobj=output, mtime=0
) as bundle:
    for root, dirs, files in os.walk(assets_dir, followlinks=True):
        dirs.sort()
        for file in sorted(files):
            path = os.path.join(root, file)
            name_bytes = ("/" + os.path.relpath(path, rel_dir)).encode("UTF-8")
            bundle.write(struct.pack("<I", len(name_bytes)))
            bundle.write(name_bytes)
            with open(path, "rb") as asset:
                bundle.write(struct.pack("<I", os.fstat(asset.fileno()).st_size))
                shutil.copyfileobj(asset, bundle)
