# Audiobook Edition (on top of SonixOS HUE)

Everything in HUE is unchanged (themes, wallpapers, apps). This branch adds an audiobook-first layer.

## What it adds
- **Home**: a big Continue card (cover, title, author, time left, progress, play), plus My books, More apps and Settings.
- **My books**: grid or list view; Library, Continue, Series, Authors, Genres, Finished.
- **Authors and genres are split** into single names (a book tagged "Adventure, Classics" is under both). Sort by name, most books, or newest/oldest added.
- **Series**: missing books in a series are called out. Long-press a book for its description.
- **Whole-book time left** on the player, not just the chapter.
- **Remove a misclick**: long-press a book in Continue or Finished and choose Remove.
- **Icons** (Settings > Appearance > Icons): pick the icon art (Celestial, Line, Flat, Classic) and adjust colour, tint, size and brightness.
- **Help**: Settings > My books has a short explanation of every control.

## Building
Actions > "Build and Release SonixOS HUE (HiBy R1)" > Run workflow, then take `r1.upt` from the Releases page.

## Flashing
Copy `r1.upt` to the top level of the SD card, charge above 30%, then Settings > System > Update firmware > From SD card.

## Adding an icon set
Edit `sonix-player/tools/make_icon_sets.py`, run it, and add one line to the table in `sonix-player/src/gui/shell/iconstyle.c`.

## Releases and in-player updates
The player's **Update firmware > Via internet** checks this repository's releases. It only offers a release whose tag number is higher than the installed `OS_version` (in `sonix-packer/assets/R1/usr/resource/sonix/components/system-info.json`), so raise that number to match the tag before building a new release (tag `v1.5-audiobook` goes with `"OS_version": "1.5.0"`).
