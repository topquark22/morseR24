# morseR24 v7 — Non-blocking Serial Input and Command Parser

Status: proposed detailed design; no implementation
Parent design: [V7.md](V7.md), especially sections 2, 4 and 8.
Related designs: [PLAYBACK.md](PLAYBACK.md), [RADIO.md](RADIO.md)
Development branch: `v7`

## 1. Requirements and scope

The USB serial interface is the existing human-operated message editor and command console. Replace its blocking implementation with a bounded incremental parser, not a new user interface.

- **SER-01:** Preserve 9600 baud, the existing command syntax, parameter units, interpretation modifiers, message-entry workflow and blank-line commit/clear semantics. Do not require a new terminal setting, prompt/reply protocol, command, delimiter, host application or flow-control arrangement.
- **HW-01:** No additional wires, UARTs, pins or changes to the existing role/wiring.
- **EE-01:** Keep the existing four EEPROM banks and exact stored representation; no migration, new metadata or initialization of valid existing banks.
- Parse commands and edit text in master and standalone roles. The slave console remains for diagnostics; do not add a slave text-command interface.
- Service top-level serial input incrementally during normal operation, including marks, gaps, the inter-message pause and manual control. Reuse the same line collector in an exclusive message-entry session.
- Message entry is rare. The transmitter (master/standalone) may pause all other application activities throughout local message entry until commit or rejection; only the editor and its necessary serial I/O need run. Replacement and validated speed/pause changes may interrupt playback. No timing compensation, saved playback position, concurrent editing/playback machinery or waveform continuity across these rare operations. Slave radio reception remains cooperative.
- Rare explicit EEPROM commits remain synchronous. No EEPROM write queue or concurrent servicing design.
- No serial command directly manipulates GPIO, writes EEPROM or performs RF24 transmission. It requests an action from the application controller. Preserve the one-way radio transport and user-initiated resend policy.

The console is not an RPC service. Output diagnostics are human-readable; preserve useful existing feedback but do not introduce mandatory machine-readable transactions or exact response timing.

### 1.1 Baseline behavior and defects

The existing `morse/morse_xmit.cpp` uses a 64-byte `line` buffer, accepts at most 63 bytes per read, strips CR/LF, then waits 10 ms after each byte. It waits indefinitely for additional message lines, discards the previously active text when editing starts, and can truncate text or interpret a burst suffix as another command. It identifies commands by the first byte at top level; subsequent lines in message entry are always text. It accepts unsigned decimal timing values without checking arithmetic overflow.

The documented workflow is to enter one or more lines of up to 63 characters and submit a blank line to commit. The normal storage capacity is 239 data bytes plus NUL (despite the README's historical 240-character description). The old code also commits automatically when 239 bytes have accumulated; that boundary quirk is discussed in section 5.3.

Because the old reader uses a burst of available bytes rather than an explicit delimiter, it can also accept commands or text without line endings. Distinguish this legacy behavior from the documented line workflow, and verify it on the actual serial-monitor configuration before changing the parser (section 3.2). Do not blindly replace readLine() with a blocking Stream method such as readStringUntil() or parseInt().

## 2. Ownership and interface

```mermaid
flowchart TD
    USB[USB serial / HardwareSerial]
    LINE[Incremental bounded line collector]
    PARSER[Top-level grammar / editor state]
    APP[Application and mode controller]
    STORE[Message store / synchronous EEPROM]
    PLAY[Playback / output arbitration]
    RADIO[One-way radio transmitter]
    LOG[Bounded console writer]
    USB --> LINE
    LINE --> PARSER
    PARSER -->|validated command or edit event| APP
    APP --> STORE
    APP --> PLAY
    APP --> RADIO
    APP --> LOG
    PARSER -->|preview / errors| LOG
    LOG --> USB
```

| Component | Responsibility |
|-----------|----------------|
| Line collector | Read available bytes within a budget, recognize line boundaries, accumulate bounded bytes, identify an invalid/overlong line and recover framing. No application side effects. |
| Parser / editor | Interpret complete lines according to editor state; validate commands and append complete text lines to shared staging storage. Issue a bounded event or report an error. |
| Application controller | Own role, mode, commit/cancel actions, arbitration, synchronous settings/message save and radio requests. Changes playback/output only after the corresponding valid event (or explicit key event). |
| Message store | Own active committed message, shared staging buffer, setting representations and persistence. |
| Console writer | Emit previews, status and diagnostics incrementally without waiting for UART TX capacity. |

These are responsibilities, not a requirement for separate classes. A single fixed-size parser object with a line buffer, small editor state and a few counters is sufficient. Do not build an event bus, dynamic task framework, large input queue or a second staging-message buffer.

The parser shall operate on explicit byte lengths. Add a NUL where convenient for a bounded display operation, but never rely on untrusted input being NUL-terminated or use unbounded strlen() on it. A complete line is consumed or copied into its destination before the line buffer is reused. Neither application nor logger retains an unprotected pointer into that buffer.

## 3. Incremental line collection

### 3.1 Delimiter handling

Collect a line over successive loop invocations; no application-level sleep or wait for a line to arrive. For the usual line-ending configurations recognize:

| Input bytes | Logical meaning |
|-------------|-----------------|
| LF (0x0A) | End the current line. |
| CR (0x0D) | End the current line. |
| CR LF | One end of line, including if received in separate loop calls. |
| Any other valid data byte | Append exactly as supplied within the capacity limit. |

Use a single CR-followed-by-LF suppression flag. After accepting CR as a delimiter, skip exactly one immediately following LF, even on another service call. If the next byte is not LF, clear the flag and handle that byte normally. Do not require another byte to arrive before completing a CR-only line. Adjacent LF/LF or CR/CR are two line boundaries; CRLF CRLF is two, not four.

An empty line is a genuine line boundary with no preceding data bytes since the previous boundary. A line containing spaces or tabs is not empty. Do not trim whitespace, normalize letter case, insert a space or newline between message lines, or remove the Morse interpretation modifiers. Ignore no bytes except recognized delimiters and the LF belonging to CRLF. Do not synthesize an empty line merely because serial input has been idle.

For example, the following byte stream enters `HELLOWORLD` and commits it, even if all bytes are already in the UART RX buffer:

```text
HELLO\r\nWORLD\r\n\r\n
```

It must not commit the first line because of the LF portion of CRLF, or merge the first two lines into one overlong input due to a single USB burst.

### 3.2 Legacy input with no line ending (compatibility decision)

There is a genuine framing ambiguity in the old interface. In Arduino Serial Monitor's "No line ending" setting, a command such as `^1` is only two data bytes with no explicit boundary. The old reader eventually returns when the available byte burst is exhausted. A blank send with no line-ending bytes cannot be distinguished from no input, in any implementation. Conversely, interpreting any idle interval as a delimiter may split a slowly delivered explicit-delimiter line.

Proposed compatibility policy to verify against the user's current terminal/host workflow:

- Prefer explicit delimiters whenever present: process a delimiter as soon as it is consumed, including across loop calls.
- Also support a non-blocking legacy burst fallback: if at least one byte of a line has arrived, the RX buffer is drained and a short idle interval has elapsed since the last byte, finalize that nonempty line. An initial trial interval of 30 ms is a measurement/compatibility starting point, not a new mandatory user input delay. Use rollover-safe elapsed time; never wait inside the service. Do not permanently latch into a delimiter-only mode merely because a previous line used one; users must be able to use their existing terminal settings or switch between them without new commands.
- Do not finalize while unconsumed bytes remain, and do not create an empty line on an idle timeout. Apply the same bounded/error/discard rules to a line completed by the fallback.
- A command or nonempty text line without a delimiter can therefore be accepted in a legacy no-line-ending session. Committing/clearing an edit still requires an actual blank line (a delimiter), since a zero-byte command cannot be sent. A first explicit delimiter after an already completed legacy burst is treated according to the current editor state, just as a blank input would be.
- A delimiter-bearing line split by a sufficiently long idle interval is inherently ambiguous. Under the proposed compatibility rule, a delimiter received after a nonempty burst was already finalized is a new boundary, just as in the old burst-oriented reader; an actual delayed delimiter and a deliberate blank line cannot always be distinguished. Do not claim arbitrarily delayed byte delivery within one line is supported when accepting unterminated bursts. Verify timing against the baseline and the actual host/terminal before implementation; preserve valid existing usage without a new command, reset, setting or required input rhythm.

Ordinary CR, LF and CRLF terminal sends are normally contiguous bursts at 9600 baud. This does not prove that USB delivery can never be delayed. Keep the legacy fallback conservative relative to the old reader's 10 ms inter-byte delay and verify slowly delivered lines that were valid before. The deterministic tests must cover explicit framing, mode changes and the unavoidable legacy ambiguity. Do not use a timeout to commit an entire edit or clear stored text.

### 3.3 Line limits and malformed byte handling

Use the existing 64-byte logical line buffer (63 data bytes plus a terminator). A line of exactly 63 bytes is valid; accept its following delimiter without adding another data byte or classifying the next byte as a new line. A 64th data byte marks the entire line invalid. Do not execute the first 63 bytes as a command, append a truncated prefix to the message or begin parsing the suffix as a separate line.

Reject embedded NUL, which would conflict with the stored text representation and could masquerade as the end of a command. Use byte lengths for detection. Retain unsupported but otherwise representable text bytes for the existing playback invalid-character diagnostics; do not use the current Morse alphabet as an input whitelist. CR/LF are framing, not stored characters. The first byte of a nonempty committed message cannot be 0xFF (the legacy erased-bank sentinel); reject such a new entry explicitly rather than storing a message that would appear erased on reset. Do not change the bounded reading of valid legacy EEPROM messages.

Collector states:

| State | Action |
|-------|--------|
| COLLECT | Accept non-delimiter bytes up to the limit; emit a completed line on a delimiter (or eligible legacy burst end). |
| DISCARD_LINE | Line has overflowed or contains invalid data; consume the remaining bytes without storing or interpreting them. At its boundary emit one invalid-line event and reset collection. |

Maintain enough information to distinguish an invalid command-prefixed line from an invalid line that was intended as text and to tell whether discarded lines contain data. A discarded nonempty line is never a blank line even if the buffer has been reset. Report the error once, not per byte. CR/LF suppression is still applied in discard mode.

## 4. Top-level command grammar

Only when no edit is in progress, classify a complete nonempty line by its first byte. The exact grammar below uses ASCII characters and decimal digits D = 0 through 9.

| Input (excluding its line ending) | Meaning |
|-----------------------------------|---------|
| Empty line | Clear the stored message and stop playback; send an explicit empty message transaction in master mode. |
| `^` | Resume/restart the existing committed message; in master mode, send the current message again (synchronize). |
| `^0` | Enter deliberate manual control, logical output OFF. |
| `^1` | Enter deliberate manual control, logical output ON. |
| `>0` | Disable secondary follower. |
| `>1` | Enable secondary follower. |
| `*s` followed by one or more D | Set dot duration in milliseconds. |
| `*p` followed by one or more D | Set inter-message pause in milliseconds. |
| Nonempty line not starting with `^`, `>` or `*` | First line of a new message; begin an editing transaction. |

A top-level line beginning with a command introducer must be exactly a valid command. For example `^00`, `^1X`, `>2`, `*S100`, `*s`, `*s-1`, `*p1.5` and `*p100 ` are invalid commands, not text or partial commands. Do not trim leading/trailing whitespace or accept a new syntax. A leading space followed by a command introducer is text, just as before. Lowercase `s` and `p` are case-sensitive. Numeric leading zeros remain valid when the resulting duration is positive and in range.

The interpretation modifiers `_`, `$`, `#`, `%` are ordinary text at this layer; the Playback Encoder interprets them. No escaping or quoting rule is introduced. Existing limitations of starting a new message with a reserved command prefix are not silently changed.

### 4.1 Numeric validation

Parse the complete digit sequence into an unsigned 32-bit accumulator. Validate each digit and check the representability of each multiply-by-ten/add-digit operation before performing it (the current value must not exceed (UINT32_MAX − digit) / 10). Reject a missing digit, a nondigit, overflow or zero. Do not use an AVR signed 16-bit int for the result or an intermediate.

After lexical/numeric validation, use the same common timing-range validator used for radio input and safe EEPROM loading. Dot duration must support all derived phase durations without overflow, including the longest individual phase defined in PLAYBACK.md (currently 12 × dot duration) and any retained resume guard. The representability ceiling for 12 × T in uint32_t is 357,913,941 ms, not a proposed usable speed. If the timer policy uses signed-delta comparisons, the appropriate half-range bound is stricter. Pause duration must also be within the approved positive interval range. Practical supported bounds are a separate v7 decision; do not invent or change accepted practical ranges in the serial parser alone.

Validate the entire command and relevant setting before saving, requesting a radio frame, changing output mode or restarting playback. Invalid timing commands leave both values and playback state unchanged. Stored timing values are governed separately by EE-01; no automatic EEPROM rewriting to repair invalid settings.

### 4.2 Command dispatch and side effects

| Valid action | Application behavior |
|--------------|----------------------|
| Manual OFF/ON | Cancel active playback, enter manual mode, apply logical OFF/ON via output controller. In master mode send MANUAL_SET; the radio module owns periodic refresh. No message or manual-state EEPROM write. |
| Resume/synchronize | Deassert prior manual state, cancel/reset playback, start the committed message from its beginning (idle if empty). In master mode transmit that text once even if unchanged. No EEPROM message write solely for synchronization; the existing optional 6T OFF guard, if retained, is non-blocking and owned by the controller. |
| Follower setting | Persist the validated setting synchronously, apply through the output controller, send its absolute setting once in master mode. No implicit playback restart. |
| Dot/pause setting | Interrupt active playback immediately if needed, save the new setting synchronously, restart from the beginning with new timings if previously playing; send its absolute value once in master mode. If manual or paused, keep that mode, not playback. |
| Blank line at top level | Clear committed text via the message store, save its empty representation, cancel playback and send explicit empty text in master mode. |

Even entering an unchanged setting is a deliberate command and must still send it in master mode, allowing the user to recover a missed earlier command. EEPROM.update() may skip unchanged bytes; there is no automatic retransmission.

Standalone behavior is identical locally, except no RF requests. The parser does not wait for network acknowledgment or report successful remote delivery. In slave role, no received serial line enters this command grammar. Power-up/reset does not implicitly send a message or settings to the slave.

## 5. Message editor

### 5.1 State and data

The editor has three logical states, independent of line collection:

| State | Meaning |
|-------|---------|
| TOP_LEVEL | Accept commands, top-level blank clear or initial text. |
| EDITING | Build replacement text in the shared staging buffer. All nonempty lines are literal data, including lines beginning with command introducers. |
| DISCARD_EDIT | An input error has invalidated a replacement; discard remaining nonempty input through its terminating blank line. Do not interpret suffix lines as commands. |

```mermaid
stateDiagram-v2
    [*] --> TOP_LEVEL
    TOP_LEVEL --> TOP_LEVEL: command / deliberate blank clear
    TOP_LEVEL --> EDITING: first valid text line
    EDITING --> EDITING: append valid nonempty line
    EDITING --> TOP_LEVEL: blank line / commit
    TOP_LEVEL --> DISCARD_EDIT: invalid initial text
    EDITING --> DISCARD_EDIT: invalid line or capacity overflow
    DISCARD_EDIT --> DISCARD_EDIT: nonempty or invalid line
    DISCARD_EDIT --> TOP_LEVEL: real blank line / discard complete
```

On first valid text line, request the controller to stop playback and deassert its output (or transition appropriately from manual control); clear the staging length, not the active committed message. Copy/append the complete validated line into staging. A local message update is rare, so the transmitter may pause every other application activity during EDITING and associated DISCARD_EDIT recovery: stop playback/output, cancel any old outgoing message operation, and suspend key polling, radio sends/manual refresh, PWM/status housekeeping and ordinary playback logging. Only serial input and necessary editor feedback run until successful commit or rejection/recovery. There is no requirement to service these suspended activities, hold a waveform phase, buffer missed key transitions or allocate concurrent message copies. Stage text using one shared buffer; in slave mode the same storage is reused by cooperative radio assembly instead.

Before each append, calculate remaining capacity using bounded lengths, then append the whole line only if it fits. Concatenate with no inserted characters whatsoever. Store an in-RAM NUL after the current staging data for bounded display convenience. Do not copy incoming delimiters, and do not alter case, spaces, modifiers or the originally supplied bytes.

By design the editor may stay open indefinitely while the user types, and the transmitter is permitted to remain exclusively in its editor throughout that interval. The previous committed message and EEPROM remain untouched. Do not make an inter-line timeout automatically commit or delete anything, or invent a required new cancel or escape command. Reset discards uncommitted staging and reads the existing EEPROM record normally. A blank line remains the ordinary completion mechanism; the user can then enter another replacement.

### 5.2 Commit and failure

A valid blank line in EDITING commits the staged text once, without interpreting it as a separate clear. Validate the full length/representation, stop/cancel any transmit operation holding the old text, replace the committed text via the store, and save the existing EEPROM representation synchronously. Return the editor to TOP_LEVEL and resume normal application servicing; restart from the beginning if the controller permits, and in master mode request a single new radio message transaction. A further genuine blank line outside editing deliberately clears the message.

The controller owns the commit (and safe output state), not the parser. Stop output before a potentially long message save. No async EEPROM workflow, extra persistent setting or full TX duplicate buffer is needed. Do not continue playing an old cursor into mutable data. A local valid commit need not wait for any receiving device.

For an invalid top-level command, reject only that line; keep the prior message, settings, editor and mode unchanged. For an invalid/overlong text line or a total-message overflow, reject the entire replacement rather than committing a truncated prefix or silently ignoring the invalid suffix. Keep the previous committed message in RAM and EEPROM. Enter DISCARD_EDIT and consume subsequent lines as discarded text until a *genuine* blank line, which ends recovery without clearing the old message. Invalid/discarded nonempty lines and CRLF suffixes cannot masquerade as this terminator.

Proposed local error policy: if an edit had already interrupted playback, leave output paused after rejecting the edit, consistent with the failed-radio-message policy. If an invalid first line was rejected before playback had been interrupted, leave the existing output mode alone. A new successful message or explicit `^` resumes normally. No stale ON or partial message is restored automatically. The error and required ordinary blank-line completion should be visible at the console; no additional cancellation syntax.

### 5.3 Exact capacity and existing edge behavior

The normal writable text length is 239 bytes, plus NUL in the existing 240-byte message area. The 240-data-byte legacy read/synchronization case documented in V7.md and RADIO.md does not increase USB text-entry capacity. In RAM, the shared staging/committed buffers can accommodate the extra terminator needed for that exceptional legacy read; the serial editor must still enforce 239.

Exactly 239 bytes assembled from valid lines must never be truncated or trigger overflow solely because the terminator follows. A 240th data byte is an over-capacity edit, not an implicit new command. The old code automatically commits when it reaches 239 accumulated bytes, even without a blank line; a further blank line can then clear the just-committed message. This conflicts with the documented blank-line commit workflow.

The recommended design is to keep a full 239-byte edit pending until a blank line, equally for messages below the limit. Treat exact-capacity automatic commit as a specific compatibility decision, not an accidental change: verify whether the user or host software relies on it before fixing the behavior. If required, retain the legacy automatic commit at exactly 239 rather than introducing an undocumented extra step, and agree on the meaning of a following blank line. No implementation of either policy is authorized yet. In all cases, over-capacity/truncated entry must not silently commit invalid partial data.

### 5.4 Examples

The following tables use "blank" for an actual empty line, not an idle period.

| Top-level input sequence | Result |
|-------------------------|--------|
| HELLO, WORLD, blank | Store HELLOWORLD; start from beginning. |
| #20, _E E, blank | Store #20_E E unchanged; modifiers interpreted during playback. |
| HELLO, ^1, >0, *s100, blank | Store HELLO^1>0*s100; do not execute any embedded command. |
| ^1, ^0, ^ | Enter manual ON, then manual OFF, then resume/synchronize the stored message. |
| *s00100, *p3000 | Set dot to 100 ms then pause to 3000 ms; send existing absolute settings in master mode. |
| blank | Deliberate clear, not a no-op. |
| HELLO, overlong line, ^1, blank | Discard replacement and the suffix ^1, retain previously stored message, finish recovery without clearing it. |
| Invalid top-level ^1extra, then ^0 | Reject the malformed command; process the next complete valid command normally. |

All examples retain their meaning when lines arrive over multiple service calls, several lines arrive in a single burst, or CRLF is split across iterations, subject to the explicit legacy framing ambiguity in section 3.2.

## 6. Cooperative scheduling and manual mode

The master/standalone main loop services the top-level line collector even while an old message is playing, the signal is in a long OFF pause, or manual control owns the output. Merely receiving a partial command or unrelated byte is not a reason to abort a waveform; a valid action or initiation of an edit can do so. During an exclusive text edit, all other application servicing may stop. Reuse the incremental line collector/editor; no additional concurrency scheme or separate parser is needed. Outside explicit edit/persistence exceptions do not use `while (!Serial.available())`, `delay(10)`, `Serial.flush()` as a wait, or Stream timed reads.

At 9600 baud with 8N1 framing, each byte occupies about 1.04 ms on the wire. An initial service budget of up to eight data bytes per loop and at most one completed-line event per iteration is ample relative to the parent design's 2 ms normal service interval target, provided it is actually achieved. Measure on the actual AVR core. When a budget is reached in normal operation, return to key/radio/playback/status work; leave any unread bytes in the existing HardwareSerial RX buffer for the next iteration. During the exclusive edit, the normal-service budget is relaxed; simply continue servicing editor input and feedback. Do not repeatedly loop until the UART is empty under continuous traffic. One line copy/validation is bounded by 63 bytes; dispatch promptly rather than waiting for diagnostic output.

Synchronous EEPROM commits are an explicit exception, not a normal serial processing method. The AVR core's usual small RX ring can overflow if a host floods it during a rare long save or other stall; the ordinary HardwareSerial API may not report every dropped byte. Do not claim end-to-end loss detection for an unframed legacy text console. No new handshake, mandatory pacing, driver change or concurrency design is proposed for those rare writes. Measure normal throughput and the exception separately. The existing manual re-entry workflow remains available.

### 6.1 Manual-key interaction

The old `testRoutine()` uses a blocking key loop and exits on the presence of a serial byte, without consuming that byte. The documented way to resume playback on the slave is a new message or ^ synchronization (or reset of the slave).

Preserve non-blocking key sampling and the ability to exit the key-driven test mode by serial input. Proposed application policy: on the master/standalone, the first received byte while in *key-driven* manual mode requests an exit from that key-control session and a safe OFF state; do not discard the byte or assume that a complete valid resume command has arrived. Pass it to the normal line collector. If exiting requires remote manual OFF, the controller sends that state promptly; no blocking key wait. A deliberate serial `^0` or `^1` mode is distinct: partial input or an unrelated invalid command must not release it. Playback resumes through a valid ^ or new message, not merely arbitrary pending input.

Before starting an exclusive local edit, leave manual/test output safely OFF and cancel its refresh. An existing remote manual assertion expires under the slave's ordinary lease if no new control frame arrives; no need to maintain refresh while entering text. The transmitter need not sample the key during message entry or capture transitions missed during it. On leaving the editor, re-evaluate the current key state and normal ownership policy; do not replay events or catch up expired periodic refreshes. A completed valid new message can request resume, subject to the current key state. Confirm the exact local-key exit and held-key precedence with the auxiliary-controller workflow. The slave continues to service the radio while in local test mode; do not expose the master command language on its USB input. Verify any existing local key-test exit on serial byte presence without swallowing master input or causing an endless loop on unread slave UART data.

### 6.2 Bounded console output

Preserve existing useful prompts/instructions, message preview followed by the '<' indicator, clear/commit and timing/manual/follower reports, and playback diagnostics. The preview represents the accumulated staged text, not the old committed text. Output formatting changes must not require a new input workflow.

Serial TX can block once its ring is full even when RX parsing is non-blocking. Use a small bounded writer serviced from the loop, testing `Serial.availableForWrite()` and writing at most the available space and a fixed byte budget. Keep constant text in flash. Avoid constructing arbitrary String objects or enqueueing full previews/messages. Stream a preview from the shared staging buffer with an explicit offset and bounded length; ensure the view stays valid while it is used. If another line arrives or the edit completes/fails, coalesce/cancel an obsolete preview before reusing that buffer. Prefer the latest valid preview rather than requiring all old previews to finish. Normal human-paced input should display the preview and '<' as before.

Prioritize command/commit/error feedback and current edit preview above repetitive playback character logging. During exclusive editing, no playback/key/radio service deadlines apply to preview output; the only reason to pace it is to preserve serial input and useful editor feedback. Coalesce/drop nonessential diagnostics during bursts; do not allow a full log queue to block parsing, playback, key or radio service. Do not claim a radio transmission was remotely committed; distinguish local command success from local TX failure or unconfirmed transmission.

## 7. Memory and validation boundaries

Retain the parent SRAM budget: 64-byte line buffer, 241-byte active message and one shared 241-byte staging/editor buffer (including room for the legacy read case), existing AVR UART buffers, and small fixed parser/editor state. State includes current length, CRLF flag, last byte activity/idle fallback, discard state, staging length and a small pending-event/value representation. No additional full message/line copies, dynamic allocation or large queue. Inspect static RAM, stack and flash for the complete Nano/Uno build.

The parser is not the Morse encoder, EEPROM decoder, timing scheduler, or radio packet parser. It uses the common text/timing validators and controller entry points so valid local and remote operations have the same effects. Preserve the same committed byte sequence through local text entry, EEPROM and RADIO.md's wire format. Text validation must not reject ordinary text merely because it contains an invalid character for the current interpretation mode; that is a playback diagnostic.

## 8. Verification plan

### 8.1 Deterministic parser/editor tests

Feed byte arrays in arbitrary bounded service chunks with injected time and application-event capture; no real sleeps or UART hardware needed for pure logic. Verify events, stored/staged text and mode/persistence requests separately.

| Area | Cases |
|------|-------|
| Delimiters | LF, CR, CRLF; CRLF split across services, consecutive CRLF pairs, leading blank, no data/idle, whitespace-only line; multiple commands in one burst and one byte per service. |
| Legacy burst compatibility | No-line-ending ^0/^1/^ and numeric commands; nonempty text bursts; no synthetic blank; idle timer rollover; byte arrivals just before/after the threshold; explicit terminator before/after the fallback interval, switch line-ending settings without resetting. Document the delayed-delimiter ambiguity and replay actual v6 host inputs. |
| Command recognition | Every valid command; command prefixes embedded in text/edit lines; leading/trailing spaces; uppercase timing opcode; missing or extra arguments, malformed booleans and unsupported prefix combinations; next valid command after an invalid one. |
| Numeric validation | Zero, leading zeros, 1, defaults, UINT32_MAX, UINT32_MAX+1, excessively long digit sequence, nondigit, signs/decimal/fraction/whitespace, largest representable multiplication and practical configured boundaries. Invalid commands have no state/save/TX effect. |
| Line capacity | 0, 1, 62, 63 and 64+ data bytes, delimiter immediately after full line, overflow suffix with ^1, overlong command, split CRLF after overflow, NUL in command/text. No accidental clear or command execution. |
| Message entry | Single/multiline concatenation, modifiers and whitespace, blank commit/clear, 238/239 bytes and 240-byte overflow, exact-capacity legacy behavior decision, many lines over multiple iterations, invalid bytes, leading 0xFF, rejected edit/suffix followed by blank and new valid entry. Old committed message survives failure. |
| State transitions | Edit starts in playback/manual/paused states; exclusive edit may suspend all other transmitter activities; explicit resume, empty stored message, reset mid-edit, key held when editor exits, failed local edit, invalid top-level input, timing/follower setting while paused/manual, same-value setting resend. No automatic exit from manual or resume after failed radio message. |
| Role policy | Standalone has all local operations without RF; master sends each valid operation once, ^ sends unchanged text, boot sends nothing; slave USB is diagnostic only. |
| Bounded service | Continuous input, long gaps, slow TX writer, coalesced preview, obsolete preview invalidation, event consumption and buffer bounds. No busy-wait, unbounded queue, stale buffer reference or repeated commit. |

For each rejected input, verify unchanged active message, settings and EEPROM, with explicit mode behavior as defined above. Test the line collector separately from the grammar/editor, then test them together; parsing only whole strings does not establish non-blocking line correctness.

### 8.2 Target tests

1. Test the actual Arduino Serial Monitor at 9600 baud with the existing line-ending configurations and any existing host-side tool; replay the normal v6 workflow verbatim. Confirm the no-line-ending and exact-capacity decisions before implementation completion.
2. Enter commands during dot, dash, letter/word gaps, inter-message pause, continuous manual ON/OFF and key-driven test mode. Confirm responsive dispatch and proper logical output state. Measure normal time from a complete valid line to action, independently from any rare EEPROM save.
3. Enter text slowly by line; send several short lines and blank in a single burst; exceed line and message capacity; verify no unintentional clear, no partial message save and recovery via the same blank-line workflow.
4. Exercise the manual key and auxiliary controller during normal serial command entry, and radio transmission while commands arrive. Verify transmitter output stops during a message edit and normal servicing returns on leaving the editor; missed key transitions during editing are acceptable. Verify unchanged GPIO wiring, follower behavior and normal manual refresh. Stress RX and TX UART buffers with playback diagnostics; measure main-loop/radio-service gaps outside exclusive editing.
5. Test the user-initiated retransmission after a slave loses an incomplete message; the slave remains paused with its stored text intact until a successful new transmission. Verify no slave transmission or automatic retries.
6. Load each bank from existing EEPROM without erasing it; verify bytes correspond to the previously stored messages and settings. Exercise a valid local commit, deliberate clear and timing/follower setting updates; check exact old EEPROM offsets and changed-byte-only updates.
7. Compile with RF24 1.4.7 and GPIOUtils 2.4.4 on classic Nano and Uno; measure flash/static SRAM, stack headroom and throughput. Measure rare synchronous save latency separately from normal waveform timing; document limits without introducing a new host protocol.

## 9. Decisions for review

This document specifies the recommended incremental parser and editing model without implementing it. Confirm the following before implementation:

1. Verify the actual v6 host/Serial Monitor line-ending usage, particularly unframed commands/text and changes of line-ending setting. Confirm the proposed non-blocking idle-burst fallback interval without requiring an input workflow change.
2. Verify the exact 239-byte auto-commit edge and choose explicitly between preserving that legacy behavior and consistently requiring the documented blank-line commit. No silent compatibility break or accidental extra clear.
3. Confirm the local edit-error output policy (pause if already interrupted, preserve committed data), manual key exit and current-key precedence. Radio reception failure already has its agreed pause-and-retain policy.
4. Finalize common practical timing limits and measure service budgets, normal UART throughput and diagnostic behavior on hardware.

Suggested implementation order after approval: deterministic line collector and tests; grammar and numeric validation; editor and bounded recovery; application command dispatch and persistence/transmission integration; bounded diagnostic writer and hardware verification. Keep the stages independently reviewable.

No source code, serial input syntax, EEPROM layout, radio implementation or release version is changed by this document.
