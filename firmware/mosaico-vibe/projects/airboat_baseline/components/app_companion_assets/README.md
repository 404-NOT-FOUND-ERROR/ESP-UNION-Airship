# app_companion_assets

Read-only Square Pop visual catalog: 29 semantics mapped to 21 AFM1 clips.
`square-pop/manifest.json` and `square-pop/square-pop.afm` are hash-pinned to the
accepted library delivery; the AFM payload is 4,607,851 bytes. The old per-expression
EAF files are no longer included in the production build. The 100,609-byte
`listen.eaf` remains a separate transparent overlay.

## Ownership and build

The component has no mutable state, device access, allocation or task. All public
lookups return immutable process-lifetime pointers; a missing name or index returns
NULL. `listen` is a separate overlay asset. Calls are thread-safe and non-blocking.

The build generator validates the AFM container, every decoded sprite, frame bounds,
aliases and transition lengths, then emits the shared PC/S31 catalog in the build
directory. S31 keeps the AFM bytes in read-only application Flash; the bounded player
workspace is allocated in PSRAM. The previous EAF snapshot remains for provenance
and can still be generated with `tools/embed.py --baseline` for comparison.

```c
const app_companion_emote_t *emote = app_companion_assets_find("happy");
/* emote is borrowed, immutable and never freed by the caller. */
```

`scripts/import-airboat-expressions.py` imports the fixed Git objects from the local
DeskBot clone. Normal builds use the checked-in asset copy and need no DeskBot tree,
network connection or device. The importer reads DeskBot without modifying it.
The workspace's `scripts/prepare-airboat-expression-trial.py` converts the
trial artwork and records its source and output hashes.
