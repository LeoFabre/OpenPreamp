# Fonts

- `UnivoxDubplex-Regular.woff2` — **Univox Dubplex**, the Dubplex Audio display face (wordmark and
  module titles, `font-dubplex`). Released in 2022 under **CC0** (no rights reserved), per the font's
  own name table. Converted to WOFF2 from `UnivoxDubplex-Regular.otf` (the Siren-1 VST's
  `plugin/art/`), glyphs unchanged. **Its bounding box was corrected on 2026-12-02** (`head` and CFF
  `FontBBox` recomputed from the outlines with fontTools: the original declared xMax 942 / yMax 6004,
  width and height swapped). WebKit trusts that box: Safari and the desktop app's WebView cut the
  right side of every title's LAST glyph ("SAMPLER" read "SAMPLEF"); Chrome recomputes it and hid
  the bug. Any re-export of this font must keep a correct bounding box. The desktop launcher embeds the same font
  (`desktop/src/DubplexFont.h`).
