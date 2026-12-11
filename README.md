# lg-c1-hdmi-dts

**HDMI-input DTS 5.1 passthrough over HDMI ARC / Optical for rooted LG OLED C1 TVs (webOS 6, kernel `4.4.84-229.kcl4tv.6`).**

LG dropped DTS licensing on the 2020–2022 OLED lineup (CX, C1, C2). On the LG C1, LG not only omits a DTS decoder — it also omits DTS from the HDMI EDID and blocks DTS bitstream passthrough from external HDMI inputs (PS5, 4K Blu-ray players, media boxes) to ARC/Optical receivers with *"Audio is not supported"*, forcing discs with DTS-only tracks to be squished to 2.0 PCM.

`lg-c1-hdmi-dts` unlocks the C1's native DSP HDMI bypass path so external HDMI devices can send **DTS 5.1** straight through the TV to an ARC or Optical AV receiver — while keeping 4K120, VRR, HDR10, Dolby Vision, and regular PCM/Dolby audio untouched.

> **Disclaimer:** This loads an unsigned kernel module that patches three instructions in kernel memory at runtime. It is fail-closed (verifies exact kernel release, symbol addresses, and instruction opcodes before touching anything) and cleanly unloadable, but use it at your own risk. Not affiliated with LG Electronics.

---

## Requirements

- **Rooted LG OLED C1** with the [Homebrew Channel](https://www.webosbrew.org/) and root SSH access
- **Kernel:** `4.4.84-229.kcl4tv.6` (tested on webOS `6.5.3` / firmware `03.53.45`)
- **AV receiver / soundbar** connected via **HDMI ARC** or **Optical** that supports DTS 5.1
- TV setting: **Settings → Sound → Advanced Settings → Digital Sound Output → Pass Through**
- Source device (e.g. PS5 / Blu-ray player) set to **Bitstream** audio for Blu-ray discs

## Quick install

Download the latest release tarball from [Releases](../../releases), unpack it, and run `install.sh` from your computer:

```sh
tar -xzf lg-c1-hdmi-dts-v0.1.3.tar.gz
cd lg-c1-hdmi-dts-v0.1.3

# Install for HDMI 4 (default):
./install.sh root@<tv-ip>

# Or specify an SSH key and/or multiple HDMI ports (avoid HDMI 2, which is ARC):
./install.sh -i ~/.ssh/my_tv_key root@<tv-ip> --ports 1,3,4
```

Check status or uninstall cleanly at any time:

```sh
./install.sh root@<tv-ip> --status
./install.sh root@<tv-ip> --remove
```

Everything is installed to `/var/lib/webosbrew/c1-hdmi-dts` with a boot hook at `/var/lib/webosbrew/init.d/40-c1-hdmi-dts`. `--remove` stops the daemons, restores your TV's original EDID, unloads `c1_hdmi_dts.ko` (restoring all patched kernel instructions), and deletes every installed file.

---

## How it works

Reverse-engineering the C1's `4.4.84-229` kernel and `audio_b0_dsp0.bin` firmware revealed that the C1's hardware **already has** full HDMI DTS passthrough plumbing:

1. **The DSP natively handles HDMI DTS:** `HDMI_IN_0` parses IEC 61937 DTS (`ES data type: 11~13:DTS`), and for HDMI inputs `_AUDIO_ConnectRenderer_Decoder` connects `HDMI_IN_0`'s dedicated bypass output port (`0x108`) **directly** to the ES bypass renderer (`INCTRL_10` → `OUTES_ARC` → HDMI ARC / Optical), completely bypassing the audio decoder (`DEC_0`).
2. **Why LG blocked it:**
   - The stock HDMI EDID omits the DTS Short Audio Descriptor (SAD), so sources like the PS5 fall back to 2.0 PCM.
   - Even with DTS advertised in EDID, `decoder_hdmi_audiomode_get` reports `LX_HDMI_AUDIO_DTS` as codec `48` (`0x30`), which both userspace (`libelement-audio-decoder.so`'s `_checkValidCodec`) and kernel (`decoder_codec`) reject with *"Audio is not supported"*.
   - When the AC-3 bypass graph is built for an incoming DTS stream, `AUDIO_SetProtectMode(ren_es, 1)` sets `HDMI_IN_0`'s bypass-path data drop (`Data drop flag = 2`) and leaves `INCTRL_10` stopped/muted waiting for the Dolby decoder to decode a frame (which never happens for DTS).
   - The kernel only calls `AUDIO_EnableLipsync()` on the Dolby decoder path, so the bypass renderer runs with `lipsync on/off = 0` and free-runs on a stale input buffer; audio then stays 150–500 ms behind the picture. The daemon sends the same `0x52000004 1` command `AUDIO_EnableLipsync()` would, as part of arming the renderer, so it tracks the video base time from the first frame.

`lg-c1-hdmi-dts` bridges all three gaps cleanly without shipping any LG files:

| Component | Role |
|---|---|
| `scripts/edid-dts.py` | Runs on the TV, backs up each chosen HDMI port's live EDID, and surgically appends a 3-byte DTS 5.1 48 kHz SAD (`3d 07 50`) to the CEA-861 Audio Data Block. |
| `src/hpd64.c` | Sends the 64-bit V4L2 `RestartHPD` ioctl to `/dev/video12` so connected HDMI devices re-read the updated EDID without unplugging cables. |
| `src/c1_hdmi_dts.c` | Fail-closed kernel module (`c1_hdmi_dts.ko`): verifies the exact original opcodes, then atomically patches the two `mov w19, #0x30` (DTS) sites in `decoder_hdmi_audiomode_get` to `mov w19, #0x10` (AC-3) so LG builds the `HDMI_IN_0 → port 0x108 → INCTRL_10 → OUTES_ARC` bypass graph. Restores original instructions on `enabled=0` or `rmmod`. |
| `src/c1_hdmi_dts_d.c` | Zero-CPU `/dev/kmsg` daemon: wakes up when `decoder_config` (`LX_HDMI_AUDIO_DTS`) + `decoder_start_put` fire (play, resume, seek, rewind, chapter skip), verifies ARC/Optical is in `BYPASS`, clears `HDMI_IN_0` data drop (`0x43040008 0 0`), starts + unmutes the ES renderer (`0x10010000`, `0x53030004 0`) and enables its lip-sync engine (`0x52000004 1`, the command `AUDIO_EnableLipsync()` sends). The DSP picks whichever `INCTRL_*` instance is free, so the daemon discovers the live renderer by name instead of assuming a fixed id. |
| `scripts/init.sh` | Boot hook + `soundOutput`/`soundOutputDigital` watcher: enables the DTS EDID & module only when Sound Out is ARC or Optical on **Pass Through**, automatically restoring the stock EDID when switching to TV speakers, Bluetooth, or headphones (so TV speakers still get normal 2.0 PCM). |

---

## Verified hardware & limitations

### Verified
- **TV:** LG OLED55C1 (`webOS 6.5.3`, kernel `4.4.84-229.kcl4tv.6`)
- **Source:** PlayStation 5 Pro playing 4K UHD Blu-ray with DTS:X-only audio (*The Mummy* trilogy)
- **Receiver:** LG LHB645 5.1 over plain HDMI ARC (`[EARC] EArcOnOff=Off`, `ArcMode=BYPASS`)
- **Result:** Real discrete **DTS 5.1** output over ARC, in sync with the picture, automatic recovery across rewinds, pauses, and chapter skips, 4K/24p/HDR & 4K120/VRR EDID intact.

### Limitations
- **DTS 5.1 core only (not lossless DTS-HD MA / DTS:X):** The EDID intentionally advertises standard DTS 5.1 (48 kHz, up to 1.5 Mbps), which works over both plain HDMI ARC and Optical. For DTS:X / DTS-HD MA discs, players automatically send the embedded 5.1 DTS core.
- **Lip-sync:** The daemon turns on the ES renderer's lip-sync engine as part of arming it, before the renderer produces audio, and on the tested PS5 Pro + LHB645 chain A/V sync is correct. Turning lip-sync on *after* the renderer has already free-run through a stream leaves a fixed offset of 100–150 ms (the renderer keeps the stale position it was at), so a re-arm that lands mid-stream needs the graph rebuilt: switch the TV input away and back, or reboot.
- **No internal TV speaker DTS playback:** The C1 has no DTS decoder for its built-in speakers. When you switch Sound Out away from ARC/Optical Pass Through, the watcher automatically restores the stock EDID so your console/player decodes DTS to 2.0 PCM for TV speakers.
- **Exact kernel build only:** `c1_hdmi_dts.ko` targets `4.4.84-229.kcl4tv.6` and refuses to load on any kernel whose instructions don't match.

---

## Build from source

Requires `aarch64-linux-gnu-gcc` and `python3`:

```sh
make          # builds out/c1_hdmi_dts.ko, out/c1_hdmi_dts_d, out/hpd64
make test     # runs EDID patcher unit tests and shell syntax checks
make release  # creates dist/lg-c1-hdmi-dts-dev.tar.gz + .sha256
```

## License

GPL-2.0-only — see [LICENSE](LICENSE) and [NOTICE](NOTICE).
