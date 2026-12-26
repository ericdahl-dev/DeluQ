# The Device page of M24: a map of models

M24 is a hosted synth of many sound models (`deluge/hosted/m24`, the manual's "The M24 synth"). It is on the [Device page](push-device-page.md) with one page of [settings](push-device-page-2.md), SHAPE, like the other synths. This text has only what is new for it: choosing one of the models with one knob, without a manual.

The pictures are made by [push_device_page_m24.py](push_device_page_m24.py) with the sister pages' drawing code, and the models, their groups, names and lines are read from the engine's own table (`m24_labels.h`); the values are examples. `push_device_page_m24_test.py` checks the rules. The page's own drawing is compared with the pictures pixel for pixel (`push_device_page_tests.cpp`, references by `push_device_page_m24_reference.py`). Nothing here has been tried on a Push or the board.

## 1. At rest

![FILTER](push-device-page-m24/1-melodic.png)

Column 1 is MODEL. It shows the model's name, 3x up to 6 characters, else (or in two words) 2x, and an ordinary bar: the model's place among all. The other names are the engine's and go with the model. A touch alone only inverts the name, as on every page: a hand that brushes the encoder hides nothing.

## 2. The map

![MODEL turned](push-device-page-m24/model-turned.png)

- **It comes with the first step of a turn of encoder 1.** The model changes at the twelfth, so one sees the map before anything is changed.
- A column for each group, in the map's order; at most 8 groups of 4. The model that plays is filled in the track's color; the one it was at the touch has a white outline. The model's line is beside `MODEL`.
- **The strip says what undo brings back** once another model is chosen: `UNDO: FILTER`, or `UNDO: FILTER + KNOBS` if knobs set by hand were let go of. Until then it is the sound's.
- **It goes** when the finger lifts, when another control is turned, on another page, track or sound, and 1.5 s after the last step if no touch was felt.
- A popup of the Deluge hides it, as it hides the values.
- It shows the models this build plays, 21; the FM column has room for the three sets that are planned.

| | x, y | |
|---|---|---|
| Cleared | 0, 21, 960 x 22 and 0, 48, 960 x 91 | the color bar and the name keys stay |
| `MODEL` | 2, 21, 116 x 21 | filled white, black text at 10, 25 |
| The line | 130, 25 | 2x, white |
| Group | column + 10, 50 | 2x, dim |
| Model | column + 4, 65 + 18 a row, 112 x 18 | text at + 6, + 2, 2x |

## 3. Automation

- **`AUTO STAYS`** is in the strip for 1.5 s after the map has gone, if another model was chosen and any of knobs 2 to 8 is automated: that automation stays with its knob, whatever the knob is now, also where the new model has no use for it.
- **While MODEL's automation plays**, knobs 2 to 4 and 8 are `KNOB 2`, `KNOB 3`, `KNOB 4` and `KNOB 8`, in percent (OFF for 8 at 0), since their names would flicker. Stopped, with a step held, or while a hand records MODEL over its automation, they have the model's own names.

![MODEL automated](push-device-page-m24/model-automated.png)

## 4. For the builder

- The engine says how many places its map has, where it is and where it was at the touch, and whether knobs were let go of (`engine_status::Device`). What stands at a place the page takes from the engine's table (`hosted_maps.h`), so the state isn't larger by 21 names.
- `Core::mapShown()` is when; `PushSession` times `AUTO STAYS`.
- The notices' order: a held step's, then these, then the others of the settings' pages.

## 5. Cases

| Case | Picture |
|---|---|
| A preset; three knobs turned; chords | [1-melodic](push-device-page-m24/1-melodic.png), [1-melodic-turned](push-device-page-m24/1-melodic-turned.png), [1-chords](push-device-page-m24/1-chords.png) |
| A model with an envelope of its own | [1-own-envelope](push-device-page-m24/1-own-envelope.png) |
| A drum in a kit | [1-drum](push-device-page-m24/1-drum.png), [1-drum-turned](push-device-page-m24/1-drum-turned.png) |
| MODEL touched; turned; let go | [model-touched](push-device-page-m24/model-touched.png), [model-turned](push-device-page-m24/model-turned.png), [model-chosen](push-device-page-m24/model-chosen.png) |
| Automation: MODEL's plays; a knob's stays | [model-automated](push-device-page-m24/model-automated.png), [auto-stays](push-device-page-m24/auto-stays.png) |
| The settings | [2-shape](push-device-page-m24/2-shape.png) |
