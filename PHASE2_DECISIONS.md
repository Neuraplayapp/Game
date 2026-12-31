# Phase 2 decisions — proving destruction in the test yard

- **Blast:** not adopted. NVIDIA Blast would add a large external dependency and a second
  physics/solver stack next to Jolt. The custom bond/support graph plus the multi-frame
  load solver meets the gate on the test wall: wall breaks into 26-40 chunks, unsupported
  pieces fail over consecutive frames, and the break costs 0.7-2.4 ms CPU in Release.
  Keep the cooked bond data format so a Blast-style solver can be swapped behind the same
  interface later if debris targets demand it.
- **Chunk representation:** each cooked/kit element fractures into material-matched chunk
  grids. Occupancy is tested with a point-in-mesh ray against the element's closed mesh so
  door, window and crenel voids stay empty. Chunk meshes use world-scale UVs and beveled
  edges so broken faces sample the same PBR sets at true density without stretching.
- **Chunk primitives:** four shared chunk assets (ashlar block, timber splinter, slate
  tile, cobble stone) are resident before the first hit. Small impact/landing chips reuse
  the same material-matched primitives instead of untextured spheres.
- **Break-path budget:** full render-geometry rebuild copies every unique body mesh
  (~35 ms at 135 bodies). Breaks now use a cached instance refresh (append-only body mesh
  cache, forced-resident chunk/chip meshes) and update the instance/candidate buffers only.
  Release wall break: 0.7-2.4 ms CPU (spawn ~0.3, collapse ~0.4-1.6, refresh ~0.2-0.5).
- **Dynamic update path:** dynamic transforms are still uploaded every frame through the
  instance/TLAS update; the cut-back fast refresh must always keep terrain chunk instances
  first in the instance list (regression caught by capture review and fixed).
- **Budget measurement caveat:** GPU timestamps taken during this session were contaminated
  by an external GPU-heavy process (cs2.exe at ~96% utilization, 10.7 GB VRAM in use), so
  measured 1080p/4K frame times were 20-55 ms instead of the earlier ~15-21 ms baseline.
  Re-measure the wall-break steady-state max on an idle GPU before signing the frame budget.
- **Save/load:** dynamic chunk bodies are serialized in the manifest and reload with the
  same transforms; wall break -> save -> load -> second wall break round-trips with an
  identical manifest hash (177 instances). Chunks remain dynamic bodies until they settle
  and merge into static rubble after 3 s.
- **Debris stress target:** `--debris-stress 1000,8000 --physics-threads 8` spawns 1,000
  awake + 8,000 asleep material chips (9,124 bodies total after raising the body cap to
  10,000 and Jolt limits to maxBodies 16,384 / maxBodyPairs 32,768 /
  maxContactConstraints 32,768; sleeping stress bodies are excluded from the TLAS).
  Measured 6.29 ms average Jolt step at 640x360 with 8 threads vs 32.8 ms on the
  deterministic single-threaded headless path, so interactive play must keep the thread
  pool enabled for this target. GPU 2.39 ms/frame at 640x360.
- **Ray tracing extensions:** RTX 5080 probe reports both
  `VK_NV_partitioned_acceleration_structure` and `VK_NV_cluster_acceleration_structure`
  SUPPORTED, plus `VK_EXT_opacity_micromap` and `VK_EXT_ray_tracing_invocation_reorder`.
  They stay probe-only for now: chunks and chips reuse shared BLASes built before the
  first hit and only TLAS transforms change, which already keeps breaks free of BLAS
  rebuild stalls. Plain KHR acceleration structures remain the fallback.
