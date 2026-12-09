# sparcmidi testing

| Test | What it covers |
| --- | --- |
| [Package smoke test](recipes/sparc-midi/test.sh) | On Solaris 7 after installing `SSTspmi`, checks SPARC ELF library and relocatable driver, headers, library symlinks, and installed hardware files. |
| [Installed MIDI output test](tests/midi-output-smoke.c) | Opens `/dev/midi0` through the installed library and sends one note-on and note-off. |
| `make test` and [`bppmidi_test`](bppmidi_test.c) | Builds the register-level test. Run it on a target Solaris workstation as root for ioctl and register bring-up. |
| [`midi_send`](midi_send.c), [`midi_recv`](midi_recv.c), and [`bppmidi_bitbang`](bppmidi_bitbang.c) | Exercise the Unix socket tools at `/tmp/bppmidi.sock`. Build these with `make userland`. |
| Driver binding and device links | After package installation on a physical Sun workstation, confirm the `SUNW,bpp` binding and the `/dev/bppmidi0` and `/dev/midi0` links. Check removal on a test system. |
| Physical MIDI IN, OUT, and THRU | Send a known note-on and note-off to a connected synth through the raw device. Send input from a controller and compare captured bytes. Compare THRU against the incoming bytes. |

The [first Sunstorm release](https://github.com/Sunstorm-Project/sparcmidi/releases/tag/sunstorm-1.1.1)
installed on an emulated SPARCstation 4 running Solaris 7. The package
smoke test passed, both raw MIDI links resolved to the `SUNW,bpp` driver,
and the installed library passed the note-on and note-off test. To
repeat that test on a target with `SSTspmi` installed, run this from the
repository root using the native GCC:

```sh
gcc -I/opt/sst/include -L/opt/sst/lib -Wl,-R,/opt/sst/lib \
    -o midi-output-smoke tests/midi-output-smoke.c -lsparc_midi
./midi-output-smoke
```

The driver and adapter are already in use on a physical SPARC workstation.
Electrical timing, MIDI IN and THRU, and audible output are separate
hardware checks.

The adapter still needs electrical qualification. Check MIDI IN polarity against the [MIDI electrical specification](https://midi.org/wp-content/uploads/wpforo/default_attachments/1709416667-ca33-MIDI-10-Electrical-Specification-Update.pdf#page=3) before connecting external equipment.
