# Inter

Upstream: https://github.com/rsms/inter

Pinned release: Inter 4.1 (`Inter-4.1.zip`, SHA-256
`9883fdd4a49d4fb66bd8177ba6625ef9a64aa45899767dde3d36aa425756b11e`), SIL Open Font License 1.1.
`LICENSE.txt` is the release's, unmodified.

No font file is kept here. `scripts/gen/font_tables.py` downloads the pinned release, checks its SHA-256 and rasterises
Inter Light 18 px, Regular 13 px and Medium 11 px (ASCII and the ellipsis) with FreeType into
`target/ui/font_data.ipp`: the menu's text (#187), drawn by `target/ui/frame.cpp`.
