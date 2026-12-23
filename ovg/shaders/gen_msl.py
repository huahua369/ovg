#!/usr/bin/env python3
"""Regenerate the embedded MSL C headers used by the SDL GPU Metal backend.

For each renderer module this runs slangc directly on the .slang.h source with
-target metal, then rewrites the entry-point resource indices to match SDL's
MSL binding order (uniform buffers first, then read-only storage buffers,
then read-write storage buffers; sampled textures, then read-only, then
read-write storage textures). Slang numbers resources by declaration order
across the whole file and keeps slots for resources the entry point does not
use, which does not match SDL's per-stage numbering.

Usage: python3 gen_msl.py [path-to-slangc]
Requires slangc from the Vulkan SDK on PATH, via $SLANGC, or via $VULKAN_SDK.
The generated headers in msl_c/ are checked in; normal builds need no compiler.
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
OUT_DIR = HERE / "msl_c"

# (source file, entry point, stage or None, array base name)
MODULES = [
    ("avg.slang.h", "main", None, "vg_vert"),
    ("avg.slang.h", "fragMain", None, "vg_frag"),
    ("base3d.slang.h", "main", None, "a_base3d_vert"),
    ("base3d.slang.h", "fragMain", None, "a_base3d_frag"),
    ("effect_mask.slang.h", "fs", None, "a_effect_mask_frag"),
    ("effect_present.slang.h", "vs", None, "a_effect_present_vert"),
    ("effect_present.slang.h", "fs", None, "a_effect_present_frag"),
    ("blur.slang.h", "main", "compute", "a_blur_comp"),
]


def find_slangc(explicit):
    if explicit:
        return explicit
    env = os.environ.get("SLANGC")
    if env:
        return env
    found = shutil.which("slangc")
    if found:
        return found
    sdk = os.environ.get("VULKAN_SDK")
    if sdk:
        for name in ("slangc.exe", "slangc"):
            candidate = Path(sdk) / "Bin" / name
            if candidate.exists():
                return str(candidate)
    raise SystemExit("slangc not found: set SLANGC, add it to PATH, or set VULKAN_SDK")


def split_params(text):
    """Split a parameter list on top-level commas (track (), <>, [])."""
    parts = []
    depth_paren = depth_angle = depth_bracket = 0
    start = 0
    for i, ch in enumerate(text):
        if ch == "(":
            depth_paren += 1
        elif ch == ")":
            depth_paren -= 1
        elif ch == "<":
            depth_angle += 1
        elif ch == ">":
            depth_angle = max(0, depth_angle - 1)
        elif ch == "[":
            depth_bracket += 1
        elif ch == "]":
            depth_bracket -= 1
        elif ch == "," and depth_paren == 0 and depth_angle == 0 and depth_bracket == 0:
            parts.append((start, i))
            start = i + 1
    parts.append((start, len(text)))
    return parts


def remap_signature(msl):
    """Rewrite buffer/texture/sampler indices in the entry signature."""
    header = re.search(r"\[\[(?:vertex|fragment|kernel)\]\]", msl)
    if not header:
        raise ValueError("no entry point found in generated MSL")
    open_paren = msl.index("(", header.end())
    depth = 0
    close_paren = None
    for i in range(open_paren, len(msl)):
        if msl[i] == "(":
            depth += 1
        elif msl[i] == ")":
            depth -= 1
            if depth == 0:
                close_paren = i
                break
    if close_paren is None:
        raise ValueError("unbalanced entry signature")
    signature = msl[open_paren + 1 : close_paren]
    entry_name = re.findall(r"[A-Za-z_]\w*", msl[header.end() : open_paren])[-1]

    # Classify each resource parameter in appearance order.
    buckets = {
        "uniform": [], "ro_buffer": [], "rw_buffer": [],
        "sampled": [], "ro_texture": [], "rw_texture": [], "sampler": [],
    }
    occurrences = []  # (start, end, kind, old_index) offsets within signature
    for seg_start, seg_end in split_params(signature):
        segment = signature[seg_start:seg_end]
        for attr in re.finditer(r"\[\[(buffer|texture|sampler)\((\d+)\)\]\]", segment):
            kind_name, old_index = attr.group(1), int(attr.group(2))
            if kind_name == "buffer":
                if "constant" in segment:
                    kind = "uniform"
                elif "access::read_write" in segment:
                    kind = "rw_buffer"
                else:
                    kind = "ro_buffer"
            elif kind_name == "texture":
                if "access::read_write" in segment:
                    kind = "rw_texture"
                elif "access::read" in segment:
                    kind = "ro_texture"
                else:
                    kind = "sampled"
            else:
                kind = "sampler"
            buckets[kind].append(len(occurrences))
            occurrences.append([seg_start + attr.start(2), seg_start + attr.end(2), kind, old_index])

    mapping = {}
    for order in (("uniform", "ro_buffer", "rw_buffer"),
                  ("sampled", "ro_texture", "rw_texture"),
                  ("sampler",)):
        next_index = 0
        for kind in order:
            for occ_pos in buckets[kind]:
                mapping[occ_pos] = next_index
                next_index += 1

    new_signature = signature
    for occ_pos in sorted(range(len(occurrences)), reverse=True):
        start, end, _kind, _old = occurrences[occ_pos]
        new_signature = new_signature[:start] + str(mapping[occ_pos]) + new_signature[end:]
    return msl[: open_paren + 1] + new_signature + msl[close_paren:], entry_name


def main():
    slangc = find_slangc(sys.argv[1] if len(sys.argv) > 1 else None)
    OUT_DIR.mkdir(exist_ok=True)
    for source, entry, stage, base in MODULES:
        with tempfile.TemporaryDirectory() as tmp:
            out_path = Path(tmp) / "out.metal"
            cmd = [slangc, "-lang", "slang", source, "-target", "metal",
                   "-entry", entry, "-o", str(out_path)]
            if stage:
                cmd += ["-stage", stage]
            subprocess.run(cmd, cwd=HERE, check=True, capture_output=True, text=True)
            msl = out_path.read_text(encoding="utf-8")
        msl, entry_name = remap_signature(msl)
        header = (
            f"// Generated by gen_msl.py from {source} (entry {entry}). Do not edit.\n"
            "#pragma once\n"
            f'static const char {base}_msl[] = R"VGMSL({msl})VGMSL";\n'
            f'static const char {base}_msl_entry[] = "{entry_name}";\n'
        )
        (OUT_DIR / f"{base}.msl.h").write_text(header, encoding="utf-8")
        print(f"generated {base}.msl.h (entry {entry_name})")


if __name__ == "__main__":
    main()
