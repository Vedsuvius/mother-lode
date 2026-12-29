Mother Lode
===========

An enhanced, unofficial PC port of Mega Man Legends 2 that runs the game
from your personal dumped copy. You need an image of the North American
PlayStation disc (SLUS-01140), as a CUE sheet with its BIN, a CHD, or a raw
BIN, ISO or IMG.

Playing
-------

1. Unzip this folder anywhere, and keep its files together.
2. Double-click motherlode.exe. Windows may warn that it doesn't know the
   program, since it isn't signed: choose "More info", then "Run anyway".
3. Choose Play. On first run, you'll be prompted to select your disc image.

Updating
--------

Mother Lode's first screen asks github.com whether a newer version is out,
and offers to download it and put it in this folder in this one's place.
Your settings and saves aren't touched. The Game tab of the settings has
"Check for updates", to turn the asking off.

On a keyboard, F1 opens the settings, where the Controls tab shows every key
and lets you change it.

Keys that can't be changed
--------------------------

F1    Settings: display, graphics, game and controls.
F12   Capture: saves a picture and the settings, for reporting a glitch.

Your files
----------

Settings, saves and captures are kept in %APPDATA%\motherlode (paste that
into Explorer's address bar). Deleting this folder's files leaves them.

Reporting a problem
-------------------

Press F12 where it happens; the port saves a capture. Attach that folder's
picture.png, and say what you were doing. If the port stops with a message,
include the message.

Licences
--------

Mother Lode is under the MIT licence (licenses/motherlode.txt), which
grants nothing in the game itself. The port is built with SDL, libusb,
libchdr (with LZMA, Zstandard and miniz) and the Pixel Operator font.
Their licences are in the licenses folder too. libusb is used under the
LGPL, as libusb-1.0.dll, which you may replace with a build of your own.
Its source is on the release page beside this zip, and at
https://libusb.info.
