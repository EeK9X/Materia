# ff7remakedevice.sav (in-game options)

`Documents\My Games\FINAL FANTASY VII REMAKE\Steam\<id>\ff7remakedevice.sav`, 1056 bytes, no checksum
(changing three options changed exactly three bytes). Mapped 2026-11-05 from two samples.

| Offset | Setting | Values | Status |
| --- | --- | --- | --- |
| 0x07A | HDR Luminance | signed byte, menu value - 10 (7 = 0xFD) | confirmed |
| 0x264 | Characters Displayed | 10 = 0x0A | likely |
| 0x265 | Display Mode | 1 = Borderless Full Screen | likely |
| 0x266 | Screen Resolution width | uint16 LE (3840) | likely |
| 0x268 | Screen Resolution height | uint16 LE (2160) | likely |
| 0x26B | Texture Resolution | 0 High, 1 Low | confirmed |
| 0x26C | Shadow Resolution | 0 High (by menu order) | likely |
| 0x26D | Framerate | 0 = 30, 1 = 60, 2 = 90, 3 = 120 | confirmed (60), 120 from the menu's 30/60/90/120 |

Since 3.9, Quality > In-game options > Set recommended writes the mapped fields on Apply.

Not yet located: Dynamic Range, Brightness, HDR Darkness, HDR Brightness, UI Brightness.
