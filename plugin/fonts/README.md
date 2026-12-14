# Brutalis's fonts

The editor's type (D9, C. Drafting; [design.md](../../docs/gui/design.md#as-built)), embedded in the plugin as binary data (`brutalis_fonts` in [plugin/CMakeLists.txt](../CMakeLists.txt)) so that every platform and every headless test draws the same letters.

| File | Family, style | Used for | SHA-256 |
|---|---|---|---|
| `IBMPlexSansCondensed-Medium.ttf` | IBM Plex Sans Condensed, Medium | captions | `426350c298277f7f9d1a93956572799ca3d16e2d43e7f60eec8382bcd795ec30` |
| `IBMPlexSansCondensed-SemiBold.ttf` | IBM Plex Sans Condensed, SemiBold | headings | `a081ca60548aea14100757a2d6fe71ca60fd90ebce779c9a8ae5a0c8fb4526d4` |
| `IBMPlexMono-Regular.ttf` | IBM Plex Mono, Regular | values and the LCD | `6a3412f058c7d8dfd9170c41e85ade48e5156ecb89356110ca57a0a27734af46` |

**Source:** Google Fonts' repository, `https://raw.githubusercontent.com/google/fonts/main/ofl/ibmplexsanscondensed/` and `.../ofl/ibmplexmono/` (fetched 2026-12-13).

**Licence:** the SIL Open Font License 1.1, in [OFL.txt](OFL.txt) (the same text for both families): Copyright © 2017 IBM Corp., with Reserved Font Name "Plex". The OFL allows the fonts to be bundled with software of any licence, the MIT code and the JUCE-licensed binary included, provided the licence travels with them and they are not sold on their own. The files are used unmodified; a modified version may not be called "Plex". The licence is not the project's MIT licence: these files are covered by OFL.txt alone.

**Changing them:** a new file or version is a change to the look; record its source and hash here, and keep its licence beside it.
