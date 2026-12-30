# A card reader for EZ2PORT

A small touch screen that reads NFC cards. Tap a card and the game has your name, scroll speed and options; the reader also has your lane cover and rank. The game works without one.

This program has nothing of the original game in it: its pictures are drawn by `art/assets.py`. It is made from the reader used while the port was written, without that one's previews of panels and notes. Since they were taken out it has been checked in the simulator and built, but not yet tried on a real board: please [say](https://github.com/Roganis/EZ2PORT/issues) how it goes.

## What you need

| Part | Notes |
|---|---|
| LCDWIKI **ES3C28P** board | ESP32-S3 with 16 MB flash and 8 MB PSRAM, a 2.8" 240x320 screen (ILI9341V) and touch (FT6336G). Another board needs changes in `main/display_config.h`, `main/lcd.cpp` and `main/touch.cpp` |
| **PN532** NFC module (V3) | the kind with two small switches that choose I2C or SPI |
| 6 wires, a USB cable | the cable must carry data, not only power |
| NFC cards | any the PN532 can read: MIFARE, NTAG, most transport cards. Nothing is written to them |

## The case

A sloped box, 67 x 128 x 104 mm, to print yourself. The files are in [case](case), in millimetres and already the right way round for printing. None needs supports.

| File | Print | What it is |
|---|---|---|
| `wedge_body.stl` | 1 | the box, open on its slope |
| `wedge_panel.stl` | 1 | the front, with the screen's window and the place to tap. Its outside lies on the bed |
| `pcb_clip_extra_loose.stl` | 2 | holds the screen board, two of its holes each |

You also need four countersunk M3 x 10 screws for the front. They cut their own thread in the plastic.

1. Do the wiring and put the program on the board first: it is easier to reach.
2. Lay the screen board in the front, its USB socket towards the end that will be the top. Push a clip through the holes at each end. Four M3 screws do the same if a clip does not hold.
3. Press the PN532 into its frame until the four hooks hold it, its antenna towards the front.
4. Pass the USB cable through the slot at the top of the back, and plug it in.
5. Screw the front on.

The base has four holes for 4 mm wood screws, to fix it to a cabinet: use them before you close it. The grille has room behind it for a 30 x 20 x 5 mm speaker, which this program does not use.

To change the case, for another slope, speaker or board, edit the sizes at the top of `case/nfc_reader_wedge.py` and run it: `pip install cadquery`, then `python3 nfc_reader_wedge.py`. It writes the box and the front to a folder named `out`. The clip is not in it.

The board sits upside down in this case, and the program is made for that. In another case, see `LCD_FLIP` below.

## Wiring

Set the PN532's switches to **SPI**, then:

| PN532 | Board |
|---|---|
| SCK | IO14 |
| MOSI | IO21 |
| MISO | IO2 |
| SS | IO3 |
| VCC | 3V3 |
| GND | GND |

IRQ and RSTO stay free.

## Putting the program on it

With Python installed, in this folder. Replace `PORT` with the board's port: `COM3` for example on Windows, `/dev/ttyACM0` on Linux.

```
pip install esptool
esptool --chip esp32s3 -p PORT write_flash 0x0 prebuilt/bootloader.bin 0x8000 prebuilt/partition-table.bin 0x10000 prebuilt/ez2port_reader.bin
```

If the board does not answer, hold its BOOT button while you plug it in. The same command updates a reader later and keeps its players. A new board may hold leftovers of another program: run `esptool --chip esp32s3 -p PORT erase_flash` first, which wipes everything on it.

## Using it

In `ez2port/settings.ini`, set `CardReader = auto`, or the port's name. On Linux your user must be allowed to open serial ports: that is the `dialout` group, or `uucp` on Arch. Then start the game.

1. Tap a card, choose CREATE PROFILE, then give it a name and a 4-digit PIN.
2. Next time, tap it and enter the PIN.
3. OPTIONS has the player's options. COVER, COMBO has the lane cover, the lift, and how much of the combo and the judgement is seen.
4. SEARCH moves the song list to your own tab, and finds songs by level, BPM, group (HOT or the others, as the rank has them), first letter, and what you have cleared. SHOW puts them in that tab.
5. While a song plays, the screen is four bars for those: slide a finger on one to change it, tap it to turn it off or on.

For two players, use two readers: on each, open RECENT and tap PLAYER 1 or PLAYER 2. A profile made on one works on the other: the game passes them on when a card is tapped. The [wiki](https://github.com/Roganis/EZ2PORT/wiki/Player-Cards) has the rest.

A reader keeps 64 players in its own memory, and the game keeps them all in `ez2port/cards`, with a hash of each PIN. **It is a convenience, not a lock**: a 4-digit PIN can be guessed by anybody who has the reader or that folder, and a card's number can be copied.

| On the screen | Meaning |
|---|---|
| CARD READER NOT FOUND | the PN532 does not answer: check its switches, the wires and 3V3 |
| TOUCH NOT WORKING | the touch panel does not answer; it is tried again by itself |
| everything upside down, in a case of your own | set `LCD_FLIP` to `false` in `main/display_config.h` and build it |

## Building it

With [ESP-IDF](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/get-started/) 5.5:

```
idf.py -p PORT flash monitor
```

The first build fetches the touch driver.

- **The screens:** `main/ui.cpp`. `sh art/sim/sim.sh OUT` plays through them all on a PC and leaves pictures of them in `OUT`.
- **Pictures and letters:** `python3 art/assets.py` makes `main/assets.bin` and `main/assets.h`.
- **The link to the game:** `main/link.h`. Lines of JSON, `@NFC` to the game and `@CMD` from it, as in [Plugins](https://github.com/Roganis/EZ2PORT/wiki/Plugins).
- **Speed:** the wire to the screen carries about half a picture in a 60th of a second, so only the 8x8 tiles that changed are drawn and sent (`main/gfx.cpp`).

## Licence

GPL-3.0-or-later, as the rest of the port. The typeface is Saira, renamed: [SIL Open Font License](art/fonts/OFL.txt). `prebuilt` also contains ESP-IDF and Espressif's touch driver (Apache 2.0).
