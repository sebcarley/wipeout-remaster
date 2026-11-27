# assets — what you provide

*A placeholder: fuller instructions will replace this.*

The game needs data from games you own. None of it is in this repository.
Put what you have in the folders here, then run one command from the
repository's root:

```sh
python3 tools/setup_assets.py
```

It copies and converts what it finds into the folders the game reads
(`wipeout/`, `wipeout2097/`, `wipeout3/` beside the sources) and prints what
is ready and what is missing. Nothing here is changed, and it is safe to run
again: finished games are skipped.

| Put here | What | Needed? |
|---|---|---|
| `assets/wipeout/` | The 1995 *WipEout* data folder: the NTSC PlayStation version's files, with the `common/` models from the PC version and the music as `music/track01.qoa` onward. It is the same folder the upstream project asks for. | **Yes** |
| `assets/wipeout2097/` | Your *WipEout 2097* (or *Wipeout XL*) PlayStation disc as an image: the `.cue` file and its `.bin` file or files. | Optional: adds its eight circuits, ships, HUD, sounds and music |
| `assets/wipeout3/` | Your *WipEout 3: Special Edition* PlayStation disc as an image: the `.cue` and its `.bin` files. | Optional: adds its eight circuits, ships and announcer |
| `assets/wipeout3-hud/` | A texture dump of a *WipEout 3* race from the DuckStation emulator (the PNG files). | Optional: gives WipEout 3 races their own HUD; without it they use 2097's |

Check that `assets/wipeout/` looks like this before you run the command:

```
assets/wipeout/common/
assets/wipeout/textures/
assets/wipeout/music/track01.qoa
assets/wipeout/track01/ ... track14/
assets/wipeout/intro.mpeg        (optional)
```

The command also downloads the free (CC0) material sets the remastered looks
use, about 600 MB, into `content/`. Add `--no-materials` to skip that; the
game then draws the original textures.

`python3 tools/setup_assets.py --check` only reports what is ready.
