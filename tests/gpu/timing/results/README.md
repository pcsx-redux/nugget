Serial output of the gpu-timing test from four consoles, the lines that fit.py
reads (REV, SUMMARY, Q, S, V, Y, O). r1 was built from d263b8e2b, r2 from 72afb72c3; r2
adds shapes to the S, Y and O arms and is otherwise the same. r3 was built from
b290f7816, which refills the drawing area before every GP0(E6h) mask-check
sample; its mask-check figures match r1 and r2 to within 0.01 cycles per pixel. SCPH-1000 has the
v0 GPU (160-pin), SCPH-1001, SCPH-5501 and SCPH-7001 the v2 GPU (208-pin).
Regenerate a fit with `python3 fit.py results/scph1001-r2.log`.
r4 was built from a262ec2f5 and adds the N (textured quads not mapped 1:1,
missfit.py), Z2 (partly clipped primitives), I (480i field skip, interlace.py)
lines and the copy heights (copyheights.py).
r5 was built from 8c3a092f2 and adds the L2 lines (left and right clip sweep,
clipfit.py); its logs carry only the REV, SUMMARY and L2 lines.
r6 was built from eadfa11e7 and adds the L3 (clipped lines and poly-lines) and
A2 (drawing-area window swept over fixed primitives) lines, fitted by linefit.py.
r7 was built from a8d929b0f and adds the L4 lines (line tails by exit edge),
also fitted by linefit.py.
r8 (SCPH-1000 and SCPH-1001 only) was built from 13d0d1357, which fills the 480i
control background with GP0(E1h) bit 10 set; its logs carry the REV, SUMMARY and I lines.
