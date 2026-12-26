# Sun lighting

Sun lighting shades each face of the aircraft, buildings and other models by
how it turns towards the world's sun, so that models show their shape instead
of a flat silhouette. Each face is one shade, for a low-poly look. Level
surfaces such as runways and the ground keep their colour, faces turned to the
sun brighten and faces turned away darken without going black, and markings
painted on a surface are lit as that surface. A low sun warms the lit faces; at
night a weaker moonlight only darkens faces turned away, so night stays night.
Lines, dots, discs and billboards such as the sun, stars and the ground crew's
faces are not lit. It works with haze on or off: with haze off, the sky and
ground keep their flat colours and only the faces change, while the monochrome
display shows shades of grey, as it does with haze. It changes only what is
drawn. Toggle it in Options, under Graphics, where it is saved, or with
`--sun-lighting on`. It starts on while the GPU renderer draws, and off with the CPU renderer until you turn it on.

## Pictures

The pictures in this folder are CI's captures of sun lighting off and on; [the screenshot tool's page](../capture.md) gives the scenes they show and how CI captured them.
