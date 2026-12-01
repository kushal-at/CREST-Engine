MORTAL2D - Matrix Engine fighting game
====================================

A playable local Mortal Kombat fan adaptation with newly authored vector
characters, animation and stage art created/exported through AssetEngine.
This is not a frame-perfect reproduction of an original Mortal Kombat release.
It has its own art, sound, timing and simplified mechanics. No original game
files, ripped sprites, recordings or ROMs are included.

Launch MORTAL2D.exe or Play MORTAL2D.lnk. No browser or development tools needed.

MODES
Arcade: fight through the other five characters. Win two rounds per opponent.
Local Versus: two players sharing a keyboard; each chooses a fighter.
Training: unlimited time, regenerating health; F2 toggles CPU, R resets.

MENU
WASD / arrow keys: navigate. Enter: confirm. Escape: back.
Left/Right on title screen: CPU difficulty. Tab on selection: arena palette.

PLAYER ONE
A / D         Move
W             Jump
S             Crouch
J             Punch
K             Kick (low; crouch-block to defend)
L             Hold to block
S + J         Uppercut
I             Character special
U             Super attack (requires full energy meter)

PLAYER TWO (number keys above the letters, not numpad)
Left / Right  Move
Up / Down     Jump / crouch
1 / 2         Punch / kick
P             Hold to block
Down + 1      Uppercut
3 / 4         Special / super

Escape        Pause / resume
Enter         Continue after a match
M             Mute / unmute
F11           Borderless fullscreen / windowed

COMBAT
Confirm a punch, then press kick during recovery to cancel into a combo.
Follow with a crouching punch for an uppercut. Repeated hits scale damage.
Crouching ducks standing punches. Jumping evades projectiles and allows
cross-ups. Attacking while blocking is disabled. Blocks take small chip damage.
Hits and damage received build energy. U consumes a full meter for a super.
After the second round win, press I or U during FINISH HIM for a finisher.

SCORPION     Spear pulls the opponent into close range.
SUB-ZERO     Ice blast freezes the opponent briefly.
REPTILE      Acid applies poison damage over time.
NOOB SAIBOT  Shadow teleport strikes from behind.
ERMAC        Telekinetic blast launches the opponent.
RAIDEN       Fast lightning projectile.

Keyboard hardware may limit simultaneous keys in local versus.
No network multiplayer or gamepad support in this version.

TECHNICAL
Native C++20 game, built in Release with Matrix Engine's Direct3D 12 renderer,
input, platform and WASAPI audio mixer. Simulation runs at 120 Hz.
Six AssetEngine sprite sheets: 8 columns x 12 animation rows, 192px cells.
Editable source is in C:\GameDev\CREST\examples\mortal2d.
Asset generation provenance is in assets\manifest.json.
The AssetEngine project ledger and SVG/PNG source exports remain in the source
project. TGA textures are the runtime format supported by Matrix Engine.

Diagnostics:
MORTAL2D.exe --self-test
MORTAL2D.exe --input-test
MORTAL2D.exe --headless --demo --frames 1200
MORTAL2D.exe --demo --frames 180 --capture screenshot.png

Mortal Kombat and its characters belong to their respective owners.
This is an unofficial local fan project, not an official release.
