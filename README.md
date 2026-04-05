# bppmidi

Solaris 7 kernel driver + userland tools that turn the **SPARC BPP
(Bidirectional Parallel Port)** into a MIDI input/output device.
Written for sun4c/sun4m machines with `SUNW,bpp` hardware — SS4, SS5,
SS10, SS20, SS1000, and compatible workstations.

## What it does

The MIDI serial protocol is 31 250 baud 8-N-1 across two pins: MIDI OUT
and MIDI IN (via optoisolator). The SPARC BPP has no UART — it's a
parallel port. This driver **bit-bangs** MIDI bytes on the BPP data
register by toggling individual pins at 32 µs intervals, synthesising
the serial timing in kernel-mode drv_usecwait() loops.

Pin assignments (match the `sparc-midi-adapter` hardware):

| BPP pin | DB-25 pin | Function                             |
|---------|-----------|--------------------------------------|
| D0      | 2         | MIDI OUT serial data                 |
| D1      | 3         | MIDI OUT/THRU +5 V reference (high)  |
| D2      | 4         | MIDI THRU serial data (echoes IN)    |
| D7      | 9         | MIDI IN opto VCC (held high)         |
| nError  | 15        | MIDI IN serial data (opto output)    |

## Device nodes

Once installed and bound via `add_drv -i '"SUNW,bpp"' bppmidi` the
driver registers **two** character-device minor nodes per BPP instance:

- **`/dev/bppmidi0`** — raw MIDI byte stream. `write(fd, bytes, n)`
  pushes bytes to MIDI OUT at 31.25 kbaud; `read(fd, buf, n)` returns
  MIDI IN bytes as they arrive. `poll()`/`select()` work. This is the
  modern POSIX raw MIDI contract (analogous to Linux `/dev/midi*`).

- **`/dev/sequencer`** — OSS (Open Sound System) sequencer
  compatibility. Accepts 4-byte `SEQ_MIDIPUTC` packets and unwraps
  them into the same MIDI output path. This lets OSS-era applications
  — ScummVM's `seq` music driver, older `timidity`, `playmidi`,
  `midish`, etc. — talk to the MIDI port **without any source
  changes**.

Install creates a convenience symlink `/dev/midi0 → /dev/bppmidi0` so
apps that open `/dev/midi0` (the POSIX convention) find the device.

## Build

Native on Solaris 7 (Sun Workshop or GCC):

```sh
make
make userland
```

Cross-build from the Sunstorm toolchain container:

```sh
make CROSS=sparc-sun-solaris2.7- \
     KFLAGS='--sysroot=/opt/sysroot -mcpu=v8 -std=gnu89 -w \
             -include /opt/sysroot/usr/include/sys/disp.h'
```

The kernel module produces a relocatable ELF-32 SPARC binary
(`bppmidi`, ~9 KB). Copy to `/usr/kernel/drv/bppmidi` and run
`add_drv` to register it.

## Install (Solaris target)

```sh
cp bppmidi      /usr/kernel/drv/bppmidi
cp bppmidi.conf /usr/kernel/drv/bppmidi.conf
add_drv -i '"SUNW,bpp"' bppmidi       # first install only
ln -s /dev/bppmidi0 /dev/midi0        # POSIX convenience
```

Subsequent loads are automatic on boot (driver binds to the SUNW,bpp
node via OBP `compatible` property — no hardcoded addresses needed).

The Sunstorm Project ships this pre-packaged as the `sparc-midi`
SVR4 package, which handles `add_drv`, the symlink, and sysroot
staging of the userland API.

## Userland API (optional)

`libsparc_midi.so` + `sparc_midi.h` (shipped in the `sparc-midi`
package) wrap `open("/dev/midi0") + write()` with typed helpers:

```c
sm_midi_t *m = sm_midi_open(NULL);                    /* /dev/midi0 */
sm_midi_note_on(m, 0, 60, 100);                       /* C4, vel 100 */
sm_midi_control_change(m, 0, 7, 96);                  /* volume */
sm_midi_close(m);
```

Apps can skip the library entirely and just `open("/dev/midi0")`.

## Test tools

- `bppmidi_test` — low-level register peek/poke via ioctl, for bringup
- `midi_send` / `midi_recv` — simple MIDI event generators/loggers,
  currently talk to the legacy `bppmidi_bitbang` userland daemon
  socket (`/tmp/bppmidi.sock`). Being migrated to `/dev/midi0`.
- `bppmidi_bitbang` — **legacy** userland bit-bang daemon; superseded
  by the in-kernel bit-banger in `bppmidi.c`. Kept for bringup on
  systems where the kernel driver isn't loaded.

## Hardware

The companion `sparc-midi-adapter` (DB-25 → 2× 5-pin DIN) passive
adapter provides MIDI OUT + MIDI IN with the optoisolator required by
the MIDI spec. Schematic in the `sparc-midi-adapter` repo.

## License

Same as the rest of the Sunstorm Project — see LICENSE (TBD).
