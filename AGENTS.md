# AGENTS.md: Mirrorball

Why the code is the way it is. `CLAUDE.md` is the command reference; the design is
`~/Projects/resolume/specs/SPEC-mirrorball.md`, whose "As built" section lists where this
repo departs from it. Built 2026-11-16 from the spec, in one session, in `~/dev`; moved
into the fleet and made public on 2026-11-18.

## The idea

**Each facet is a flat mirror: it reflects the pin spot by the law of reflection and does
not change its divergence, so each spot is the pin spot seen through a small square
window.**

The ball is rings of equal latitude (`source/Ball.cpp`), each ring's facets at a hashed
offset; the pin spot is a uniformly bright 114 mm pupil of luminance I₀/(π(A/2)²) with the
gobo focused at infinity and a round gate of half-angle α. For every surface pixel P the
final pass finds the ideal facet normal (the bisector of P's direction and the pupil's),
searches ±K rings and ±K facets round it, and for each candidate reflects the ray from P
back through the facet (ω_in = û − 2(û·n)n), traces it to the pupil's plane and the gate,
and adds ρ L_e gobo(g) c_pupil c_gate Ω_f cos θ_P. The facet's finite size is a linear
coverage ramp across the pupil's rim and the gate's rim, half a facet (plus half a pixel's
footprint) wide; the ramp is the exact convolution of a square window with a straight
edge. The spill (the lamp's own light past the ball) is the same pupil-and-gate test with
the ball's shadow. The motor runs on the CPU in double and hands the phase over in turns.

What falls out (the README lists it): near-field spots carrying the whole gobo and
far-field spots carrying a window onto it, mirrored; ellipses at a slant; spots crowding
where each is dim; far spots racing; holes that turn with the ball; the spill's ring.

## Decisions taken without asking (the brief says decide and write it down)

- **The ramp's edge holds the disc's area (`rampEdge`).** The spec centred each coverage
  ramp on the rim and allowed the w²/(3r²) it adds. Measured, that was +3.1% of a facet's
  flux in the far field: a real bias, not a tolerance. The ramp's middle now sits at
  r_c = √(r² − w²/3) (and, when the ramp is wider than the disc, at (6wr²)^⅓ − w, where it
  never reaches 1), so the ramped disc holds exactly πr². What remains is second order:
  the light a ray carries isn't uniform over the pupil (cos³/L², the facet's cosine), and
  a ramp of half-width w raises the disc's second moment by w²/3, which moves the flux by
  about −(4/3)(w/L)². `--flux` allows 2(w/L)². The half-light contour now sits at r_c, not
  r, so `--area` and `--window` shrink their expected outlines by the same r_c, derived
  again in the harness (`rampEdgeRef`), not shared with the shader.
- **The gate is never baked into the gobo texture.** The first gobo pass masked the gate
  (|g| > 1 black) into the 256² mipmapped texture. Near field, the spot's light was 5.9%
  short: the mip levels blur the mask's edge inward, and the final pass's own analytic gate
  ramp then cut the blurred edge again. The texture is now the gobo alone, the gate only
  the final pass's ramp.
- **The clip is premultiplied, in and out, and filtered by hand (`clipAt`).** Resolume
  hands an effect its input PREMULTIPLIED (v0.1.0 assumed straight alpha, and lit a soft
  edge's colour as if it were opaque: the bright fringes v0.1.1 fixes). Each texel's colour
  is first held to its alpha (min(rgb, a)), so a transparent texel carries none whatever
  the host left under it; `clipAt` fetches four texels, takes each one's own colour
  (rgb/a), linearises it, premultiplies it again in linear light and filters them itself,
  because the host's bilinear filter would blend a transparent texel's colour into its
  neighbours (found by `--alpha`'s checker card, once mutant 24 survived on a flat card).
  `tools/clips.py` premultiplies the demo clips before they go in, as Resolume does, and
  unpremultiplies the output to measure it.
- **The cap is K_max = 6: at most 169 candidates a pixel.** Measured with `--cap`: the
  defaults visit at most 49 (1280×720) and 81 (320×180). The worst setting the controls
  reach that I found, the 1 m ball of 5 mm facets with a 6° beam 0.9 m away, would visit
  2,401 uncapped; capped, it loses 0.77% of the light on the room (1.30% at 320×180). The
  bench gives its cost.
- **The Over's Exposure default is +2/3 stop, set from Resolume's demo clips; the source's
  stays 0.** The rule: the largest Exposure, in sixth-stop steps, at which the spots blow
  out (drive to 255 a channel the clip had below 250) at most 1% of the spot-lit pixels of
  the median clip. Spot-lit means the light's gain on the pixel's brightest channel, read
  off the frames as out/in in linear light where that channel is at least code 32, is over
  twice the room light, readable judged on the premultiplied byte the Over is handed. Over
  all 33 clips at 640×360, 30 frames each, premultiplied as Resolume hands them over: 0.81%
  at +2/3, 1.32% at +5/6 (v0.1.1). v0.1.0 fed the clips in straight and got +5/6 (0.76%, 1.42%
  at +1); the alpha fix moved it a sixth of a stop. One control table can't hold two defaults, so `DefaultOf( id, effect )` gives the
  Over its own; `tools/clips.py defaults` fails if the binary's default is not what the
  clips give. The source's 0 stays: E_ref = 3 lux was chosen so a default spot on the back
  wall reads at about 0.8 of white.
- **Room Light 0.03 and Clip As Surface are choices, not measurements.** The spec said
  both would be set on the demo clips. There is no measurement that picks an ambient level
  for a look that is mostly darkness; 3% is the source's, and keeps the clip faintly there
  between the spots. Clip As was judged by eye on a contact sheet of four clips
  (`tools/clips.py sheet`: IntoTheGlow_02, NeonRoom2_32, Beat 001, Ethnik2): Surface shows
  each clip through the spots; Gobo at the defaults turns every clip into tinted dots,
  each carrying a disc of it 0.27 of the gobo's radius, and the picture is lost. Four clips
  by eye is not a measurement; it's in the open questions.
- **Output alpha, premultiplied out.** Source: 1 everywhere. Surface: the clip's alpha (no
  wall where it is transparent); the clip's own colour is lit, then multiplied by α again,
  mix(pre, lit·α, Mix), so a soft edge is lit as the opaque pixel beside it and never comes
  out brighter than its alpha, and white painted under a transparent pixel changes nothing.
  Gobo: alpha mix(α, 1, Mix), colour pre·(1 − Mix) + room·Mix, the room opaque wherever
  Mix shows it. Mix 0: the clip back, its colour held to its alpha, so bit-exact for any
  valid premultiplied clip.
- **The governor (v0.1.1).** Arena on a software renderer stopped answering REST behind
  plugins taking seconds a frame; one 720p frame of this one took 7 s there at full size,
  53 s at the cap's worst case. `governor::` in `Mirrorball.h`: the gather's GPU time from
  `GL_TIME_ELAPSED` queries (four in a ring, read a frame or more later, never waited on;
  only timings taken at the current factor count), a 10 ms budget, a factor up to 32 each
  way but never under 67 rows. A finer factor is predicted from the per-pixel cost measured
  at the coarser one, which is never cheaper (a coarse pixel's window is wider), so the
  prediction errs coarse and that is the hysteresis. A renderer whose GL_RENDERER names
  software starts at the coarsest factor. The source draws its whole picture coarse and
  reads it back bilinearly (Stage 3: on Apple's software renderer even a full-raster
  exposure pass cost 3.7× a pass-through at 4K); the Over draws only the irradiance coarse
  (Stage 1, the ball left out so the wall behind it is lit) and composites at full raster
  (Stage 2). WebGL2 has no timer query, so the demo stays at 1. `--swcost` at 720p: the
  cap's worst case 53 s → 0.65 s a frame.
- **The clock (v0.1.1).** The fleet's repeat guard: an instant drawn again (Resolume's
  preview, output and thumbnail) advances nothing. When the clock jumps by more than the
  frame's step (a host clock that went back or stalled, or the switch from the wall clock
  to the host's after four frames agree), `MotorState::Shift` moves the glides in flight by
  the excess, so they progress by one frame's step instead of snapping or hanging.
- **GLState (v0.1.1)** saves and restores the program, VAO, array buffer, textures and
  samplers on units 0-3, the draw and read framebuffers, the renderbuffer, the pixel store
  and pixel-buffer bindings, blend, colour mask, viewport, clear colour and
  depth/cull/scissor; InitGL and DeInitGL are guarded by it too. `--state` hands over a
  deliberately dirty host state and checks it comes back and changes no pixel.
- **Diag (v0.1.1)** makes its log folder with mkdir(2), one component at a time, only in
  InitGL: a shell costs milliseconds, a fork from a host thread can inherit a lock another
  thread holds, and a quote in $HOME broke the old quoted `mkdir -p`.
- **The harness writes the spec's constants itself.** `--flux` builds its lamp from
  `kA = 0.114`, `kSpecReflectance = 0.86` and the Chauvet literals (4,120 lux at 2 m,
  6°), and `--rate` sets Speed as the host value 0.6 (1 rpm), so a slipped constant in
  `Ball.h` or `Controls.cpp` fails instead of being shared by both sides. Mutants 6, 11,
  12 and 19 prove it.
- **`--missing` matches spots on a plane facing the lamp, not the back wall.** The first
  version looked for isolated spots' centre rays on the back wall and found none to
  sample. A plane square to the lamp's direction catches the facets facing the lamp, 191
  of them isolated at 1280×720. The identity checks (twins, re-initialised, 120 frames on)
  stay on the wall.
- **`--circles` predicts the light-weighted centroid, and runs at 5 rpm.** The ideal
  doubling law ignores the facet's offset R n from the centre, and the centre ray isn't
  the light's centroid either (the facet's cosine and 1/D² weight the spot); the harness
  integrates the rays over the pupil (100 × 100, in double) for the prediction, and
  allows how far the facet's own size moves it. 5 rpm covers a quarter turn in 3 s.
- **The bench renders no 4K**: the machine is shared (load near 20 at times today).
- **The workflows are haze's** (`ci.yml`, `release.yml`), added 2026-11-18 when the repo
  went public, with pinhole's `tools/wincheck.ps1` (it takes the first parameter's name)
  and stoatworks-backend's current `scripts/release-lib.sh` (`rl_nsis --ffgl`).

## The traps actually hit

- **The ramp's own area** (above): +3.1% in the far field until `rampEdge`.
- **The gate baked into a mipmapped texture** (above): −5.9% in the near field.
- **Straight alpha through a bilinear filter** (above): found only once the alpha card
  had colour in its transparent texels. A flat card can't show it.
- **A check on the wrong plugin.** `--window` first built source rigs (`Rig()`), which have
  no clip to decode. `Rig( true )` is the Over.
- **No spots to sample on the wall** (above): `--missing` sampled 0 spots until it moved
  to a lamp-facing plane.
- **A tolerance tighter than the host's data.** `--sync` first held the step instants to
  1e-9 s and failed. FFGL hands the bar phase over as a float, so a beat's instant is known
  to 2⁻²⁴ bars: 1.1e-7 s at 128 BPM. The tolerance is now that; the starts are off by up
  to 3.4e-8 s.
- **The centre ray is not the centroid** (above): `--circles`' radius was off by more than
  its bound at 1280×720 until it predicted the light-weighted centroid.
- **The ramp's second moment** (above): `--flux`'s 0.6 m planes, at −1e-4 to −2.4e-4,
  were over a bound without the curve term.
- **Mutants that survived, and what they found.** Mutant 4 first turned the pupil plane's
  distance `/ den` into `* den`. For any ray that passes a 5° gate, den = ω·a is within
  0.1% of −1, so the mutant moved nothing `--area` can see: near-equivalent, replaced by
  one that moves the gate's half-light contour.
  Mutant 6 (the pupil's diameter) survived `--area` and is now `--flux`'s, which writes
  114 mm itself and catches it. Mutant 24 (the gobo ignoring the
  clip's alpha) survived a flat alpha card; the checker card that caught it found the
  straight-alpha bleed.
- **Straight alpha assumed (v0.1.0).** Resolume's effect input is premultiplied; treating
  it as straight lit soft edges too bright. `clips.py` fed the clips straight too, so it
  agreed with the bug; it premultiplies them now.
- **Timer queries in the harness never complete without a `glFlush`.** A headless context
  with nothing presenting never submits the work, and the governor's query results never
  arrive; the harness flushes each frame as a host's swap would.
- **The software renderer's first frames are shader compiling** (3–8 s each at 720p), not
  the gather, so `--swcost` skips the first 4 and only reports them.
- **Test host times must stay positive**, or the plugin falls back to the wall clock and a
  clock check measures the wrong clock.
- **Never start a thread from a plugin constructor or a static initialiser.** dlclose holds
  dyld's loader lock, and a thread that needs it deadlocks the host's unload. The preset
  install runs synchronously in the constructor, once per process; `--construct` holds the
  first constructor under 1 ms.
- **Slow one-time work goes in the first InitGL**, not the constructor: hosts construct
  instances to read their parameters, often, and on their own threads.
- **From the brief, avoided:** no GLSL reserved word as an identifier (`verify.sh` greps);
  no `||` in a mutant (`mutate.sh` splits on `|`); `std::max` drops NaN, so every "worst"
  in the harness goes through `worse()`, which keeps it; the objects and the binary are
  deleted before each mutant, and the mutant is proved to be in the binary; perl's alarm
  for a time limit (macOS has no `timeout`); `ffmpeg -nostdin`; `/usr/bin/head` and
  `command grep` in scripts; nothing heavy at 4K.

## Verified, and assumed

**Measured** (verify.sh, this Mac's GPU, 1280×720 and 320×180; the tolerances' sources are
in the next section): the law of reflection, the near-field ellipse and the far-field
disc, a facet's flux against what it intercepts, the circles and their rate, the gobo
window and its mirroring, the missing facets against the CPU's hash and the light they
take, Free's frame-rate independence, the 499,000,000 ms clock, Sync's steps on the host's
beat, the cap and its loss, alpha in both modes (on synthetic cards and on Resolume's two
DXV clips with transparency), resize, GL state, names, cues, the facet counts, `--pipe`'s
framing and refusals, both bundles through `oxbow`; from v0.1.1 the repeat guard, a
host clock jumping back and the wall-to-host switch, the governor's rule and its cost on
the software renderer, a dirty host's GL state, the constructor's cost, and the Arena
presets' XML against `presets/arena.json`.

**Assumed**, each in the spec with its source or the lack of one:

- the ring layout, the ring offsets and the 10% grout (no sheet gives a layout or count);
- tile reflectance 0.86, EN 1036's floor for silvered float glass (the tiles' own not
  found);
- the pupil: 114 mm (a PAR36's diameter), uniformly bright, the gobo focused at infinity,
  a hard round gate; no LED pin spot sheet gives a lens size;
- the flux: Chauvet's 4,120 lux at 2 m with the 6° lens (141.9 lm), held as Beam changes;
  the GE 4515's own figures contradict each other;
- the room's proportions and albedos (walls 0.7, ceiling 0.5, floor 0.2), the filter
  colours, E_ref = 3 lux;
- Sync is a show-control feature, not a real motor.

**Not measured at all:** how the picture reads at a show, or anything in Resolume beyond one
layer over a still (v0.1.0 in Arena on the Mac and on win-lab's software renderer) and v0.1.1's
REST load on the Mac (every preset listed, recalled exactly and drawn as a still). v0.1.1 on
Windows: Arena 7.27.1 on win-lab (Mesa llvmpipe) loaded both plugins with every control as declared and listed and recalled all 9 presets exactly; the gate passed 15 checks and failed none.

## Each claim, its tolerance, and where the tolerance comes from

Every picture check runs at 1280×720 and 320×180. Numbers are verify's run (1280×720
first).

| check | measured | tolerance | from |
| --- | --- | --- | --- |
| `--reflect` | angle off equal by 5.57e-5 rad (5.58e-5); out of plane 1.8e-7; worst at 0.09 (0.08) of the bound | per facet: (b₁ + b₂)/separation + β²(1 + tan θ_f) | b is a centroid's midpoint-rule bound, 1/(4·ramp px) of a pixel: the midpoint rule errs by \|slope change\|h²/8 per unit of edge at a linear ramp's kinks. β²(1 + tan θ_f) is the facet's cosine varying across the spot, which skews the centroid |
| `--area` near | area 1.53e-4 (7.26e-4), axis ratio 1.31e-4 (1.19e-3); 0.01 (0.02) of the bound | (√2·perimeter + 4)/area in pixels; 4× that for the axis ratio | the half-light contour can misclassify at most the pixels it crosses: √2 per pixel of perimeter, +4 for the corners |
| `--area` far | 2.05e-4 (7.84e-4); 0.02 of the bound | the same | the same |
| `--flux` | worst 2.42e-4 (2.84e-4), at 0.30 (0.12) of the bound | 2(w/L)² + perimeter/(8 w_px)/area + 1e-4 | the ramp's second moment (−(4/3)(w/L)², above), the midpoint rule at the ramp's kinks, float32 summed over a plane |
| `--circles` | centre 5.37e-5 m (7.82e-4); radius off the light-weighted centroid 1.1e-4 m (8.6e-4); rate 0.999995–1.000000 (0.999944–1.000091); worst 0.28 (0.06) | centre and radius: 2b + smear + 1e-5 m; rate: 2(b/ρ)/span + 1e-6 | two centroids' midpoint-rule bounds; `smear`, how far the facet's own size moves the centroid (computed in the harness: the shader's ramp models it only to second order); the prediction's quadrature; the rate's from the same bound over the quarter turn's angle |
| `--window` | radius 0.2715 against 0.2707 (0.2713/0.2706); worst 0.12 (0.10) | 0.4 w + 0.5 px + 2⁻¹²·2·aspect | the contour pixels sit inside the ramp's middle 40%, half a pixel, the gobo's half-float u near 0.5 |
| `--window` handedness | +1 reflected, −1 spill | sign | a classification over 224,716 and 133,652 pixels |
| `--missing` identity | 0.0 between twins, re-initialised, 120 frames on | 1e-5 of the picture | one context, one GPU: a deterministic rasteriser is all it needs |
| `--missing` spots | 0 of 191 (189) disagree | 0 | integer hash, the same on both sides |
| `--missing` light | 0.7016 (0.7019) against 0.7000 ± 0.0233 | 3σ of the binomial | weighted by each facet's flux: N_eff = (Σw)²/Σw² over 3,491 facets |
| `--layout` | 31,175 of 103,702 missing against 31,111 ± 443 | 3σ binomial | the same hash, counted on the CPU |
| `--rate` | the four rates agree to 6.2e-16 turns; 1 rpm's to 1.6e-8 | 1e-9 turns; the float control's half ulp, 2.0e-8 | double over 4 s; 0.6f is not 0.6, so 1 rpm is known to the float's half ulp × 10 rpm × 4 s |
| `--clock` | 1.0e-12 turns | 1e-9 | double phase reduced each frame |
| `--sync` | 3.4e-8 s (30 fps), 1.4e-8 s (240 fps); ψ between rates 2.1e-9 turns | 2⁻²⁴·240/BPM s = 1.1e-7 s; twice that × the glide's fastest rate for ψ | FFGL's bar phase is a float: each frame's end is off by half an ulp below 1, the beat between them by 2⁻²⁴ bars |
| `--cap` | 169 at most (2,401 uncapped); loss 0.77% (1.30%) | ≤ 169 exactly | the cap is a count |
| `--alpha` | 0 values differ (Mix 0); alpha 0 off; Room Light 1 returns the clip to 1.2e-7 | 0; 1e-6; 1e-4 | texelFetch is exact; one float mix; the sRGB round trip in float |
| demo clips alpha | within 0.00 (Surface) and 0.50 (Gobo) codes; 0 bytes changed | 0.5 code; 0 bytes | an 8-bit store rounds a half; the paint must not reach the output at all |
| `--resize` | 0 bytes | 0 | one context, deterministic |

## Would this hold on another rasteriser, at another raster?

Every tolerance above comes from pixel geometry (the midpoint rule, the boundary pixels,
half a pixel), from float formats (half-float u, float32 sums, a float bar phase), or from
counting statistics, and scales with the raster; none was fitted to this GPU. Both rasters
pass with every check at most 0.30 of its bound. Bit-exact comparisons (`--missing`'s
identities, `--resize`, `--alpha`'s Mix 0) stay within one GL context, because Apple's
software renderer is not bit-identical across contexts under load.

**Apple's software renderer** (`MBTEST_RENDERER=software`, 320×180), one run of every GL
check on 2026-11-16, each passing, with its time on a shared machine: `--reflect` 41 s
(worst at 0.08 of its bound), `--area` 27 s (0.02), `--flux` 58 s (0.12), `--circles` 72 s
(0.06), `--window` 25 s (0.14), `--missing` 109 s (0 disagreements; light kept 0.7019),
`--rate` 342 s, `--clock` 20 s, `--sync` 661 s (3.4e-8 s), `--cap` 35 s (loss 1.30%),
`--alpha` 96 s, `--resize` 470 s (0 bytes, both sizes), `--state` 23 s. Each check's worst fraction of
its bound is the GPU's at 320×180 except `--window`'s (0.14 against 0.10: radius 0.2717
against 0.2713); single numbers differ in their last digits (one `--flux` plane +2.41e-6
against +2.29e-6). A different rasteriser, the same answers inside the same bounds. Verify reruns the five cheapest that
between them cover the reflection, the outlines, the gobo's handedness, alpha and the GL
state (`reflect area window alpha state`), plus `governor` (v0.1.1), and then `--swcost` at
1280×720; the rest are covered on the GPU at both rasters.

**`--swcost` (v0.1.1, 2026-12-05)**, Apple's software renderer at 1280×720 with the governor
running, every frame after the first 4 against 3× the Over at Mix 0 (0.58 s a frame: the
clip handed back, the least a frame costs there) plus twice the budget: source defaults
worst 0.38 s, the cap's worst case 0.67 s, Over Gobo 0.52 s, Over defaults 1.40 s (bound
1.755 s). Before the governor the same cases took 11.8, 53.3, 7.4 and 7.1 s and failed. The
first frames, 3–8 s, are shader compiling.

## The negative controls and mutants

`mbtest --negative`: 18 wrong models, each must fail its check (and each check also
asserts the thing measured happened: the spot in frame and off the edges, facets measured).

| check | the wrong model | failed |
| --- | --- | --- |
| reflect | the spot follows the facet's normal | 2 of 2 |
| reflect | reflection without its factor 2 | 2 of 2 |
| area | the gate's cone from the lamp's mirror image (apex at L + D) | 4 of 4 |
| area | the pupil ignored: every spot the gate's full cone (the brief's literal "divergence equals the pin spot's") | 2 of 4: the far field's, 4.4 times the area |
| flux | the facet's solid angle without its cosine | 7 of 8 (the near-field facet at 1.2° incidence moves only +6.6e-4, inside 320×180's bound of 8.8e-4; 720p's 2.0e-4 catches it) |
| flux | the facet's solid angle without 1/D² | 8 of 8 |
| circles | each ring turning at ω cos(latitude) | 2 of 2 |
| window | the pupil ignored: every spot the whole gobo | 2 of 4: the far field's |
| window | the reflected gobo read unmirrored | 4 of 4 |
| missing | the hash salted by the frame | 4 of 6 |
| rate | Free advancing 1/60 s a frame whatever the frame's length | 1 of 1 |
| clock | the phase from the host's absolute clock in float | 1 of 1 |
| sync | a step at its frame, not where the beat fell inside it | 1 of 1 |
| cap | the cap lifted (K up to 24) | 2 of 2 |
| alpha | Gobo passes the clip's alpha through | 1 of 5 |
| alpha | Surface keeps the colour under alpha 0 | 1 of 5 |
| resize | the motor reset when the frame changes size | 2 of 2 |
| cues | every control ramped between keys | 1 of 1 |

`tools/mutate.sh`: 32 one-character mutants of the shipped GLSL and C++, each built
arm64-only from deleted objects, proved to be in the binary, and run at 320×180 under a
600 s alarm (a timeout counts as caught). All 32 caught (verify, 2026-12-05):

| # | the mutant | caught by |
| --- | --- | --- |
| 1 | GLSL: reflection's factor 2 made 3, 2 -> 3 | `--reflect` |
| 2 | GLSL: the facets placed against the ring's offset, + -> - | `--reflect` |
| 3 | C++: the CPU's facet normals mirrored (the GPU's are not), - -> + | `--reflect` |
| 4 | GLSL: the gate's half-light contour moved out by a fifth of its ramp, 5 -> 7 | `--area` |
| 5 | GLSL: the facet's ramp on the pupil from D - L, + -> - | `--area` |
| 6 | C++: the pupil a millimetre wide of the PAR36's (the near field's luminance 1.7% low), 4 -> 5 | `--flux` |
| 7 | GLSL: the ramp's edge set for w^2/4, not w^2/3, 3 -> 4 | `--flux` |
| 8 | GLSL: the wide ramp's edge (the second branch) from 7 w r^2, 6 -> 7 | `--flux` |
| 9 | GLSL: the facet's solid angle over 2D, not D^2, * -> + | `--flux` |
| 10 | GLSL: the wall's cosine from behind it, - -> + | `--flux` |
| 11 | C++: the Chauvet anchor misread, 2 -> 3 | `--flux` |
| 12 | C++: the facet's reflectance 0.88, 6 -> 8 | `--flux` |
| 13 | GLSL: the gather's window turned against the ball, - -> + | `--circles` |
| 14 | GLSL: the reflected gobo read unmirrored, ' ' -> - | `--window` |
| 15 | GLSL: the spill's gobo mirrored, ' ' -> - | `--window` |
| 16 | GLSL: the GPU's missing hash salted differently from the CPU's, 4 -> 5 | `--missing` |
| 17 | C++: the CPU's missing hash salted differently from the GPU's, 4 -> 5 | `--missing` |
| 18 | C++: Free's rpm over 50 s, 6 -> 5 | `--rate` |
| 19 | C++: Speed's range +-6 rpm, not +-5, 5 -> 6 | `--rate` |
| 20 | C++: the beat's place in its frame from the sum of phases, - -> + | `--sync` |
| 21 | C++: the glide's raised cosine starting at 0.1, 5 -> 6 | `--sync` |
| 22 | C++: the glide's length from 50 s a minute, 6 -> 5 | `--sync` |
| 23 | C++: the own clock's beats at 50 s a minute, 6 -> 5 | `--sync` |
| 24 | GLSL: the gobo ignores the clip's alpha, 0 -> 1 | `--alpha` |
| 25 | GLSL: the Over's alpha mixed toward clear, 1 -> 0 | `--alpha` |
| 26 | GLSL: Surface's lit colour left straight, not premultiplied again, * -> / | `--alpha` |
| 27 | GLSL: the Over's colour not held to its alpha (white under alpha 0 shows), a -> 1 | `--alpha` |
| 28 | C++: the facets 20% apart, not 10%, 1 -> 2 | `--layout` |
| 29 | C++: a clock jump moves the glides the wrong way, + -> - | `--timejump` |
| 30 | C++: the glides moved by the sum of the two clocks at the switch, - -> + | `--clockswitch` |
| 31 | C++: the governor's factor from cost x budget, / -> * | `--governor` |
| 32 | C++: the host's sampler object left on the gobo's unit while drawing, ! -> = | `--state` |

## The sweep's honest list

`python3 tools/sweep.py` sweeps all 19 of the source's controls that have pixels and 20 of
the Over's (the About block has none; the source has no Clip As or Mix, the Over no View)
at both ends of their range and finds every one live. `--bare` drops the per-control
contexts and finds the same four dead in both plugins, for the reason each context exists:

- **Seed**: it only picks which facets are missing; at Missing 0 there are none.
- **Step On**, **Step Angle**, **Glide**: they act only in Sync; the default Motor is Free.

## Render cost

`mbtest --bench`, GPU time by GL_TIME_ELAPSED around the whole frame, median (and worst)
of 120 after 240 of warm-up, from verify's run on 2026-12-05 (v0.1.1) with other builds on
the machine. No 4K: the machine is shared. The governor stays at 1 on this GPU throughout.

| | 720p | 1080p |
| --- | --- | --- |
| source, defaults (Room view) | 0.61 ms (worst 0.72) | 1.28 ms (1.52) |
| source, Wall view | 0.58 (0.70) | 1.25 (1.42) |
| source, 1 m ball of 5 mm facets (103,702), 6° beam at 0.9 m: the cap's worst case | 3.32 (4.01) | 7.20 (8.07) |
| Over, defaults (Surface) | 0.60 (0.72) | 1.28 (1.59) |
| Over, Gobo | 0.67 (0.82) | 1.43 (1.75) |
| Over, the cap's worst case | 3.50 (4.35) | 7.74 (8.73) |

At the defaults 1080p is about 7.7% of a 60 fps frame. The cap's worst case, every pixel
visiting 169 facets, is 43–47% at 1080p: the cap is what keeps it there (uncapped it would
visit 2,401). An earlier verify run the same hour gave the source's defaults 0.69 ms at
720p (worst 2.79, one frame) and the cap's worst case up to 6% less: the machine is shared.
One GPU only; a small GPU or the software renderer is another matter.

## The browser demo (2026-11-18)

https://mirrorball-demo.stoatworks-labs.com/, from `demo/`, deployed by `wrangler.toml` (a
Worker route: the zone is at Cloudflare's 100 custom domains, so `mirrorball-demo` is a
proxied AAAA `100::` record made through the API) and `.github/workflows/deploy.yml` on every
push to main. Both plugins on one page: the Plugin dropdown is a new instance of either
constructor, `?plugin=over` opens the effect.

- **It runs the plugin, it doesn't port it.** `demo/mirrorball-core.wasm` is `Mirrorball.cpp`
  and everything it calls (Motor, Ball, Controls, PassBuffer, Shaders, Diag) plus the FFGL
  SDK's plugin classes, FFGLShader, FFGLFBO and the screen quad, compiled unmodified by
  emscripten (`demo/tools/build-wasm.sh`, pinhole's pattern). The motor, the ring layout, the
  room and the lamp's place are that C++ in double; a port would have had only a reader to
  check it. Left out: the two registration files (`SourcePlugin.cpp`, `EffectPlugin.cpp`) and, from
  v0.1.1, `ArenaPresets.cpp` (`check_shaders.py` skips it too; the install call in
  `Mirrorball.cpp` is under `#if !defined( __EMSCRIPTEN__ )`, as are the timer queries).
  The script fails if a `source/*.cpp` it doesn't list appears.
- **What is the page's**: `demo/wasm/glue.cpp` plays the host (constructs either plugin,
  reads its declarations back through the SDK so the panel is built from them, forwards
  SetFloatParameter, SetTime, SetBeatInfo and ProcessOpenGL as mbtest's rig does, and hands
  the page the plugin's own read-outs: phase, unwrapped turns, Sync steps, the plugin's clock,
  facets and rings, the throw in use); `demo/wasm/gl_shim.cpp` takes four GL calls
  (glShaderSource, refusing any text that isn't byte for byte the page's assembly of
  `demo/shaders.js`, then the kit's `port()`; glEnable/glDisable/glIsEnabled, for
  GL_PROGRAM_POINT_SIZE, which WebGL2 lacks and the plugin saves and restores); the host row
  (the tempo Sync steps on, 60–174 BPM, the page's, said so on the page); the read-outs'
  units, the tooltips, the Seed number field, the line under the picture, Diag's log shown
  from emscripten's memory file system (`MIRRORBALL_LOG_DIR=/mirrorball/logs`), and the ten
  presets (written in metres, degrees and rpm, converted by the plugin's own inverse
  functions through `mb_param_from`). The About block is off the panel.
- **The clock, and two things the page had to do about the plugin's.** The page sends
  seconds from frame deltas (capped at 0.1 s a frame). (1) Until four frames agree on seconds
  or milliseconds, the plugin turns the ball on the wall clock, so a host whose time stands
  still (a paused page) still sees it turn. The page primes every new instance with five
  frames about a millisecond apart before the first one shown; 40 control moves on a paused
  page then left the phase unchanged. (2) Sync moves are keyed to absolute host time, so a
  clock sent backwards leaves a move in flight hanging until time comes round again. Restart
  is therefore a new instance at the panel's settings, never the clock rewound. Both are the
  plugin's own rules, not bugs found in it; neither matters to a host whose time always
  advances, and whether Arena's ever steps back is not known.
- **A photosensitivity gate.** The guide measured flashing (over three a second in the worst
  third of the picture) only with a small ball, the lamp in close and a fast turn. The page
  opens on the defaults; no preset is in that region (checked at load for both plugins at
  every tempo the host row offers, and the page throws if one is); a link with the ball 0.3 m
  or smaller, Throw 1.5 m or nearer and either over 3 rpm in Free or, in Sync, any Glide or
  more than six steps a second opens paused with a caution line. The warning
  (`#photosensitivity`) is at the top, from the guide's figures. No plugin default was
  changed. Embed mode (`?embed=1`) shows neither the warning nor applies the rule.
- **Checked by `tools/verify.sh`** (`demo/tools/check_shaders.py`): every GLSL piece
  character for character, the order AssembleVertex()/Assemble() join them and InitGL's
  stage table; every uniform each pass declares set by the setter its GLSL type takes and
  nothing undeclared set (gobo 5, final 48 as of v0.1.1: WebGL2 drops a wrong setter without an error),
  types read from the plugin's `uniform()` overloads and the declarations of what it passes;
  and the hashes of every input the .wasm was built from (`demo/wasm/inputs.sha256`, 38
  files as of v0.1.1). A float made int, an int made float, a missing sampler, a glUniform1ui made 1i and a
  double passed each failed it. Any change under `source/` needs `demo/tools/build-wasm.sh`
  rerun and its outputs committed.
- **Compared with mbtest, once (2026-11-18), by `demo/tools/crosscheck.py`** (in the repo;
  nothing runs it by itself: it needs Chrome, cdpshot and a built mbtest). Headless Chrome on
  the real GPU (ANGLE on Metal), Speed 0 rpm from the first frame (the phase is 0 on both
  sides whatever either clock does), the page paused; for the Over, Mix 0 makes the final
  pass hand the clip back untouched, so the canvas read then is the exact input frame; that
  frame goes to `mbtest --pipe` at the same raster with the same host values (as the page's
  `hostValue()` sends them). Apple M4 Max, page through ANGLE/Metal against mbtest through
  Apple's OpenGL, 640×360 (691,200 colour values a case):

  | case | clip | colour values off | max |
  | --- | --- | --- | --- |
  | source, defaults | | 9 | 1 code |
  | source, View Wall | | 3 | 1 code |
  | source, star: 20 cm ball, lamp 0.5 m, amber | | 1 | 1 code |
  | source, worn: 60% missing, Seed 7 | | 3 | 1 code |
  | source, Dots, lamp 1 m behind the ball | | 0 | 0 |
  | source, big amber hall | | 5 | 1 code |
  | Over, defaults | scene | 0 | 0 |
  | Over, Clip As Gobo, lamp 1 m behind | bars | 0 | 0 |
  | Over, Mix 50%, Bars gobo, Blue | grid | 16 | 1 code |

  Alpha identical in every case. The negative control (mbtest with Diameter one slider step,
  0.001, off) puts 122,454 values off on the defaults case, up to 222 codes, so the
  comparison sees a step the panel can make. Motor and Sync are not in it (the picture, not
  the clock).
- **Also checked on the page** (CDP, the real GPU, a stepped clock and the real one): the
  defaults read back as the plugin's (0.50 m, 10.0 mm, 0%, Seed 1, Free, +1.00 rpm, On Beat,
  15°, Glide 0.50, 5.0°, 5.00 m, +10°, +75°, Open, White, 12.0 m, Room, 3.0%, Exposure 0.00;
  the Over's +0.83 stops, Surface, 100%) and 6,452 facets in 70 rings, as the guide says;
  Throw, View, Seed, Clip As and Mix each change the picture; Defaults gives the first frame
  back exactly; Sync steps 4 times in 2 s at 120 BPM and twice at 60; Play turns 30° a second
  at 5 rpm; all ten presets render in both plugins with no GL error; the rows each plugin
  lacks are hidden; the gate opens region links paused and the defaults playing; embed mode;
  no horizontal scroll at 375 px; no console errors. It also runs on SwiftShader (Playwright's
  headless shell), which is what the deploy's smoke check uses.
- **Every gap, as the page discloses it** (banner, the "does not reproduce" list): it runs
  the plugin, not a port, and the panel's units, tooltips and presets are the page's; no
  audio, and none missing (Mirrorball has no audio input); the tempo and bar phase are the
  page's; the clock is the page's, primed and with Restart a new instance; a frame is a
  display refresh; GL is emscripten's WebGL2 with four shimmed entry points and the kit's GLSL
  port, GL_PROGRAM_POINT_SIZE reading as off; the RGBA16F gobo and RGBA32F ring table need
  EXT_color_buffer_float (refused without it); WebAssembly has no fused multiply-add and
  musl's libm; the Over's clip is the kit's and premultiplied, so the kit's alpha clip is
  left out; Seed is a number field and the About block is off the panel; the warning, caution
  line and open-paused rule are the page's; the crosscheck ran once, on one GPU; nothing is
  measured, and the plugin has never been in Resolume.
- **Traps hit**: a paused kit draws only on request and the canvas has no
  `preserveDrawingBuffer`, so read it in the same task as the redraw, or force the attribute
  from outside with `Page.addScriptToEvaluateOnNewDocument` and a `getContext` override;
  `check_shaders.py` has to infer each `uniform()` argument's type from the plugin's own
  declarations (a two-float call is typed by its arity, since a double argument converts);
  preset 10 as first written (Clip As Gobo, the lamp 1 m in front at 8°) rendered flat grey,
  because the lit patch reflects away from the back wall, so presets 6 and 10 put the lamp
  behind the ball (Bearing 150°, Beam 12°); only the files that include the SDK get
  `-D__linux__=1` (its FFGLPlatform.h stops on a platform it doesn't know; told Linux, it
  includes `<GL/glew.h>`, which emscripten provides).

## Arena presets (v0.1.1)

Nine presets in Resolume's own menu, Arena-native: neither plugin has a Preset control.
SW Mirrorball (`Sources/SW Mirrorball/`): Ballroom Waltz, Amber Lounge, Star Gobo Close-up,
Beat Steps, Worn Club Ball; they set every control (`keep` is empty). SW Mirror Over
(`Video Effects/SW Mirror Over/`): Slow Spots, Clip as the Gobo, Amber Sweep, Beat Glints;
they keep `Mix` and `Opacity` (Arena's own, which it drives by name from the layer's fader).
Every preset writes Step On, Step Angle and Glide, which act only in Sync, and Seed, which
acts only with Missing above 0.

- **Workflow.** Edit `presets/arena.json` (host values 0..1, options by name, Seed as its
  integer). Then, from `~/Projects/infrastructure/stoatworks-backend/resolume-presets`,
  `python3 arena_presets.py build <repo>` writes `presets/arena/**.xml`.
  `cmake/ArenaPresets.cmake` compiles them in; verify.sh's "Arena presets" step runs
  `build . --check` and fails if they're stale. `arena_presets.py harvest` re-reads the
  control list from a running Arena into `presets/arena-schema.json` (harvested from Arena
  7.29.0).
- **Install.** `source/ArenaPresets.cpp`, called from each plugin's constructor, writes them
  once per process into `Documents/Resolume Arena/Presets/...` (Avenue's own folders in
  Avenue) before Resolume reads the folder, and does nothing outside Arena and Avenue. A
  ledger keyed by the plugin id means it only replaces a file it wrote and nobody edited;
  a deleted one stays deleted. `STOATWORKS_ARENA_PRESETS=off` stops it.
- **Checked:** Arena 7.29 on the Mac, by REST (2026-12-05): both plugins load, every preset
  listed and recalled exactly, each drawn as a still on a test picture (a contact sheet);
  never watched moving. Flashing, by the guide's measure on `mbtest --film` output: every
  preset 0.0 flashes/s in the worst third-of-the-picture patch and over the whole picture
  (the Beat presets at 120 and 180 BPM); the guide's flashing corner (20 cm ball, 12° beam,
  lamp 1.1 m, a dark 6 m room, 5 rpm, +4 stops) 5.0 flashes/s per patch, over the line, as
  the guide says. v0.1.1 on Windows: Arena 7.27.1 on win-lab (Mesa llvmpipe) loaded both plugins with every control as declared and listed and recalled all 9 presets exactly; the gate passed 15 checks and failed none.

## Open questions

- **Clip As: Surface or Gobo?** Gobo is the idea in the brief ("the clip as the spot's
  gobo"), but at the defaults (lamp 5 m away, far field) each spot carries only a disc of
  the clip 0.27 of the gobo's radius across, and the picture is lost in tinted dots. With
  the lamp inside L\* (Throw under 1.31 m at 5°) every spot carries the whole clip. Should
  the Over's default Throw be near field, with Gobo the default?
- **Room Light 0.03 in the Over** leaves the clip nearly black between the spots. A VJ may
  want the clip more present (Room Light 0.1–0.2) and the spots as highlights.
- **Two Exposure defaults.** The source's is 0 (E_ref chosen), the Over's +2/3 (measured
  on the clips). Is a per-plugin default acceptable, or should one E_ref serve both?
- **The photometry is two fixtures.** Chauvet's LED flux, a PAR36's lens. A tungsten
  PAR36 pin spot's real figures would move the default exposure, not the look.
- **The 10% grout** sets the light lost between facets (17%); the sheets say "gapless".
- **The cap** drops 0.77% of the light at the worst setting found; a costlier K_max would
  remove it.
- **Barely in Resolume.** One layer over a still (v0.1.0, Mac and win-lab) and v0.1.1's REST
  load on the Mac. Nothing is known about Arena's beat reaching it, or how it reads at a
  show. The governor has never run inside Resolume on a slow machine.
- **Windows**: v0.1.0 built in CI and ran in Arena on win-lab's software renderer; v0.1.1 on
  Windows: Arena 7.27.1 on win-lab (Mesa llvmpipe) loaded both plugins with every control as declared and listed and recalled all 9 presets exactly; the gate passed 15 checks and failed none.
- **Two of the Over's presets (Slow Spots, Amber Sweep) set Exposure +5/6**, v0.1.0's
  default, a sixth of a stop over v0.1.1's measured one. A look, not a measurement.
