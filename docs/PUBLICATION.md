# Project publication

This repository collects the mainline firmware and experience work into one checkout.

| Source | Published snapshot |
| --- | --- |
| AirBoat application | 1.54.0 executable source and resources matched to the recorded build inputs |
| Mosaico workspace | `1872fd88c01d7807556d01fd2a19864e40a307c9` with pinned BSP/utilities and local BSP changes |
| Square Pop library | `cf025ec394a2ca26e4d66b34e0bd55cba6ebfe05`; AFM `1b835f35bd1cb71d08590f3027fba25d2892a8ec5bb7f56a5145e3be16ea359b` |
| P1 tablet | `Airboat-Manual-Control` at `4c6fe2ad5a5b242edeb99bf9757502481d6b641a` |
| Radio experiments | Current local N1/CSI source and simulated fixtures; device captures remain local |

The [verification receipt](evidence/publication-checks.json) contains the current S31 rebuild, host regressions, expression release checks and P1 proxy tests. [1.54.0 evidence](evidence/1.54.0.json) records the earlier official installation and observation window.

The public checkout carries source, assets, component notices and selected receipts. Local credentials, Gateway state, core dumps, temporary firmware builds and original radio captures stay in the development workspace.
