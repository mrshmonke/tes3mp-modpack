# Join Big Dawg's Morrowind server (Linux)

For a friend joining Big Dawg's server from Linux (Ubuntu, Kubuntu, Mint, Pop and similar). About 5 minutes plus downloads.

> Already installed? You don't need to do anything. Keep playing from **Morrowind Multiplayer (Test Client)** in your
> apps menu. It updates the game and the mods by itself every time you start it.

## Before you start

- You need your own copy of Morrowind Game of the Year (with Tribunal and Bloodmoon), installed from Steam, GOG or disc.
  On Steam, install it and start it once.
- Ask Big Dawg for the server password.

## Install

Open a terminal (Ctrl+Alt+T), paste this one line and press Enter:

    python3 -c "import urllib.request as u; u.urlretrieve('https://raw.githubusercontent.com/mrshmonke/tes3mp-modpack/main/installer/Morrowind-Multiplayer-Setup-Linux.py','mm-setup.py')" && python3 mm-setup.py

It finds your Morrowind, asks which screen you play on, asks for the server password, and installs everything to
`~/Games/TES3MP`. It doesn't need sudo and doesn't change your system. Say yes to "Play now" at the end. The first
start downloads the server's mods (about 330 MB).

## Play

Open your apps menu. There are two entries:

- **Morrowind Multiplayer (Test Client)**: use this one. It is Big Dawg's custom build of the game, with the mechs, vehicles
  and the other things the plain game can't do.
- **Morrowind Multiplayer**: the plain game. A spare, in case the other one gives you trouble.

Both use the same character. The first time you join, make up a character name and a password and remember the
password. You have 60 seconds. Press Y to chat.

## If the game runs slowly

Open **Morrowind Multiplayer (Graphics)** from your apps menu, pick **Fast** and start the game again. Fast switches
off the fancy lighting, shadows and far view, which is what slows most PCs down. Your choice is kept from then on,
and you can go back to Medium (what setup chose) the same way.

The entry shows up after you have started the game once. The same thing from a terminal:

    python3 ~/Games/TES3MP/morrowind-multiplayer.py graphics fast

## If something goes wrong

- **It can't find Morrowind**: it lets you pick the folder. Pick the one that contains "Data Files".
- **The game doesn't start**: paste `python3 ~/Games/TES3MP/morrowind-multiplayer.py fixlibs` in a terminal, then try again.
- **Wrong password or anything else**: run the install line again, or send Big Dawg the file `~/Games/TES3MP/launcher-log.txt`.
