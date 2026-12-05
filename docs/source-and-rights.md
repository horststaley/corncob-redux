# Corncob 3D / Corncob Deluxe: source and rights

This file records what public sources say about the original game's makers, source code and reuse terms, as a record
for the Corncob Redux fork. **It is not legal advice.**

Research date: 2026-12-04. Each claim links its source. Lines marked **Inference** are this document's reading of
those sources, not something a source says.

## Summary for the owner

As things stand:

- **The original source code is public.** The author posted it in 2001 as `3srcj12.zip`, and an archive of that
  name is on the Internet Archive and mirrored on GitHub. It comes with no licence file. Beyond the author's own
  download page, which says "You are welcome to download anything you see", the only permission on record is
  second-hand: a fan archivist, TideGear, reports that Kevin Stokes, the main author, gave "his permission
  to do whatever we like with this". Nothing on record comes from George Welch, the
  second programmer, or from MVP Software, the publisher, about the source.
- **The game itself is freeware.** The same fan reports that Stokes and Welch allowed both games to be released as
  freeware. **Inference:** that covers handing out the original game free of charge, and only that. No source grants
  permission to modify the art, sound, missions or maps, or to reuse them in another program.
- **The music is excluded.** The game's own manual says the music is by James L. Collymore and may not be used
  outside Corncob 3D, nor copied without his permission.
- **The name is a claimed trademark.** MVP Software's licence says it distributes the game "under the Trademark "CORNCOB
  3D"" and reserves "the right to use the Trademark". MVP has stopped
  selling products, and this research did not confirm whether the mark was ever registered.

What a **port** could use today (**Inference**):

- the original code, as a reference to translate, on the strength of Stokes's informal permission. That permission
  is second-hand, carries no licence text, and has nothing from Welch or MVP;
- the original art, sound, missions and maps only by having each player supply their own copy of the freeware
  game, as one of the two existing fan ports does. Shipping those files inside a port, as the other port does with
  some of them, or changing them, would go beyond the "freeware" permission on record;
- no original music shipped with the port. Whether a port may play music from a player's own copy is not
  settled: the manual forbids using it "for any purposes except for Corncob 3D";
- the name "Corncob" only with risk: MVP's licence reserved "the right to use the Trademark "CORNCOB 3D"", and a
  name built on "Corncob" may be close enough to it to matter.

What an **original game in the same genre** could do instead (**Inference**):

- use its own name, art, sound, music, missions and maps. That avoids every open question above;
- keep the genre and the general kind of play: an arcade flight-combat game with missions in theatres. The US
  Copyright Office says: "Copyright does not protect facts, ideas, systems, or methods of operation, although it may
  protect the way these things are expressed." It also says: "Copyright does not protect names, titles, slogans, or
  short phrases. In some cases, these things may be protected as trademarks." Source: [Copyright Office
  FAQ][usco-faq]. That covers US law only;
- avoid copying the original's code, data files, text, mission layouts or look. Reading the original source to learn
  how it works is covered by Stokes's informal permission, but writing new code from scratch is safer than
  translating his code line by line.

For a port, **Inference:** the written permissions listed under [What would settle it](#what-would-settle-it) should
come before any original code or asset goes into a port's repo.

## The game, its makers and releases

- **Developer: Pie in the Sky Software, Durham, North Carolina; author Kevin Stokes.** The 1991 shareware
  documentation says: "Copyright (c) Kevin Stokes, Pie in the Sky Software 1991" and "Corncob was written by Kevin
  Stokes, with a lot of additional programming done by George Welch." It gives the address "PO Box 4742", "Durham,
  NC". Source: [`corncob.doc`, 1991 preliminary documentation][doc-1991].
- **Publisher: MVP Software, Grand Rapids, Michigan.** The documentation for the sequel reads "An MVP Software
  Production" and "1992 Pie in the Sky Software". Source: [`ccowc.doc`, Other Worlds Campaign
  manual][doc-ow]. The v3.42 shareware's own files read "Corncob 3D ver 3.42 by MVP Software". Source: `FILE_ID.DIZ`
  in the [v3.42 shareware archive][zip-342].
- **Other credits.** The v3.42 manual says: "Original music was written by Jim Collymore, A.S.C.A.P." and "These
  photos were extensively retouched using the excellent program MVP Paint, by David Johndrow." Source: `CORNCOB.DOC`
  in the [v3.42 shareware archive][zip-342].

### Releases and versions

| Release | What the sources say | Source |
| --- | --- | --- |
| Corncob 3D, early shareware (1991–92) | "This shareware program has a projected release date of Dec 91, and has an economy registration fee of $15." Registration came from Pie in the Sky. | [1991 documentation][doc-1991] |
| Corncob 3D: The Other Worlds Campaign (1992) | The sequel, sold by MVP Software as the paid version. The 1993 manual's order form reads: "Please send me Corncob Other Worlds Campaign". | [Other Worlds manual][doc-ow] (the sequel), [1993 manual][doc-1993] (the order form) |
| Corncob 3D v3.42 shareware | "Updated version 3.42". Its files are dated 1991–1996. A fan archivist who collected the releases writes: "As far as I've seen, these are the latest versions." | [v3.42 archive][zip-342], [TideGear 2018][tg-2018] |
| Corncob Deluxe | "Corncob 3D (a.k.a. Corncob Deluxe, name of the registered version)". A fan archivist who has a Deluxe disk writes: "It seems "Deluxe" is just the shareware v3.42 on a disk?" | [Home of the Underdogs][hotu], [TideGear 2018][tg-2018] |

Wikipedia dates the game to 1992 and says "Corncob 3D in 1992, later published by MVP Software". Source:
[Wikipedia, Pie in the Sky (game engine)][wp-pits].

**Inference:** "Corncob Deluxe" is the registered or boxed edition of Corncob 3D rather than a different game. The
source code has a build switch, `MVPCD`, for a CD edition. Source: `F3DEQU.INC` in the [source mirror][foone].

### Who holds the rights now

No public source states who holds the rights today. The record shows:

- **Copyright in the program:** the notices name Kevin Stokes and Pie in the Sky Software. Source: [1991
  documentation][doc-1991], `CORNCOB.DOC` in the [v3.42 archive][zip-342] ("Copyright 1991,1992 Pie in the Sky
  Software").
- **MVP Software's claim:** its v3.42 licence says: "we have and reserve the exclusive copyright and other right,
  title and interest to copy and distribute the Program, and the right to use the Trademark "CORNCOB 3D" in
  connection with it." Source: `LICENSE.DOC` in the [v3.42 archive][zip-342].
- **MVP Software today:** its home page says: "After nearly thirty years of operation, we are no longer offering
  products for sale." It still hosts the v3.42 shareware (`cc3d342.zip`). Corncob is not among the registered titles
  it gives away free. Sources: [MVP home page, 2026][mvp-home], [MVP download folder][mvp-attic], [MVP free
  registered versions][mvp-reg].
- **Pie in the Sky Software today:** Wikipedia says "In 2010, the company was restarted". It names no current
  owner. Source: [Wikipedia][wp-pits].
- **Music:** "All music in the game is copyright 1986-1991 James L. Collymore". Source: `CORNCOB.DOC` in the [v3.42
  archive][zip-342].

**Inference:** Stokes, and Welch for his part, appear to own the code. MVP appears to have held at least an
exclusive distribution licence and the trademark. Whether MVP's rights were an assignment or a licence, and whether
they ended, is not public.

## The source code

### Where it is and on what terms

- **Released by the author in 2001.** Pie in the Sky's downloads page offered `3srcj12.zip`: "Here is the source code
  to our Corncob 3D game from the 80's. It is mostly in 8086 assembly, and is an 16bit Realmode Dos game which uses
  the EGA card 16 color mode. I doubt this will be any use to any body, but people have asked for it...." The page
  opens with: "You are welcome to download anything you see". It first lists the file in an April 2001 capture.
  Sources: [psky.com downloads, January 2002][psky-2002], [psky.com downloads, April 2001][psky-2001].
- **Internet Archive copy (2018):** item "Corncob 3D source code", "Source code for Pie in the Sky's Corncob 3D aka
  Corncob Deluxe.", creator MVP Software, dated 1994, uploaded 2018-04-12. The item states no licence. Source:
  [archive.org `3srcj12`][ia-src].
- **GitHub mirror (2018):** [foone/Corncob3D][foone] imports the same files. Its README says: "This code has no
  official licensed attached, but the original developer said "do whatever you like with it"". It cites a 2018
  tweet by TideGear for that, which could not be read for this research (X refuses unauthenticated readers). An
  earlier version of the README said: "This code has no licensed attached. Make of that what you will." Sources:
  [foone README][foone], [README change][foone-lic].
- **TideGear's account (2018):** "The game's source code as provided by Jason Biniewski and Anatoly Shashkin (Kevin
  Stokes has given his permission to do whatever we like with this!)". Source: [TideGear 2018][tg-2018]. The page
  now lives at [tidegear.dev][tg-now], with the same permission sentence.

The source files have no copyright header and no licence text. This was checked by searching every file of the
mirror, as first imported, for "copyright", "licen", the authors' names and "all rights". There are two hits. One is
a message that registered builds print: "This program is not shareware nor public domain." and "Copying this program
for use by persons other than the person named above is a violation of the copyright." Source: `3.ASM` in the
[source mirror][foone-asm]. The other is a code comment in `3MACS.INC` naming the macro for that message.

Wikipedia lists the game as "Public domain software" with a 2016 source release. Source: [Wikipedia, list of games
with later released source code][wp-list]. **Inference:** the sources above do not support either point. The source
was public by 2001; TideGear's January 2016 page did not yet offer it ([TideGear 2016][tg-2016]); and no source
dedicates it to the public domain.

### Build instructions and toolchain

- **Language:** "Corncob 3D was written in assembler and C. The excellent library of routines Spontaneous Assembly
  was used in developing the program." Source: `CORNCOB.DOC` in the [v3.42 archive][zip-342]. The 1991 notes say:
  "Most of the program is written in assembler for compactness and speed." They name `3.exe`, `srats.exe` and
  `Rimg.exe` as the programs written in assembler, and say of the others: "The rest are written in Power C." Source:
  [1991 documentation][doc-1991].
- **Build files:** the `MAKEFILE` has two program targets, `3r` (registered: `masm /Dshareflag=0 /Dmbflag=1`) and `3s`
  (shareware: `masm /Dshareflag=1 /Dmbflag=0`), and links each with a response file (`link @3r.lnk`, `link
  @3s.lnk`); both response files name the output `3`. It also has targets for the object files, for `usermac.inc`
  and for `clean`. It uses a Unix-style `mv` to rename object files. `3S.LNK` links `c:\sa\lib\starts` and
  `c:\sa\lib\sas.lib`, the Spontaneous Assembly library. Source:
  [`MAKEFILE`][foone-make] and [`3S.LNK`][foone-lnk] as first imported.
- **Building it today:** foone wrote: "It can be compiled with MASM 6.0b after I've made minor changes. It needs
  Spontaneous Assembly libraries, I believe." Those changes touch `3.ASM`, `HLINE.ASM`, `KLINE.ASM` and `MAKEFILE`.
  Source: [foone README][foone], [build fixes][foone-fix].
- **What is missing:** the archive has no `sas.lib` and no source for the front-end programs shipped with the game
  (`MOAG.EXE`, `TOWER.EXE`, `ISCORE.EXE`, `CCTITLE.EXE`, `JVCC.EXE`). This was checked by comparing the mirror's
  file list with the v3.42 archive's. A 2026 port's notes agree: "the menu programs and the author's `sas.lib` were
  never part of it." Source: [skortscheff/Corncob3D README][sk]. The `MAKEFILE` also makes the `3s` target depend
  on `username.dat`, and has a rule that regenerates `USERMAC.INC` from it with a `usermac` program. `USERMAC.INC` is
  in the release; `username.dat` and `usermac` are not. foone's build fixes comment out that rule but keep the
  `username.dat` dependency. Sources: [`MAKEFILE`][foone-make], [build fixes][foone-fix].

**Inference:** a faithful rebuild of the DOS game needs MASM, a DOS linker and the commercial Spontaneous Assembly
library, and would still lack the menus. A port would translate the logic rather than build this code.

### Existing fan ports

Two 2026 fan projects ported the game from this source. **Inference:** they are precedents, not permissions:

- [skortscheff/Corncob3D][sk]: a C++/SDL2 port, MIT-licensed for its own code. It keeps the original assembly
  in the repo, saying "Its author publicly permitted free use of it; it is not relicensed here", and makes players
  supply the game data: "The data files are **not** in this repository, because they are copyrighted."
- [whiteyt223/corncob3d][wt]: a browser port. Its licence file says: "There is no single blanket standard license
  asserted for all files." It leaves out the music: "No permission to redistribute those music files is implied."
  Source: [its LICENSE.md][wt-lic]. It does ship some original game files: its `originals` folder holds ten of the
  eleven v3.42 `*.IMG` picture files, sound (`3.ADL`) and theatre (`*.CCT`, `*.TWR`) files, and the Other Worlds
  mission data. Source: [its `originals` folder][wt-orig].

## What may be reused, by kind

### Code

| Statement | Source |
| --- | --- |
| "Here is the source code to our Corncob 3D game from the 80's. [...] people have asked for it...." (author's page, 2001) | [psky.com, 2002 capture][psky-2002] |
| "Kevin Stokes has given his permission to do whatever we like with this!" (TideGear, reporting Stokes) | [TideGear 2018][tg-2018] |
| "This code has no official licensed attached, but the original developer said "do whatever you like with it"" | [foone README][foone] |

**Reuse, modification, distribution:** Stokes, through others, allows any use. No licence text exists, Welch has said
nothing on record about the source, and MVP's licence claimed exclusive rights "to copy and distribute the Program".
**Inference:** reading and translating the code is the best-covered use. Republishing the original files, or a
close translation of them, rests on an informal permission that a rights holder could dispute.

### Assets: art, sound, music, missions and maps

The game's assets are its picture files (`*.VGA`, `*.IMG`, `*.JPG`, `*.PAL`), its AdLib sound file (`3.ADL`), its
music (`*.ROL`, `CCMUSIC.BNK`) and its four theatres, which are its missions and maps (`DUSK`, `MORNING`,
`WASTELND`, `WHTSANDS`: `*.CCT` and `*.TWR`). Source: the file list of the [v3.42 archive][zip-342].

| Asset | Statement | Source |
| --- | --- | --- |
| The whole game (both games) | "(Now officially freeware!)" and "I tracked down the developer, Kevin Stokes, and received permission from him and George Welch to release both games as freeware!" | [TideGear 2016][tg-2016] |
| The whole game, historically | "Non-commercial distribution is permitted without further authorization provided the program is NOT represented as free or public domain." Commercial distributors must "distribute all of its files together in compressed or other format as released by us". | `LICENSE.DOC`, [v3.42 archive][zip-342] |
| The whole game, today | "the shareware versions are provided on an as-is basis." | [MVP home page, 2026][mvp-home] |
| Music | "the use of the three music files for any purposes except for Corncob 3D is strictly illegal." and "These files cannot be legally copied or distributed without the author's permission." | `CORNCOB.DOC`, [v3.42 archive][zip-342] |
| Art | "The VGA directory [...] contains all the digitized artowrk in the game. These photos were extensively retouched using the excellent program MVP Paint". | `CORNCOB.DOC`, [v3.42 archive][zip-342] |
| Picture decoder | "This software is based in part on the work of the Independent JPEG Group." | `CORNCOB.DOC`, [v3.42 archive][zip-342] |
| Missions and maps | No statement beyond the whole-game ones above. | — |

**Inference:**

- "Freeware" lets people hand out the original game free of charge. It does not say that the art, sound, missions
  or maps may be changed or used in another program.
- The 2016 freeware permission came from the authors, not from MVP Software, whose old licence claimed the
  exclusive right to distribute.
- The art is "digitized" from photos whose sources are not named, so third parties may hold rights in some of them.
- The music needs James L. Collymore's permission for any use outside Corncob 3D. Under the manual's separate
  clause, "These files cannot be legally copied or distributed without the author's permission", it also needs
  his permission for the freeware release, unless he agreed to it; no source says he did.

### Branding: the name and logos

| Statement | Source |
| --- | --- |
| "distributed by us under the Trademark "CORNCOB 3D"" and "the right to use the Trademark "CORNCOB 3D" in connection with it." | `LICENSE.DOC`, [v3.42 archive][zip-342] |
| Commercial distributors must "include the words "MVP Software" in every description of the program that you put in any catalog or other product promotion". | `LICENSE.DOC`, [v3.42 archive][zip-342] |

The title logos are picture files in the game (`TLOGOGR.VGA`, `BLOGOGR.VGA` by name; **Inference** from the file
names) and fall under the asset rows above. No source gives permission to use the name "Corncob", "Corncob 3D" or
"Corncob Deluxe", or the logos, for another product.

**Inference:** MVP's licence claims "CORNCOB 3D", not "Corncob" alone or "Corncob Deluxe". "Corncob Deluxe
Remake" does not use that exact mark, but shares its distinctive word, so the claim may still reach it. Whether the
mark is registered or still in force was not settled here: the trademark search sites tried refused automated access.

## What stays unknown or unclear

1. **What exactly Stokes allowed.** "Do whatever we like with this" reaches us through TideGear. There is no
   statement from Stokes himself, no date and no licence text.
2. **George Welch's position on the source.** He is on record, through TideGear, only for the freeware release of
   the games.
3. **MVP Software's position.** Its 1990s licence claimed exclusive distribution rights and "the right to use the
   Trademark "CORNCOB 3D"". Nothing
   public says whether those rights ended or returned to the authors, or whether MVP agreed to the freeware release.
4. **The music.** No permission from James L. Collymore for the freeware release, or for any other use, is on
   record.
5. **The photos behind the art.** Their sources are not named.
6. **The trademark.** Whether "CORNCOB 3D" was ever registered, and who owns it now.
7. **Whether "freeware" allows modification.** No source defines its scope.

## What would settle it

Written permission, ideally a licence file or a signed statement naming the rights, from:

- **Kevin Stokes** (Pie in the Sky Software): a licence for the source code, and permission to modify and
  redistribute the art, sound, missions and maps.
- **George Welch:** the same, for his share of the code.
- **MVP Software, Inc.** (Grand Rapids, Michigan): confirmation that it claims no remaining rights in Corncob 3D, or
  a licence, and its position on the "CORNCOB 3D" trademark.
- **James L. Collymore:** a licence for the music, if a port wants the original music.

A search of the USPTO's trademark records for "CORNCOB" would show any US federal registration and recorded
owner. It would not show rights in an unregistered mark. **Inference:** only MVP Software could confirm those. This
research contacted no one; any request to these people is the owner's.

## Sources

Archived pages are Wayback Machine captures; each link names its capture date.

- [1991 preliminary documentation, `corncob.doc`][doc-1991] (Shareware Games Galore! CD, at discmaster.textfiles.com)
- [1993 manual, `manual.doc`][doc-1993] (Planet Fun CD, at discmaster.textfiles.com)
- [Other Worlds Campaign manual, `ccowc.doc`][doc-ow] (Games All CD, 1993, at discmaster.textfiles.com)
- [Corncob 3D v3.42 shareware, `cc3d342.zip`][zip-342] (TideGear's copy, captured 2016-08-21); files read:
  `LICENSE.DOC`, `VENDOR.DOC`, `FILE_ID.DIZ`, `README`, `CORNCOB.DOC`
- [psky.com downloads page, captured 2002-01-08][psky-2002] and [2001-04-12][psky-2001]
- [TideGear's Corncob page, captured 2016-01-07][tg-2016], [captured 2018-05-01][tg-2018], and [today][tg-now]
- [Internet Archive item `3srcj12`][ia-src]
- [foone/Corncob3D on GitHub][foone], with its [README change][foone-lic], [build fixes][foone-fix],
  [original `MAKEFILE`][foone-make], [original `3S.LNK`][foone-lnk] and [original `3.ASM`][foone-asm]
- [MVP Software home page, captured 2026-08-07][mvp-home], [download folder, captured 2026-08-07][mvp-attic] and
  [free registered versions, captured 2026-07-16][mvp-reg]
- [Home of the Underdogs, Corncob 3D][hotu]
- [Wikipedia, Pie in the Sky (game engine)][wp-pits]
- [US Copyright Office FAQ, "What does copyright protect?"][usco-faq]
- [Wikipedia, list of commercial video games with later released source code][wp-list]
- [skortscheff/Corncob3D][sk] and [whiteyt223/corncob3d][wt] with [its licence file][wt-lic] and [its `originals`
  folder][wt-orig]

[doc-1991]: https://discmaster.textfiles.com/view/16614/Shareware%20Games%20Galore!.iso/arcade/cc120/corncob.doc
[doc-1993]: https://discmaster.textfiles.com/view/20294/Planet%20Fun.iso/corncob/manual.doc
[doc-ow]: https://discmaster.textfiles.com/view/13105/Games%20All%20-%20Over%20500%20Value%20-%20All%20Copyrighted%20Games%20-%20No%20Registration%20Fees%20%28Affiliated%20Software%20Distribution%29%281993%29.bin/docs/ccowc.doc
[zip-342]: https://web.archive.org/web/20160821064105/http://tidegear.net/corncob/cc3d342.zip
[psky-2002]: https://web.archive.org/web/20020108042105/http://psky.com/prog/downloads.htm
[psky-2001]: https://web.archive.org/web/20010412161008/http://www.psky.com/prog/downloads.htm
[tg-2016]: https://web.archive.org/web/20160107121459/http://tidegear.net/corncob/index.html
[tg-2018]: https://web.archive.org/web/20180501154331/http://tidegear.net/corncob/index.html
[tg-now]: https://tidegear.dev/corncob/index.html
[ia-src]: https://archive.org/details/3srcj12
[foone]: https://github.com/foone/Corncob3D
[foone-lic]: https://github.com/foone/Corncob3D/commit/c723ba1
[foone-fix]: https://github.com/foone/Corncob3D/commit/bf205c0
[foone-make]: https://github.com/foone/Corncob3D/blob/2759414/MAKEFILE
[foone-lnk]: https://github.com/foone/Corncob3D/blob/2759414/3S.LNK
[foone-asm]: https://github.com/foone/Corncob3D/blob/2759414/3.ASM
[mvp-home]: https://web.archive.org/web/20260807115227/https://www.mvpsoft.com/
[mvp-attic]: https://web.archive.org/web/20260807114200/https://mvpsoft.com/pub/attic/
[mvp-reg]: https://web.archive.org/web/20260716044724/https://mvpsoft.com/pub/attic/registered/
[hotu]: https://homeoftheunderdogs.net/game.php?id=2825
[wp-pits]: https://en.wikipedia.org/wiki/Pie_in_the_Sky_(game_engine)
[wp-list]: https://en.wikipedia.org/wiki/List_of_commercial_video_games_with_later_released_source_code
[sk]: https://github.com/skortscheff/Corncob3D
[wt]: https://github.com/whiteyt223/corncob3d
[wt-lic]: https://github.com/whiteyt223/corncob3d/blob/main/LICENSE.md
[wt-orig]: https://github.com/whiteyt223/corncob3d/tree/main/originals
[usco-faq]: https://www.copyright.gov/help/faq/faq-protect.html
