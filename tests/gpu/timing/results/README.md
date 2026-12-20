Serial output of the gpu-timing test from four consoles, the lines that fit.py
reads (REV, SUMMARY, Q, S, V, Y, O). r1 was built from d263b8e2b, r2 from 72afb72c3; r2
adds shapes to the S, Y and O arms and is otherwise the same. SCPH-1000 has the
v0 GPU (160-pin), SCPH-1001, SCPH-5501 and SCPH-7001 the v2 GPU (208-pin).
Regenerate a fit with `python3 fit.py results/scph1001-r2.log`.
