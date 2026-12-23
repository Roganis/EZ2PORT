# Adding custom songs to EZ2PORT: instructions for an agent

EZ2PORT is a reimplementation of the EZ2AC rhythm game engine. It imports custom
songs from `.bmson` charts. Your job is to produce one source folder per song.
The game converts it to its own format; do not write the converted files yourself.

## Where songs go

The songs folder is `songs` inside the game's settings folder:

| Setup | Songs folder |
|---|---|
| Linux | `~/.config/ez2port/songs/` |
| Windows or arcade cabinet, with `ez2play.exe` in the game folder | `<game folder>\ez2port\songs\` |
| Anywhere else | start the game with `--songs DIR` |

Create the folder if it does not exist. Entries already in it may be symbolic
links to songs stored elsewhere. Do not delete, rename or replace existing entries.

## Source folder

One folder per song. All files sit directly in it.

```
songs/
  My New Song/
    nm.bmson
    hd.bmson
    kick.wav
    piano.ogg
    jacket.png
    video.mp4
```

Rules:

1. Charts must be `.bmson`. `.bms`, `.bme` and `.osu` are not read; convert them first.
2. At most 16 `.bmson` files per folder. Files whose name starts with `__` are ignored.
3. The song's ID is the folder name reduced to `a-z` and `0-9` (lowercased,
   everything else dropped) and cut to 15 characters. `My New Song` becomes
   `mynewsong`.
   - It must not be empty: a name with no unaccented letters or digits fails.
   - It must be unique among the folders in `songs`. A song whose ID is already
     taken is not converted. Check this before you create the folder.
   - Prefer a folder name that is not already equal to its ID (add a space or a
     capital). The converted files then go to a separate folder.
4. Sounds: `.wav`, `.ogg`, `.flac` or `.mp3`.

## The `.bmson` file

UTF-8 JSON, one file per chart. This is a complete, working example:

```json
{
  "version": "1.0.0",
  "info": {
    "title": "My New Song",
    "artist": "Artist Name",
    "genre": "House",
    "mode_hint": "ez2-5k",
    "chart_name": "NM",
    "level": 5,
    "init_bpm": 120,
    "judge_rank": 100,
    "resolution": 240,
    "title_image": "jacket.png"
  },
  "bpm_events": [ { "y": 7680, "bpm": 140 } ],
  "sound_channels": [
    {
      "name": "kick.wav",
      "notes": [
        { "x": 11, "y": 1920, "l": 0, "c": false },
        { "x": 13, "y": 2160, "l": 0, "c": false },
        { "x": 1,  "y": 2400, "l": 0, "c": false }
      ]
    },
    {
      "name": "piano.ogg",
      "notes": [
        { "x": 0,  "y": 1920, "l": 0,   "c": false },
        { "x": 15, "y": 2880, "l": 480, "c": false }
      ]
    }
  ],
  "bga": {
    "bga_header": [ { "id": 1, "name": "video.mp4" } ],
    "bga_events": [ { "id": 1, "y": 0 } ]
  }
}
```

### `info`

| Field | Meaning |
|---|---|
| `title`, `artist`, `genre` | Shown in the game. |
| `mode_hint` | Which mode the chart is for. See the next table. |
| `chart_name` | Names the difficulty. |
| `level` | A whole number, **1 or more**. A chart with level 0 cannot be played. |
| `init_bpm` | Starting BPM. |
| `resolution` | Pulses per quarter note. 240 is usual. |
| `judge_rank` | Timing window in percent. 100 is normal; higher is easier. |
| `title_image`, `eyecatch_image`, `back_image` | Jacket image file (PNG, JPEG or BMP). One is enough. |

`title`, `artist`, `genre` and the images are read from one chart per song, so
give them the same values in every chart of the folder.

### Modes

| `mode_hint` | Mode in the game | Lanes (`x`) it accepts |
|---|---|---|
| `ez2-5k-only` | 5KeyMix | 1, 10, 11-15 |
| `ez2-5k` | StreetMix | 1, 10, 11-15 |
| `ez2-5k-scratch` | ScratchMix | 1, 10, 11-15 |
| `ez2-ruby` | RubyMix | 1, 10, 11-15 |
| `ez2-7k` | 7StreetMix | 1, 10, 11-15, 31, 32 |
| `ez2-10k` | ClubMix | 1, 2, 10, 20, 11-15, 21-25 |
| `ez2-14k` | SpaceMix | 1, 2, 11-15, 21-25, 31-34 (no pedals) |

**Mode words override `mode_hint`.** If the file name or `chart_name` contains
`5key`, `street`, `7street`, `scratch`, `ruby`, `club`, `space`, `5radio`,
`7radio` or `10radio`, that decides the mode. Avoid these words unless you mean
them: a chart file named `street dance.bmson` always becomes StreetMix, or
7StreetMix if it says `7street`. The folder name and `title` do not count.

The older hints `beat-5k`, `beat-7k`, `beat-10k` and `beat-14k` are accepted,
but they use a different lane numbering. Use the `ez2-` hints for new charts.

### Lanes

| `x` | Lane |
|---|---|
| 0 | Background sound: plays by itself, not a note |
| 1 | Player 1 turntable |
| 2 | Player 2 turntable |
| 10 | Player 1 pedal |
| 20 | Player 2 pedal |
| 11-15 | Player 1 keys 1-5 |
| 21-25 | Player 2 keys 1-5 |
| 31-34 | Effector buttons 1-4 (extra keys in 7- and 14-key) |

A note in a lane its mode does not accept is **not an error**. It silently
becomes background sound, so check lanes yourself.

### Difficulty

Each mode has four difficulties: `NM`, `HD`, `SHD`, `EX`. Put one of them as a
separate word in `chart_name` or the file name. Use each once per mode. A fifth
chart for the same mode is not imported.

### Notes and sounds

Each entry of `sound_channels` is one sound file and the notes that play it.

| Field | Meaning |
|---|---|
| `x` | Lane. |
| `y` | Position in pulses from the start. One 4/4 bar is `4 * resolution`. |
| `l` | Length in pulses for a held note; 0 for a tap. |
| `c` | `true` continues the sound from the channel's previous note instead of restarting it. This is how one long recording is cut across several notes. |

- For a song that is one audio file, give that file its own channel with a
  single `x: 0` note where the music starts, and put the played notes on other
  channels.
- Leave about two bars before the first note.
- `bpm_events` (`y`, `bpm`) change the tempo. `stop_events` (`y`, `duration`)
  keep the timing, but the notes do not freeze on screen.

### Jacket and video

A picture or video that is only placed in the folder is ignored. The chart must
name it:

- **Jacket:** `title_image`, `eyecatch_image` or `back_image`. A square picture
  works best; it is cropped to a disc.
- **Video:** `bga`, as in the example. Accepted files: `.mp4`, `.webm`, `.mkv`,
  `.avi`, `.wmv`, `.mpg`, `.mpeg`, `.mov`. Only the first event is used. Still
  images are not used as backgrounds.

## Converting

New folders are converted when the game builds its song list. To convert one
folder now, without opening the game:

```
ez2play --root GAME_DATA --exe UNPACKED_EXE --songs SONGS_DIR --import SOURCE_FOLDER
```

`GAME_DATA` is the EZ2AC data folder, and `UNPACKED_EXE` is the user's own unpacked
EZ2AC executable. Ask the user for both paths if you do not know them. The
command prints one line per chart and exits with 0 on success. Example:

```
  nm.bmson -> StreetMix NM (mode_hint)
    notes 4 (holds 1), auto 1, keysound slots 2 (0 slices), 2 .ssf, ...
  wrote 1 chart(s), song.ini
import: done
```

Check that:

- every chart is listed with the mode and difficulty you meant;
- `notes` equals the number of notes with `x` other than 0, and `auto` equals
  the number with `x: 0`. A higher `auto` means a lane the mode does not accept;
- there are no lines starting with `!` that you cannot explain.

The result is `songs/<ID>/` with a `song.ini` and the converted files.

## Category (optional)

Songs appear in the CUSTOM category. To use another one, edit `song.ini` in the
**converted** folder and add a `Category` line under `[Song]`:

```ini
[Song]
Key = mynewsong
Category = MY PACK
```

The tab is created on the next start and added to `songs/categories.ini`, where
tabs can be renamed and reordered. There can be 16 custom tabs in total,
including CUSTOM, DJM and BM3.

## Changing a song later

1. Edit the source folder.
2. Remove the old conversion. Look before you delete:
   - if the converted folder is separate from the source, delete the converted folder;
   - if there is only one folder, because its name is already the ID, delete
     **only its `song.ini`**. The folder holds the source.
3. Convert again, then add the `Category` line back.

## If a song does not appear

| Cause | Fix |
|---|---|
| Looking in another mode | Songs show only in modes they have a chart for. |
| `level` is 0 or missing | Set it to 1 or more and convert again. |
| ID already taken | Rename the source folder. |
| No mode recognised | Set `mode_hint` to a value from the table. |
| Game was already running | Restart it. |
| Faithful mode is on | It hides custom songs. |

On a cabinet, the conversion messages are in `ez2port\ez2play.log`, on lines
starting with `import:`.

## Before you finish

- [ ] The ID is not empty and not already in `songs`.
- [ ] Every sound, image and video named in a chart exists in the folder.
- [ ] Every lane is one its mode accepts.
- [ ] Every level is 1 or more.
- [ ] No difficulty is used twice in the same mode.
- [ ] The conversion printed the expected mode, difficulty and note counts.
- [ ] You did not change any other song.
