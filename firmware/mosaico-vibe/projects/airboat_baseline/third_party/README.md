# Pinned dependencies

`esp-opus/` is the unmodified cached registry package `78/esp-opus` **1.0.5**,
repository revision `5854a9f7de06ab3505b8fe6e8943db581c2cbe70`. It is also the
package used by the project's fixed DeskBot reference. Its 689 registry checksum
entries were verified before copying; provenance is saved in
`research/concept/20261110-opus-frames/dependency-provenance.json` at the project root.
The application builds the portable fixed-point implementation on ESP32-S31.

Keep upstream files unchanged. `esp-opus-host.cmake` adapts its source list to
the Windows host compiler for codec tests and the shared GSP backend. It does not
replace the target's upstream IDF CMake entry. Third-party source is excluded from
application style rewrites.

Preserve `COPYING`, `LICENSE_PLEASE_READ.txt` and the per-file copyright notices.
The registry metadata calls the package MIT; the bundled Opus source and `COPYING`
contain the applicable BSD-style terms. Include these files with redistribution.
