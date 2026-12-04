# Jinxed Writer

A writerdeck for the M5Stack Tab5: a USB keyboard, a dim screen, every
word kept on the SD card, and nothing else. Standalone ESP-IDF 6.1
firmware on the feckless-libs-for-m5tab5 components. The writer is a
boxed app: one ELF in a feckless box, run by this firmware's own small
launcher, or by any launcher with a box -- Avoidant's (`UMODE.md`).

Not ready for human consumption yet. `writerdeck_spec.md` is the design;
`CLAUDE.md` is how patches are made.

## What works today

- **Writing.** One file a day, `jinxed/YYYY-MM-DD.md` on the card, opened
  at the end. The keys are in the spec, section 5:
  Windows' on a PC keyboard (Ctrl; the Windows key does nothing), the
  Mac's on an Apple one (Command and Option). Shift with any movement
  selects; Cmd+A, and Cmd+C / X / V with a clipboard kept until power-off.
  Cmd+Z undoes and Cmd+Shift+Z (or Ctrl+Y) redoes; Tab and Shift+Tab
  indent; Cmd+F finds, F3 (or Cmd+G) again.
- **Nothing lost.** The document is a log of every edit, written twice
  (`.YYYY-MM-DD.md.h0` and `.h1`) and recovered from whichever twin is
  longer after a power cut; the `.md` is regenerated from it a few
  seconds after typing stops, or on Ctrl+S (Command+S). Edited on a
  computer meanwhile, it is left alone and `YYYY-MM-DD.conflict.md` written
  beside it. The export ends in a footer: who wrote it, if you set a name
  in Settings, when it was exported, and the Jinxed build. Each edit
  says whether you made it or the spelling check did.
- **Spelling, on demand.** F7 (or Command+; on an Apple keyboard) walks the document from the cursor:
  1-9 or Enter take a suggestion, E types the word yourself, A adds it to
  `jinxed/spell/words.txt`, I ignores it until power-off. No marks while
  you type.
- **The dictionary** (`jinxed/spell/english.sym`, 15 MB) is downloaded on
  the Tab5 itself when it is missing: press D in the spelling view. It
  comes from
  [jinxed-writer-spellcheck-dictionaries](https://github.com/Sudrien/jinxed-writer-spellcheck-dictionaries)
  over Wi-Fi, resumes where it stopped, and is checked before it is used.
- **Notes** (Ctrl+O, Command+O; Ctrl+N or Command+N for a new one): every note in `jinxed/`, newest first, to open,
  make, rename or put in `jinxed/trash/`. Settings, Mode: Daily opens
  today's at power-on, File the one last opened.
- **Markdown**, drawn as you type: bold, italic, strikethrough, `code`
  and headings, the markers kept and dim. Off in Settings, Highlighting.
- **F1** shows the keys for the keyboard plugged in, **F11** a bare page
  (no word count, no gear), **F12** page stats.
- **Settings** (the gear, Ctrl+, or Command+,): the email account, a test email,
  the name your edits are credited to, which way up the screen is, the colours, the text size (also Ctrl+=
  and Ctrl+-, or Command, while writing), all kept across power-offs; and the library
  versions and licences. Under a launcher with a box (Avoidant's), the
  page's header has **To launcher** beside Back: the text is on the card
  already, so it goes straight back.
- **Battery** in the status line, before the word count: `BATT N%`,
  `CHRG N%`, `CHARGED`, or `NO BATT` on USB-C with no pack (0053).
  The charger is set up as M5's own firmware does it (feckless-libs
  9014); that it charges while the board is off is not yet checked.
- **Sleep** (0051, 0054), as Defeatist does it: dim to half after 30 s,
  fade to dark after 2 min (the key that wakes it is typed, a tap is
  not; 0055), and after 30 min the log flushed, exported and the board
  powered off -- each a row on the settings page, Never to 2 h. It does
  not power off while the card is missing text or a send is running.
  A pack under 6.3 V for 30 s powers off too. Only the power button
  turns it back on, or:
- **Scheduled send** (0051): if the note open at power-off has edits
  not yet emailed and email is set up, the RTC's alarm wakes the board
  an hour later, dark, to send that note and power off again; a
  failure tries again at twice the interval, up to 2 hours, and the
  result is in the status line at the next power-on. Not yet tried with
  the battery alone (USB-C unplugged).
- **Email now:** Ctrl+Enter (Command+Enter), or Send notes now in
  Settings, mails the open note -- today's, in daily mode -- to the
  account set up there: in the body, and attached as its `.md` with its
  log (`.md.h0`) beside it.

## Not yet

Background sends while typing, checkpoint records in the log, the
highlight-mode picker and TeX, setting the clock by hand (NTP sets it
whenever there is a network). The spec describes each.

## Building

A `v*` tag builds and releases the standalone image (flash it at 0x0, or
from the flasher page), the app-only image and the writer's ELF for
another launcher (`.github/workflows/m5tab5.yml`).

From `m5tab5/`: `idf.py build flash`. After a change to
`sdkconfig.defaults`, `rm sdkconfig` first. Host tests for the log, the
spelling check, the editor's redraw and the box's shim: `./test/run.sh`
(the last two with `FECKLESS=<feckless-libs checkout>`).

One build makes two things: the writer's ELF (`m5tab5/elf/`, from
`main/`), and the .bin whose `main/standalone.c` is the whole of a
launcher -- NVS, the card, the USB port, the network stack -- and runs that
ELF in a box on core 1. The .bin embeds the ELF; flashing the .bin is all
there is. The same ELF is `build/jinxed_writer.app.elf`, for Avoidant or
any other launcher with a box: it needs feckless-libs' box as of v0.13.0
(the keyboard, mail, the wake alarm and the way back to the launcher)
and, to send mail, a launcher that links `feckless_mail`.

Every feckless-libs component follows that repository's `main` branch
(`main/idf_component.yml`); `m5tab5/dependencies.lock`, which both builds
share, is committed and holds the commit a build used. Under another launcher a scheduled send's wake
boots that launcher, not the writer.

What the box changes, against the writer before it: an editor that stops
(a fault) is restarted by the launcher, the text on the card as the last
append left it; every keystroke's file writes are host calls, about 5 %
dearer than before (UMODE.md, u-jinxed-0009 and 0010); the mail account
is kept in the writer's own NVS namespace, `jinxed`, moved there once from
feckless_mail's shared one; and power off is the launcher's, asked for as
the writer ends.

## Credit

SymSpell, its C port and the dictionary's sources: `CREDITS.md`. MIT
licence: `LICENSE`.
