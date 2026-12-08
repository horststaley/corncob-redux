# Building shadows

Building shadows let the control tower, the radar's magenta base and dish, the
generator orbs, the platform and steps, the enemy sites, fuel dumps, fences,
survey markers' posts, the tower's doorway and runways raised off the ground
cast shadows from the sun onto the ground and the runways on it, as
[aircraft shadows](../aircraft-shadows) do for aircraft. They look the same: in
sixteen colours they are dark grey, or black on dark ground, and on black a
sparse dark-grey stipple, so they show only faintly on black runways; in full
colour they darken the ground's own colour translucently, with sun lighting
shadowed ground keeps only the ambient light, with haze they fade into it far
off, and with smooth edges their outlines blend into the ground over about a
pixel. A tall building's shadow is long: the White Sands tower, 320 metres
tall, lays one as long again under its 45 degree sun, and much longer under
Morning's and Dusk's low suns. They fade out between 8 and 12 kilometres away.
There are none at night or with the sun on the horizon.

They fall only on the ground and the runways lying on it. Flat things, such as
runways, markings and the parts of a building at its foot, cast none. They do
not fall across other buildings, raised platforms or rooftops, aircraft, or
people: each renderer casts shadows by flattening shapes onto the surface they
land on, which suits the flat ground, while darkening an aircraft standing in a
tower's shadow would need the shapes in between tested pixel by pixel, which
neither renderer does. Aircraft, vehicles and people keep their own shadows,
with the aircraft shadows setting; where both fall on the same ground it
darkens once.

Both renderers draw them, the GPU renderer on its replacement models too, so a
replacement such as the radar's curved dish casts its own shape. (The
replacement tower keeps the original block's outline: its plant room lies
within the roof's shadow, and its mast, drawn as lines, casts none.) They change only what is drawn. Toggle them in Options and controls,
where they are saved, or with `--building-shadows on`. With the CPU renderer
they start off; while the GPU renderer draws, they start on, as every modern
look does, unless you turn them off.

They have been seen only with Mesa's software OpenGL (llvmpipe) in CI: not on
a real graphics card, whose rounding may move a few edge pixels, and whose
frame times would differ.
