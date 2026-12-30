# morseR24

An Arduino sketch that converts text to Morse code and other formats, outputs to GPIO, and can transmit message to slave devices using an nRF24L01 radio.

It can store up to 4 different messages (selectable by jumpers), each containing up to 239 characters when entered via the serial monitor.

## Hardware requirements

This project was developed using the Arduino Nano V3, and a compatible board with integrated nRF24L01 radio.

Arduino Uno will work, but lacks support for PWM output.

## Software requirements

Install the RF24 library from TMRh20,Avamander version 1.4.7 or greater.

Install [GPIOUtils](https://github.com/topquark22/GPIOUtils) version 2.4.4 or greater.

The host-side [regression test harness](tests/README.md) can be run without Arduino hardware.

## Initialization

Upload **morse/morse.ino**. The sketch will work initially with Arduino factory settings (EEPROM set to all 0xFF). When a previously unused message bank is selected, it is initialized with an empty message and the default settings.

When upgrading an existing morseR24 installation, upload the new sketch without erasing the EEPROM. The existing layout is preserved, and valid messages and settings in all 4 banks are retained.

**Do not run eeprom_reset/eeprom_reset.ino when upgrading or changing message banks.** This utility deliberately erases the entire EEPROM, including all stored messages and settings. Use it only if you intend to start afresh (for example, when repurposing an Arduino with unrelated EEPROM contents). Back up any data you wish to keep before running it, then reupload **morse/morse.ino**.

## Wiring

The output pin is D5 and the inverted output is D3.

Many behaviours of the device are determined by jumper wirings to ground on various GPIO input pins. See below for the details of each of these. Jumper settings are only detected at setup (reset) of the Arduino.

Here are the descriptions of each pin. All INPUT_PULLUP pins are active-low according to the function described:

| Pin | mode         | function               |
|-----|--------------|------------------------|
| D2  | OUTPUT       | error/status signal    |
| D3  | OUTPUT       | inverted Morse signal  |
| D4  | INPUT_PULLUP | disable radio          |
| D5  | OUTPUT       | Morse signal (PWM)     |
| D6  | INPUT_PULLUP | code key switch        |
| D7  | OUTPUT       | secondary output \[note 2\]      |
| D8  | INPUT_PULLUP | slave (receiver) mode \[note 2\] |
| D9  | SPI          | CSN \[note 2\]         |
| D10 | SPI          | CE \[note 2\]          |
| D11 | SPI          | MOSI to external radio |
| D12 | SPI          | MISO to external radio |
| D13 | SPI          | SCK to external radio  |
| 3v3 | power        | to external radio      |
| A0  | INPUT_PULLUP | radio power, bit 1     |
| A1  | INPUT PULLUP | radio power, bit 0     |
| A2  | INPUT_PULLUP | radio channel select \[note 1\]  |
| A3  | INPUT_PULLUP | radio channel select \[note 1\]  |
| A4  | INPUT_PULLUP | device ID, bit 1       |
| A5  | INPUT_PULLUP | device ID, bit 0       |
| A6  | unused       |                        |
| A7  | INPUT        | sets PWM (Nano only)   |

\[note 1\]  see **channel setting** below

\[note 2\] There are at least two versions of integrated Nano + nRF24l01 boards out there. The one for which this project was built (and that we recommend) has CE on pin 10 and CSN on pin 9. The other one we've seen has **RF-NANO** printed on the board, and it uses pin 7 for CE and 8 for CSN. Boards using this pinout are not compatible with the circuit described here and are not supported by *morseR24*.


### PWM support and pin A7

Ensure that the board is set correctly at compile time.

On boards that support analog INPUT pin A7 (such as the Nano), we support PWM output on D5. The pulse width is controlled by the voltage on A7, and it is enabled by default. On boards (such as the Uno) that do not have this A7 input, it is disabled by default.

Support for A7 is detected at compile time depending on the characteristics of your board. On boards that do have it, PWM is enabled by default. If you do not want to use this feature, then either:

- (Recommended:) Physically wire A7 to +5V (neighbouring pin). If A7 is left floating, you will get erratic results, and a warning is printed to the serial console at run time.
- Define MORSER24_NO_PWM at compile time, by by editing `platform.local.txt` (in the same directory as `platform.txt`, typically `~/.arduino15/packages/arduino/hardware/avr/1.8.6/` for AVR boards) and adding `compiler.cpp.extra_flags=-DMORSER24_NO_PWM`

If using PWM, connect A7 to a voltage divider. Unlike jumper settings, the PWM duty can be adjusted without a device reset; a new setting takes effect on the next ON assertion.

### Code key switch

Connect pin D6 to ground via a normally-open pushbutton switch.

(Recommended:) Also connect D6 to ground via a 100nF (0.1 µF) ceramic capacitor. This provides hardware debouncing together with the Arduino's internal pullup resistor and Schmitt-trigger input feature. While keying, GPIOUtils also debounces subsequent key transitions in software (5 ms).

### Indicator LED

Connect a red LED from pin D2 via a current-limiting resistor to ground. This is used to indicate error and operating conditions (see below).

## Status signals (red LED)

This signal is available on D2.

Single or double 1/10 second blink following reset:
- If seen, the local radio was initialized successfully:
  1. single blink: Device is in master mode.
  2. double blink: Device is in slave mode.
- A successful standalone startup has no radio blink. A startup fault may also prevent these blinks.
- Successful radio initialization does not establish that another device can receive the transmissions.

Continuous fast blink (250 ms on, 250 ms off):
- Radio initialization, connection or data rate configuration failed.
- An initialized EEPROM bank contains an invalid dot duration, pause duration or follower setting.

Solid red:
- Slave mode is enabled and the radio is disabled. This is an unsupported configuration.
- The configured radio channel or device ID is invalid.

One-second red indication:
- On a running slave, a rejected radio packet or failed message reception asserts the error indication for one second, even if no further packet arrives. Repeated errors during the indication do not extend it. Failed message reception also pauses playback and preserves the previous committed message; the end of the indication does not resume playback.

Startup faults inhibit normal output and report the specific cause as a `FAULT:` message in the serial monitor. Correct the cause and reset the device; there is no automatic recovery from a startup fault.

A local transmit failure is reported as `Radio TX failed` in the serial monitor; it does not assert the status outputs or latch a fault.

Short blink during message display:
- Invalid character in the message. (**\*** will also be printed after the character in the serial monitor.)

## Secondary output

Pin D7 serves two functions: As a code output, and a status output. In most cases you would connect it to a buzzer, which helps to monitor the unit if (say) it is located in another room.

- As a code output, it is turned off normally. It is enabled and disabled using the '>' commands (see **message entry** below.) This setting is persisted to the EEPROM. This output does not use PWM.

- As a status output, pin D7 is activated along with D2 for startup faults and radio reception errors, overriding the follower setting. The radio startup blinks and invalid-character blinks use D2 only. This helps to alert on error conditions.

## Manual mode

Pressing and holding the pushbutton enters manual mode. The button will subsequently act as a code key for manual input.

In order to exit manual mode on the transmitter, you can reset it; but this will not resume message display on the receiver. To do this, either enter a new message, or use the '^' command to retransmit the message and restart display on the receiver.

## Radio configuration

If not using a radio, see **standalone mode** below.

### Channel setting

The nRF24L01 supports wireless channels 0-125. **morseR24** supports 4 channels, from 40 to 70 in increments of 10. The channel is specified using jumpers on pins A2, A3. If none of these are wired to ground, the channel defaults to 70.

Wiring chart:
| A2  | A3  | radio channel |
|-----|-----|---------------|
| -   | -   | 70            |
| GND | -   | 60            |
| -   | GND | 50            |
| GND | GND | 40            |

A utility **freqmon/freqmon.ino** is included to identify channels with potential interference.

### Device ID setting

Configured by jumpers on pins A4, A5. This selects both:
- The nRF24L01 radio transmit ID
- The message/settings bank in use (see **message entry** for more details)

### Power setting

The radio power is set by jumpers on pins A0, A1.

| A0  | A1  | radio power |
|-----|-----|-------------|
| -   | -   | MAX         |
| -   | GND | HIGH        |
| GND | -   | LOW         |
| GND | GND | MIN         |

For external radio modules, start with LOW (A0 grounded, A1 open) and increase
the power only if needed. Reset the device after changing the jumpers.

In a hardware test on 2026-12-30, using a Nano with an external radio as the
master and an integrated Nano + nRF24L01 board as the slave, an alternating
20-packet A/B startup test gave the following results with the standalone
receiver sketch:

| Master power | Unique packets received |
|--------------|-------------------------|
| MAX          | 8/20 (40%)              |
| LOW          | 20/20 (100%)            |

At MAX, both transmission buffer paths received 4/10 packets. At LOW, both
received 10/10 (with one additional reception of packet 1). The original v7
PHASE3 firmware was then restored on both devices, and the ^1 and ^0 commands
worked at LOW without any firmware modifications. These are observations
from one hardware setup, not a general specification for all radios.
An earlier device ID mismatch caused by A5 was corrected before these
tests. No external decoupling capacitor was fitted to the master's radio;
insufficient supply decoupling is suspected, but the electrical cause was
not conclusively established. A successful local TX result does not prove
that the slave received the packet.

For an external radio, it is recommended to add a 10 µF capacitor across
the module's 3.3 V supply and GND, as close to the module as possible, with
a 100 nF ceramic capacitor in parallel if practical. See the
[RF24 troubleshooting guide](https://nrf24.github.io/RF24/md_COMMON__ISSUES.html).
On a classic Nano, the 3v3 pin is not adjacent to a GND pin, and a plugboard
layout may leave no convenient nearby holes for the capacitor. If possible,
fit the capacitor at the external radio's power connections or on its supply
adapter instead. Do not use the adjacent REF (AREF) pin as ground; it is the
ADC reference and grounding it can interfere with analog measurements or
damage the device. Observe the polarity of polarized capacitors and install
them with power disconnected.

## Standalone mode

If not using a radio:

- Wire pin D4 to ground
- Leave pin D8 unconnected
- Refer to **message entry** below.
                                                                                                                             
## Master (transmitter) mode

For master mode, leave pin D8 unconnected.

Simply starting or resetting the master will *not* initiate a transmission and does not update the message displayed by the slave, *even though the master may be actively displaying a message.* So it is possible for the two devices to be out-of-sync.

### Message entry

It is possible to store up to 4 messages. The message bank in use is determined by the device ID setting on pins A4, A5.

Connect to computer via USB.

To transmit (synchronize) the current message from the master to the slave, use the **^** command.

Set the serial monitor to send a line ending (LF, CR or CRLF). The "No line ending" setting is not supported.

To enter a new message, input text in the serial monitor console. The maximum message length for new serial input is 239 characters (239 data bytes plus a terminating zero byte in EEPROM). Existing valid legacy messages occupying all 240 bytes of the message area are still supported. It accepts multiple lines and concatenates them together. A text line longer than 63 characters is truncated to its first 63 characters, with a warning; the remaining characters on that line are discarded. Overlong commands are rejected. If the message reaches 239 characters, any excess text is discarded with a capacity warning; further nonempty lines are ignored. The retained message is displayed followed by a '<' symbol. Enter a blank line to commit the message, including when it is full. If a blank line is the first line of entry (including after an input error has restarted entry), it clears the stored message and exits the editor.

The following in-line characters will cause the text to be interpreted in several different ways:

- Morse code (the default, or preceded by an underscore **_** )
- Unary (using the **#** character). For example, **#314159**
- Hexadecimal (using the **$** character). For example, **$600DF00D**
- Chess coordinates (using the **%** character). For example, **%e2e4 e7e5**

You can change these in-line modifiers mid-text.

### Manual control

The following commands entered on the serial monitor allow manual control of the output pins, without erasing the current message:

- **^0** turns the GPIO output D5 off, and inverted D3 on
- **^1** turns the GPIO output D5 on, and inverted D3 off
- **^**  wait the configured inter-message pause, sync slave with master and resume display (an empty message synchronizes immediately)

(To resume display on the slave without retransmitting the message, you must reset the slave.)

### Secondary output control

The following commands allow control of data output to pin D7. This is initially disabled; but if enabled, it provides another copy of the Morse output. This is useful, for instance, using a buzzer in another room for troubleshooting.

- **>0** turns output follower off
- **>1** turns output follower on

This setting is persisted in the EEPROM and will persist over a device reset. Changing it does not restart the message on either device.

### Change timings

The timings can be changed using the "star commands." For example:

- **\*s100** changes the dot length to 100 ms
- **\*p3000** changes the inter-message pause to 3000 ms

Timing values are specified in whole milliseconds. The default dot duration is 100 ms and the default inter-message pause is 3000 ms.

For new timing settings:

- The dot duration must be positive.
- The inter-message pause must be at least 10 times the dot duration and no greater than 86,400,000 ms (one day), inclusive.
- Each proposed change is validated against the other current timing setting. Out-of-range or overflowing values are rejected without changing or saving the settings.

Accepted settings are saved to EEPROM and, in master mode, transmitted to the slave. If message playback is active, a speed or pause change restarts it from the beginning after the resulting inter-message pause; changing a timing setting does not by itself resume a suspended message. The slave validates the received value against its own current timing settings. A rejected command on the master is not transmitted. Previously stored, usable legacy timings are retained even if they fall outside the limits for new settings.

## Slave (receiver) mode

For slave mode, wire pin D8 to ground.

The serial monitor will display the characters as they are output, as well as any speed and pause timing changes.

## Example use cases

### Tone generator

Here, an LM555 timer in astable mode generates a tone that is sent to a mono audio jack. The output on pin D5 is sent to pin 4 (active low reset) of the LM555 to modulate the signal. This example uses a Nano V3 (compatible) with external radio connected to the SPI bus. This circuit can be used in master mode (with or without radio) or slave mode.

![Tone generator](audio-board.jpg)

### External device control

This example uses an integrated Nano V3 + nRF24L01 board. It is configured as a slave. Here, the output D5 (green) drives the gate of an IRF540N MOSFET in open drain configuration, that can then be used to control an external circuit. The 3-terminal connector provides access to the MOSFET drain (brown), unregulated power from the barrel jack (orange), and GND.

![MOSFET board](mosfet-board-IRF540N.jpg)

Similarly, the inverted output D3 could be used to drive a P-channel MOSFET such as the IRF9540.

### Auxiliary control

By utilizing test mode, a device *A* running *morseR24* can be used as an auxiliary radio from a secondary device *B* running different code. See [aux](aux/) for a simple example.
