# Decoder source and scope

The indexed palette conversion and count/value RLE path are ported from
Espressif `esp_emote_gfx` 2.1.0, repository commit
`1103eb368c7562bc1024d9b5ed58b08057dd85a6`.

Original file: `src/lib/eaf/gfx_eaf_dec.c`.
SHA-256: `61931bc0f6f8c1fe28e7efd491a0b15ca659267c285f9a913aeff23dd94f6c96`.
Apache-2.0 copyright and license are preserved in LICENSE.upstream.
The original was read from DeskBot's anchored component snapshot.

The port retains original EAF table offsets, metadata markers, BGRA palette,
RGB565 conversion, RLE count/value semantics and padded final blocks. It adds
explicit file/range/checksum validation, portable unaligned little-endian reads,
reusable instance-owned memory and exact output bounds. Only the fixed catalog's
8-bit RLE path is enabled; unsupported formats return false. Other upstream
renderers, timers, task ownership and dynamic Huffman allocations are not linked.

Assets retain their own upstream MIT license in app_companion_assets/LICENSE.assets.
Every original frame is compared with DeskBot's separate Python decoder; mirror,
full-frame, half-height and listening compositions are compared pixel for pixel.
GSP Canvas and product playback/navigation are AirBoat adapters.
