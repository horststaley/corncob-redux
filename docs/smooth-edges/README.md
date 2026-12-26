# Smooth edges

Smooth edges anti-aliases the 3D view: polygon, line and disc edges blend into
what lies behind them over about a pixel, instead of showing stair-steps, and
thin distant geometry stays continuous rather than breaking up as the view
moves. It only adds that blend around each shape: the pixels the sixteen-colour
renderer gives a shape keep their colour, so small distant aircraft stay at
least as visible as before, and ground dots, model points, stars, the gunsight,
the cockpit panel, the map and the menus stay crisp. With sun lighting on, each
face's edge blends its lit colour. It works with haze on or off, as sun
lighting does. It changes only what is drawn. Toggle it in Options, under Graphics, where it is saved, or with `--smooth-edges on`. It starts on while the GPU renderer draws, and off with the CPU renderer until you turn it on.

## Pictures

The pictures in this folder are CI's captures of smooth edges off and on; [the screenshot tool's page](../capture.md) gives the scenes they show and how CI captured them.
