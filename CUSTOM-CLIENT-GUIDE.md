# Version 2: the custom client (Test Client)

This is the **new** version of the game for Big Dawg's server. It adds things the normal game can't do, like the
drivable mech with its own camera and controls.

It installs **next to** the game you already have. Nothing you have now is replaced or changed, and you can go back
any time by clicking the old icon.

## Which version is which

| | Version 1: the normal game | Version 2: the custom client |
|---|---|---|
| Desktop icon | **Morrowind Multiplayer** | **Morrowind Multiplayer (Test Client)** |
| What it is | Standard TES3MP 0.8.1 | Big Dawg's own build of TES3MP 0.8.1 |
| Where it lives | `Games\TES3MP` | `Games\TES3MP\custom\<build number>` |
| Guide | [WINDOWS-GUIDE.md](WINDOWS-GUIDE.md) | this page |
| Character, saves, settings, mods | shared | shared |

Both versions join the same server with the same character. You don't make a new one.

## Windows: get Version 2

You need Version 1 installed first. If you don't have the **Morrowind Multiplayer** icon yet, follow
[WINDOWS-GUIDE.md](WINDOWS-GUIDE.md), then come back.

1. **Start the game once from your normal Morrowind Multiplayer icon**, then close it. This updates the launcher.
2. **Look at your desktop.** There is a new icon called **Morrowind Multiplayer (Test Client)**.
3. **Double-click the new icon.** The first time, it downloads the custom client (about 30 MB), then starts the game.
4. Log in with your usual character name and password.

That's it. From now on, use the **(Test Client)** icon when Big Dawg says to, and the normal icon otherwise.
The custom client updates itself each time you start it from that icon.

## Linux: get Version 2

You need Version 1 installed first (see the Linux part of [README.md](README.md)).

Open a terminal and paste:

    python3 ~/Games/TES3MP/morrowind-multiplayer.py play --custom

The first time, it downloads the custom client (about 75 MB), then starts the game. Use the same line each time
you want Version 2. Your apps menu entry **Morrowind Multiplayer** still starts Version 1.

## Going back to Version 1

Click the normal **Morrowind Multiplayer** icon. Nothing else to do.

If the custom client crashes within 30 seconds of starting, the launcher starts the normal game for you.

## If something goes wrong

- **No (Test Client) icon appeared**: start the normal game once more and close it. If it still isn't there,
  Big Dawg hasn't switched Version 2 on yet.
- **The (Test Client) icon starts the normal game**: the log will say "No test client is available right now".
  Same cause: Version 2 isn't switched on yet, or the download failed. Try again.
- **"The test client download was damaged"**: just start it again.
- **Windows Firewall asks about tes3mp.exe**: click **Allow**. It asks once more because this is a second copy.
- **Windows warns about an unknown program**: the custom client is built by Big Dawg and isn't signed. Choose
  **More info**, then **Run anyway**.
- **Anything else**: send Big Dawg the file `launcher-log.txt` from `Games\TES3MP` (Windows) or
  `~/Games/TES3MP` (Linux), and play on the normal icon in the meantime.
- **To remove Version 2**: delete the `custom` folder inside `Games\TES3MP` and the (Test Client) icon.
  Version 1 is untouched.

---

## For the host: switching Version 2 on

Friends only get the (Test Client) icon after `manifest.json` on `main` has a `"client"` entry. Until then
this page describes something they can't see yet.

To switch it on, from a checkout of `main`:

    python3 tools/set-client-build.py            # newest build that has both Windows and Linux files
    python3 tools/set-client-build.py 16         # or a specific build number
    git commit -am "Switch on custom client build N" && git push

To switch it off again: `python3 tools/set-client-build.py --off`, commit and push. Friends keep the icon, but
it starts the normal game.

Status on 2026-12-17: the Linux build is tested on the host's machine. The Windows build has never been run on a
real Windows PC, so have one friend try it before telling everyone.

Builds are the `client-<N>-windows` and `client-<N>-linux` prereleases on the
[Releases page](https://github.com/mrshmonke/tes3mp-modpack/releases). Old builds (7 and below) can't join
the server.
