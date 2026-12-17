# Playing it for a test

Nobody has played this port from start to finish yet. What scripts could check is checked; this page
says what a person should try, what is already known, and what to send when something is wrong.

## Start

Follow "Quick start" in the [README](../README.md) and start the game with `Play.exe` every time. Play with
the default settings first. Each start keeps a recording of your buttons and of the frame times by itself.

## What to do

1. **New game.** Watch the opening movie and the scenes to the entrance hall, sound on.
2. **Save in the hall.** Pause Menu > Save Game. Quit, start again, and take Data Load on the title screen.
3. **Change a setting in the game.** Pause Menu > PC Settings: the Screen Mode, then the Render Scale. Quit
   and start again: is it still set?
4. **AI Textures** (optional, Windows): turn it on under PC Settings > Graphics, quit, play the first rooms,
   quit and start again with the launcher. Does it ask before the download? Are walls, floors and pictures
   sharper, and is all text as before?
5. **Change a key or a button** under PC Settings > Buttons and Keys, then use it.
6. **Change hands.** Move between mouse, keyboard and controller in a room and in the menus.
7. **Meet an enemy**, get away, and be caught once (Game Over, then load).
8. **Play on for 30 minutes or more.** Later chapters matter most: no script has been there.

## What to look at

- Does it run at the right speed, and evenly? Does anything stutter, flash or tear, above all when the
  camera cuts or pans, or when an enemy is close?
- Is anything missing, black, in the wrong place, or visible through a wall?
- Can you read every text in the time it is there?
- Is the sound clean? Do voices fit the picture in movies and scenes?
- Does each item, prompt and menu do what it says? Do saves come back to the room you
  saved in, with everything you had when you came into it?

## Known already

- On a monitor faster than 60 Hz the half-way pictures come one picture (17 ms) later. **Performance >
  Smooth Motion** off, or **Present Thread** off, takes that away.
- With a Shader on, the game shows 60 pictures a second, whatever the monitor can do.
- The pointer on the Game Over screen moves 30 times a second. Movies keep the disc's 30 pictures a second.
- A save puts you back to the moment you came into the room, with the Play Time of that moment. The game keeps
  it that way itself.
- Widescreen shows more to the left and right in rooms; title pages and movies stay 4:3.
- There is no HDR output.
- The game's folder may only have English letters in its path. The disc can be anywhere.
- A setting marked RESTART TO APPLY changes at the next start.
- **AI Textures** turns Smooth Motion off (30 pictures a second) once enlarged textures are there. The game
  collects textures while you play, and the launcher enlarges them at the next start, so a room you have not
  been to looks as before. An emulator save state can leave them out.

## Tested by script only

These work in our checks, but no person has reported on them: exclusive fullscreen; a real monitor faster
than 60 Hz; graphics cards other than one NVIDIA RTX 4070 SUPER; windows on a screen with another Windows
scale; controllers other than an Xbox one; Linux since the first versions; anything after Chapter 1's first rooms.

## What to send

Open an [issue](https://github.com/ZacheerKour/ClockTower2Recomp-ElectricBoogalo/issues/new/choose), one for
each problem. The form asks for what is needed. These help most:

- **A short recording with sound** (Windows + Shift + R). Most picture faults last one frame, and a
  screenshot misses them.
- **The newest folder in `build/quick/saves/diagnostics`**, zipped, after you have quit the game normally. It
  has your buttons, frame times, settings and a copy of your memory cards. Press both sticks of the
  controller down together when you see the problem: that marks the place.
- **`build/quick/psx_last_run_report.json`** if the game stopped. The launcher names it in its message. Copy
  it before you start the game again, because each run writes a new one.

Never send the disc, files from it, or the built game.
