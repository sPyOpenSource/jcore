#!/usr/bin/env python3
"""Export models/model.json -> models/model_kernel.bin (compact binary weight blob).

Format (little-endian):
  header:
    char  magic[4]   = "GMOD"
    int32 n_layer
    int32 n_head
    int32 n_embd
    int32 vocab_size
    int32 block_size
    int32 n_tensors
  per tensor:
    int32 name_len
    char  name[name_len]
    int32 rows
    int32 cols
    float data[rows*cols]   row-major

Linear-layer weights are stored transposed (kernel expects in,out; MLX json
stores out,in). wte.weight is left as-is (embedding table).
"""
import json
import struct
import sys
from pathlib import Path

MODEL_JSON = Path(__file__).resolve().parent.parent / "models" / "model.json"
OUT_BIN = Path(__file__).resolve().parent.parent / "models" / "model_kernel.bin"
CONFIG_JSON = Path(__file__).resolve().parent.parent / "models" / "config.json"


def main():
    model_json = sys.argv[1] if len(sys.argv) > 1 else str(MODEL_JSON)
    out_bin = sys.argv[2] if len(sys.argv) > 2 else str(OUT_BIN)
    config_json = sys.argv[3] if len(sys.argv) > 3 else str(CONFIG_JSON)

    with open(model_json) as f:
        raw = json.load(f)

    cfg = {}
    if Path(config_json).exists():
        with open(config_json) as f:
            cfg = json.load(f)

    n_layer = int(cfg.get("n_layer", 4))
    n_head = int(cfg.get("n_head", 4))
    n_embd = int(cfg.get("n_embd", 256))
    vocab_size = int(cfg.get("vocab_size", 256))
    block_size = int(cfg.get("block_size", 512))

    # Order tensors deterministically; wte.weight first (embedding, no transpose).
    items = list(raw.items())
    items.sort(key=lambda kv: (kv[0] != "wte.weight", kv[0]))

    out = []
    out.append(b"GMOD")
    out.append(struct.pack("<iiiii", n_layer, n_head, n_embd, vocab_size, block_size))
    out.append(struct.pack("<i", len(items)))

    for name, mat in items:
        rows = len(mat)
        cols = len(mat[0])
        # Transpose linear layers; leave wte.weight (embedding) as-is.
        transpose = name != "wte.weight"
        if transpose:
            mat = [list(col) for col in zip(*mat)]
            rows, cols = cols, rows
        name_b = name.encode("utf-8")
        # Pad name to 4-byte alignment so weight data stays 4-aligned
        # (kernel builds with -mno-unaligned-access).
        pad = (-len(name_b)) % 4
        out.append(struct.pack("<i", len(name_b)))
        out.append(name_b)
        out.append(b"\x00" * pad)
        out.append(struct.pack("<ii", rows, cols))
        flat = [float(v) for row in mat for v in row]
        out.append(struct.pack("<%df" % len(flat), *flat))

    data = b"".join(out)
    Path(out_bin).write_bytes(data)
    print(f"wrote {out_bin}: {len(data)/1e6:.2f} MB, {len(items)} tensors")
    print(f"  config: n_layer={n_layer} n_head={n_head} n_embd={n_embd} "
          f"vocab={vocab_size} block={block_size}")


if __name__ == "__main__":
    main()
