# runtime/

The PS2 runtime, recompiler and offline tools, reused in ReUnite from
[urban-reign-recomp](https://github.com/thiagordsfx/urban-reign-recomp) (UR) by thiagordsfx. GPL-3.0 (`LICENSE`
here). ReUnite's changes are marked by a `Modified by ReUnite` line at the top of each changed file; credits for everything reused are in
`../CREDITS.md`.

Where UR's copy came from (UR's own `runtime/README.md`):

- **Upstream:** [TaylorNAlbarnaz/PS2Recomp](https://github.com/TaylorNAlbarnaz/PS2Recomp), branch `sotc-port` (the fork
  used by the [Shadow of the Colossus port](https://github.com/LightVelox/sotc-vibe-pc), from
  [ran-j/PS2Recomp](https://github.com/ran-j/PS2Recomp)). Its original README is `README.upstream.md`.
- **UR's changes on top:** GS threading, MTVU timing, VU1 AOT, IOP/SIF, the PCSX2 GS back end, IPU, pnach, savestates
  and more, documented in UR's dev log.
- **Contents:** `ps2xRuntime` (EE/VU/GS/IOP host runtime), `ps2xIOP` (IOP emulation), `ps2xRecomp` (the recompiler),
  `ps2xTest/gs_reference` and `ps2xTest/tools` (vu1_recomp, gs_replay, vu0_audit), plus the EE float semantics test
  (`ps2x_tests`). Upstream's analyzer, studio, the other unit tests and the
  Android/Vita targets are not included; `CMakeLists.txt` here and in `ps2xTest/` replace upstream's.
- `ps2xRuntime/src/lib/ipu/` comes from the
  [Ace Combat 5 static recompilation](https://github.com/sal063/Ace-Combat-5-Static-recompilation) (Apache-2.0,
  `../docs/licenses/AC5-Recomp-APACHE-2.0.txt`).

**Comments citing `docs/...`** (for example `docs/PROGRESS.md §50`, `docs/LINUX.md`, `docs/GS_PCSX2.md`,
`docs/ROADMAP.md`) refer to UR's repository, not to ReUnite's `docs/`.
