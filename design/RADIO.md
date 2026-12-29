# morseR24 v7 — Radio Protocol

Status: proposed detailed design; no implementation
Parent design: [V7.md](V7.md), especially sections 3, 6, 7 and 9.
Related design: [PLAYBACK.md](PLAYBACK.md)
Development branch: `v7`

## 1. Scope and compatibility

The radio sends text, settings and manual-control state, not encoded Morse pulse trains. Each device generates its own waveform. The slave retains the committed message and settings and can play independently of the master.

The primary requirements remain unchanged:

- **HW-01:** no wiring changes. Retain the existing CE/CSN, SPI, role, channel, device-ID and radio-power jumpers.
- **SER-01:** no USB text input changes. No new commands, required configuration dialogue or changes to existing command syntax or timing units.
- **EE-01:** no EEPROM layout changes, reinitialization or new radio metadata in nonvolatile storage.
- Use GPIOUtils 2.4.4 or later for cooperative timers and RF24 1.4.7 or later, after testing the specified APIs against the minimum version.
- Keep radio service, playback, key sampling and console handling cooperative in normal operation. Message updates and speed/pause changes may interrupt output at any time; there is no requirement to preserve the interrupted waveform or cursor. Rare synchronous EEPROM writes are permitted. Do not invent concurrency to maintain output during these operations.

The protocol is strictly one-way: one master transmits to the selected radio address, and the slave only listens. There is usually one slave; other slaves on the same address may passively receive the same packets without special handling. This is not a life-critical or guaranteed-delivery system. If an update is lost, the user detects the problem and reissues the existing command (typically ^ for a message). RF24 CRC protects individual radio frames from accidental corruption, not authentication. This is a trusted local radio system, not a security protocol.

The new packet format is incompatible with v6. Upgrade participating master and slave firmware together, preserving their settings and wiring. No legacy decoder or dual-protocol operation is proposed.

### 1.1 Baseline problems

The existing firmware sends a one-byte token and 31 bytes of text or control data, waits 100 ms between text fragments and uses zero data/extra empty packets as termination. The slave clears its active message on the first packet and waits in a blocking receive loop. A lost chunk can result in an incorrectly committed truncated message; an unexpected token can halt the firmware. The transmitter ignores the return value of radio.write().

Issue [#33](https://github.com/topquark22/morseR24/issues/33) reports a 120-character message truncated at the receiver to 92 characters. The three-payload RX FIFO and blocking playback/receive code are incompatible with reliable burst reception. Version 7 fixes both scheduling and framing so that incomplete messages are rejected rather than played, and must not merely increase the inter-packet sleep.

## 2. Link configuration

### 2.1 Existing hardware mapping

| Function | Configuration |
|----------|---------------|
| Radio disabled | D4 LOW (standalone, D8 HIGH). No RF operations or remote manual-control timeout. |
| Role | D8 HIGH master; LOW slave. Sample at reset. |
| CE / CSN | D10 / D9; no RF-NANO alternate pinout. |
| SPI | D11–D13, existing 8 MHz SPI setting; verify hardware. |
| Channel | 40 + 10 × digitalRead(A2) + 20 × digitalRead(A3); default 70 with both open. Preserve MORSER24_RADIO_CHANNEL_BASE. |
| Address / bank | Existing five-byte address DEVICE_ID_BASE + bank, where bank = 2 × !digitalRead(A4) + !digitalRead(A5). Default base 0x600DFF2440. Preserve MORSER24_DEVICE_ID. |
| PA level | Existing 2 × digitalRead(A0) + digitalRead(A1) mapping to MIN, LOW, HIGH, MAX. |

Validate the computed channel (0–125, subject to local authorized frequency use) and five-byte address range without overflow, including compile-time overrides. A4/A5 select the existing shared radio address and EEPROM bank. Do not repurpose these jumpers to assign per-slave identities.

### 2.2 Explicit RF24 settings

| Setting | Proposed initial value |
|---------|------------------------|
| Data rate | RF24_1MBPS |
| Address width | 5 bytes; retain the existing RF24 address serialization |
| Payload | Exactly 32 bytes, fixed/static payloads |
| Packet CRC | 16 bits |
| Dynamic payloads / ACK payloads | Disabled |
| Hardware automatic acknowledgment / retries | Disabled; the slave must never transmit even a hardware ACK. |
| RX pipe | Slave only: pipe 1, configured address. |
| TX destination | Master only: configured address. |

Explicitly configure these parameters instead of relying on RF24 defaults, including `setAutoAck(false)` on both devices. Check radio.begin(), chip connectivity and supported data rate; verify effective configuration and transitions in hardware tests. All participating devices use the same channel, address and link settings. If a required radio is missing, fails initialization or has a confirmed operating hardware failure, enter a latched hardware FAULT, report it, deassert output, invalidate the remote assertion and disarm its timeout. Do not attempt automatic reinitialization or retry initialization. The user must attend to the hardware and reset the device; the next startup attempts ordinary initialization. The fault loop services status/diagnostics without further RF operations. An ordinary lost message, invalid packet or recoverable TX error is not evidence of hardware failure.

### 2.3 One-way delivery

There is one protocol, with no alternate delivery modes, receiver discovery, reply windows, application acknowledgments or automatic message retransmission. The master sends each message once. Master and slave play their own stored messages with their own timing settings; these need not match. Entering or remaining in the master's local editor initiates no packet of any type, including manual OFF or refresh. A previously airborne packet cannot be recalled; if an earlier message transmission is abandoned, the slave handles incomplete reception as usual. Otherwise autonomous slave playback continues unaffected, and a remotely asserted ON is subject to the ordinary one-minute timeout. The slave validates the complete received message before replacing its previous committed text. An incomplete active reception leaves output paused, with the prior text intact. A transmission may be lost altogether; the user can retry using the existing commands. A master-side TX completion only indicates local transmission, never successful reception or persistence.

## 3. Frame layout

All frames are exactly 32 bytes, explicitly serialized. The wire representation does not depend on C++ struct packing, AVR int size or EEPROM byte order. Use unsigned little-endian integers (consistent across v7 peers); the legacy v6 big-endian integer packets are not accepted.

| Byte offsets | Width | Field |
|--------------|-------|-------|
| 0 | 1 | Magic/version: 0xD7 |
| 1 | 1 | Frame type |
| 2–5 | 4 | Master session ID |
| 6–9 | 4 | Operation sequence number |
| 10–31 | 22 | Type-specific body; all unused bytes zero |

The marker cannot be a valid v6 packet token (1–5). A v7 device rejects a frame with any other marker, unknown type, wrong direction or nonzero reserved bytes. Do not treat invalid traffic as a message, clear, manual edge, manual-state refresh or session start. An old device receiving v7 traffic is not supported and may report a protocol error.

The master session ID identifies a volatile period of operation, not the radio address or a persistent device ID. Sequence 0 is reserved for SESSION. All other commands have a nonzero sequence; the fragments of one message share its sequence, and each newly generated manual refresh has its own sequence. A user-initiated resend is a new operation.

### 3.1 Packet types

| Type | Value | Direction | Body |
|------|-------|-----------|------|
| SESSION | 0x10 | Master → slaves | All body bytes zero. Sequence 0. |
| BEGIN | 0x11 | Master → slaves | Byte 10: total text length L; bytes 11–12: whole-message CRC-16; remaining zero. |
| DATA | 0x12 | Master → slaves | Byte 10: fragment index k (zero-based); bytes 11–31: up to 21 data bytes, unused suffix zero. |
| END | 0x13 | Master → slaves | Same body as BEGIN, same session and sequence. Explicit commit request. |
| MANUAL_SET | 0x20 | Master → slaves | Byte 10: logical state (0/1); remaining zero. Explicit mode/state change. |
| MANUAL_REFRESH | 0x21 | Master → slaves | Byte 10: current logical state (0/1); remaining zero. Fresh sequence. |
| SPEED | 0x22 | Master → slaves | Bytes 10–13: dot duration in milliseconds, uint32; remaining zero. |
| PAUSE | 0x23 | Master → slaves | Bytes 10–13: inter-message pause in milliseconds, uint32; remaining zero. |
| FOLLOWER | 0x24 | Master → slaves | Byte 10: enabled (0/1); remaining zero. |

The application validates the resulting speed/pause pair against the same accepted ranges as serial input, including multiplied phase durations: positive dot duration, and a pause of at least ten dot durations and at most 86,400,000 ms (one day). Validate each received setting against the other setting currently held by the slave before applying or saving it. Booleans accept exactly 0 or 1. No raw EEPROM addresses, arbitrary remote GPIO commands or authenticated device identities are present in the protocol.

### 3.2 Session and sequence semantics

A session is announced only when there is an actual user-initiated radio operation, not just because the master powered up. Include SESSION before each message, setting command and explicit manual-state command; repeat it periodically during active manual refresh so a restarted slave can recognize the session. Announcement alone never starts playback, erases the message, changes settings or asserts a signal.

- Obtain a nonzero 32-bit session tag when commencing a new master session, using available volatile timing/entropy (for example, the timing of user input). Investigate and test actual variation on Nano and Uno; do not claim guaranteed uniqueness or assume an unused floating analog pin, hardware serial number or cryptographic RNG. Do not write a boot counter to EEPROM. Flush stale radio FIFOs on initialization.
- Master increments a 32-bit operation sequence for each new operation and each new manual refresh. A deliberate resend via ^ or another existing command receives a new sequence. Require a new session before sequence exhaustion; no in-session wrap or signed comparison ambiguity.
- A receiver accepts commands only for its announced session. A repeated SESSION with the same tag is idempotent and does not reset freshness checks.
- On a valid new SESSION, abort incomplete assembly, invalidate old sequence history and clear any remote manual assertion and disarm its timeout without restoring stale ON. Keep the committed message/settings and current playback or paused state if no interrupted transaction or remote manual control was active. If an incomplete transaction is aborted, leave output paused. A SESSION is not evidence of a fresh manual command. Ignore the immediately retired session's announcements/traffic during the current session to tolerate delayed frames.
- Maintain bounded RAM-only freshness state: a shared mode/message sequence high-water mark for BEGIN and manual commands, plus last accepted sequences for each setting type. DATA/END packets are accepted only for the matching active message operation. A later valid manual event or BEGIN supersedes earlier mode operations; delayed BEGIN/END cannot resume playback after a newer manual command.
- Freshness checks apply before changing output or persistent state. Ignore stale or duplicate completed commands; do not write EEPROM or restart playback on duplicate completion. Reject conflicting metadata or data within an active message.

Session/sequence state is lost on reset; no durable exactly-once execution or replay protection is claimed. A boot-tag collision can cause new requests to be rejected as stale; recover by a new session or deliberate reset/resynchronization. Test resets and deliberate colliding tags. The first implementation must reject stale frames during ordinary running; it cannot establish uniqueness or freshness against arbitrary replay across power loss with the existing hardware/EEPROM restrictions. Do not add EEPROM metadata to solve that problem.

## 4. Message transfer

### 4.1 Text encoding and fragmentation

Transmit the original text bytes exactly, including ASCII modifiers and spaces, not parsed or normalized character codes. No NUL terminator on the wire. L is the declared number of data bytes (0–240); normal USB message entry remains at most 239 characters plus terminator. Reject embedded NUL and other bytes prohibited by the common message validator, without changing valid serial inputs or rejecting merely unrecognized playback characters.

The 240-byte case supports synchronizing a valid existing full-area legacy EEPROM message (EE-01). The proposed receiver representation may hold 240 data bytes with an extra in-RAM NUL; for this exceptional length, preserve the legacy full area on save without writing a terminator into the settings region. Normal messages retain the existing terminating-NUL convention. Confirm this legacy edge behavior on hardware before release; never silently truncate an existing message or change the entry capacity.

With 21 data bytes per fragment, N = ceil(L / 21) (zero for L = 0), maximum 12. Fragment k contains bytes at offsets 21k through min(21k + 20, L - 1). Validate k < N before computing/copying the offset, derive the exact expected count from L, and verify the zero padding of the final fragment. Track the next expected index; no fragment bitmap, reordering or retransmission buffer is required.

Whole-message checksum: CRC-16/CCITT-FALSE (polynomial 0x1021, initial 0xFFFF, no reflection, final XOR 0), computed over the L text bytes in order, including spaces/modifiers and excluding padding, headers and terminator. Check vector ASCII "123456789" → 0x29B1; empty message → 0xFFFF. Serialize the CRC little-endian. Compare both BEGIN and END metadata. This detects accidental assembly errors in addition to RF24 link CRC; it is not cryptographic authentication.

| Text length | DATA count | Last fragment's data length |
|-------------|------------|-----------------------------|
| 0 | 0 | None |
| 1 | 1 | 1 |
| 20 | 1 | 20 |
| 21 | 1 | 21 |
| 22 | 2 | 1 |
| 120 (issue #33) | 6 | 15 |
| 231 | 11 | 21 |
| 239 | 12 | 8 |
| 240 (legacy full area) | 12 | 9 |

A message transmission is SESSION, BEGIN, DATA 0 through N−1 in order, END. END is always explicit, even for an empty message or exact fragment multiple. There is no untyped empty packet and no automatic repeat of the transmission.

Example (session 0x12345678, sequence 1, text `E`): CRC = 0xF991. The four fixed-width frames are:

```text
SESSION D7 10 78 56 34 12 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00
BEGIN   D7 11 78 56 34 12 01 00 00 00 01 91 F9 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00
DATA    D7 12 78 56 34 12 01 00 00 00 00 45 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00
END     D7 13 78 56 34 12 01 00 00 00 01 91 F9 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00
```

### 4.2 Receiver transaction

The receiver stages message data in the shared fixed buffer, with bounded length, CRC, next expected fragment index, identity and timeout state. Keep the previous committed message intact until validation, solely for failure recovery, not to maintain uninterrupted playback. On a valid new BEGIN, cancel/deassert playback, clear any remote manual assertion and disarm its timeout. A deliberate successful message commit (including ^ or a clear) is a request to resume playback of the committed message, or idle if empty.

| State | Behavior |
|-------|----------|
| IDLE | Await a valid new BEGIN; ignore DATA/END with no matching transaction. |
| ASSEMBLING | Store the next expected indexed fragment. An identical already accepted fragment or BEGIN is ignored; missing or out-of-order fragments abort assembly. |
| VERIFYING | Matching END has arrived and all fragments are present. Check complete length, data validator and CRC. Compute/check in bounded work slices if needed to meet normal loop latency. |
| COMMITTING | After validation and final precedence check, commit the complete buffer, synchronously save EEPROM, and return to IDLE. Keep playback stopped during the save; restart from the beginning after commit if permitted by mode arbitration. |

If END arrives before all fragments are present, a fragment is missing/out of order, CRC/validation fails, a duplicate conflicts with stored data, or matching metadata/length/padding/index is invalid, abort the assembly without committing. Ignore irrelevant malformed traffic without halting the MCU. No response or automatic retry is generated; the user may issue a new transmission.

An inactivity timeout aborts staging. Reset the timeout only on a newly accepted expected fragment; duplicates or unrelated traffic cannot keep it alive. A newer valid BEGIN may replace an incomplete transaction; manual takeover can cancel it. Do not reopen an aborted or completed message with the same identity. On failure, discard staging, retain the previously committed message in RAM and EEPROM, and leave logical output OFF with playback suspended. Do not automatically restart the old message or restore the prior manual state. Resume playback only on a deliberate successful message reception (including ^ synchronization) or another explicitly defined resume action. Explicit newer manual control retains its normal priority. The pause is transient and not persisted; a normal reset retains its existing startup behavior. No message must be cleared because a transfer failed. A valid explicit L = 0 transaction clears the message only after END and CRC verification.

The sender must not mutate its referenced committed text while transmitting it. Because updates are rare, cancel/supersede the previous transmission before replacing the buffer; no additional full TX copy or concurrency mechanism is necessary.

```mermaid
stateDiagram-v2
    [*] --> IDLE
    IDLE --> ASSEMBLING: valid BEGIN
    ASSEMBLING --> ASSEMBLING: next valid DATA
    ASSEMBLING --> VERIFYING: END and all fragments
    VERIFYING --> COMMITTING: content and CRC valid
    COMMITTING --> IDLE: save and restart
    ASSEMBLING --> IDLE: missing fragment / timeout / cancellation
    VERIFYING --> IDLE: invalid / cancellation
```

### 4.3 Sender and delivery policy

The master starts a transaction on a completed new message, explicit blank-line clear, or ^ synchronization (after the master's full configured pause P for a nonempty message; immediately if empty). Local commit and playback do not depend on whether any slave is reachable. Calculate the checksum from the stable message; all fragments come from that buffer without copying the full message. Announce and send one frame at a time using the cooperative link service. Use bounded pacing between frames to avoid filling the receiver FIFO, not a blocking delay.

Send one complete transmission. Do not repeat the message or individual fragments automatically, wait for confirmation, solicit responses or roll back local data. If the radio reports a local TX failure or timeout, abort the transmission and report the error. Otherwise report transmission completed, delivery unconfirmed. A receiver that detects an incomplete active transaction pauses output without changing its stored message. A receiver that never recognizes the start of a transmission cannot detect the loss and may continue playing its previous message. The user can issue ^ again to resend the current text, beginning a fresh transaction.

The master must remain responsive throughout transmission. A manual takeover may cancel message sending immediately; if a slave has already committed, it retains that message and obeys the newer mode state. If it has not committed it discards the superseded staging. Do not wait for the message transmission to finish before transmitting manual OFF.

## 5. Commands and manual control

### 5.1 Mapping existing USB workflow

| Existing action | Radio operation |
|-----------------|-----------------|
| Enter or remain in local message editor | No radio packets, including manual OFF or refresh. Stop only master output. |
| Message finalized by blank line | BEGIN/DATA/END transaction, including explicit empty clear where applicable; resume on successful commit. |
| ^ | Same transaction with the stored current text, even unchanged; send once after the master's full configured pause P, or immediately if empty. Deliberate resume/synchronization. The slave resumes upon successful commit; no second pause or mandatory settings snapshot. |
| ^0 / ^1 | Immediate MANUAL_SET OFF/ON; subsequent refreshes while in manual control. |
| Code-key press/release in manual mode | MANUAL_SET state transition; subsequent refreshes. |
| *s + milliseconds | Absolute SPEED, persisted as before. |
| *p + milliseconds | Absolute PAUSE, persisted as before. |
| >0 / >1 | Absolute FOLLOWER, persisted as before. |
| Master boot/reset | No automatic message or setting transfer. |

Keep ^ as a message synchronization/resume command, not an implicit broadcast of all settings (proposed conservative preservation of v6). Other timing and follower commands remain separate. No requirement for simultaneous physical waveform edges at master and slave; timing still occurs locally using the configured settings.

### 5.2 Settings delivery

Validate before applying or persisting the new value, then send the typed absolute value rather than a delta. For each accepted speed or pause change, update RAM and synchronously save settings. In playback mode cancel the current waveform, wait the full resulting inter-message pause P after the save, then restart from the beginning; no phase-boundary coordination or compensation. In manual mode (local key, local serial or remote as applicable), retain ownership and the current manual signal without a forced OFF due to the timing command, subject to normal remote manual-control timeout and fault handling. If paused after a receive failure, remain paused. The master and slave each apply this policy according to their local mode and validated settings. Follower changes apply via the output controller and do not restart message playback unnecessarily.

Send each setting command once. If it is missed, the user may enter the same command again; no automatic retry or acknowledgment is needed. Do not reapply older settings when a newer sequence for that field has been accepted. Duplicate commands within a session do not write EEPROM or restart playback again. If a receiver reset loses RAM duplicate history, EEPROM.update() still avoids writes to unchanged bytes; do not promise exactly-once restart after reset.

Serialize rare message/setting operations in the transmitter. A setting request can be queued/coalesced by field using bounded state while a message transfer completes; a newer message can supersede the earlier transfer. Local changes remain validated and effective; report any remote operation superseded or unable to be scheduled. No mandatory input delays or changes to command syntax. Manual transitions, especially OFF, always take priority over ordinary message or setting transmission.

### 5.3 Remote manual state and timeout

Agreed remote manual-control timeout: one minute (60,000 ms). The agreed initial refresh interval is 100 ms, subject to adjustment if hardware testing reveals a need. Send MANUAL_SET once, promptly on each deliberate state change; periodic MANUAL_REFRESH carries an absolute state and a fresh sequence. This refresh is for current manual output state, not automatic retransmission of messages or settings. An accepted OFF or OFF refresh turns the remote output OFF immediately; if OFF is lost and no further eligible ON update arrives, force it OFF one minute after the last accepted ON update. Old duplicates or unrelated packets do not reset the timeout. This applies equally to remote ON originating from `^1` or manual keying.

Slave behavior:

- A valid new MANUAL_SET supersedes an older message/mode operation, cancels playback and takes remote manual ownership, subject to local override and fault policy. Apply OFF immediately; apply ON only if permitted by safety/arbitration. A repeated same-sequence SET has no additional side effects.
- A fresh MANUAL_REFRESH updates only eligible remote manual control. OFF is always the safe logical state; a fresh OFF refresh may recover a missed explicit OFF transition and establish remote manual OFF when permitted. An ON refresh may maintain an already established ON state and reset the timeout, but cannot assert ON from idle, playback, PAUSED or remotely held OFF. Require an explicit fresh MANUAL_SET ON to initiate an assertion. This trades potential missing ON for fail-safe behavior.
- Start/reset the remote manual-control timer when an eligible remote ON is accepted. While remote ON is asserted, check elapsed time; at 60,000 ms without another eligible ON update, force OFF (logical 0), clear remote ownership of ON, disarm the timer, enter PAUSED and report the remote manual-control timeout (the finite communication-error indication in OUTPUT.md). Do not resume autonomous playback or reassert a previous ON merely because refresh traffic returns. An accepted OFF disarms the timer; do not report a timeout when the remote output is already OFF. A fresh valid explicit MANUAL_SET ON may assert again without an intervening OFF, subject to normal freshness, ownership and fault checks. A deliberate successful message resume (^ or new message) restarts playback. No separate timeout recovery latch is needed.
- A new session, hardware fault, or accepted message BEGIN deasserts an old remote manual output. On any failed active message update remain OFF. A slave reset initializes its output OFF, then may play the unchanged stored message normally; ON refresh alone does not re-enter manual mode.
- Manual state is RAM-only; never save it to EEPROM. A master in deliberate local manual mode may hold its own logical signal until user action; the slave's remote ON is subject to the one-minute remote manual-control timeout. A sustained deliberate ON can continue as long as eligible ON updates arrive within the timeout.

Off/stop, local key and the remote manual-control timeout have priority over an in-flight waveform or ordinary transmission. Maintain only the latest pending manual state: replace obsolete queued ON with OFF, never send a stale ON after a newer OFF. An already airborne frame cannot be recalled; send the current state next. Flush a stale hardware TX entry only when the radio is in a verified safe state; keep at most one radio payload in flight. If a slave is busy in the rare synchronous message save, playback is already stopped; a manual SET may be missed, particularly ON. A later OFF refresh or fresh explicit SET ON recovers the corresponding manual state safely. No concurrency or unsafe automatic ON recovery is required.

Local slave key arbitration remains an application-controller decision. Proposed default: local deliberate manual control has priority over remote assertion; process radio packets and check the remote manual-control timeout without allowing remote ON to override the local key. Require explicit mode release/resume before yielding. Do not let later stale packets restore ON. Confirm this policy with the auxiliary-controller workflow before implementation.

## 6. Cooperative link and scheduling

### 6.1 Radio service states

The link driver is distinct from message assembly and mode policy. It owns the RF24 object, single 32-byte scratch frame and the hardware TX slot. All I/O occurs on the main loop through bounded services, without requiring the IRQ pin to be wired. The application owns stable message/staging buffers and events.

| Link state | Work |
|------------|------|
| DISABLED | No RF operations. |
| RX (slave) | Remain in listening mode; drain a bounded RX packet budget, validate/dispatch each frame before reusing the scratch buffer. |
| TX_IDLE / TX_PREPARE (master) | Remain in transmit standby between frames. Before submitting exactly one frame, verify no in-flight TX and ready FIFO/status. |
| TX_PENDING | Start once, then poll status on later passes. Never call a blocking retry/standby method. |
| TX_COMPLETE | On TX_DS, distinguish local air transmission from delivery; advance to the next paced frame or idle. |
| TX_FAILURE | On deadline, unexpected MAX_RT or FIFO/status error, abort the operation and report its local failure. If the radio remains functional, safely quiesce TX, flush stale TX as needed and return to idle for the next user command. If hardware failure is confirmed, enter FAULT. |
| FAULT | Confirmed missing/failed radio; inhibit output, cancel all pending operations, report and indicate the fault until physical reset. No further RF operations or automatic reinitialization. |

The master configures the writing pipe and stays in transmit standby when idle; the slave configures its reading pipe and stays in receive mode. No role turnaround or reply state machine. No second in-flight TX payload, no dynamic queue and no SPI calls from a timer interrupt.

The exact RF24 1.4.7 source at [tag v1.4.7](https://github.com/nRF24/RF24/tree/v1.4.7) provides `startWrite(const void*, uint8_t, bool)`, `whatHappened(bool&, bool&, bool&)`, `isFifo(bool, bool)`, `flush_tx()`, `startListening()` and `stopListening()`. In this version startWrite submits one payload and pulses CE, rather than waiting until delivery; its bool return reports whether TX_FULL was set at submission, not TX success. Use the normal payload command (multicast argument false) with automatic ACK disabled, avoiding dependence on dynamic-ACK support. Poll status centrally; whatHappened reads and clears status bits, so no competing subsystem may consume completion flags. Use radio.available() to drain actual RX FIFO contents even after RX_DR has been cleared. Verify the API behavior, CE pulse and status/FIFO semantics in the compiled minimum version. Short internal hardware settling calls in RF24 are distinct from application waits and must be measured.

Do not use radio.write(), writeBlocking(), txStandBy() or any indefinite FIFO wait in a time-critical service. Do not flush RX as a normal response to a duplicate/invalid packet; it can discard unrelated valid data. Flush stale hardware state during initialization or recovery of a failed operation on otherwise functional hardware when justified, not while a live transaction owns it. Never use a TX failure as a reason to repeatedly initialize the radio. Check FIFO/IRQ state after timeout and before starting another send; use a bounded software timer even in no-ACK mode. In this mode TX_DS signifies transmission completion only, never receipt.

### 6.2 Main-loop order and physical limits

- Observe time-critical expirations and valid manual OFF/key events before any new output assertion. Service playback due transitions frequently except during deliberately stopped updates.
- Drain pending RX packets with a bounded budget (initially up to three, reflecting FIFO depth); dispatch mode/remote manual-control timeout events before allowing new playback or manual marks. Under bursts, return promptly to other work and continue draining on subsequent iterations.
- Process a bounded amount of serial input and select the highest-priority pending radio operation; run at most one new TX submission/transition per service budget. Do not schedule obsolete ON or stale transaction fragments after cancellation.
- Service asynchronous protocol deadlines/pacing, GPIOUtils periodic refresh, PWM/status and bounded diagnostic output. Use monotonic unsigned elapsed time and positive intervals; no delay() between frames.
- Rare synchronous EEPROM commit is the explicit exception. Validate entirely before committing, with playback stopped for message/timing changes when playing; manual timing changes retain manual ownership and signal subject to ordinary key, remote manual-control timeout and fault handling. If another command arrives during the save and is lost, the user can try again. Re-evaluate the remote manual-control timeout and faults after any synchronous save; no sender/receiver persistence coordination, EEPROM task queue or concurrency required.

Use GPIOUtils `SoftWatchdog` for relevant active receive and remote manual-control timeouts and `PeriodicTimer` for manual refresh, or simple rollover-safe elapsed deadlines where the latter more clearly express protocol states. Initialize timers, reset/cancel on state changes, never kick on arbitrary traffic. Keep timeout semantics distinct: link transmission, receive inactivity, remote manual-control timeout and waveform pause are different timers.

### 6.3 Initial timing parameters (not measured)

| Parameter | Proposed starting value |
|-----------|-------------------------|
| Normal radio-service interval | Target ≤ 2 ms (parent architecture); measure actual worst case |
| Frame TX completion deadline | 20 ms after admission |
| Inter-frame start spacing in a message | 10 ms, subject to completion and FIFO readiness |
| Manual refresh interval | 100 ms (agreed starting value) |
| Remote manual-control timeout | 60,000 ms (one minute, agreed) |
| Manual SESSION refresh | At most once per 100 ms refresh cycle (one announcement before refresh; measure and simplify if unnecessary) |
| Receive inactivity timeout | 1000 ms since BEGIN or last newly accepted fragment |

The one-minute remote manual-control timeout is an agreed requirement. The 100 ms manual refresh and normal radio-service target of at most 2 ms are agreed starting values for hardware testing; other timing values are proposed starting values. These are not demonstrated bounds. A maximum transmission has one SESSION, BEGIN, twelve DATA frames and END (15 frames). Normal 10 ms pacing is not proof against every stall, so completeness/CRC and FIFO service are also required. The slave's synchronous save occurs after the final frame; no sender wait for persistence is required. A lost or missing packet must not cause continuous blocking. A failed transmission on functional hardware is retried only on a new user command. A confirmed hardware failure requires physical attention and reset.

Manual preemption is independent of frame pacing. If a frame is already in flight, bound its completion/abort time; a newer manual OFF may wait for that short hardware operation but not the entire message.

## 7. RAM, reliability and diagnostics

Use one active text buffer and one shared staging/editor buffer; no separate full TX copy, received packet array or pulse list. The sequence and session values, expected metadata, next fragment index, cursors and timers are small fixed-size state. The master needs only one operation being transmitted plus coalescible pending absolute settings/manual state. The slave has one assembly and bounded sequence history. The single 32-byte scratch frame can be reused after RF24 has copied its bytes and after receive dispatch, provided no deferred consumer retains a pointer into it.

Do not store any protocol state in EEPROM. Keep existing settings and message offsets byte-for-byte compatible. A synchronous commit may fail to be atomic under power loss with the legacy format; no new persistent journal, checksum, receiver ID or counter is introduced. No incomplete/invalid transaction may start a persistent write.

Diagnostics should identify frame rejection, incomplete transfer, checksum failure, timeouts, supersession, radio fault and remote manual-control timeout at the affected device. Use bounded counters and non-blocking logs; repeating invalid frames must not flood the serial transmitter. Distinguish "locally committed", "sent (unconfirmed)" and "local TX failed". Do not claim a link TX_DS flag is proof of receipt or remote persistence.

## 8. Verification plan

### 8.1 Host/deterministic logic tests

- Golden wire vectors for every type, little-endian fields, CRC, reserved zero bytes, exact 32-byte buffers. Reject v6 markers, unknown types, wrong session, sequence 0 outside SESSION, invalid booleans/timing fields and invalid type-specific padding. No arbitrary invalid packet may assert manual output, clear a message or alter settings.
- Lengths 0, 1, 20, 21, 22, 31, 62, 120, 231, 239, 240 and 241 (reject over-capacity); correct exact-multiple termination, last-fragment count and no extra empty packet. Test all valid ASCII text inputs/modifiers without normalization. Test exceptional full-area sync without writing beyond byte 239 of message storage.
- Loss/duplication/out-of-order DATA, conflicting duplicates, missing BEGIN/END, wrong CRC, unsafe NUL, overlap/index out of range, conflicting metadata; check the old committed text remains intact and active reception failure leaves playback suspended. Commit only after all ordered fragments and validated END; never commit twice on a duplicate completion.
- Local TX failure/timeout, lost complete transmission, duplicate END, reset of either peer, sequence exhaustion, deliberately repeated session tag and stale announcements. Verify no automatic retransmission or slave transmission occurs, and a deliberate new ^ operation can resend successfully.
- Mode supersession: BEGIN during a mark or pause, abort incomplete update, newer manual SET/OFF during staging or verification, stale END after manual takeover, new text replacing pending TX; no stale restart or ON after OFF. Verify one ^ synchronization after the full configured master pause, cancellation/supersession of pending synchronization, immediate empty-message sync and no second pause on receiver. Verify speed/pause interrupt playback and restart only after a full resulting P, retain manual ownership/output on timing changes, and verify follower update does not implicitly resume; test the 10:1 and one-day boundaries using the receiver's current settings, including a previously missed setting command. Invalid settings do not change RAM/EEPROM.
- Manual refresh and loss: immediate SET, missed ON/OFF, duplicates, out-of-order refreshes, unrelated packets, remote manual-control timeout at 60,000 ms without eligible ON updates (both keying and ^1), no timeout while already OFF or while fresh ON updates arrive, OFF recovery, fresh explicit SET ON and deliberate message resume without an intervening OFF, no automatic ON from refresh after timeout/reboot; test local arbitration and command while receiving. Simulate synchronous save with stopped playback.
- Deterministic clock tests for pacing, bounded service, TX deadline, receive timeout and remote manual-control timeout across millis() wrap. Inject delayed service, no catch-up burst or automatic retransmission. Verify buffers and queue bounds.

### 8.2 Target hardware tests

1. Compile Nano/Uno with RF24 1.4.7 and GPIOUtils 2.4.4. Verify status polling, static payload and actual CE/CSN/power/channel/address configuration, TX_DS/deadline recovery, unexpected MAX_RT handling, FIFO drain, disabled auto-ACK and no IRQ wiring.
2. Run the original issue #33 120-character test, then all fragmentation boundary lengths and a long persisted message while a receiver is repeating a different message. Verify exact committed text and settings, no partial update on loss and no residual inter-message pause delaying reception. It is acceptable for the old output stream to stop during the update.
3. One master and one slave: deliberately lose/delay a frame, disconnect the radio, reboot either peer and resynchronize with ^. Verify incomplete active transactions leave the old message intact and output paused until a successful explicit resend, the slave never transmits (including hardware ACK), the master never retries automatically and manual resending works. A locally successful transmission is not evidence of receipt. Additional passive slaves, if present, should receive the same transmission without any special handling.
4. Use a logic analyzer to measure maximum normal radio-service gap, waveform timing outside deliberate updates, frame pacing, key-to-remote-output latency, one-minute remote manual-control timeout and actual worst-case EEPROM save latency. Stress serial output and simultaneous traffic; no starvation or stale manual ON.
5. Verify no transmission at ordinary master restart or editor entry/during editing (including manual OFF and refresh), uninterrupted slave autonomous playback with independently selected text and timings, synchronization on valid commit or ^, one-minute timeout for remote ON when editing stops refresh, separate timing/follower changes, user command compatibility, all channel/bank/power jumper combinations and hardware configurations. Test explicit clear, reset with old EEPROM data, and byte-for-byte EE-01 compatibility. Check radio-disabled standalone does not require RF hardware. Test startup/operating hardware failure, continuous status indication without RF reinitialization attempts, and successful normal startup only after physical attention and reset; verify EEPROM remains unchanged.
6. Measure flash/static RAM and stack headroom on ATmega328P with maximum message and worst normal traffic. Check fault diagnostics at the console without blocking waveform timing.

## 9. Decisions for review and implementation boundaries

This is a proposed wire protocol, not implemented firmware. Review these choices before implementation:

1. Fixed 32-byte frame, little-endian fields, 21 data bytes per fragment, whole-message CRC and 240-byte legacy synchronization handling.
2. Volatile session tag generation/recovery and bounded sequence history, without adding EEPROM state or claiming cross-reset replay protection.
3. The 100 ms refresh interval is agreed as a starting value, subject to hardware testing. Recovery after the agreed one-minute remote manual-control timeout by a fresh explicit SET ON or successful deliberate message resume without an intervening OFF is agreed; verify it in hardware. Confirm local slave key priority with actual key/auxiliary use. The agreed ^ resume policy uses the master's full configured P before synchronization, without a second pause on the slave. Preserve independent settings commands unless a settings snapshot on ^ is explicitly approved.
4. Initial link/receive timings and RAM budget. Measure on hardware before treating the numbers as release limits. The single unidirectional protocol, absence of acknowledgments and user-initiated retry policy are requirements, not open delivery-profile decisions. Confirmed radio hardware failure requires physical attention and reset, not automatic reinitialization.

Suggested implementation sequence after approval: codec/frame validation and deterministic transaction tests; async RF24 link service on the minimum library version; one-way transfer and fault injection; remote manual-control timeout; serial/controller integration and physical hardware verification. Keep each stage separately reviewable.

No source code, wire protocol implementation, EEPROM data, wiring or release version has been changed by this document.
