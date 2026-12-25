# The custom client and the plain game

Big Dawg's server uses its own build of the game (the "custom client"). It adds things the plain game can't do: the
drivable mechs and vehicles with their own camera and controls, gunner seats, cutscenes and extra HUD bars.

There is **one icon, Morrowind Multiplayer**, and it starts the custom client. The custom client installs **next to**
the plain game in `Games\TES3MP\custom\<build number>`. Nothing is replaced, both use the same character, settings and
mods, and both update by themselves. If the custom client can't be downloaded or closes within 30 seconds of starting,
the launcher starts the plain game for you.

Older versions made extra icons ("Test Client", "Graphics"). They remove themselves the next time you start the game.
Graphics is now a choice in the launcher's first question.

## If something goes wrong

- **The plain game started (no mechs or vehicles work)**: the download failed or Big Dawg has switched the custom client
  off. Try again later.
- **"The test client download was damaged"**: just start it again.
- **Windows Firewall asks about tes3mp.exe**: click **Allow**. It can ask twice.
- **"Windows protected your PC"**: click **More info**, then **Run anyway**. The custom client isn't signed.
- **Anything else**: send Big Dawg `launcher-log.txt` from `Games\TES3MP` (Windows) or `~/Games/TES3MP` (Linux).
- **To start the plain game on purpose**: add `-Plain` (Windows) or `--plain` (Linux) to the icon's command.

---

## For the host: choosing the build friends get

Friends' launchers read the `"client"` entry of `manifest.json` on `main` and download that build.

    python3 tools/set-client-build.py            # newest build that has both Windows and Linux files
    python3 tools/set-client-build.py 56         # or a specific build number
    python3 tools/set-client-build.py --show     # what is set now
    git commit -am "Friends' custom client: build N" && git push

To switch it off: `python3 tools/set-client-build.py --off`, commit and push. The icon then starts the plain game.

Builds are the `client-<N>-windows` and `client-<N>-linux` prereleases on the
[Releases page](https://github.com/mrshmonke/tes3mp-modpack/releases).
