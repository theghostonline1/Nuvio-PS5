# Nuvio PS5

[![Buy Me a Coffee](https://img.shields.io/badge/Buy_Me_a_Coffee-Support_this_project-8466FF?style=for-the-badge&logo=buymeacoffee&logoColor=white)](https://buymeacoffee.com/theghostonline) [![Ko-fi](https://img.shields.io/badge/Ko--fi-8466FF?style=for-the-badge&logo=kofi&logoColor=white)](https://ko-fi.com/theghostonline) [![Discord](https://img.shields.io/badge/Discord-%23nuvio--ps5-8466FF?style=for-the-badge&logo=discord&logoColor=white)](https://discord.gg/8ZDqsS6tkA)

Nuvio on your PS5. The full Nuvio TV interface runs as a PS5 app, and when you
press play the stream opens in a native player built for the console's own
video hardware: 4K HDR, lossless audio and every subtitle format.

Browse and play like you would in Nuvio. When the film ends you're back where
you were, with your progress saved.

## What works

**Playback**
- Hardware HEVC (8 and 10-bit) and H.264 up to 3840x2160
- HDR10, with the console's display mode switched for you
- Dolby Vision profile 8 plays through its HDR10 base layer. Profile 5 is
  flagged on screen.
- UHD Blu-ray remuxes encoded in tiles, and AV1, decode in software on all CPU
  cores. 4K tiled HEVC runs in real time.
- TrueHD / Atmos, DTS-HD MA, E-AC-3, AC-3, AAC, FLAC and PCM in 7.1, and the
  best track for your language gets picked for you (never commentary)
- 30 seconds of read-ahead, and big files over HTTP come down on six
  connections at once (118 to 120 Mbit/s on a 15.7 GB remux)
- Seeking takes under a second on 4K, and you can resume from Continue Watching
- If the hardware decoder rejects a source, it reopens on the software decoder
  at the same spot

**Interface**
- Nuvio-style controls drawn over the video: title, episode, quality line,
  progress with the buffered part, clock and "ends at"
- Subtitles, audio, sources and episodes panels, so you can switch stream
  mid-film
- Next episode card and skip intro
- Subtitles from the stream (ASS/SSA with full styling, SRT, WebVTT, PGS) and
  from your Nuvio subtitle addons
- The web player never flashes up. The screen stays black until the native
  player's ready, and Back goes one step back.

**Known limits**
- The PS5 can't output Dolby Vision, so you see the HDR10 base layer. Profile 5
  has no base layer, so its colours come out wrong. Grab an HDR10 version of
  those.
- Torrents don't stream directly. An addon's torrent links play through a
  debrid service.
- Atmos and DTS:X play their 7.1 bed. The PS5 doesn't let apps pass the
  bitstream through to a receiver.
- Tiled 4K HEVC and 4K AV1 decode on the CPU. They're smooth at 24 fps, but
  seeking in them takes about two seconds.
- The PS5 browser on its own, without the app, falls back to its own player.

**Not here yet.** Already working in [PS5VR](https://github.com/theghostonline1/PS5VR),
coming here later: 8K decoding, frame generation, FSR upscaling, HDR in float buffers, ambisonics,
automatic audio delay correction, local files and USB drives, DLNA / UPnP
servers (Plex, Jellyfin, Emby), RSS feeds, spatial video and 3D Blu-ray.

## How it works

Nuvio's web interface runs as it is, apart from a small PS5 patch. Everything
else was written for the PS5:

- `service/`: serves the Nuvio interface on the console, carries play requests
  between the page and the player, keeps your settings, and reopens its own
  port if rest mode kills it. `nuvio-ps5.elf` also installs and updates the app.
- `app/`: the Nuvio app (`PPSA99176`). It hosts the Nuvio page in the system
  browser and plays natively: the player, the on-screen interface, subtitles
  and input.
- `app/engine/`: the playback engine (demuxing, decoding, audio, A/V sync), with
  the read-ahead buffer, rebuffering, HEVC stream cleaning and decoder recovery
  added here.
- `web/nuvio-ps5.patch`: the PS5 layer for Nuvio's web app.
- `toolkit/`: turns the linked program into a signed PS5 app.

## Requirements

A jailbroken PS5 that can load ELF payloads, and your Nuvio account. Tested on
firmware 13.60 with Relapse, kstuff-lite, ShadowMount+ and etaHEN. Any firmware
with a working ELF loader should do.

## Install

1. Download `nuvio-ps5.elf` from the [latest release](https://github.com/theghostonline1/Nuvio-PS5/releases/latest).
2. Send it to your ELF loader (port 9021) once. It installs the Nuvio app and
   shows "Nuvio ready".
3. Open Nuvio from the home screen and sign in as usual.

That's the only time you send anything. From then on Nuvio opens like a game.
The app carries its own service (`nuvio-service.elf`, in its folder) and starts
it through your jailbreak's ELF loader whenever it isn't running, after a
reboot too. If nothing answers on port 9021, it asks Payload Manager instead.

Rather not send a payload at all? Unzip `PPSA99176.zip` from the release and
copy the `PPSA99176` folder to `/data/homebrew/` over FTP. ShadowMount+ picks
it up like any other homebrew folder.

**Updating:** send the newer `nuvio-ps5.elf` once (the app updates as soon as
Nuvio is closed), or replace the folder. Coming from 1.7 or older with
`nuvio-ps5.elf` in an autoload list? Take it out or swap in the new one, or the
old one will put the old app back on every boot.

## Using it

- Move with the D-pad, or use the left stick as a cursor.
- After a D-pad press, Cross always acts on the highlighted item, wherever the
  cursor is. Moving the stick switches back to the cursor.
- Circle goes back, from the player to Nuvio too.
- In Search, Cross on the search box brings up the keyboard and results update
  as you type.

## Troubleshooting

- **"No streams found", or an addon in red.** If an addon only gives torrent
  links, Nuvio PS5 tells you how many it found. The PS5 can't stream torrents
  directly, so add a debrid service (Real-Debrid, AllDebrid, TorBox...) in the
  addon's own settings and its links will play. If an addon's red everywhere,
  your provider might be blocking it: set the PS5's DNS to 1.1.1.1 and 1.0.0.1
  (Settings > Network > Settings > Set Up Internet Connection, your network,
  Advanced Settings, DNS Settings: Manual).
- **White screen on launch, no sign-in code, or every addon red.** Usually DNS
  as well. Some resolvers used to block Sony's servers break normal lookups
  too. Switch to 1.1.1.1 and 1.0.0.1 and see if it clears. Changing DNS doesn't
  affect a jailbreak that's already running, but put your own resolver back
  before the next jailbreak if your exploit needs it.
- **White screen after watching something, or after rest mode.** Fixed in 1.8:
  the service reopens its port and the app restarts it if it stops answering.
  If you still see it, send `nuvio-ps5.elf` once more.
- **No QR code on the sign-in screen.** Nuvio keeps retrying by itself. If your
  PS5's date and time are way off it can't make secure connections, so fix
  them under Settings > System > Date and Time. It can also just be Nuvio's
  sign-in service having a moment.
- **A stream fails or the app closes.** [Open an issue](https://github.com/theghostonline1/Nuvio-PS5/issues)
  with your firmware, the addon, and the file name or format (MKV/MP4, codec,
  HDR).

## Other firmware and game versions

Nothing in Nuvio depends on the firmware, but it's only been tested on 13.60.
If you're on something else, pick the Tester role and your firmware in Channels & Roles on [Discord](https://discord.gg/PU9Er858Qp), then post in #nuvio-ps5-testing with your firmware, your loader setup, the
Nuvio version and what happened.

## Building

You need the PS5 Payload SDK with its homebrew sysroot (FFmpeg 7.1.1 built with
dav1d, libass, HarfBuzz, FriBidi, FreeType, libpng, libjpeg, libwebp), LLVM
with lld, Node.js, Python 3, GNU bash 4+, make, meson, ninja and nasm.

```sh
# 1. Web interface: upstream NuvioTVSmart at commit 48a94b3 plus the PS5 patch
git clone <NuvioTVSmart repository> web/NuvioTVSmart
git -C web/NuvioTVSmart checkout 48a94b347837965e2e052f82707820c0dd7c8028
git -C web/NuvioTVSmart apply ../nuvio-ps5.patch
(cd web/NuvioTVSmart && npm ci && npm run build)

# 2. Nuvio's public runtime config, taken from an official Nuvio TV release
cp <official release>/nuvio.env.js web/nuvio.env.js

# 3. The app
export PS5_PAYLOAD_SDK=/path/to/ps5-payload-sdk
app/scripts/build.sh

# 4. The service, then the installer (embeds the web build and the app)
make -C service
```

You get `service/nuvio-ps5.elf` (installer and service),
`service/nuvio-service.elf` (the copy inside the app) and
`service/build/PPSA99176.zip` (the app folder, service included).

## Support

Donations go to this port, not to the Nuvio team. If it's how you watch on your PS5 now, you can buy me a coffee.

<a href="https://buymeacoffee.com/theghostonline"><img src="https://cdn.buymeacoffee.com/buttons/v2/default-violet.png" alt="Buy Me a Coffee" height="50"></a> <a href="https://ko-fi.com/theghostonline"><img src="https://raw.githubusercontent.com/theghostonline1/.github/main/assets/kofi-button.png" alt="Support on Ko-fi" height="50"></a>

Can't donate? A star or a bug report with the source type, codec and HDR format helps too.
Every release gets posted on Discord, and it's the quickest place to get help: [#nuvio-ps5](https://discord.gg/8ZDqsS6tkA).

## Credits

Nuvio, its interface and its services are the Nuvio team's work, used the way
they publish them. Everything listed under How it works was built for this
port. Third-party components and their licences are in
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

## License

GPL-3.0-or-later, see [LICENSE](LICENSE). Forks and derivatives have to stay
open source under the same licence and keep these notices. The original
copyright notices are kept in the source files.

## Disclaimer

Unofficial. Not affiliated with, endorsed by or supported by the Nuvio team or
Sony. It comes with no addons or content. You add your own.
