# Music survey
What the author's own collection looks like, measured once with ffprobe (read only). Only totals are kept here. The rules of the
library were set by it.

| | |
|---|---|
| Files | 1036, all named `.mp3` (1035 MP3, 1 AAC with the wrong suffix) |
| Size, length | 3.8 GB, 53.1 hours; songs take 66 to 407 seconds |
| Folders | 3 below the root, flat |
| Sample rate | 919 files 48 kHz, 117 files 44.1 kHz, all stereo |
| Unreadable | 0 |
| Covers | 1029 embedded (JPEG, mostly 640×640, largest 2048×2048), none as files in the folders |
| ReplayGain | none |
| Broken diacritics | none |
| File names | 956 in the form `Artist - Title` |

## Missing tags
| title | artist | album | album artist | track | disc | year |
|---|---|---|---|---|---|---|
| 1 % | 1 % | 1 % | 5 % | 2 % | 6 % | 1 % |

## Albums and artists
- 724 albums by title, 611 of them with a single song. 64 albums have songs with different artist tags, 4 differ only in letter case.
- 646 different artist tags. 413 hold more names separated by `/`, 5 by a comma, 14 contain `&`.

## What follows from it
- `/` and `;` split artists, so each one gets a page of their own. Names that contain a slash themselves stay whole. A comma and `&` do not split, they are
  often part of a name.
- Guests on a song do not turn an album into a compilation; the album artist, or else the artist most songs share, names it.
- Albums are compared without letter case and diacritics.
- The type of a file is decided by its content, not by its suffix.
- A song without tags takes its artist and title from the file name.
- Two sample rates are common, so joining songs without a gap has to work across a change of the rate.
- On the first import the date added is the date of the file. Otherwise the whole collection would share one moment.
- ReplayGain is used where the tag exists and nothing is guessed where it does not.
