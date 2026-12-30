# morseR24 v7 — Non-blocking Message Playback Engine

Status: agreed detailed design; no v7 playback implementation
Parent design: [V7.md](V7.md), especially sections 3.3, 4, 5 and 6.
Development branch: `v7`

## 1. Scope and requirements

This document specifies the engine that converts a committed text message into a sequence of timed logical marks and spaces. It replaces the blocking `displayMessage()`, `displayMorse()`, `displayHex()`, `displayUnary()`, `displayChess()` and `beep()` execution model without changing the message-entry interface or the stored message format.

The engine shall:

- Generate Morse, hexadecimal, unary and chess-coordinate output without blocking playback, including while a mark, gap or inter-message pause is in progress.
- Return promptly from every service call so that the rest of the application can service serial input, RF24, the code key, PWM and status.
- Stream one character/element at a time rather than expanding a whole message into a pulse list.
- Repeat the committed message with the configured pause, unless disabled or interrupted by the application controller.
- Support immediate cancellation, clean restart, and safe deassertion of the output. Cancellation never waits for a current mark or pause to finish.
- Use GPIOUtils 2.4.4 or later, particularly its `OneShotEvent` timing utility.
- Correct the existing Morse word gap (11 dot durations instead of seven). Preserve the existing custom encoding formats and their intentional timing.
- Operate within the flash and SRAM constraints of the classic Nano/Uno.
- Preserve **HW-01** (existing wiring), **SER-01** (USB text input and commands), and **EE-01** (existing EEPROM layout and data). This design neither changes the user interface nor introduces new persistent settings.

Playback applies identically in standalone, master and slave roles. Radio transport, the remote manual-control timeout, editing, EEPROM persistence and GPIO/PWM arbitration are not the engine's responsibility. Rare message updates and speed/pause setting changes are explicit exceptions to uninterrupted output timing. The application controller may cancel playback at any point during local entry, radio transfer, replacement or a validated timing change and restart from the beginning of the appropriate message with the current settings after completion (after a full inter-message pause for a timing change); there is no requirement for a seamless handover, saved playback position or timing compensation during the update. Rare synchronous EEPROM saves remain an allowed exception to normal cooperative execution; stop playback before a long message save.

## 2. Separation of responsibilities

```mermaid
flowchart TD
    APP[Application / mode controller]
    MSG[Immutable committed message + timing settings]
    ENC[Streaming encoder / character cursor]
    ENGINE[Playback state machine]
    TIMER[GPIOUtils OneShotEvent]
    OUT[Central output controller]
    STATUS[Status indication and bounded diagnostics]
    APP -->|start, cancel, restart| ENGINE
    MSG --> ENC
    ENC -->|next logical phase| ENGINE
    ENGINE -->|arm, poll, reset| TIMER
    TIMER -->|elapsed| ENGINE
    ENGINE -->|logical mark or space| APP
    APP --> OUT
    ENGINE -->|character / invalid-character / cycle events| STATUS
```

| Component | Ownership |
|-----------|-----------|
| Message Store | Owns the committed message buffer, length, bank and settings. The active buffer remains stable while playback references it. |
| Encoder | Owns interpretation mode, character/element cursor and gap rules. It returns logical mark/space descriptions, without reading a clock or driving hardware. |
| Playback Engine | Owns the playback state, phase timer, repeat state, current timing snapshot and cancellation. It requests logical output and reports bounded events. |
| Application Controller | Decides when to start, stop, restart or replace playback. Arbitrates playback against manual requests, faults and message transactions. |
| Output Controller | Owns D5, D3, D7 and appropriate status outputs. Applies the requested logical state, PWM and follower policy. Only this controller touches output pins. |

These ownership boundaries need not correspond to a separate C++ class for every row. Use the simplest allocation-free implementation that preserves the separation. The encoder can be an independently testable cursor within the playback engine; the same engine is shared by all device roles.

### 2.1 Message ownership

The engine borrows a read-only view of the committed message: a pointer and explicit bounded length. It does not allocate or copy the entire message, does not inspect EEPROM directly, and does not read nor modify the staging buffer used by editing or reception.

The application controller cancels playback when a message update begins, discarding the cursor. Once the update completes, the controller can start playback of the validated committed message from the beginning. No playback-specific buffering, synchronization or partial-character resumption is needed during updates. The separate staging storage serves message validation and recovery, not uninterrupted playback; a failed transfer or edit must not introduce a partial message into this engine. A failed or incomplete radio reception leaves the committed message intact and playback suspended, not automatically restarted.

The legacy message-entry capacity remains 239 characters plus a terminator. The existing EEPROM reader can read up to 240 bytes from the message area; preserve its bounded legacy-reading behavior as specified in EE-01. Reserve an in-RAM terminator if required by the message store, but the playback cursor shall use the explicit supplied length and never read beyond it or scan into the settings region. Handle an unexpected embedded NUL safely; valid messages supplied by the store never contain one as data.

### 2.2 Conceptual engine interface

The following names describe operations and contracts, not a finalized header or implementation:

| Operation | Contract |
|-----------|----------|
| Initialize | Initialize the one-shot timer and engine state. No active playback, no signal request other than OFF. |
| Start(message, length, timings) | Bind the committed view and a validated timing snapshot, reset cursor and mode to Morse, enable repeated playback, and leave the engine ready to prepare its first phase. Return promptly. |
| Service | Advance a bounded amount of work, apply any due logical output transition through the approved output path, and return immediately. Call frequently from the main loop. |
| Cancel / suspend | Reset the timer, discard pending phase and character state, request OFF immediately while playback owns the output, and enter a state that cannot request another mark. Idempotent. |
| Restart | Cancel and start from the beginning of the current committed message with the current validated timings, entering MESSAGE_PAUSE first for the full configured P after explicit resume or a timing change. No resume of a partially emitted character. |
| Query state | Report whether playback is active, idle, paused or suspended; expose the logical requested signal and, if needed, cursor/phase for diagnostics. Do not cause hardware side effects. |

Start/restart and cancel are application events, not responses to arbitrary bytes waiting on a serial or radio interface. The engine never decides whether a packet is relevant or whether a remote command is authorized. It emits logical ON/OFF to an output arbitration path; when suspended, it must never repeatedly assert OFF over an unrelated manual output.

## 3. Streaming encoding model

### 3.1 Units and terminology

Use `T` for the configured dot duration in milliseconds and `P` for the configured inter-message pause in milliseconds. The default values remain T = 100 ms and P = 3000 ms. In the following tables:

- A dot is a logical ON mark of duration T.
- A dash is a logical ON mark of duration 3T.
- A silence is a logical OFF duration.
- The inter-element gap is always T within a character's mark sequence.
- The **trailing gap** is the total silence after the last mark of a character, not an additional delay on top of an automatically emitted T after that mark.

This last distinction is important: the old `beep()` function emitted a mark followed by T of silence, then individual encoders added their own delays. The new engine has a single owner for all interval lengths. It must not unconditionally add an extra T to the trailing gaps below.

The encoder produces a bounded stream of logical timed phases:

| Phase kind | Meaning |
|------------|---------|
| MARK | Logical ON for one or three dot units. |
| SPACE | Logical OFF for a specified positive number of dot units. |
| MESSAGE_PAUSE | Logical OFF for P milliseconds; handled by the playback state machine, not by the character encoding table. |

An interpretation modifier produces no timed phase. Invalid characters generate a silence phase and a diagnostic event. A space produces silence only. Events such as character consumption and mode changes are distinct from signal phases.

### 3.2 Interpretation modes and modifiers

Every message cycle starts in MORSE mode, regardless of the last interpretation mode used during the previous cycle.

| Modifier | New mode |
|----------|----------|
| `_` | MORSE |
| `$` | HEXADECIMAL |
| `#` | UNARY |
| `%` | CHESS |

These are the existing modifiers and remain valid at any position in a message. A modifier itself generates no mark, no artificial gap and no output-level change. Its effect is on subsequent characters. Consecutive modifiers are accepted, with the last modifier determining the current interpretation. A modifier does not reset a previously scheduled trailing gap or truncate an active sequence. Although underscore has a Morse code representation, morseR24 reserves `_` for switching to Morse mode; encoding a literal underscore is intentionally unsupported.

Do not add escape syntax, new accepted characters, mode-specific command-line settings or new USB commands as part of this engine. Case folding for the supported ASCII letters is internal to encoding; retain the original message bytes for persistence and diagnostics.

### 3.3 Character representation and bounded cursor

The proposed encoder comprises a message offset, current interpretation mode, current character's compact pattern or count, current element index, and the small amount of gap state described below.

For Morse, use a flash-resident table (for AVR, `PROGMEM` or its appropriate accessor) of at most 41 entries: 26 letters, ten digits and the five supported punctuation characters. Each entry can hold a mark count (up to six) and a packed bit pattern (one bit per dot/dash). For definiteness, bit 0 means dot and bit 1 means dash; if a pattern has n marks, consume bit n-1 first and bit 0 last. A two-byte entry is sufficient. Verify the whole table against the existing supported alphabet before implementation.

For the custom modes:

- Hex: the 4-bit value itself is the pattern, most significant bit first.
- Unary and chess: a repeat count is sufficient, with the special zero case in unary represented by one dash.
- An iterator emits one mark, then one intervening space if another mark remains, then the mode-specific trailing gap.

A bounded cursor needs no array of expanded dots/dashes, even for long unary or chess sequences. It does not scan a complete message in one tick. Each preparation operation consumes at most one byte or returns the next phase for the current byte. Zero-time modifiers can be consumed over successive main-loop calls, with an optional small fixed batch budget if measurement justifies it. Do not loop over a run of 240 modifiers in a time-critical service call.

## 4. Exact timing rules

### 4.1 Summary of the legacy encoding conventions

The following are the total gaps derived from the v6-era implementation on the v7 baseline, excluding P. They define the intended compatibility of the new custom modes.

| Mode | Valid data characters | Mark sequence | Intra-character gap | Trailing gap | Literal space |
|------|-----------------------|---------------|---------------------|--------------|---------------|
| Morse | A–Z, a–z, 0–9, period, comma, question mark, slash, at sign | International Morse for the supported subset | T | 3T | See section 4.2 (correct word gap) |
| Hexadecimal | 0–9, A–F, a–f | Four bits, MSB first: zero dot, one dash | T | 7T | Extra 6T |
| Unary | 0–9 | n dots for n = 1–9; one dash for 0 | T | 3T | Extra 6T |
| Chess file | A–H, a–h | 1–8 dots | T | 4T | Extra 12T |
| Chess rank | 1–8 | 1–8 dots | T | 7T | Extra 12T |

A literal space in a custom mode adds its silence to the preceding character's existing trailing gap; it is not a replacement word-gap rule. For example, two hexadecimal digits without a space have 7T of silence between marks from different digits, and a literal space between them gives 13T.

### 4.2 Morse timing

International Morse uses T inside a letter, 3T between letters and 7T between words. The existing source correctly emits the first two; its implementation adds 8T for a literal space after the preceding character has already contributed 3T. The total is therefore 11T. This design corrects the total to 7T.

Agreed simple streaming gap policy:

1. Emit a trailing gap of 3T after every completed valid Morse data character.
2. If the next effective item is the first Morse-mode space following that Morse data character, add 4T, giving a nominal combined silence of 7T. Zero-time modifiers do not invalidate this eligibility.
3. Treat the resulting adjacent OFF intervals as a single continuous silence at the pins; do not toggle ON or generate a diagnostic pulse on the primary output between them.
4. Leading Morse-mode spaces, and Morse-mode spaces not eligible for the above extension (including additional consecutive spaces), each contribute 7T of silence. This preserves explicit additional whitespace as an intentional delay rather than silently deleting it. Thus two Morse spaces between letters give a nominal 14T total.
5. The eligibility flag is reset after the first space extension, a non-Morse timed item, an invalid character, or message-cycle restart. A mode modifier itself contributes no time and does not change the flag.
6. If a space in a custom mode follows a Morse character, apply the custom space rule, not the Morse extension. If a Morse space follows a non-Morse data character, keep that character's existing trailing gap and add the standalone 7T Morse space.

FR-13 mandates the ordinary one-space inter-word correction. The agreed leading, repeated, trailing and mixed-mode space policy above avoids implicitly changing the serial input or collapsing deliberate spaces. There is no need for a full-message lookahead pass.

For example, the nominal timeline for `E E` is:

```
ON T | OFF 3T + 4T (continuous OFF) | ON T | OFF 3T + P
```

The implementation may coalesce adjacent silence phases if it can do so with bounded work and equivalent timing. Otherwise two contiguous silence phases are sufficient: the output remains OFF, and their nominal durations sum to seven dot units. Test the aggregate silence including scheduling latency, not only the individual phase timers.

### 4.3 Hexadecimal mode

For `$5`, the nibble is binary 0101 and emits dot, dash, dot, dash:

```
ON T | OFF T | ON 3T | OFF T | ON T | OFF T | ON 3T | OFF 7T
```

Convert lowercase a–f using the normalized uppercase character when calculating the numeric nibble. This corrects the existing `ascToHex()` arithmetic defect, although the old output happened to be correct for lowercase because only the low four bits were used.

After the last bit, emit one 7T trailing gap. Spaces are 6T extra silence. There is no Morse word-gap rule in hexadecimal mode.

### 4.4 Unary mode

For `#20`, the first digit emits two dots and the second emits one dash:

```
ON T | OFF T | ON T | OFF 3T | ON 3T | OFF 3T
```

Digits 1–9 emit exactly that many dots with T between them. Zero emits a single dash. The trailing gap is 3T. Spaces are 6T extra silence.

### 4.5 Chess-coordinate mode

Files a–h and ranks 1–8 each emit the corresponding number of dots (a/A = 1, h/H = 8). A file uses a 4T trailing gap and a rank uses a 7T trailing gap. A literal space is 12T extra silence.

For `%e2e4` the encoded data characters are:

| Character | Mark count | Gap before following data character |
|-----------|------------|-------------------------------------|
| e | 5 dots | 4T |
| 2 | 2 dots | 7T |
| e | 5 dots | 4T |
| 4 | 4 dots | 7T, then P at message end |

Do not introduce a chess-move grammar; the current format interprets each supported character independently. Commas are invalid in chess mode and produce the ordinary invalid-character diagnostic. The unreachable comma branch in the legacy implementation was removed on v7; do not add comma support.

### 4.6 Invalid characters

Valid messages may contain characters unsupported in their current interpretation mode. Do not silently discard them or introduce a new text-input rejection rule; the existing behavior is to print the character followed by an asterisk, blink the error LED and continue.

The existing code performs a T-duration red blink followed by 2T of silence, then the mode's additional post-character delay, except in chess mode. Preserve the corresponding nominal durations:

| Mode | Invalid-character silence | Status |
|------|---------------------------|--------|
| Morse | 5T (3T + 2T) | Invalid-character event, blink D2 for T |
| Hexadecimal | 9T (3T + 6T) | Same |
| Unary | 5T (3T + 2T) | Same |
| Chess | 3T | Same |

The primary logical signal remains OFF throughout. Do not call the old blocking `blinkRedLED()` from the encoder. Send a status event to the application's status/output controller, which owns the non-blocking blink and follower arbitration. The playback engine is not responsible for physical status pins or a second timer.

An invalid-character event must not reset a radio transaction, halt the MCU or alter the stored message. After its silence interval expires, continue with the next byte in the current interpretation mode.

### 4.7 Message repetition and empty input

As in the existing firmware, P is the **additional** silence after all phases of the message, including its last data character's trailing gap. Do not reinterpret P as a total last-mark-to-next-mark interval or silently subtract the trailing gap.

At the end of a complete message, output remains OFF, enter MESSAGE_PAUSE for P, then reset the cursor and interpretation to Morse and play again. For a one-character Morse message `E`, the interval from the first mark's falling edge to the next rising edge is nominally 3T + P.

An empty committed message is IDLE and stays OFF; it does not repeatedly arm pauses or print empty messages. A nonempty message consisting entirely of modifiers, spaces or invalid characters may produce no marks. It still advances in bounded steps and, on reaching the end, observes P before repeating. It must never enter a tight unbounded loop looking for a mark.

## 5. Playback state machine

### 5.1 States

| State | Logical signal | Timer | Meaning |
|-------|----------------|-------|---------|
| IDLE | OFF | Reset | Not playing, or active message is empty. |
| PREPARE | OFF | Reset | Obtain the next phase from the bounded cursor. |
| MARK | ON | Armed | A dot or dash is active, with a defined duration. |
| SPACE | OFF | Armed | Intra-element, trailing, literal-space or invalid-character silence. |
| MESSAGE_PAUSE | OFF | Armed | A complete message has finished, an explicit resume was requested, or a validated timing change has been saved; start the next full message after P. |
| SUSPENDED | Not an output owner | Reset | Cancelled/disabled. Application controller owns the output and must explicitly start playback again. |

```mermaid
stateDiagram-v2
    [*] --> IDLE
    IDLE --> PREPARE: start nonempty message
    PREPARE --> PREPARE: consume zero-time modifier
    PREPARE --> MARK: next mark
    PREPARE --> SPACE: next silence
    PREPARE --> MESSAGE_PAUSE: end of message
    MARK --> SPACE: mark elapsed
    SPACE --> PREPARE: silence elapsed
    MESSAGE_PAUSE --> PREPARE: pause elapsed / reset cursor
    SUSPENDED --> PREPARE: explicit start nonempty
    SUSPENDED --> MESSAGE_PAUSE: explicit resume or timing-change restart nonempty
    SUSPENDED --> IDLE: explicit start empty
```

From **any** state, cancellation immediately resets the timer, releases the playback output request in the OFF state and enters SUSPENDED (or IDLE when clearing playback entirely). A restart is an explicit cancellation followed by start; it never waits for the old phase. When a valid timing change is accepted in playback mode, cancel and save, then bind the new timing snapshot and enter MESSAGE_PAUSE for a full P before preparing the first character. On explicit `^`, enter the same MESSAGE_PAUSE state for the full configured P before restarting; the application may submit the one pending master synchronization when this pause expires. Reuse the existing phase timer, not an additional pause timer. A nonempty message is necessary to restart; an empty one remains idle.

When a MARK ends, request OFF on that same service call. The following space is known from the current cursor (T between marks or the character's trailing gap) and can be armed immediately; there is no need to scan future characters before deasserting the output. On SPACE expiration, bounded preparation may produce the next mark or another silence. If it produces a modifier/event only, remain safely OFF in PREPARE until the next service call.

### 5.2 GPIOUtils timer usage

Use a single reusable zero-start-delay `OneShotEvent` for all timed playback phases, including both marks and spaces and the repeat pause. Its output is **phase active**, not the physical logical signal. The playback state determines whether a phase being timed means ON or OFF.

The GPIOUtils 2.4.4 public API supports:

| Operation | Usage |
|-----------|-------|
| `begin()` | Explicit initialization in firmware setup. |
| `set_pulse_ms(duration)` | Set the validated duration before entering a new timed phase. |
| `trigger()` | Start timing the phase. |
| `read()` | Poll frequently; returns true while the zero-delay phase is active, false after expiration. Calling it is what advances the timer. |
| `reset()` | Cancel the current phase on stop/restart; no residual timer can advance a suspended engine. |

Use the zero-delay constructor configuration, so false from `read()` in an armed MARK/SPACE/MESSAGE_PAUSE means expiration rather than a pending start. The playback state records whether the timer is armed; do not interpret false while idle as a new timeout event. Do not call `trigger()` on every update or modify the active phase duration. Both would prevent a well-defined phase end.

The library timer itself reads `millis()` and determines expiration by unsigned elapsed-time subtraction, which is safe across ordinary counter rollover. It does not generate callbacks or own GPIO. A separate `PulseGenerator` per character or `TimedOutput` per pin is unnecessary; multiple timers controlling the same signal would make it harder to maintain output ownership and spacing.

### 5.3 Phase transitions and physical edge timing

Apply the new logical signal through the output controller in the same service call in which its phase is entered. Start the phase timer at the time the output change has been applied, or immediately afterward. Do not start counting a mark while its ON request is still queued for a later loop iteration; this could shorten the physical mark. For an OFF-to-OFF continuation, do not create a physical transition or needlessly rewrite an unchanged output. The OFF duration is still timed.

A stop/failsafe or validated manual takeover received during the current iteration has priority over a due playback transition. Arrange arbitration and service ordering accordingly. Once playback is cancelled, any unconsumed request from that cancelled run is invalid. Do not keep a queue of future logical marks; the next request is generated on demand from the cursor.

The engine is cooperative and does not use a new hardware timer interrupt, busy-waiting or calls to `delay()`. Existing GPIO/PWM hardware peripherals and their pin assignments remain unchanged. Timer servicing is expected to run frequently while the radio and console also make progress.

### 5.4 Timing validation and overrun policy

- Use `uint32_t` for millisecond durations and time arithmetic, including intermediate multiplication. Never pass a duration through a signed 16-bit AVR `int`.
- Validate positive dot and pause settings and all multiplied phase durations before start. Each current phase uses at most 12 dot units; a checked multiply must reject overflow (the representability limit for a 12T duration is T <= UINT32_MAX / 12).
- For newly entered or received timing settings, require 10T <= P <= 86,400,000 ms (one day), inclusive, as specified in SERIAL.md; check T <= P / 10 to avoid overflow. Keep intervals consistent with the application's rollover-safe timer policy. If other deadline checks use signed-delta comparisons, keep intervals below half the counter range. Apply runtime arithmetic and timer safety checks to legacy EEPROM settings without imposing the new-input sanity limits on otherwise usable values or silently rewriting them. If initialized EEPROM values cannot be used safely, enter persistent FAULT as specified in V7.md and OUTPUT.md, reporting the offending field on the serial console; no in-memory defaults or automatic repair.
- Snapshot timing settings at start/restart for consistent steady-state playback. A valid speed or pause change cancels active playback immediately, including mid-mark or mid-gap, then updates RAM and EEPROM and waits a full resulting P after the save before restarting from the beginning with the new settings. A speed change uses the current P; a pause change uses the new P. Another accepted timing command during MESSAGE_PAUSE replaces the pending restart with a fresh full pause after its save. No phase-boundary coordination, preservation of position or timing compensation is required. In transmitter/remote manual mode update settings without forcing the logical signal OFF or changing ownership; when paused after a failed reception, remain paused. A slave in local-key mode ignores setting commands.
- Anchor each phase to its actual start using `OneShotEvent`. When service is late, advance normally from the phase that just expired. Do not emit compressed catch-up marks or skip a required silence to maintain an artificial absolute schedule.
- A cooperative loop will make a phase somewhat longer if servicing occurs after its deadline. Millisecond quantization and output-application overhead also limit precision. Measure both individual phase error and cumulative cycle drift. Use the parent design's initial normal radio-service interval target of 2 ms as an engineering goal, not a guaranteed waveform precision.
- If a significant unexpected stall occurs with an asserted signal, deassert at the next service opportunity and apply the application-controller fault/restart policy. Determine the stall threshold after hardware testing. This is not a substitute for independent hardware safety protection.
- Prior to a rare synchronous EEPROM save of a complete message, cancel/deassert playback. Restart only when the controller next permits it. Do not attempt to maintain waveform timing while the blocked EEPROM call is executing.

A small bounded preparation budget may introduce additional measured OFF time between characters; it must not intentionally shorten any mark/gap. The test harness shall distinguish requested durations from actual timestamped transitions and measure aggregate adjacent spaces, including the 7T Morse word gap.

## 6. Interaction with application events

The mode controller owns all decisions in this table; the playback engine provides a reliable cancellation/restart mechanism to implement them.

| Event | Playback behavior |
|-------|-------------------|
| Power-up / reset | Play the stored committed message if valid, configured for normal playback and nonempty; otherwise follow the mode controller (including startup-held key selection, idle for an empty message or persistent FAULT for invalid EEPROM). Normal playback starts with Morse interpretation and output OFF. |
| New valid local message committed | Cancel old playback before replacing its buffer and saving. Start the new committed message from its beginning once permitted. |
| Valid received message committed | Same as local commit. No partial radio assembly reaches the encoder; slave local-key mode ignores all packets until reset. |
| New local edit/receive transaction underway | Suspend playback and deassert output only on the device doing the editing or receiving. Entering or remaining in the master editor initiates no radio traffic and does not interrupt autonomous slave playback. Do not preserve the affected device's waveform timing or cursor position during the update. Do not replace the active message until validated. |
| Failed / incomplete radio message reception | Discard staged text; retain the previous committed message in RAM and EEPROM. Keep the engine SUSPENDED and logical output OFF. Do not restart until explicit resume (normally successful ^ synchronization or a new valid received message); a deliberate newer manual command can take ownership as usual. |
| Serial clear / received explicit empty message | Cancel, request OFF, clear the committed message through the store; remain idle. |
| `^0`, `^1`, local code-key takeover or corresponding valid remote manual state | Cancel current playback and hand ownership to manual control, without waiting for a dot, dash, character or pause. Engine remains suspended. On a slave, local key takeover discards incomplete staging and ignores all radio traffic until physical reset. |
| `^` resume/synchronize | Cancel/reset and enter MESSAGE_PAUSE for the full configured P, then start committed playback from the beginning once the controller permits. In master mode initiate the one message-only synchronization at pause expiry, without changing any settings; the slave starts on successful message commit without an extra pause. Empty message remains idle and may synchronize immediately. No legacy 6T guard. |
| Valid `*s` or `*p` during playback | Cancel at any point, save validated settings in RAM/EEPROM, then enter MESSAGE_PAUSE for the full resulting P and restart from the beginning with the new timing snapshot. A later mode-changing action cancels that pending restart. |
| Valid `*s` or `*p` during transmitter/remote manual control or paused after reception failure | Update settings in RAM/EEPROM for future playback; retain the current mode, do not force manual output OFF and do not resume playback. |
| `>0`, `>1` / follower change | Applied by the output controller and persisted according to the application policy; does not change the playback cursor or encoding mode. Slave local-key mode ignores remote follower commands. |
| Unrelated radio packet / incomplete serial input | The engine is not responsible for deciding mode transitions merely because bytes are pending. The controller identifies the start of an update or other event requiring interruption; radio/serial servicing continues regardless of playback phase. |
| Fault / failsafe requiring safe output | Cancel and deassert playback, clear pending phase; no automatic restoration of a previous ON command. Persistent FAULT requires physical investigation and reset; report its specific cause once on the serial console. |

The exact manual-control and update failure/cancellation policy is defined elsewhere in v7; these engine operations do not imply a new serial command or a new radio protocol. Master and slave independently generate their waveforms from their own stored text and duration settings, which may differ. Only a successful local message commit or explicit ^ initiates synchronization of the message, with no effect on settings; local editing does not itself send radio traffic or stop the other device. This design does not promise sample-accurate synchronization of their clocks.

## 7. Resources and diagnostics

### 7.1 SRAM

Use a single fixed-size playback object and reuse its one-shot timer on every phase. Expected state consists of:

- Read-only message pointer and explicit length/offset.
- Interpretation mode, playback state and logical signal flag.
- Compact current character pattern or count, length/index and gap eligibility flag.
- Dot and pause snapshot (two 32-bit values).
- One GPIOUtils `OneShotEvent` and any minimal state needed for timing/diagnostic reporting.

A reasonable initial target is no more than approximately 64 bytes of additional static engine state on AVR, excluding the existing shared message buffers and independent output/status objects; verify with `sizeof` and actual linked build reports. Use an offset type that can represent the entire bounded message, including the legacy full-area read case. An 8-bit mark pattern/count is sufficient for the present encodings. Avoid allocating a pulse array, duplicating the message or storing every phase in a queue.

Keep the Morse table and static diagnostic strings in program memory on the classic AVR target. Validate the flash/SRAM budget in the context of the whole v7 firmware (RF24, GPIOUtils, serial buffers, message staging and stack), not just the standalone engine.

### 7.2 Diagnostic events

The existing serial monitor displays characters as the message is played and an asterisk after invalid characters. Retain those useful output diagnostics, including mode modifiers, subject to a bounded non-blocking logging policy; do not change the text **input** interface.

Report a character once when it is consumed, not once per mark or per update. Report invalid character status once with the byte. Report cycle completion once, and account for aborted cycles separately if useful. Diagnostic output must not determine the start time of a mark or hold its end until the serial transmitter has room. Buffer/coalesce/drop nonessential diagnostic events as required by the application logger; keep counters bounded and report overruns. Status indication is independently timed.

## 8. Verification plan

### 8.1 Deterministic encoder tests

Test the pure encoding cursor without a radio, GPIO or EEPROM. Compare nominal MARK and SPACE phases expressed in dot units:

| Input | Expected result |
|-------|-----------------|
| Every uppercase/lowercase Morse letter, digit, and supported punctuation | Exact existing mark pattern; T between marks and 3T trailing. |
| `E E` | Dot, continuous 7T silence, dot, trailing 3T. |
| `E  E` | Repeated-space rule: continuous 14T between dots. |
| ` E ` | Leading 7T, dot, trailing 7T; P additional at repeat. |
| `E_ E` | Modifier contributes no time; ordinary Morse word gap still 7T. |
| `E$ 5`, `$5_ E` | Mixed-mode spaces: 9T from E to hex 5; 14T from hex 5 to Morse E. |
| `$0`, `$F`, `$5`, lowercase a–f | Four correctly ordered zero/one marks, T between them, 7T trailing. |
| `$0 F` | 13T between the last mark of 0 and the first mark of F. |
| `#0` through `#9` | Correct zero dash or n dots, T between marks, 3T trailing. |
| `#2 3` | 9T between the two unary digit sequences. |
| `%e2e4`, `%A1h8` | Correct mark counts, 4T file gap and 7T rank gap. |
| `%e2 e4` | 19T between rank 2's last mark and file e's first mark. |
| Mixed `A#2_$F` | A in Morse, two dots in unary, four dashes in hex; modifiers silent and existing mode-specific trailing gaps retained. |
| Invalid character in each mode, including chess comma | No primary mark, correct diagnostic and nominal invalid-character silence. |
| Message with only modifiers, only spaces, or alternating modifiers | Bounded cursor progress; no spurious marks, normal cycle pause for nonempty message. |
| Empty, maximum supported data length and valid legacy full-area record | No out-of-bounds access, correct termination behavior, no additional pulse after end. |
| Cycle ending in non-Morse mode | Next cycle starts in Morse, even if the first byte is an ordinary character. |

For Morse table construction, exhaustively test all supported data characters against the existing baseline mark mappings, not just SOS. Test agreed edge-space behavior explicitly alongside ordinary Morse and the custom encodings.

### 8.2 State and timing tests

Use a mock millisecond clock (or equivalent deterministic timer adapter around the real GPIOUtils API) and record logical output edges. Do not use wall-clock sleeps in logic tests. A test of the encoder alone is not a test of the phase timer.

- Start a nonempty message, verify initial state, every transition and the repeat pause; an empty message remains OFF.
- At exactly the phase deadline, confirm transition. Just before the deadline, confirm no premature transition.
- Test cancellation during PREPARE, MARK, SPACE and MESSAGE_PAUSE; expect immediate OFF when playback owns the signal and no new mark on later services. Test repeated cancellation and restart.
- Verify start/reset twice, repeat, message replacement, manual ownership transfer, and timing changes during playback versus manual or paused mode. Verify a full configured P after explicit resume, including repeated resume/timing changes and cancellation before expiry; verify a full resulting P after each timing save while playing (including another timing change during that pause), no change of manual ownership or forced OFF, and cancellation of the pending restart on manual takeover. Verify an incomplete radio reception leaves the stored message unchanged and engine suspended until deliberate resume. Verify slave local-key mode ignores all message/setting/manual packets until reset and that invalid EEPROM triggers a persistent FAULT without starting playback. Ensure a stale timer or queued logical request cannot assert a cancelled waveform.
- Inject delayed service; check that the current mark is deasserted on servicing, subsequent marks retain their nominal duration (no compressed catch-up), and the cursor advances at most the bounded number of operations defined for one service call.
- Test milliseconds rollover around UINT32_MAX with a mark, space and message pause spanning wrap. Test the one-day pause and 10:1 boundaries for new settings, including both endpoints and adjacent invalid values; reject zero, out-of-range and overflowing durations before multiplying. Verify otherwise usable legacy timing values outside the new-input limits remain usable.
- Exercise a message containing a long run of zero-time modifiers and verify the main loop continues servicing other work between preparation steps.
- Exercise an explicit long synchronous EEPROM commit only after playback cancellation, then restart; verify it does not elongate an existing asserted mark or prevent detection of a remote manual-control timeout.
- Record character/error events once per consumed byte/cycle; simulate blocked log output and verify engine timing remains independent of diagnostics.

### 8.3 Target hardware tests

On a classic Nano and Uno, compile with GPIOUtils 2.4.4 and inspect linked flash/SRAM use. With a scope or logic analyzer:

1. Verify real D5 edge timing (dot, dash, intra-element, letter and word gaps) and the additional inter-message pause at default and representative configured speeds.
2. Verify the custom-mode gap examples in section 8.1, especially a full Morse word gap measured from falling to following rising edge.
3. Verify D3 inverse logical behavior and D7 follower/status policy under PWM, A7 changes applied at the next ON assertion and the Uno digital output path.
4. Generate a sustained old message containing long marks and silent periods, then deliver a new complete message, timing command, serial command or code-key takeover during each playback phase. Measure response latency and time to deassert the signal; confirm a full resulting P after timing changes, and no residual old pause delaying other cancellation/takeover actions.
5. Exercise radio FIFO servicing during long marks and spaces, including the issue #33 120-character test message. The encoder must not starve reception. Output may be interrupted for the message transfer; no waveform continuity is required. The full transport protocol will be verified separately.
6. Stress simultaneous serial input, radio traffic, ADC sampling and diagnostics. Record maximum main-loop and playback-service gaps, actual mark-width error, adjacent-off interval error and cycle drift. Exclude interruptions for message updates and speed/pause changes from normal waveform timing measurements; record synchronous EEPROM save latency separately.

Acceptance is based on observed tolerances and responsiveness, not just absence of `delay()` in the source.

## 9. Decisions and implementation boundaries

The agreed design favors straightforward cooperation over a scheduler framework or interrupt-driven waveform generator. Core playback behavior is agreed; the remaining measurements and implementation details are distinguished below:

1. **Agreed:** Leading, repeated, trailing and mixed-mode Morse-space policy in section 4.2 (ordinary internal word spacing is 7T).
2. Measure jitter tolerance and determine the response to significant missed deadlines. The new-input timing bounds are agreed in section 5.4.
3. **Agreed:** Commas in chess mode remain invalid. The unreachable legacy comma branch was removed; preserve ordinary invalid-character behavior.
4. **Agreed:** Manual takeover and update cancellation follow OUTPUT.md: transmitter edge-triggered key entry, exclusive editor, and reset-only slave local-key mode ignoring radio traffic. Explicit `^` resume uses the full P pause and synchronizes only the message. Genuinely invalid initialized EEPROM is a persistent FAULT, not an automatic fallback.
5. Decide whether adjacent silence phases need bounded coalescing for measured timing accuracy; prefer the simplest correct implementation.
6. Choose final class/file names and public or internal interface details after checking compiled memory use and testability.

Suggested implementation sequence (not authorized by this document alone):

- First create the deterministic streaming encoder and its tests, with no GPIO or radio dependencies.
- Add the GPIOUtils one-shot playback phase state machine and test it with a mock clock and logical output sink.
- Integrate it with the mode/output controller in standalone operation, keeping the supported pin assignments and stored messages.
- Verify waveforms and cancellation on hardware before integrating the new radio transport and serial parser.

No code, public commands, EEPROM data or release version is changed by this design document.
