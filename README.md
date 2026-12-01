# Appalachian Shadow

Search an Appalachian forest clearing at dusk. Use the first-person trail view
to move, then press **P** for the raised ridge or overhead map view. Sweep the
flashlight across the nearby rocks and tree trunks with **I/J/K/L**. Look for a
moving fragment of shadow as Bigfoot crouches, peeks, or changes cover.

Use the illuminated surface and the direction of your beam to work backward
toward Bigfoot. Move sideways and sweep again to narrow down his location.
The gold arrow in the wider views marks your own position. Press **E** when you
are close to Bigfoot's current spot. A successful check unlocks the
**Shadow Tracker** reward. Press **R** to start another search.

## Build and play

On Linux, install the GLFW, OpenGL, and GLU development libraries. The app
requires a graphical session and an OpenGL 2.1 compatibility context with a
stencil buffer.

```sh
make
./bigfoot
```

| Key | Action |
| --- | --- |
| W / A / S / D | Walk and strafe |
| Arrow keys | Turn and tilt the camera |
| I / J / K / L | Aim the flashlight up, left, down, or right |
| F | Toggle the flashlight |
| P | Cycle trail, ridge, and map views |
| E | Check your current location in ridge or map view |
| R | Start another search |
| Escape | Quit |

## Course concepts

- **Space transformations.** Model matrices place and rotate the trees, rocks,
  and hidden Bigfoot. `gluLookAt` changes the camera position and direction.
  The trail and ridge views use `gluPerspective`, and the overhead map uses
  `glOrtho`. The flashlight stays with the player in every view.
- **Lighting.** Fixed-function OpenGL lighting follows the class spotlight
  example. `GL_LIGHT0` is the movable flashlight, and `GL_LIGHT1` supplies
  cool directional light. The ground and nearby walls are subdivided so
  vertex lighting can show the spotlight across their surfaces.
- **Texture.** Three procedural, UV-mapped textures distinguish soil, bark,
  and stone. Soft color variation and mipmap filtering keep the textures
  readable at a distance. Ground UVs tile over world coordinates, and both
  hand-drawn surfaces and GLU primitives supply their own UVs.
- **Shadows.** An articulated 3D Bigfoot moves along one of three cover
  routes. In ridge and map view, the program projects his current pose from
  the flashlight onto the faceted trunks and boulders. The stencil buffer
  clips each projected fragment to its surface. Those fragments are the
  visual clues during the hunt. A location check uses Bigfoot's current world
  coordinates, and his model becomes visible on the reward screen.

Run `./bigfoot --smoke-test` from a graphical session to check tree and rock
shadows, all six cover spots, pose changes, location checks, and restart.
