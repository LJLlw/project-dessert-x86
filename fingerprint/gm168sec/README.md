# Goodix 27c6:533c (Dell XPS 13 9310)

This reader does not compare fingers itself, as our other readers do. It sends encrypted pictures over USB, and the computer compares them. So
it has a service of its own, `usb/dessert_fp_533c`; `usb/hook.sh` starts it when the reader is there.

**It has never run with a real reader.** What is tested, without one, is the protocol, the encryption against OpenSSL, and the matcher with
drawn fingers (`build.sh`). How well real fingers are told apart is not known.

| | |
|---|---|
| `dessert_fp_533c.c`, `_policy.h`, `fp_log.h` | Android's side: the fingerprint service |
| `gm168sec_hal.h`, `gm168sec_config.h` | the reader's side: USB, TLS, calibration, pictures, stored fingers |
| `matcher.c` | from there to Milan |
| `milan/` | Milan, the matcher of goodix53x5-libfprint |
| `glib/glib.h` | the little of GLib that Milan uses; Android has none |
| `test.c`, `build.sh` | `build.sh` tests, `build.sh android` builds the service |

## What to look for in the log (`fingerprint.txt` in the logs of a start)

- `533c: firmware GF5288_GM168SEC_APP_13016`: the firmware this was written for. Another one may use other commands.
- `533c: chip id 0x00220ca1`
- `533c: sensor PSK hash is not the held PSK's hash`: the reader has another key than the one from the factory (32 zero bytes), for example
  from Windows. The service never writes a key, so it ends there.
- `claim interface 0 failed`: the kernel's `cdc_acm` still holds the reader. `hook.sh` takes it away before the service starts.

One touch has to give one answer. Several `onAuthenticationFailed` in a second mean that the service did not wait for the finger to go; Android
then locks fingerprints for 30 seconds.

Fingers are stored as Milan makes them in `/data/vendor/crosfp/dessert_fp/tpl-*.bin`. The reader keeps nothing.

## Where it comes from

The protocol and Milan are from [goodix53x5-libfprint](https://github.com/seaweeduk/goodix53x5-libfprint), pull request 334 (commit 52584a5),
LGPL-2.1 or later, like everything here that has no other notice (`dessert_fp_533c.c`, `_policy.h` and `fp_log.h` are Apache-2.0). kanaan360 brought it to Android. In `milan/`, these places differ from the
original and say so:

- `match/policy.c`, `match/candidate.c`: a note about the licence, which was missing there;
- `print.c`, `print.h`: without the functions that pack a finger for libfprint;
- `template/codec.c`: the CRC-32 from zlib in place of libdeflate, which is the same sum;
- `enrollment/template.c`, `match/info.c`, `match/lifecycle.c`, `match/study.c`: without libfprint headers that they did not use.
