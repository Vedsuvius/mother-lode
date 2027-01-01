# Mother Lode

An enhanced PC port of **Mega Man Legends 2** (PlayStation, NTSC-U, `SLUS_011.40`)
that runs the game from your own disc.

**This repository holds none of the original game's files.** To play, you supply an image of your own disc.

This is an unofficial fan project. It is not affiliated with or endorsed by
Capcom. Mega Man Legends is a trademark of Capcom Co., Ltd.

Mother Lode is a spare time hobby project. Updates and releases may be sporadic.

<p>
  <a href="docs/screenshots/town.webp"><img src="docs/screenshots/town.webp" width="49%" alt="Mega Man in a snowy town square, in widescreen with the town drawn out to the fog"></a>
  <a href="docs/screenshots/combat.webp"><img src="docs/screenshots/combat.webp" width="49%" alt="Mega Man firing the Buster at an enemy in a ruin"></a>
</p>

## Playing

You need:

- Windows 10 or 11, or 64-bit Linux from 2022 or later (such as Ubuntu 22.04
  or a Steam Deck).
- A processor from about 2009 or later (one with SSE4.2), and a graphics card
  with OpenGL 4.0.
- An image of the North American disc (SLUS-01140): a CUE sheet with its
  BIN, a CHD, or a raw BIN, ISO or IMG. Other regions are not yet supported.

Then:

1. Download the latest release for your system from the [Releases page](https://github.com/Vedsuvius/mother-lode/releases): the
   `.zip` for Windows, the `.AppImage` for Linux.
2. On Windows, unzip it and double-click `motherlode.exe`. Windows may warn
   that it doesn't know the program, since it isn't signed: choose "More
   info", then "Run anyway". On Linux, mark the AppImage as executable (in
   its file properties, or with `chmod +x`) and run it.
3. Choose Play. On first run, you'll be prompted to select your disc image.

When a newer version is out, the first screen offers to download it and
update in place. Your settings and saves are kept.

On a Steam Deck, do step 3 in Desktop Mode. Then choose "Add to Steam" from
the AppImage's right-click menu to play it from Gaming Mode.

On a keyboard and mouse, the default controls are:

| Control                    | Keyboard and mouse |
|----------------------------|--------------------|
| Move                       | W, A, S, D         |
| Turn, and look up and down | mouse              |
| Jump                       | Space              |
| Buster                     | left mouse button  |
| Special weapon             | right mouse button |
| Lock-on                    | Tab                |
| Interact, confirm          | E                  |
| Cancel                     | Q                  |
| Menu                       | Escape             |
| Pause                      | Enter              |
| **Settings**               | **F1**             |

F1 opens the port's settings at any time. Its Controls tab lists every
control and rebinds it, for the keyboard, the mouse and the controller.

## What the port adds

- **High frame rates**: the game runs its world 30 times a second; the port
  draws frames in between, up to your display's refresh rate.
- **Widescreen**, including ultrawide resolutions.
- **Higher resolution and anti-aliasing**: up to 8x internal rendering resolution, with multisampling or supersampling.
- **Steadier, cleaner drawing**: polygons no longer wobble or snap to whole
  pixels, colours keep 8 bits a channel without dithering, and textures can
  be filtered.
- **Full-detail models and a longer draw distance**: full character detail at max distance, and the world drawn as far as you choose, up to the whole of most areas.
- **Mouse look**, and controls that rebind freely, with keys of their own
  for dodging left and right.
- **Fast loading**, and a setting to skip the opening.
- **Saves as files**, rather than the memory card system.
- **Optional extras**: a crosshair dot where your shots go, crystals and
  refills that stay longer before they vanish, and shadows under them.
- **Experimental settings**, off by default, on the Graphics tab: shadows
  properly hidden by terrain and a silhouette mode that displays a silhouette of Mega Man rather than cutting away terrain when there's something between the character and the camera.
- **Quit to title**: Quit asks whether to go back to the title screen or
  close the game.

Settings, saves and captures are kept in `%APPDATA%\motherlode` on
Windows and `~/.local/share/motherlode` on Linux.

## Known issues

The game has been played start to finish on this port, though not yet with 100% completion. Small visual glitches remain, mostly where the increased resolution or framerates take effect, in addition to some possible control related issues.

- Some effects may still jitter at high FPS
- Some cases where the screen squishes while opening the menu for a couple frames
- Flickering legs on shield enemies
- Shadows create a hole in terrain in some situations (the experimental Hidden shadows setting avoids it)
- Some models may distort at high FPS
- Cutscenes may have visual issues at high FPS, widescreen, etc. Game issues are being tackled before cutscenes.
- Stuttering and heavy frame rate drops in Saul Kada Desert

## Reporting a problem

Press F12 where it happens; the port saves a capture. Attach that folder's `picture.png`, and say what
you were doing. If the port stops with a message, include the message.

## How it works

The port runs the game's code from your disc, compiling it to x86-64 machine code as it runs where it can and interpreting the rest, with some routines replaced by native code for the port's enhancements. The PS1's hardware and Sony's libraries are replaced with native code: an OpenGL renderer, and SDL for the window, sound and input. [docs/building.md](docs/building.md) says how to build it.

## Licence

The project's own work, the port, the tools and the documentation, is under the [MIT licence](LICENSE). That licence grants nothing in the game itself, which remains Capcom's. The libraries and the font the port is built with keep their own licences, which each release carries.
