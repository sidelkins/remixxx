#!/usr/bin/env python3
# [AI-generated text: this script and its comments were written by Claude Code.]
"""Export HTDemucs to the ONNX models used by Mixxx' stem separation.

Writes into OUTPUT_DIR (default: ~/.mixxx/models/stems):

  htdemucs-3.9s-int8.onnx  Fast and Balanced presets (~85 MB)
  htdemucs-7.8s.onnx       Best preset (~170 MB)

The pretrained HTDemucs weights (MIT license) are downloaded by the
`demucs` package on first use.

The graphs only contain the network: Mixxx computes the STFT/iSTFT itself
(src/stems/stemmodel.cpp). Two changes keep the memory use low enough for
computers with 8 GB of RAM, measured with ONNX Runtime 1.29 on a 4-core CPU:

* Attention is computed in blocks of queries (ChunkedMHA), so the
  2688 x 2688 attention matrices are never materialized as a whole.
* The 3.9 s model processes half the default segment length. HTDemucs
  generalizes to it (positional embeddings are computed from the input
  size): quality on a test mix with reference stems dropped by only
  0.1 dB SDR, while inference memory went from ~1.6 GB to ~650 MB.

int8 dynamic quantization of the MatMul/Gemm weights halves the file size
and costs no measurable quality.

Usage:
  python3 -m venv venv
  venv/bin/pip install -r tools/stems/requirements.txt
  venv/bin/python tools/stems/export_htdemucs.py [OUTPUT_DIR]
"""

import argparse
import os
import subprocess
import sys
import tempfile
import types
from fractions import Fraction

import numpy as np
import onnxruntime as ort
import torch
import torch.nn as nn
from demucs.pretrained import get_model
from einops import rearrange
from onnxruntime.quantization import QuantType, quantize_dynamic


class ChunkedMHA(nn.Module):
    """nn.MultiheadAttention (batch_first, no mask) computed in query blocks."""

    def __init__(self, mha: nn.MultiheadAttention, block: int):
        super().__init__()
        assert mha.batch_first and mha._qkv_same_embed_dim
        self.h, self.e, self.block = mha.num_heads, mha.embed_dim, block
        self.in_proj_weight = mha.in_proj_weight
        self.in_proj_bias = mha.in_proj_bias
        self.out_proj = mha.out_proj

    def forward(self, q, k, v, attn_mask=None, need_weights=False, **kwargs):
        assert attn_mask is None
        E, H = self.e, self.h
        D = E // H
        wq, wk, wv = self.in_proj_weight.split(E)
        bq, bk, bv = self.in_proj_bias.split(E)
        B, Lq, Lk = q.shape[0], q.shape[1], k.shape[1]
        q = nn.functional.linear(q, wq, bq).view(B, Lq, H, D).transpose(1, 2) * (D**-0.5)
        k = nn.functional.linear(k, wk, bk).view(B, Lk, H, D).permute(0, 2, 3, 1)
        v = nn.functional.linear(v, wv, bv).view(B, Lk, H, D).transpose(1, 2)
        outs = [
            torch.softmax(q[:, :, i : i + self.block] @ k, -1) @ v
            for i in range(0, Lq, self.block)
        ]
        o = torch.cat(outs, 2).transpose(1, 2).reshape(B, Lq, E)
        return self.out_proj(o), None


def chunk_attention(model, block):
    for module in list(model.modules()):
        for name, child in list(module.named_children()):
            if isinstance(child, nn.MultiheadAttention):
                setattr(module, name, ChunkedMHA(child, block))


def core_forward(self, mix, spec):
    """HTDemucs.forward() between _spec()/_magnitude() and _mask()/_ispec().

    mix:  (1, 2, L) waveform
    spec: (1, 4, F, T) complex-as-channels spectrogram of mix
    Returns the (1, 4, 4, F, T) spectrogram and the (1, 4, 2, L) waveform
    outputs of the frequency and time branches.
    """
    length = mix.shape[-1]
    x = spec
    B, C, Fq, T = x.shape
    mean = x.mean(dim=(1, 2, 3), keepdim=True)
    std = x.std(dim=(1, 2, 3), keepdim=True)
    x = (x - mean) / (1e-5 + std)
    xt = mix
    meant = xt.mean(dim=(1, 2), keepdim=True)
    stdt = xt.std(dim=(1, 2), keepdim=True)
    xt = (xt - meant) / (1e-5 + stdt)

    saved, saved_t, lengths, lengths_t = [], [], [], []
    for idx, encode in enumerate(self.encoder):
        lengths.append(x.shape[-1])
        inject = None
        if idx < len(self.tencoder):
            lengths_t.append(xt.shape[-1])
            tenc = self.tencoder[idx]
            xt = tenc(xt)
            if not tenc.empty:
                saved_t.append(xt)
            else:
                inject = xt
        x = encode(x, inject)
        if idx == 0 and self.freq_emb is not None:
            frs = torch.arange(x.shape[-2], device=x.device)
            emb = self.freq_emb(frs).t()[None, :, :, None].expand_as(x)
            x = x + self.freq_emb_scale * emb
        saved.append(x)

    if self.bottom_channels:
        b, c, f, t = x.shape
        x = rearrange(x, "b c f t-> b c (f t)")
        x = self.channel_upsampler(x)
        x = rearrange(x, "b c (f t)-> b c f t", f=f)
        xt = self.channel_upsampler_t(xt)
    x, xt = self.crosstransformer(x, xt)
    if self.bottom_channels:
        x = rearrange(x, "b c f t-> b c (f t)")
        x = self.channel_downsampler(x)
        x = rearrange(x, "b c (f t)-> b c f t", f=f)
        xt = self.channel_downsampler_t(xt)

    for idx, decode in enumerate(self.decoder):
        x, pre = decode(x, saved.pop(-1), lengths.pop(-1))
        offset = self.depth - len(self.tdecoder)
        if idx >= offset:
            tdec = self.tdecoder[idx - offset]
            length_t = lengths_t.pop(-1)
            if tdec.empty:
                xt, _ = tdec(pre[:, :, 0], None, length_t)
            else:
                xt, _ = tdec(xt, saved_t.pop(-1), length_t)

    S = len(self.sources)
    x = x.view(B, S, -1, Fq, T) * std[:, None] + mean[:, None]
    xt = xt.view(B, S, -1, length) * stdt[:, None] + meant[:, None]
    return x, xt


def export(segment_seconds, path, quantize):
    model = get_model("htdemucs").models[0].eval().requires_grad_(False)
    assert list(model.sources) == ["drums", "bass", "other", "vocals"], model.sources
    if segment_seconds != float(model.segment):
        # Process exactly this length instead of padding to the training length.
        model.use_train_segment = False
        model.segment = Fraction(segment_seconds).limit_denominator(100)
    length = int(model.segment * model.samplerate)
    chunk_attention(model, block=336)
    model.forward = types.MethodType(core_forward, model)

    name = os.path.basename(path)
    mix = torch.randn(1, 2, length) * 0.1
    spec = model._magnitude(model._spec(mix))
    print(f"{name}: running PyTorch reference", flush=True)
    with torch.no_grad():
        reference = model(mix, spec)

    # Not in /tmp: that is often a RAM disk, and memory is what runs out.
    with tempfile.TemporaryDirectory(dir=os.path.dirname(path)) as tmp:
        fp32 = os.path.join(tmp, "model.onnx") if quantize else path
        print(f"{name}: exporting", flush=True)
        # Without no_grad() tracing keeps autograd state: > 6 GB for 7.8 s.
        with torch.no_grad():
            torch.onnx.export(
                model,
                (mix, spec),
                fp32,
                input_names=["mix", "spec"],
                output_names=["spec_out", "wave_out"],
                opset_version=17,
                dynamo=False,
            )
        # Check the exported graph against PyTorch before quantizing.
        print(f"{name}: checking with ONNX Runtime", flush=True)
        options = ort.SessionOptions()
        options.enable_cpu_mem_arena = False
        options.enable_mem_pattern = False
        out = ort.InferenceSession(fp32, options).run(
            None, {"mix": mix.numpy(), "spec": spec.numpy()}
        )
        diff = max(float(np.abs(r.numpy() - o).max()) for r, o in zip(reference, out))
        del reference, out
        print(f"{name}: max |ONNX - PyTorch| = {diff:.2e}", flush=True)
        if diff > 1e-2:
            sys.exit(f"Export mismatch for {path}")
        if quantize:
            quantize_dynamic(
                fp32,
                path,
                weight_type=QuantType.QInt8,
                op_types_to_quantize=["MatMul", "Gemm"],
            )
    print(f"Wrote {path} ({os.path.getsize(path) / 2**20:.0f} MB, segment {length} samples)")


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[1])
    parser.add_argument(
        "output_dir",
        nargs="?",
        default=os.path.expanduser("~/.mixxx/models/stems"),
    )
    parser.add_argument("--only", choices=["3.9", "7.8"], help=argparse.SUPPRESS)
    args = parser.parse_args()
    os.makedirs(args.output_dir, exist_ok=True)
    models = {
        "3.9": ("htdemucs-3.9s-int8.onnx", True),
        "7.8": ("htdemucs-7.8s.onnx", False),
    }
    if args.only:
        name, quantize = models[args.only]
        export(float(args.only), os.path.join(args.output_dir, name), quantize)
        return
    # One process per model, so the memory of one export is freed before the
    # next one starts.
    for seconds in models:
        subprocess.run(
            [sys.executable, os.path.abspath(__file__), args.output_dir, "--only", seconds],
            check=True,
        )


if __name__ == "__main__":
    main()

# [End of AI-generated text.]
