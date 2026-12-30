# morseR24 v7 — Non-blocking Serial Input and Command Parser

Status: agreed detailed design; no implementation
Parent design: [V7.md](V7.md), especially sections 2, 4 and 8.
Related designs: [PLAYBACK.md](PLAYBACK.md), [RADIO.md](RADIO.md)
Development branch: `v7`

## 1. Requirements and scope

The USB serial interface is the existing human-operated message editor and command console. Replace its blocking implementation with a bounded incremental parser, not a new user interface.

- **SER-01:** Preserve 9600 baud, the existing command syntax, parameter units, interpretation modifiers, message-entry workflow and blank-line commit/clear semantics. Require an explicit LF, CR or CRLF line ending; legacy "No line ending" input need not be supported. No other terminal-setting change, prompt/reply protocol, command, delimiter, host application or flow-control arrangement is required.
- **HW-01:** No additional wires, UARTs, pins or changes to the existing role/wiring.
- **EE-01:** Keep the existing four EEPROM banks and exact stored representation; no migration, new metadata or initialization of valid existing banks.
- Parse commands and edit text in master and standalone roles. The slave console remains for diagnostics; do not add a slave text-command interface or any serial exit from local slave keying. Every persistent FAULT must report its specific cause once on the serial console.
- Service top-level serial input incrementally during normal operation, including marks, gaps, the inter-message pause and manual control. Reuse the same line collector in an exclusive message-entry session.
- Message entry is rare. The transmitter (master/standalone) may pause all other application activities throughout local message entry until successful commit or reset; only the editor and its necessary serial I/O need run. Replacement and validated speed/pause changes may interrupt playback. No timing compensation, saved playback position, concurrent editing/playback machinery or waveform continuity across these rare operations. Entering or remaining in the editor affects only local output and initiates no radio packets; slave playback and radio reception remain independent and cooperative.
- Rare explicit EEPROM commits remain synchronous. No EEPROM write queue or concurrent servicing design.
- No serial command directly manipulates GPIO, writes EEPROM or performs RF24 transmission. It requests an action from the application controller. Preserve the one-way radio transport and user-initiated resend policy.

The console is not an RPC service. Output diagnostics are human-readable; preserve useful existing feedback but do not introduce mandatory machine-readable transactions or exact response timing.

### 1.1 Baseline behavior and defects

The existing `morse/morse_xmit.cpp` uses a 64-byte `line` buffer, accepts at most 63 bytes per read, strips CR/LF, then waits 10 ms after each byte. It waits indefinitely for additional message lines, discards the previously active text when editing starts, and can truncate text or interpret a burst suffix as another command. It identifies commands by the first byte at top level; subsequent lines in message entry are always text. It accepts unsigned decimal timing values without checking arithmetic overflow.

The documented workflow is to enter one or more lines of up to 63 characters and submit a blank line to commit. The normal storage capacity is 239 data bytes plus NUL (despite the README's historical 240-character description). The old code also commits automatically when 239 bytes have accumulated; v7 intentionally removes that quirk and always waits for the terminating blank line (section 5.3).

Because the old reader uses a burst of available bytes rather than an explicit delimiter, it can also accept commands or text without line endings. This legacy behavior is intentionally not supported in v7; explicit delimiters are required (section 3.2). Do not blindly replace readLine() with a blocking Stream method such as readStringUntil() or parseInt().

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

### 3.2 Explicit line endings required

Every command and text line must be terminated by LF, CR or CRLF. The Serial Monitor's "No line ending" mode is not supported. A partial line, including an apparently complete command such as `^1` without its delimiter, remains pending indefinitely within the bounded collector. Neither silence nor an empty RX buffer completes a line. Do not use an inter-byte timer, idle-burst compatibility mechanism or timeout to dispatch a line, commit an edit or clear text. This also applies to an invalid/overlong line being discarded: wait for its real delimiter before recovering.

### 3.3 Line limits and malformed byte handling

Use the existing 64-byte logical line buffer (63 data bytes plus a terminator). A line of exactly 63 bytes is valid; accept its following delimiter without adding another data byte or classifying the next byte as a new line. A 64th data byte marks the line truncated. Keep the first 63 bytes and consume the remaining bytes through the delimiter. Reject a truncated top-level command in its entirety; for otherwise valid message text, append as much of the retained prefix as fits within the total message capacity, warn that the line was truncated and display the staged message so the user can resume entry at the retained boundary. Never interpret the discarded suffix as a separate line.

Reject embedded NUL anywhere in the input line (including in a discarded suffix). NUL would conflict with the stored text representation and could masquerade as the end of a command. Use byte lengths for detection. Retain unsupported but otherwise representable text bytes for the existing playback invalid-character diagnostics; do not use the current Morse alphabet as an input whitelist. CR/LF are framing, not stored characters. The first byte of a nonempty committed message cannot be 0xFF (the legacy erased-bank sentinel); reject such a new entry explicitly rather than storing a message that would appear erased on reset. Do not change the bounded reading of valid legacy EEPROM messages.

Collector states:

| State | Action |
|-------|--------|
| COLLECT | Accept non-delimiter bytes up to the limit; emit a completed line only on a delimiter. |
| DISCARD_LINE | Line has overflowed or contains invalid data; consume the remaining bytes without storing or interpreting them, still checking for NUL. At its boundary emit one truncated-line or invalid-line event and reset collection. |

Maintain enough information to distinguish a command-prefixed line from text, distinguish truncation from invalid data, and tell whether discarded lines contain data. A truncated or invalid nonempty line is never a blank line even if the buffer has been reset. Report the warning or error once, not per byte. CR/LF suppression is still applied in discard mode.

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

A top-level line beginning with a command introducer must be exactly a valid command. For example `^00`, `^1X`, `>2`, `*S100`, `*s`, `*s-1`, `*p1.5` and `*p100␠` (␠ denotes a literal trailing space) are invalid commands, not text or partial commands. Do not trim leading/trailing whitespace or accept a new syntax. A leading space followed by a command introducer is text, just as before. Lowercase `s` and `p` are case-sensitive. Numeric leading zeros remain valid when the resulting duration is positive and in range.

The interpretation modifiers `_`, `$`, `#`, `%` are ordinary text at this layer; the Playback Encoder interprets them. Although underscore has a Morse code representation, `_` is reserved as the switch to Morse mode and cannot be encoded as literal underscore punctuation. No escaping or quoting rule is introduced. Existing limitations of starting a new message with a reserved command prefix are not silently changed.

### 4.1 Numeric validation

Parse the complete digit sequence into an unsigned 32-bit accumulator. Validate each digit and check the representability of each multiply-by-ten/add-digit operation before performing it (the current value must not exceed (UINT32_MAX − digit) / 10). Reject a missing digit, a nondigit, overflow or zero. Do not use an AVR signed 16-bit int for the result or an intermediate.

After lexical/numeric validation, use the common timing validator for serial and radio setting changes. For the resulting pair of settings (new value and current value of the other setting), let T be the dot duration and P the inter-message pause, both in milliseconds. Require T > 0 and 10 × T <= P <= 86,400,000 (one day, inclusive). Check the ratio using T <= P / 10 to avoid multiplication overflow. Dot duration must also support all derived phase durations without overflow, including the longest individual phase defined in PLAYBACK.md (currently 12 × dot duration). Apply the rollover-safe timer policy. No additional practical bounds are imposed on newly entered settings.

Validate the entire command and resulting timing pair before saving, requesting a radio frame, changing output mode or restarting playback. Invalid timing commands leave both values and playback state unchanged. On EEPROM loading, apply runtime arithmetic and timer safety checks, not the new-input sanity limits; do not reject otherwise usable legacy settings merely because they exceed one day or fail the 10:1 ratio. Stored timing values are governed separately by EE-01; genuinely invalid initialized EEPROM data enters persistent FAULT, with specific console diagnostic, no default substitution or EEPROM repair, and physical investigation/reset required.

### 4.2 Command dispatch and side effects

| Valid action | Application behavior |
|--------------|----------------------|
| Manual OFF/ON | Cancel active playback, enter manual mode, apply logical OFF/ON via output controller. In master mode send MANUAL_SET; the radio module owns periodic refresh. No message or manual-state EEPROM write. |
| Resume/synchronize | Deassert prior manual state, cancel/reset playback, wait the full configured P using MESSAGE_PAUSE, then start the committed message from its beginning. In master mode transmit that text once at pause expiry, even if unchanged. An empty message remains idle and may synchronize immediately. No EEPROM message write solely for synchronization; do not transmit settings or change them on either device. No separate 6T guard or blocking delay. |
| Follower setting | Persist the validated setting synchronously, apply through the output controller, send its absolute setting once in master mode. No implicit playback restart. |
| Dot/pause setting | Update RAM and EEPROM synchronously and send its absolute value once in master mode. In playback mode cancel the old waveform, wait the full resulting P after saving (current pause for `*s`, new pause for `*p`), then restart from the beginning. In manual mode, including key-driven manual mode, keep the same manual ownership and signal; do not force OFF or resume playback. If paused, remain paused. |
| Blank line at top level | Clear committed text via the message store, save its empty representation, cancel playback and send explicit empty text in master mode. |

Even entering an unchanged setting is a deliberate command and must still send it in master mode, allowing the user to recover a missed earlier command. EEPROM.update() may skip unchanged bytes; there is no automatic retransmission.

Standalone behavior is identical locally, except no RF requests. The parser does not wait for network acknowledgment or report successful remote delivery. In slave role, no received serial line enters this command grammar, and no serial input exits local manual-key mode. In persistent FAULT, report the fault cause on the console but do not dispatch application commands or write EEPROM. Power-up/reset does not implicitly send a message or settings to the slave.

## 5. Message editor

### 5.1 State and data

The editor has two logical states, independent of line collection:

| State | Meaning |
|-------|---------|
| TOP_LEVEL | Accept commands, top-level blank clear or initial text. |
| EDITING | Build replacement text in the shared staging buffer. All nonempty lines are literal data, including lines beginning with command introducers. |

```mermaid
stateDiagram-v2
    [*] --> TOP_LEVEL
    TOP_LEVEL --> TOP_LEVEL: command / deliberate blank clear
    TOP_LEVEL --> EDITING: first valid or truncated text line
    EDITING --> EDITING: append valid nonempty line or truncated prefix
    EDITING --> TOP_LEVEL: blank line with nonempty staging / commit
    TOP_LEVEL --> EDITING: invalid initial text / report error, empty staging
    EDITING --> EDITING: capacity exceeded / retain up to 239 bytes, warn
    EDITING --> EDITING: full staging and nonempty line / ignore input, warn
    EDITING --> EDITING: invalid line before staging is full / clear staging, report error
    EDITING --> TOP_LEVEL: first blank line (empty staging) / deliberate clear
```

On the first message text line, request the controller to stop local playback or manual output and deassert only the transmitter's own signal; clear the staging length, not the active committed message. If the line is valid, append it (or its retained prefix if truncated); otherwise report the error and start with empty staging in EDITING. A local message update is rare, so the transmitter may pause every other application activity during EDITING: stop playback/output, cancel any old outgoing message operation, and suspend radio sends/manual refresh, PWM/status housekeeping and ordinary playback logging. Do not poll the code key at all during EDITING; manual keying cannot take over the output. Only serial input and necessary editor feedback run until successful commit or reset. No new radio transmission is initiated on entry or during editing, even if the previous mode was manual ON. The slave continues independent playback; it is not instructed to stop or enter the editor. Invalid text restarts entry within the editor while capacity remains. Once staging is full, further nonempty input is ignored until the terminating blank line. There is no requirement to service these suspended activities, hold a waveform phase, buffer missed key transitions or allocate concurrent message copies. Stage text using one shared buffer; in slave mode the same storage is reused by cooperative radio assembly instead.

Before each append, calculate remaining capacity using bounded lengths, then append only the portion of the retained line (up to 63 bytes) that fits. If any bytes are discarded because of the total-message limit, warn and preview the retained message. Concatenate with no inserted characters whatsoever. Store an in-RAM NUL after the current staging data for bounded display convenience. Do not copy incoming delimiters, and do not alter case, spaces, modifiers or the originally supplied bytes.

By design the editor may stay open indefinitely while the user types, and the transmitter is permitted to remain exclusively in its editor throughout that interval. The previous committed message and EEPROM remain untouched. Do not make an inter-line timeout automatically commit or delete anything, or invent a required new cancel or escape command. Reset discards uncommitted staging and reads the existing EEPROM record normally. A blank line remains the ordinary completion mechanism; the user can then enter another replacement.

Print the prompt `> ` before waiting for each continuation line, including after a rejected or truncated line. End the prompt line when the input line arrives, so preview, diagnostics and resumed playback start on their own lines. Do not print the prompt outside the editor.

### 5.2 Commit and failure

A valid blank line in EDITING with nonempty staging is the only event that commits the staged text, including at exactly 239 bytes; do not interpret that blank line as a separate clear. A blank line as the first line of entry, including after an edit error has restarted entry with empty staging, deliberately clears the previous message and exits EDITING. Validate the full length/representation, stop/cancel any transmit operation holding the old text, replace the committed text via the store, and save the existing EEPROM representation synchronously. Return the editor to TOP_LEVEL and resume normal application servicing; restart from the beginning if the controller permits, and in master mode request a single new radio message transaction. A further genuine blank line outside editing deliberately clears the message.

The controller owns the commit (and safe output state), not the parser. Stop output before a potentially long message save. No async EEPROM workflow, extra persistent setting or full TX duplicate buffer is needed. Do not continue playing an old cursor into mutable data. A local valid commit need not wait for any receiving device.

For an invalid top-level command, reject only that line; keep the prior message, settings, editor and mode unchanged. For an otherwise valid overlong text line, retain up to the first 63 bytes subject to the remaining message capacity, warn and preview the accumulated text without clearing staging. A total-message overflow retains the first 239 bytes and discards excess input with a warning; further nonempty lines at full capacity are ignored. For an invalid text line before staging is full, or a full-message validation failure at commit, discard the entire staged replacement, including all previously entered lines, rather than committing invalid data. Keep the previous committed message in RAM and EEPROM. Consume only the remainder of the offending line through its delimiter (using DISCARD_LINE where needed); the next complete line is accepted as the beginning of a fresh replacement, not discarded or interpreted as a command.

Print a clear error and invitation to restart message entry, for example "Invalid message; entry cleared. Enter message from the beginning." Reset staging length to zero and set its first byte to NUL. Remain in EDITING with output OFF. There is no separate discard-edit state, no required blank line to recover, no automatic playback restart, and no additional cancellation syntax. A subsequent valid text message is committed normally on a blank line. A blank line immediately after an error is the first line of the restarted entry: it deliberately clears the previous committed message and exits the editor. The error itself neither clears the committed message nor transmits anything.

### 5.3 Exact capacity and existing edge behavior

The normal writable text length is 239 bytes, plus NUL in the existing 240-byte message area. The 240-data-byte legacy read/synchronization case documented in V7.md and RADIO.md does not increase USB text-entry capacity. In RAM, the shared staging/committed buffers can accommodate the extra terminator needed for that exceptional legacy read; the serial editor must still enforce 239.

Exactly 239 bytes assembled from valid lines must never be truncated or trigger overflow solely because the terminator follows. A 240th data byte is discarded with a capacity warning, not treated as an implicit new command or cause to discard the staged message. The old code automatically commits when it reaches 239 accumulated bytes, even without a blank line; a further blank line can then clear the just-committed message. This conflicts with the documented blank-line commit workflow.

The v7 requirement is to keep a full 239-byte edit pending indefinitely until a genuine blank line, exactly as for a shorter message. Reaching the limit must not cause an EEPROM write, radio transmission, playback restart or transition to TOP_LEVEL. A blank line then commits the complete 239-byte message once; only a further blank line at TOP_LEVEL clears it. If a line extends beyond the remaining capacity, retain only the portion that fits, warn and preview the complete 239-byte staged message. If another nonempty line is submitted before the commit, consume and ignore it with a capacity warning, including malformed input; preserve both the full staged message and the previously committed message. This deliberately corrects the legacy automatic-commit behavior.

### 5.4 Examples

The following tables use "blank" for an actual empty line, not an idle period.

| Top-level input sequence | Result |
|-------------------------|--------|
| HELLO, WORLD, blank | Store HELLOWORLD; start from beginning. |
| #20, _E E, blank | Store #20_E E unchanged; modifiers interpreted during playback. |
| HELLO, ^1, >0, *s100, blank | Store HELLO^1>0*s100; do not execute any embedded command. |
| ^1, ^0, ^ | Enter manual ON, then manual OFF, then wait P and resume/synchronize the stored nonempty message (idle if empty). |
| *s00100, *p3000 | Set dot to 100 ms then pause to 3000 ms; send existing absolute settings in master mode. |
| blank | Deliberate clear, not a no-op. |
| Invalid text, blank | Restart entry after the invalid text; the first blank line of the restarted entry deliberately clears the stored message and exits the editor. |
| HELLO, overlong valid text line, WORLD, blank | Retain HELLO, append the first 63 bytes of the overlong line with a warning and preview, append WORLD and commit the concatenation. |
| HELLO, overlong valid text line, blank | Retain HELLO, append the first 63 bytes of the overlong line with a warning and preview, then commit on the blank line. |
| 238 staged bytes, ABC, further nonempty line, blank | Append A, warn and preview all 239 staged bytes. Ignore the further nonempty line with a warning. Commit the retained 239 bytes only on the blank line. |
| Invalid top-level ^1extra, then ^0 | Reject the malformed command; process the next complete valid command normally. |

All examples retain their meaning when lines arrive over multiple service calls, several lines arrive in a single burst, or CRLF is split across iterations. No command or text line is processed before its delimiter.

## 6. Cooperative scheduling and manual mode

The master/standalone main loop services the top-level line collector even while an old message is playing, the signal is in a long OFF pause, or manual control owns the output. Merely receiving a partial command or unrelated byte is not a reason to abort a waveform; a valid action or initiation of an edit can do so. During an exclusive text edit, all other application servicing may stop. Reuse the incremental line collector/editor; no additional concurrency scheme or separate parser is needed. Outside explicit edit/persistence exceptions do not use `while (!Serial.available())`, `delay(10)`, `Serial.flush()` as a wait, or Stream timed reads.

At 9600 baud with 8N1 framing, each byte occupies about 1.04 ms on the wire. An initial service budget of up to eight data bytes per loop and at most one completed-line event per iteration is ample relative to the parent design's 2 ms normal service interval target, provided it is actually achieved. Measure on the actual AVR core. When a budget is reached in normal operation, return to key/radio/playback/status work; leave any unread bytes in the existing HardwareSerial RX buffer for the next iteration. During the exclusive edit, the normal-service budget is relaxed; simply continue servicing editor input and feedback. Do not repeatedly loop until the UART is empty under continuous traffic. One line copy/validation is bounded by 63 bytes; dispatch promptly rather than waiting for diagnostic output.

Synchronous EEPROM commits are an explicit exception, not a normal serial processing method. The AVR core's usual small RX ring can overflow if a host floods it during a rare long save or other stall; the ordinary HardwareSerial API may not report every dropped byte. Do not claim end-to-end loss detection for an unframed legacy text console. No new handshake, mandatory pacing, driver change or concurrency design is proposed for those rare writes. Measure normal throughput and the exception separately. The existing manual re-entry workflow remains available.

### 6.1 Manual-key interaction

The old `testRoutine()` uses a blocking key loop and exits on the presence of a serial byte, without consuming that byte. In v7, by agreement, local manual-key mode on the slave exits only by physical reset; radio packets and serial input are ignored for mode control.

Preserve non-blocking key sampling and the ability to exit the key-driven test mode by an explicit serial mode-changing action. On the master/standalone, pass received bytes to the ordinary line collector without any mode/output change merely on byte arrival. Continue key-driven manual control while collecting, validating and dispatching `*s` or `*p`; update RAM and EEPROM but remain in that manual mode without forcing OFF. A follower change likewise does not change ownership. Partial/invalid commands leave manual mode unchanged, whether key-driven or established by `^0`/`^1`. Only a mode-changing action exits transmitter manual control (such as `^`, `^0`/`^1`, clear or new message entry), regardless of the physical key level. Entry into local-key mode during normal operation is by debounced logical rising edge only, so a held key cannot re-enter after such an action. No separate held-key gate is needed. If exiting requires remote manual OFF, send it promptly, except when entering the editor; no blocking key wait. Playback resumes through a valid ^ or new message, not merely arbitrary pending input.

Before starting an exclusive local edit, leave only the transmitter's own manual/test output OFF and cancel its refresh without sending OFF or any other radio packet. If the slave was remotely asserted ON, its existing remote manual-control timeout forces that signal OFF one minute after the last eligible ON update. Autonomous slave playback is unaffected by the master's editor. The transmitter does not sample the code key during message entry or capture any transitions. On leaving the editor, reinitialize the key debouncer from the current pin level without generating a press event; do not replay events or catch up expired periodic refreshes. A valid message commit resumes normal playback regardless of the key level. Only a subsequent debounced key press can take over. Preserve the auxiliary-controller startup-held key behavior; an initial held key selects manual mode and the local output follows the debounced key, without special startup pulse suppression on the slave. While the slave is in LOCAL_KEY, ignore all radio traffic (including settings) without disabling or reconfiguring the receiver. Ignore serial input for mode control; only physical reset with the key released at startup restores normal operation.

### 6.2 Bounded console output

Preserve existing useful prompts/instructions, message preview followed by the '<' indicator, clear/commit and timing/manual/follower reports, and playback diagnostics. The preview represents the accumulated staged text, not the old committed text. Output formatting changes must not require a new input workflow.

Serial TX can block once its ring is full even when RX parsing is non-blocking. Use a small bounded writer serviced from the loop, testing `Serial.availableForWrite()` and writing at most the available space and a fixed byte budget. Keep constant text in flash. Avoid constructing arbitrary String objects or enqueueing full previews/messages. Stream a preview from the shared staging buffer with an explicit offset and bounded length; ensure the view stays valid while it is used. If another line arrives or the edit completes/fails, coalesce/cancel an obsolete preview before reusing that buffer. Prefer the latest valid preview rather than requiring all old previews to finish. Normal human-paced input should display the preview and '<' as before.

Prioritize command/commit/error feedback and current edit preview above repetitive playback character logging. During exclusive editing, no playback/key/radio service deadlines apply to preview output; the only reason to pace it is to preserve serial input and useful editor feedback. Coalesce/drop nonessential diagnostics during bursts; do not allow a full log queue to block parsing, playback, key or radio service. Do not claim a radio transmission was remotely committed; distinguish local command success from local TX failure or unconfirmed transmission.

## 7. Memory and validation boundaries

Retain the parent SRAM budget: 64-byte line buffer, 241-byte active message and one shared 241-byte staging/editor buffer (including room for the legacy read case), existing AVR UART buffers, and small fixed parser/editor state. State includes current length, CRLF flag, discard state, staging length and a small pending-event/value representation. No additional full message/line copies, dynamic allocation or large queue. Inspect static RAM, stack and flash for the complete Nano/Uno build.

The parser is not the Morse encoder, EEPROM decoder, timing scheduler, or radio packet parser. It uses the common text/timing validators and controller entry points so valid local and remote operations have the same effects. Preserve the same committed byte sequence through local text entry, EEPROM and RADIO.md's wire format. Text validation must not reject ordinary text merely because it contains an invalid character for the current interpretation mode; that is a playback diagnostic.

## 8. Verification plan

### 8.1 Deterministic parser/editor tests

Feed byte arrays in arbitrary bounded service chunks with injected time and application-event capture; no real sleeps or UART hardware needed for pure logic. Verify events, stored/staged text and mode/persistence requests separately.

| Area | Cases |
|------|-------|
| Delimiters | LF, CR, CRLF; CRLF split across services, consecutive CRLF pairs, leading blank, no data/idle, whitespace-only line; multiple commands in one burst and one byte per service. |
| Unterminated input | Incomplete command, apparently complete ^0/^1/^ or numeric command without delimiter, text without delimiter, and an overlong line without delimiter. Insert long idle intervals (including millis rollover); verify no dispatch, synthetic blank, commit or error recovery until a real delimiter. |
| Command recognition | Every valid command; command prefixes embedded in text/edit lines; leading/trailing spaces; uppercase timing opcode; missing or extra arguments, malformed booleans and unsupported prefix combinations; next valid command after an invalid one. |
| Numeric validation | Zero, leading zeros, 1, defaults, UINT32_MAX, UINT32_MAX+1, excessively long digit sequence, nondigit, signs/decimal/fraction/whitespace, largest representable multiplication, P = 10T − 1 and P = 10T, P = 86,400,000 and P = 86,400,001, and speed changes that cross the 10:1 boundary against the current pause. Invalid commands have no state/save/TX effect. |
| Line capacity | 0, 1, 62, 63 and 64+ data bytes, delimiter immediately after full line, truncation warning and exact retained 63-byte preview, overflow suffix with ^1, overlong command rejection, split CRLF after overflow, NUL in command/text including discarded suffix. No accidental clear or command execution. |
| Message entry | Single/multiline concatenation, modifiers and whitespace, blank commit/clear, 238/239 bytes pending without commit until blank line, verify no EEPROM write/TX/restart on reaching 239, successful blank-line commit of all 239 bytes, truncation to remaining capacity on overflow, ignore subsequent nonempty lines at full capacity without losing staging, many lines over multiple iterations, invalid bytes before full capacity, leading 0xFF, rejected edit discards all staged text, error prompt, next line starts a fresh entry without an intervening blank, blank immediately after error deliberately clears old text and exits editing. Old committed message survives failure until an explicit subsequent commit or clear. |
| State transitions | Edit starts in playback/manual/paused states; exclusive edit may suspend all other transmitter activities, with no key polling or manual keying; explicit resume with full configured P before restart, empty stored message, reset mid-edit, key held or released when editor exits (playback resumes without synthetic or replayed key transitions), failed local edit restarts with empty staging and output OFF, invalid top-level input, timing/follower setting while paused/manual, follower commands during playback on master/standalone and corresponding packets on slave preserve the current message position and do not insert a repetition pause, incomplete/invalid timing input during keying, full resulting P before restart after timing changes in playback (including repeated timing commands during that pause), same-value setting resend. No automatic exit from manual or resume after failed radio message. |
| Role policy | Standalone has all local operations without RF; master sends each valid operation once, ^ sends unchanged text only and does not change any settings, boot sends nothing; slave USB is diagnostic only, including reset-only LOCAL_KEY with all radio traffic ignored. In FAULT verify specific console diagnostic and no command dispatch, output or EEPROM writes. |
| Bounded service | Continuous input, long gaps, slow TX writer, coalesced preview, obsolete preview invalidation, event consumption and buffer bounds. No busy-wait, unbounded queue, stale buffer reference or repeated commit. |

For each rejected input, verify unchanged active message, settings and EEPROM, with explicit mode behavior as defined above. Test the line collector separately from the grammar/editor, then test them together; parsing only whole strings does not establish non-blocking line correctness.

### 8.2 Target tests

1. Test the actual Arduino Serial Monitor at 9600 baud with LF, CR and CRLF and any existing host-side tool using line endings; replay the normal supported v6 workflow verbatim. Verify unterminated commands do not execute, even after a long idle interval.
2. Enter commands during dot, dash, letter/word gaps, inter-message pause, continuous manual ON/OFF and key-driven test mode. Confirm responsive dispatch and proper logical output state. Measure normal time from a complete valid line to action, independently from any rare EEPROM save.
3. Enter text slowly by line; send several short lines and blank in a single burst; reach 239 characters and wait before entering a blank line; verify no automatic commit, then commit all 239 characters. Exceed line and message capacity; verify the retained prefix is displayed with a warning, staged text is preserved, additional nonempty lines at full capacity are ignored and there is no save before the blank-line commit. For invalid text before capacity is reached, verify recovery by re-entering the message from the beginning without an intervening blank line.
4. Exercise the manual key and auxiliary controller during normal serial command entry, and radio transmission while commands arrive. Verify only transmitter output stops during a message edit and normal servicing returns on leaving the editor; verify no code-key polling or manual output during editing and successful commit regardless of the current key position; missed key transitions are discarded. With a slave playing a different message at a different speed, verify no packet on editor entry or during editing (including error recovery), uninterrupted autonomous slave output and synchronization only on a valid commit. From remote manual ON, verify no OFF packet and timeout after one minute without eligible ON updates. Verify unchanged GPIO wiring, follower behavior and normal manual refresh. Enter local slave keying, send all radio command types and serial bytes, and verify none exits local mode or changes settings; verify only physical reset restores normal reception. Stress RX and TX UART buffers with playback diagnostics; measure main-loop/radio-service gaps outside exclusive editing.
5. Test the user-initiated retransmission after a slave loses an incomplete message; the slave remains paused with its stored text intact until a successful new transmission. Verify no slave transmission or automatic retries.
6. Load each bank from existing EEPROM without erasing it; verify bytes correspond to the previously stored messages and settings. Exercise a valid local commit, deliberate clear and timing/follower setting updates; check exact old EEPROM offsets and changed-byte-only updates. Inject invalid initialized EEPROM and verify a specific console FAULT diagnostic without defaults substitution, modification, radio operations or playback until physical attention and reset.
7. Compile with RF24 1.4.7 and GPIOUtils 2.4.4 on classic Nano and Uno; measure flash/static SRAM, stack headroom and throughput. Measure rare synchronous save latency separately from normal waveform timing; document limits without introducing a new host protocol.

## 9. Agreed decisions

This document specifies the agreed incremental parser and editing model without implementing it. The following decisions are settled; service budgets remain subject to testing:

1. Agreed: timing commands do not exit key-driven manual mode; timing changes during playback wait the full resulting P before restart. Transmitter mode-changing commands exit keying regardless of the key level; only logical rising edges enter local manual-key mode, with no separate held-key gate. Editor mode does not sample the key or transmit; the slave independently plays its own message. Slave local keying follows the physical key and ignores all radio traffic and serial exits until physical reset. ^ synchronizes only the message. The agreed local edit-error policy clears staged text on invalid data before capacity is reached, reports the error and restarts message entry with output OFF; length overflow instead truncates and preserves staging. Radio reception failure retains the committed message and pauses output.
2. The accepted `*s` and `*p` value ranges for new settings are agreed in section 4.1: positive dot duration, pause at least ten dot durations and at most one day. Genuinely invalid initialized EEPROM is a persistent FAULT with specific serial diagnostic and physical attention/reset, not automatic repair or substitution of defaults. Measure timing accuracy, service budgets, normal UART throughput and diagnostic behavior on hardware.

Suggested implementation order after approval: deterministic line collector and tests; grammar and numeric validation; editor and bounded recovery; application command dispatch and persistence/transmission integration; bounded diagnostic writer and hardware verification. Keep the stages independently reviewable.

No source code, serial input syntax, EEPROM layout, radio implementation or release version is changed by this document.
