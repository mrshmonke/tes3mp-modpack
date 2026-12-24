# The two icons: custom client and plain game

Big Dawg's server uses its own build of the game (the "custom client"). It adds things the plain game can't do: the
drivable mechs and vehicles with their own camera and controls, gunner seats, cutscenes and extra HUD bars.

It installs **next to** the plain game. Nothing is replaced, and both use the same character, settings and mods.

| | Custom client | Plain game |
|---|---|---|
| Icon | **Morrowind Multiplayer (Test Client)** | **Morrowind Multiplayer** |
| Use it | Always | Only if the other one gives trouble |
| What it is | Big Dawg's build of TES3MP 0.8.1 | Standard TES3MP 0.8.1 |
| Where it lives | `Games\TES3MP\custom\<build number>` | `Games\TES3MP` |
| Updates | By itself, every time you start it | Mods update by themselves |

New installs get both icons from setup: [WINDOWS-GUIDE.md](WINDOWS-GUIDE.md), [LINUX-GUIDE.md](LINUX-GUIDE.md).

## I installed a while ago and only have one icon

- **Windows**: start the game once from **Morrowind Multiplayer** and close it. The **(Test Client)** icon appears on
  your desktop. Play from that.
- **Linux**: start **Morrowind Multiplayer** once from your apps menu and close it. **Morrowind Multiplayer (Test Client)**
  appears in the apps menu.

## If something goes wrong

- **The (Test Client) icon starts the plain game**: the download failed or Big Dawg has switched the custom client off.
  Try again later.
- **"The test client download was damaged"**: just start it again.
- **It closes within 30 seconds of starting**: the launcher starts the plain game for you. Tell Big Dawg.
- **Windows Firewall asks about tes3mp.exe**: click **Allow**. It asks once for each icon.
- **"Windows protected your PC"**: click **More info**, then **Run anyway**. The custom client isn't signed.
- **Anything else**: send Big Dawg `launcher-log.txt` from `Games\TES3MP` (Windows) or `~/Games/TES3MP` (Linux).
- **To remove the custom client only**: delete the `custom` folder inside `Games\TES3MP` and the (Test Client) icon.

---

## For the host: choosing the build friends get

Friends' launchers read the `"client"` entry of `manifest.json` on `main` and download that build.

    python3 tools/set-client-build.py            # newest build that has both Windows and Linux files
    python3 tools/set-client-build.py 56         # or a specific build number
    python3 tools/set-client-build.py --show     # what is set now
    git commit -am "Friends' custom client: build N" && git push

To switch it off: `python3 tools/set-client-build.py --off`, commit and push. The (Test Client) icon then starts the
plain game.

Builds are the `client-<N>-windows` and `client-<N>-linux` prereleases on the
[Releases page](https://github.com/mrshmonke/tes3mp-modpack/releases).
