# Shadow directions (GEN-73 prototype)

Contact sheets from CI's `shadow-directions` job (run 48506208386, commit 42b02c9), for choosing how the aircraft and
building shadows are reworked. Each sheet shows one camera at 1920×1080, halved: the original with shadows off, today's
shadows, then directions A, B and C, all with both aircraft and building shadows on. `-cpu` is the original renderer
in sixteen colours, `-lit` the original renderer in full colour (`--haze --sun-lighting --smooth-edges`), and `-gpu`
GPU mode with its other looks on. The job's artifact holds every capture and the sheets for Morning's low sun too.

- **A: flat palette shade.** Today's silhouettes, as a solid darker shade of whatever they fall on.
- **B: blob and footprint.** An oval beneath each aircraft, vehicle and person; a short footprint beside each building.
- **C: light and short.** Today's silhouettes in a lighter shade; buildings' half as long, aircraft's gone by 60 m up.

This folder goes once a direction is chosen.
