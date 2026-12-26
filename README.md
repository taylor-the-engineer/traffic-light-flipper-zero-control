# Stoplight

Stoplight is a Flipper Zero app that replaces the remote for a HOMIER decorative traffic light. It sends the lamp's 433.92 MHz remote codes from the Flipper's built-in radio, so you can step through the lights by hand or let the app run them on a timer.

The app is for a novelty lamp that you own. It does not control real traffic signals, and it must not be used to try. Read [Radio rules](#radio-rules) before you transmit: the timed modes do not fit the usual US rule for remote controls.

## Controls

Turn all the lights off before opening the app. Each code toggles one light and the lamp never reports back, so the app has to assume a starting state of all off.

| Button | Action |
| --- | --- |
| OK | Start or stop the selected mode |
| Left / Right | Change mode |
| Up | Stop the mode and step to the next light |
| Down | Send the all on/off code |
| Back | Turn off the current light and exit |

| Mode | Timing |
| --- | --- |
| Cycle | Green 5 s, yellow 3 s, red 5 s, repeating |
| Yellow Blink | 0.5 s on, 0.5 s off |
| Slow Blink | 1 s on, 1 s off |

When you step to yellow with Up, the app moves on to red by itself after 3 s.

If the screen and the lamp disagree, exit the app, turn every light off with the original remote, and open the app again. The Down button also toggles, so the screen shows "All off" after either press.

## Building

The app builds with [uFBT](https://github.com/flipperdevices/flipperzero-ufbt), Flipper's tool for compiling a single app without the full firmware source. You need Python 3 and Git. The first build downloads the Flipper SDK and an ARM compiler, so it takes longer than later ones.

Install uFBT on Linux or macOS:

```bash
python3 -m pip install --upgrade ufbt
```

On Windows:

```powershell
py -m pip install --upgrade ufbt
```

If Linux refuses with an "externally managed environment" error, install it in a virtual environment or with `pipx install ufbt`.

Get the source and compile it:

```bash
git clone https://github.com/taylor-the-engineer/traffic-light-flipper-zero-control.git
cd traffic-light-flipper-zero-control
ufbt
```

The compiled app is `dist/stoplight.fap`.

A `.fap` is tied to the firmware API it was built against. The code was last checked against official release firmware 1.5.1 (target 7, API 88.2). If the Flipper reports an API mismatch, update its firmware, refresh the SDK, and build again:

```bash
ufbt update --channel=release
ufbt
```

Third-party firmware can have a different API and may need its own SDK.

## Installing on the Flipper Zero

The Flipper needs a microSD card.

### Over USB with uFBT

Connect the Flipper by USB, unlock it, and close qFlipper, which otherwise holds the serial port. Then run this from the project folder:

```bash
ufbt launch
```

This builds the app, copies it to the SD card, and starts it.

### With qFlipper

1. Connect the Flipper by USB and open [qFlipper](https://flipper.net/pages/downloads).
2. Open the file manager and go to `SD Card/apps/Sub-GHz`. Create the `Sub-GHz` folder if it is missing.
3. Drag `dist/stoplight.fap` into that folder.

You can also copy the file to `apps/Sub-GHz` with a card reader. Unmount the SD card in the Flipper's settings before removing it.

On the Flipper, open **Apps > Sub-GHz > Stoplight**.

## Matching a different remote

The codes in `stoplight.c` came from one lamp, and another unit may use different ones. To check yours, open **Sub-GHz > Read** on the Flipper, set it to 433.92 MHz with AM650 modulation, and press each button on the original remote. The remote should decode as Princeton, 24 bit. Copy each key into the settings at the top of `stoplight.c`:

| Setting | Meaning | Default |
| --- | --- | --- |
| `GREEN_CODE` | Green toggle | `0x551578` |
| `YELLOW_CODE` | Yellow toggle | `0x551579` |
| `RED_CODE` | Red toggle | `0x551572` |
| `ALL_CODE` | All on/off | `0x551571` |
| `TE_US` | Shortest pulse, in microseconds | `308` |
| `FRAMES` | Copies sent of each code | `5` |

The light timings are in the same block. Rebuild after any change.

## Radio rules

This is a plain-language summary checked in December 2026, not legal advice. Rules differ by country and change, and the person pressing the button is responsible for following them.

### What the app transmits

The app sends on-off keyed bursts at 433.92 MHz. One code, repeated five times with its gaps, lasts about 0.23 s. Changing from one light to another sends two codes and lasts about 0.46 s. Measured as total burst length including the gaps, that works out to:

| Mode | Share of time in a burst |
| --- | --- |
| Cycle | about 11% |
| Slow Blink | about 23% |
| Yellow Blink | about 46% |

These figures are calculated from the code timings. Radiated power and field strength have not been measured.

### United States

Low-power devices operate without an individual license under [47 CFR Part 15](https://www.ecfr.gov/current/title-47/chapter-I/subchapter-A/part-15). A device that does not meet Part 15 needs a license or another exemption (§ 15.1). Two sections matter most here.

[§ 15.231](https://www.ecfr.gov/current/title-47/section-15.231) covers remote controls in this part of the spectrum:

- Paragraph (a) allows control signals such as those from remote switches. A manual transmitter must stop within 5 s of the button being released, and an automatic one within 5 s of starting.
- Paragraph (a) does not permit the radio control of toys, or periodic transmissions at regular predetermined intervals.
- Paragraph (e) allows periodic transmission at a lower field strength, but each transmission can last at most 1 s. The silence after it must be at least 30 times the transmission length and never less than 10 s.
- Both paragraphs set field strength limits.

**All three timed modes transmit at regular intervals, which paragraph (a) does not permit, and none of them leaves the 10 s of silence that paragraph (e) requires.** Do not assume they are lawful to use over the air in the US. Stepping by hand is closer to what paragraph (a) describes, but that is not a finding that it complies, and the automatic change from yellow to red is still a timed transmission.

[§ 15.5](https://www.ecfr.gov/current/title-47/section-15.5) applies to every Part 15 device. You may not cause harmful interference, you must accept interference from others, and you must stop transmitting if the FCC tells you the device is causing harmful interference. Separately, [47 U.S.C. § 333](https://www.law.cornell.edu/uscode/text/47/333) prohibits willful or malicious interference with licensed or government radio communications.

The 433 MHz range is also part of the 70 cm amateur band. An amateur license does not make this app's use acceptable by default, because amateur operation has its own rules, including station identification.

### Europe and the United Kingdom

Many European countries allow short-range devices from 433.05 to 434.79 MHz without an individual license. The common limit, from [CEPT Recommendation 70-03](https://docdb.cept.org/document/845), is 10 mW effective radiated power with a duty cycle of up to 10%. National rules decide what applies, so check with your regulator, which is [Ofcom](https://www.ofcom.org.uk/spectrum/radio-equipment/short-range-devices) in the UK. By the burst lengths above, all three timed modes can exceed 10%.

### Everywhere else

Check with your national radio regulator before transmitting. The band, the power limit and the permitted uses all vary, and some countries do not allow this band for remote controls.

### The Flipper's region lock

Official firmware blocks transmission on frequencies that are [not allowed in the Flipper's region](https://docs.flipper.net/zero/sub-ghz/frequencies). The app shows "TX blocked: region" when a transmission is refused. The lock checks only the frequency. It does not check duty cycle, timing or purpose, so a transmission that goes through is not proof that it is legal. Do not bypass the lock.

### Safe use

- Transmit only to a lamp you own or have permission to control.
- Never transmit at real traffic signals, vehicles, gates, alarms, or medical or safety equipment.
- Stop at once if anything nearby misbehaves while the app is transmitting.

## Disclaimer

THIS SOFTWARE IS PROVIDED "AS IS" AND "AS AVAILABLE", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING ANY WARRANTY OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE, NON-INFRINGEMENT, OR COMPLIANCE WITH ANY RADIO REGULATION.

You use this software at your own risk. You are solely responsible for how you build, change, install and use it, and for complying with every law that applies where you transmit, including rules on frequency, power, duty cycle, interference and equipment authorization.

TO THE MAXIMUM EXTENT PERMITTED BY LAW, THE AUTHOR, DANISKA ENGINEERING AND ANY CONTRIBUTORS ARE NOT LIABLE FOR ANY CLAIM, DAMAGES, LOSS, INJURY, FINE, PENALTY, EQUIPMENT DAMAGE, RADIO INTERFERENCE OR OTHER LIABILITY ARISING FROM THIS SOFTWARE OR ITS USE OR MISUSE, WHETHER IN CONTRACT, TORT (INCLUDING NEGLIGENCE) OR OTHERWISE, EVEN IF ADVISED THAT IT WAS POSSIBLE.

Nothing in this repository is legal advice or permission to transmit. If you do not accept these terms, do not use the software.

This is an independent project. It is not affiliated with or endorsed by HOMIER or Flipper Devices Inc. Product names belong to their owners.
