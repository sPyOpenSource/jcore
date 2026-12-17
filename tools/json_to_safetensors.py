#!/usr/bin/env python3
"""Write models/model.json as models/model.safetensors, the way MLX saves it.

The kernel reads safetensors directly (src/run_model.c). A model trained
with MLX can skip this script and save the file itself:

    mx.save_safetensors("models/model.safetensors",
                        dict(tree_flatten(model.parameters())),
                        metadata={"n_layer": "4", "n_head": "4", ...})

Weights keep the MLX layout: linear layers (out, in), wte.weight (vocab,
n_embd). Values from config.json go into __metadata__ as strings.

Usage: json_to_safetensors.py [model.json] [out.safetensors] [config.json]
"""
import json
import struct
import sys
from pathlib import Path

import numpy as np

MODELS = Path(__file__).resolve().parent.parent / "models"
CONFIG_KEYS = ("n_layer", "n_head", "n_embd", "vocab_size", "block_size")


def main():
    model_json = Path(sys.argv[1] if len(sys.argv) > 1 else MODELS / "model.json")
    out = Path(sys.argv[2] if len(sys.argv) > 2 else MODELS / "model.safetensors")
    config_json = Path(sys.argv[3] if len(sys.argv) > 3 else MODELS / "config.json")

    weights = {k: np.asarray(v, dtype="<f4") for k, v in json.loads(model_json.read_text()).items()}
    cfg = json.loads(config_json.read_text()) if config_json.exists() else {}
    metadata = {k: str(int(cfg[k])) for k in CONFIG_KEYS if k in cfg}

    header = {"__metadata__": metadata} if metadata else {}
    blobs, off = [], 0
    for name in sorted(weights):
        a = np.ascontiguousarray(weights[name])
        header[name] = {"dtype": "F32", "shape": list(a.shape),
                        "data_offsets": [off, off + a.nbytes]}
        blobs.append(a.tobytes())
        off += a.nbytes
    h = json.dumps(header, separators=(",", ":")).encode()
    h += b" " * (-len(h) % 8)   # data 8-byte aligned, as the safetensors library does

    with open(out, "wb") as f:
        f.write(struct.pack("<Q", len(h)))
        f.write(h)
        for b in blobs:
            f.write(b)
    print(f"wrote {out}: {(8 + len(h) + off) / 1e6:.2f} MB, {len(weights)} tensors, metadata {metadata}")


if __name__ == "__main__":
    main()
