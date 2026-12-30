#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Choose the CTS cases for the PS4 reference: cts-cases.py <VK-GL-CTS checkout> > reference/cts-cases.txt

Everything in the port's two smoke lists, then an even sample of each group below. The groups follow the
hardware facts in PLAN.md. The choice depends only on the checkout, so the same commit gives the same list.
"""
import re
import sys
from pathlib import Path

GROUPS = [  # file under mustpass/main/vk-default, pattern, how many cases
    ("api.txt", r"^dEQP-VK\.api\.copy_and_blit\.core\..*3d", 40),
    ("api.txt", r"^dEQP-VK\.api\.(object_management|command_buffers|fill_and_update_buffer)\.", 60),
    ("binding-model.txt", r"\.shader_access\.", 80),
    ("clipping.txt", r"", 30),
    ("compute.txt", r"\.(basic|indirect_dispatch)\.", 40),
    ("conditional-rendering.txt", r"", 80),
    ("draw.txt", r"\.renderpass\.indirect_draw\.", 80),
    ("geometry.txt", r"", 80),
    ("glsl.txt", r"\.indexing\.tmp_array\.", 40),  # scratch memory
    ("image", r"\.(store|load_store)\..*3d", 40),
    ("memory.txt", r"\.(allocation|mapping)\.", 40),
    ("pipeline/monolithic", r"\.vertex_input\.", 120),
    ("pipeline/monolithic", r"\.(blend|depth|stencil|multisample)\.", 80),
    ("query-pool.txt", r"", 40),
    ("ray-query.txt", r"\.(builtin|advanced|traverse|misc|acceleration_structures)\.", 80),
    ("renderpasses.txt", r"\.renderpass1\.|\.renderpass\.", 60),
    ("synchronization.txt", r"\.basic\.", 60),
    ("tessellation.txt", r"", 100),
    ("transform-feedback.txt", r"", 40),
]
# Each of these ends a run. Measured to stop the console: multiview with multisample, descriptor arrays in
# geometry. Out of memory, which dEQP treats as fatal: tests that hold many VkDevice objects at once.
SKIP = re.compile(r"object_management\.(max_concurrent|multithreaded_\w+)\.device(_group)?$|multiview.*multisample|geometry.*descriptor_array|descriptor_array.*geometry")


def lines(path):
    files = sorted(path.rglob("*.txt")) if path.is_dir() else [path]
    return [name for f in files for name in f.read_text().split()]


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    root = Path(sys.argv[1])
    chosen = []
    for name in ("cases-smoke.txt", "cases-tess-smoke.txt"):
        chosen += lines(root / "targets/orbis" / name)
    for name, pattern, count in GROUPS:
        found = [c for c in lines(root / "external/vulkancts/mustpass/main/vk-default" / name)
                 if re.search(pattern, c) and not SKIP.search(c)]
        if not found:
            sys.exit(f"cts-cases: nothing matches {pattern} in {name}")
        count = min(count, len(found))
        chosen += [found[i * len(found) // count] for i in range(count)]
        print(f"{name:28} {pattern:62} {count:4} of {len(found)}", file=sys.stderr)
    chosen = list(dict.fromkeys(chosen))
    print(f"cts-cases: {len(chosen)} cases", file=sys.stderr)
    print("\n".join(chosen))


main()
