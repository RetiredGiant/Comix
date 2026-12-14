# Comix

A comic book reader (`.cbr`, `.cbz`, `.rar`, `.zip`) for Nintendo Switch homebrew.

Comix has a dark, OLED-friendly interface, remembers where you stopped reading, and supports portrait mode: hold the console sideways and the page fills the whole screen.

*Türkçe özet en altta.*

## Features

- Library browser with folders, reading progress bars and smooth scrolling
- Reads CBR (RAR), CBZ (ZIP) and plain RAR/ZIP archives; JPG, PNG, GIF and BMP pages
- Fit to page or fit to width, zoom up to 6x
- Smart advance: `A` scrolls down the page first, then turns it
- Portrait mode (rotate the view in software, tilt the console)
- Right-to-left reading direction for manga
- Full touch support: tap edges to turn pages, drag to pan, pinch to zoom
- Resumes where you left off; remembers your last folder and settings
- Idle-aware rendering to save battery
- Turkish interface

## Install

1. Download `comix.nro` from the Releases page.
2. Copy it to `/switch/` on your SD card.
3. Launch it from the Homebrew Menu.
4. Put your own comics anywhere on the SD card and browse to them.

Comix stores extracted pages and settings in `/switch/comix/`. Use `X` in the library to clear the cache.

## Controls

**Library**

| Button | Action |
| --- | --- |
| D-pad Up / Down | Move selection |
| L / R | Jump 6 items |
| A | Open folder or comic |
| B | Parent folder |
| X | Clear cache |
| + | Exit |

**Reader**

| Button | Action |
| --- | --- |
| L / R, D-pad Left / Right | Previous / next page |
| A | Smart advance |
| Sticks | Pan |
| ZL / ZR | Zoom out / in |
| Y | Fit to page / fit to width |
| X | Rotate: landscape / portrait right / portrait left |
| - | Reading direction: left-to-right / right-to-left |
| + | Help |
| B | Back to library |

## Build

Requires [devkitPro](https://devkitpro.org) with the Switch toolchain.

```
pacman -S --needed switch-sdl2 switch-sdl2_image switch-sdl2_ttf switch-libarchive
make
```

Run `make` in the project folder (use the devkitPro MSYS2 terminal on Windows). `icon.jpg` is picked up automatically as the app icon.

## Known limitations

- RAR5 support depends on libarchive and may be partial for some archives.
- Pages larger than about 8 megapixels are downscaled to protect memory.
- The first open of a large archive takes a while because pages are extracted to the SD card cache.
- Tested on a Switch OLED only so far. Bug reports are welcome.

## Legal

Comix is a reader only and ships no comics. Use it with files you own or have the right to read.

## Third-party software

Comix is built with the following libraries, each under its own license:

- [libnx](https://github.com/switchbrew/libnx) (ISC)
- [SDL2](https://www.libsdl.org), SDL2_image, SDL2_ttf (zlib)
- [libarchive](https://www.libarchive.org) (BSD 2-Clause)
- FreeType, HarfBuzz, libpng, libjpeg, zlib and others provided through the devkitPro portlibs

The interface text is rendered with the console's built-in shared system font through libnx.

Comix is not affiliated with or endorsed by Nintendo.

## License

[MIT](LICENSE) © 2026 RetiredGiant

---

## Türkçe özet

Comix, Switch homebrew için bir çizgi roman okuyucudur (CBR, CBZ, RAR, ZIP). Koyu, OLED dostu arayüzü vardır, kaldığın sayfayı hatırlar ve dikey modu destekler: konsolu yan tutunca sayfa ekranı tamamen doldurur.

**Kurulum:** `comix.nro` dosyasını SD kartta `/switch/` klasörüne kopyala, Homebrew Menu'den aç. Çizgi romanlarını SD kartta istediğin klasöre koyabilirsin.

**Önemli tuşlar:** okurken `X` ekranı yatay/dikey çevirir, `Y` sayfaya ya da genişliğe sığdırır, `-` okuma yönünü değiştirir, `+` yardımı açar. Kütüphanede `X` önbelleği temizler.

**Derleme:** devkitPro MSYS2 terminalinde yukarıdaki `pacman` komutunu çalıştırıp proje klasöründe `make` yazman yeterli.

Comix yalnızca bir okuyucudur ve çizgi roman içermez. Kendi sahip olduğun dosyalarla kullan.
