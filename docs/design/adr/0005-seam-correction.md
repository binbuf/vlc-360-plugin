# ADR 0005 · Local color correction and adaptive MAX blending

## Status

Accepted and implemented. Extends [ADR 0002](0002-d3d11-shader-stitch-readback.md)
for seam analysis and rendering.

## Context

Misalignment, occlusion and differences in lens exposure can all create
a visible step. Correcting color across unrelated objects can spread an
artifact. A wide blend can hide a step but soften an otherwise sharp edge.
Temporal filtering can also carry a bad match into a new scene.

## Decision

Keep one CPU matcher for both renderers. Estimate bounded additive U and V
differences at the aligned cut, weighted by residual luma agreement. Smooth
within the X4 ring or within each MAX tile and over successive frames.
Reuse the UV planes already present in the CPU frames. Apply the same field
in the CPU sampler and the D3D11 shader. Retain additive luma correction
and remove the unused multiplicative gain grid.

On MAX, use the remaining luma disagreement to widen the blend locally.
Constrain the width to the duplicated strip after displacement, with room
for chroma filtering. Keep the X4 blend narrow and its optional calibration
fixed after the first frame pair.

Discard temporal state on seek, decoder fallback or a simultaneous change
in both tracks' luma distributions and spatial structure. Preserve it on
pause and resume.

## Consequences

The renderers share the same cut, color offsets and width. Any future
reduction in CPU download size must retain the chroma samples and the
interior luma samples used for scene detection. Close objects may still
blur or double. A conservative detector can retain history through a cut
between similar scenes or reset it on an abrupt change in both views.
