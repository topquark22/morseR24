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

The design targets one master per configured radio group and one or more slaves. It deliberately distinguishes message completeness at a receiver from evidence of delivery at the sender. RF24 CRC protects individual radio frames from accidental corruption, not authentication. This is a trusted local radio system, not a security protocol.

The new packet format is incompatible with v6. Upgrade participating master and slave firmware together, preserving their settings and wiring. No legacy decoder or dual-protocol operation is proposed.

### 1.1 Baseline problems

The existing firmware sends a one-byte token and 31 bytes of text or control data, waits 100 ms between text fragments and uses zero data/extra empty packets as termination. The slave clears its active message on the first packet and waits in a blocking receive loop. A lost chunk can result in an incorrectly committed truncated message; an unexpected token can halt the firmware. The transmitter ignores the return value of radio.write().

Issue [#33](https://github.com/topquark22/morseR24/issues/33) reports a 120-character message truncated at the receiver to 92 characters. The three-payload RX FIFO and blocking playback/receive code are incompatible with reliable burst reception. Version 7 fixes both scheduling and framing, and must not merely increase the inter-packet sleep.

## 2. Link configuration

### 2.1 Existing hardware mapping

| Function | Configuration |
|----------|---------------|
| Radio disabled | D4 LOW (standalone, D8 HIGH). No RF operations or leases. |
| Role | D8 HIGH master; LOW slave. Sample at reset. |
| CE / CSN | D10 / D9; no RF-NANO alternate pinout. |
| SPI | D11–D13, existing 8 MHz SPI setting; verify hardware. |
| Channel | 40 + 10 × digitalRead(A2) + 20 × digitalRead(A3); default 70 with both open. Preserve MORSER24_RADIO_CHANNEL_BASE. |
| Address / bank | Existing five-byte address DEVICE_ID_BASE + bank, where bank = 2 × !digitalRead(A4) + !digitalRead(A5). Default base 0x600DFF2440. Preserve MORSER24_DEVICE_ID. |
| PA level | Existing 2 × digitalRead(A0) + digitalRead(A1) mapping to MIN, LOW, HIGH, MAX. |

Validate the computed channel (0–125, subject to local authorized frequency use) and five-byte address range without overflow, including compile-time overrides. A4/A5 select a **group**, not a unique identifier for each receiver; they also select the EEPROM bank. Do not repurpose these jumpers to assign per-slave identities.

### 2.2 Explicit RF24 settings

| Setting | Proposed initial value |
|---------|------------------------|
| Data rate | RF24_1MBPS |
| Address width | 5 bytes; retain the existing RF24 address serialization |
| Payload | Exactly 32 bytes, fixed/static payloads |
| Packet CRC | 16 bits |
| Dynamic payloads / ACK payloads | Disabled |
| Hardware automatic acknowledgment / retries | Disabled in both directions; application-layer confirmation where applicable |
| RX pipe | Pipe 1, configured group address |
| TX destination | Same group address; one transmitter at a time under the policy below |

Explicitly configure these parameters instead of relying on RF24 defaults. Check radio.begin(), chip connectivity and supported data rate; verify effective configuration and transitions in hardware tests. All participating devices use the same channel, address and link settings. A missing radio is a recoverable fault; retry initialization with bounded backoff, not a blocking error loop. On a fault affecting remote manual control, deassert the output and invalidate the lease.

### 2.3 Delivery profiles and why they differ

The old common address permits several slaves with no individual receiver identity. If all transmit RF24 hardware acknowledgments on that address, their replies can collide, and an ACK from one device does not identify or count all receivers. A5/A4 cannot distinguish receivers belonging to the same group.

Proposed profiles, using the same frame format and no new USB commands:

| Profile | Behavior and evidence |
|---------|-----------------------|
| Group broadcast (proposed default) | One master sends bounded repeated passes/absolute control frames, without any slave replies. Each slave verifies completeness and commits independently. Report transmission completed but **delivery unconfirmed**. Preserve existing one-to-many use with no new setup. |
| Confirmed point-to-point (optional) | Explicitly selected at build time for a group known to contain exactly one master and one listening slave. Use application RESULT frames on the same address, with TX/RX turnaround. A positive RESULT for a message means the complete message was committed and its synchronous save finished. Bounded retries handle loss of the request or result. |

Group broadcast is intentionally not an all-slaves delivery guarantee. Confirmed mode assumes exactly one replying slave; do not infer that from a single response. Profile selection must match on both ends; the optional one-to-one profile must not become a requirement for existing circuits. No new mandatory configuration steps, unique device IDs or EEPROM fields are proposed. A future design providing verified delivery to a known set of individually identified receivers would require a separate decision about receiver identity and membership.

For simplicity, use the same no-auto-ACK radio configuration for both profiles. In confirmed mode, only the master sends requests while the slave sends a short result in the designated reply window; in group mode slaves never transmit. No automatic detection of receiver count or silent fallback from confirmed to group mode.

## 3. Frame layout

All frames are exactly 32 bytes, explicitly serialized. The wire representation does not depend on C++ struct packing, AVR int size or EEPROM byte order. Use unsigned little-endian integers (consistent across v7 peers); the legacy v6 big-endian integer packets are not accepted.

| Byte offsets | Width | Field |
|--------------|-------|-------|
| 0 | 1 | Magic/version: 0xD7 |
| 1 | 1 | Frame type |
| 2–5 | 4 | Master session ID |
| 6–9 | 4 | Operation sequence number |
| 10–31 | 22 | Type-specific body; all unused bytes zero |

The marker cannot be a valid v6 packet token (1–5). A v7 device rejects a frame with any other marker, unknown type, wrong direction or nonzero reserved bytes. Do not treat invalid traffic as a message, clear, manual edge, lease refresh or session start. An old device receiving v7 traffic is not supported and may report a protocol error.

The master session ID identifies a volatile period of operation, not the group address or a persistent device ID. Sequence 0 is reserved for SESSION. All other requests have a nonzero sequence; repeated copies/fragments of one operation use the same sequence, except that each newly generated manual refresh has its own sequence. RESULT echoes the request session and sequence.

### 3.1 Packet types

| Type | Value | Direction | Body |
|------|-------|-----------|------|
| SESSION | 0x10 | Master → slaves | Byte 10: profile (0 = group, 1 = confirmed); all remaining bytes zero. Sequence 0. |
| BEGIN | 0x11 | Master → slaves | Byte 10: total text length L; bytes 11–12: whole-message CRC-16; remaining zero. |
| DATA | 0x12 | Master → slaves | Byte 10: fragment index k (zero-based); bytes 11–31: up to 21 data bytes, unused suffix zero. |
| END | 0x13 | Master → slaves | Same body as BEGIN, same session and sequence. Explicit commit request. |
| RESULT | 0x14 | Slave → master, confirmed only | Byte 10: request type (END, SPEED, PAUSE or FOLLOWER); byte 11: status; rest zero. |
| MANUAL_SET | 0x20 | Master → slaves | Byte 10: logical state (0/1); remaining zero. Explicit mode/state change. |
| MANUAL_REFRESH | 0x21 | Master → slaves | Byte 10: current logical state (0/1); remaining zero. Fresh sequence. |
| SPEED | 0x22 | Master → slaves | Bytes 10–13: dot duration in milliseconds, uint32; remaining zero. |
| PAUSE | 0x23 | Master → slaves | Bytes 10–13: inter-message pause in milliseconds, uint32; remaining zero. |
| FOLLOWER | 0x24 | Master → slaves | Byte 10: enabled (0/1); remaining zero. |

The application validates speed and pause against the same accepted ranges as serial input, including multiplied phase durations. Booleans accept exactly 0 or 1. SESSION must declare the configured profile. No raw EEPROM addresses, arbitrary remote GPIO commands or authenticated device identities are present in the protocol.

### 3.2 Session and sequence semantics

A session is announced only when there is an actual user-initiated radio operation, not just because the master powered up. Include SESSION before each message pass, each repeated settings request, and the initial manual-state train; repeat it periodically during active manual refresh so a restarted slave can recognize the session. Announcement alone never starts playback, erases the message, changes settings or asserts a signal.

- Obtain a nonzero 32-bit session tag when commencing a new master session, using available volatile timing/entropy (for example, the timing of user input). Investigate and test actual variation on Nano and Uno; do not claim guaranteed uniqueness or assume an unused floating analog pin, hardware serial number or cryptographic RNG. Do not write a boot counter to EEPROM. Flush stale radio FIFOs on initialization.
- Master increments a 32-bit operation sequence for each new operation and each new manual refresh. Retries use the original identity and body. Require a new session before sequence exhaustion; no in-session wrap or signed comparison ambiguity.
- A receiver accepts requests only for its announced session/profile. A repeated SESSION with the same tag is idempotent and does not reset freshness checks.
- On a valid new SESSION, abort incomplete assembly, invalidate old sequence history and clear any remote manual assertion/lease without restoring stale ON. Keep the committed message/settings and autonomous playback if no interrupted transaction or remote manual control was active. A SESSION is not evidence of a fresh manual command. Ignore the immediately retired session's announcements/traffic during the current session to tolerate delayed frames.
- Maintain bounded RAM-only freshness state: a shared mode/message sequence high-water mark for BEGIN and manual commands, plus last accepted sequences/results for each setting type. A DATA/END packet is accepted only for the matching active or most recently completed message operation. A later valid manual event or BEGIN supersedes earlier mode operations; delayed BEGIN/END cannot resume playback after a newer manual command.
- Freshness checks apply before changing output or persistent state. A duplicate of the latest completed valid request in its sequence domain may cause its prior result to be repeated, never a second EEPROM commit or playback restart during the same receiver session. Compare cached setting values and BEGIN/END metadata before repeating a result. Ignore DATA after completion. Conflicting payloads sharing an active identity are protocol errors; older requests beyond the cached result are stale.

Session/sequence state is lost on reset; no durable exactly-once execution or replay protection is claimed. A boot-tag collision can cause new requests to be rejected as stale; report confirmed-mode failures and recover by a new session or deliberate reset/resynchronization. Test resets and deliberate colliding tags. The first implementation must reject stale frames during ordinary running/retries; it cannot establish uniqueness or freshness against arbitrary replay across power loss with the existing hardware/EEPROM restrictions. Do not add EEPROM metadata to solve that problem.

## 4. Message transfer

### 4.1 Text encoding and fragmentation

Transmit the original text bytes exactly, including ASCII modifiers and spaces, not parsed or normalized character codes. No NUL terminator on the wire. L is the declared number of data bytes (0–240); normal USB message entry remains at most 239 characters plus terminator. Reject embedded NUL and other bytes prohibited by the common message validator, without changing valid serial inputs or rejecting merely unrecognized playback characters.

The 240-byte case supports synchronizing a valid existing full-area legacy EEPROM message (EE-01). The proposed receiver representation may hold 240 data bytes with an extra in-RAM NUL; for this exceptional length, preserve the legacy full area on save without writing a terminator into the settings region. Normal messages retain the existing terminating-NUL convention. Confirm this legacy edge behavior on hardware before release; never silently truncate an existing message or change the entry capacity.

With 21 data bytes per fragment, N = ceil(L / 21) (zero for L = 0), maximum 12. Fragment k contains bytes at offsets 21k through min(21k + 20, L - 1). Validate k < N before computing/copying the offset, derive the exact expected count from L, and verify the zero padding of the final fragment. A 16-bit bitmap tracks the maximum 12 fragments.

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

A message pass is SESSION, BEGIN, DATA 0 through N−1, END. END is always explicit, even for an empty message or exact fragment multiple. There is no untyped empty packet. All passes for the same operation use identical BEGIN/DATA/END contents and identity.

Example (group profile, session 0x12345678, sequence 1, text `E`): CRC = 0xF991. The four fixed-width frames are:

```text
SESSION D7 10 78 56 34 12 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00
BEGIN   D7 11 78 56 34 12 01 00 00 00 01 91 F9 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00
DATA    D7 12 78 56 34 12 01 00 00 00 00 45 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00
END     D7 13 78 56 34 12 01 00 00 00 01 91 F9 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00
```

### 4.2 Receiver transaction

The receiver stages message data in the shared fixed buffer, with bounded length, CRC, bitmap, identity and timeout state. Keep the previous committed message intact until validation, solely for failure recovery, not to maintain uninterrupted playback. On a valid new BEGIN, cancel/deassert playback and release any remote manual lease. A deliberate successful message commit (including ^ or a clear) is a request to resume playback of the committed message, or idle if empty.

| State | Behavior |
|-------|----------|
| IDLE | Await valid BEGIN; ignore DATA/END with no matching transaction except duplicate completion handling. |
| ASSEMBLING | Store each valid indexed fragment once. Accept out-of-order fragments; identical duplicates are harmless. Keep the bitmap across equivalent repeated passes. A repeated identical BEGIN does not clear collected data or restart playback. |
| VERIFYING | Matching END has arrived and all fragments are present. Check complete length, data validator and CRC. Compute/check in bounded work slices if needed to meet normal loop latency. |
| COMMITTING | After validation and final precedence check, commit the complete buffer, synchronously save EEPROM, record completed identity and outcome in RAM. Keep playback stopped during the save; restart from the beginning after commit if permitted by mode arbitration. |
| COMPLETE (cached result) | No active assembly; remember the latest completed identity and metadata. Repeated BEGIN/DATA cannot open a new transaction, matching duplicate END can elicit the cached RESULT in confirmed mode. |

If END arrives before all fragments are present, keep valid staged data until another pass/END fills the bitmap or the transaction times out. In confirmed mode return INCOMPLETE (no commit). If CRC/validation fails, reject and discard staging, allow a bounded retry from BEGIN of the same operation where appropriate; record permanent failures so invalid retries cannot mutate state. If a duplicate fragment differs from a stored fragment, a matching BEGIN/END has conflicting metadata, or a frame has invalid length/padding/index, reject rather than overwrite accepted data. A malformed unrelated frame must never terminate the MCU or overwrite the buffer.

Timeout on inactivity or absolute transaction lifetime aborts staging. Only a relevant valid request/fragment may refresh inactivity; duplicates are subject to the hard lifetime. A newer valid BEGIN may replace an incomplete transaction; manual takeover can cancel it. After retryable failure or inactivity timeout, reopen assembly for the same identity only on matching BEGIN if it is still the latest mode operation and within its original absolute lifetime. Keep the identity, original lifetime origin and metadata in bounded RAM until superseded; never extend the hard deadline with retries. After a permanent rejection or hard expiry, reject repeats until a newer operation or session. On failure, restart the previous committed message from the beginning if previously in playback. If previously under manual control, remain safely OFF; do not restore the prior ON state. No message must be cleared because a transfer failed. A valid explicit L = 0 transaction clears the message only after END and CRC verification.

The sender must not mutate its referenced committed text while any pass uses it. Because updates are rare, cancel/supersede the previous transmission before replacing the buffer; no additional full TX copy or concurrency mechanism is necessary.

```mermaid
stateDiagram-v2
    [*] --> IDLE
    IDLE --> ASSEMBLING: valid BEGIN
    ASSEMBLING --> ASSEMBLING: valid DATA / repeated BEGIN
    ASSEMBLING --> VERIFYING: END and complete bitmap
    VERIFYING --> COMMITTING: content and CRC valid
    COMMITTING --> IDLE: save, remember result, restart
    ASSEMBLING --> IDLE: timeout / cancellation
    VERIFYING --> IDLE: invalid / cancellation
```

### 4.3 Sender and delivery policy

The master starts a transaction on a completed new message, explicit blank-line clear, or ^ synchronization. Local commit and playback do not depend on whether any slave is reachable. Calculate the checksum from the stable message; all fragments come from that buffer without copying the full message. Announce and send one frame at a time using the cooperative link service. Use bounded pacing between frames to avoid filling the receiver FIFO, not a blocking delay.

**Group profile:** send up to three complete identical passes by default, separated by a non-blocking guard long enough for a receiver's synchronous commit/save. A receiver missing a particular fragment during one pass can gather it in another. Completed receivers ignore redundant data and do not save/restart on each pass. A receiver missing all copies, lacking a complete bitmap or rejecting a checksum never commits partial data. Local TX failure is reported; broadcast completion is reported as unconfirmed, not as acceptance by all slaves.

**Confirmed profile:** after END, the master listens for RESULT. The slave waits a short non-blocking turnaround guard before transmitting its matching response, and sends COMMITTED only after successful validation and synchronous save. The master accepts only an expected RESULT from the matching session/sequence/type while awaiting that operation. Incomplete results, lost packets or no matching response cause a bounded retry with the same identity (repeat the entire pass); no need for selective-fragment resend in the first implementation. A permanent rejection ends retries. If RESULT is lost after commit, repeating END or the complete pass obtains the cached result. Retry exhaustion is a failure to confirm delivery, not proof that the slave did not commit. Do not remotely roll back an otherwise valid slave message or local committed data.

The master must remain responsive throughout passes, retry timers, reply windows and guards. A manual takeover may cancel message sending immediately; if a slave has already committed, it retains that message and obeys the newer mode state. If it has not committed it discards the superseded staging. Do not wait for a multi-second transfer before transmitting manual OFF.

### 4.4 RESULT statuses

| Value | Name | Meaning |
|-------|------|---------|
| 0 | COMMITTED | Complete message or validated absolute setting applied and required synchronous save finished. |
| 1 | INCOMPLETE | Missing fragments; no commit. Retry the complete pass with the same identity. |
| 2 | RETRY | Recoverable transaction error (e.g. checksum mismatch); start a new assembly for the same identity. No commit. |
| 3 | REJECTED | Permanent invalid request or conflicting identity; no commit. |
| 4 | SUPERSEDED | A newer operation took precedence; old operation must not resume. |

Only the confirmed profile emits RESULT; no replies from a group slave. A RESULT for a setting uses the setting's request type rather than END. The message sender may retry an absent response or a retryable status up to the same total attempt budget. Treat unknown status as invalid, never success. "COMMITTED" is not a guarantee against later power loss or undetectable EEPROM corruption.

## 5. Commands and manual control

### 5.1 Mapping existing USB workflow

| Existing action | Radio operation |
|-----------------|-----------------|
| Message finalized by blank line | BEGIN/DATA/END transaction, including explicit empty clear where applicable; resume on successful commit. |
| ^ | Same transaction with the stored current text, even unchanged; deliberate resume/synchronization. No mandatory settings snapshot. |
| ^0 / ^1 | Immediate MANUAL_SET OFF/ON; subsequent refreshes while in manual control. |
| Code-key press/release in manual mode | MANUAL_SET state transition; subsequent refreshes. |
| *s + milliseconds | Absolute SPEED, persisted as before. |
| *p + milliseconds | Absolute PAUSE, persisted as before. |
| >0 / >1 | Absolute FOLLOWER, persisted as before. |
| Master boot/reset | No automatic message or setting transfer. |

Keep ^ as a message synchronization/resume command, not an implicit broadcast of all settings (proposed conservative preservation of v6). Other timing and follower commands remain separate. No requirement for simultaneous physical waveform edges at master and slave; timing still occurs locally using the configured settings.

### 5.2 Settings delivery

Validate before applying or persisting the new value, then send the typed absolute value rather than a delta. Speed and pause changes may stop a current mark/gap, synchronously save settings and restart from the beginning with the new timings; no phase-boundary coordination or compensation. Accepting these settings while under manual control must not exit manual mode. Follower changes apply via the output controller and do not restart message playback unnecessarily.

Group: send the same operation a small bounded number of times, spaced by a non-blocking guard sufficient for the short synchronous settings save. Confirmed: wait for a matching RESULT after the slave's save and retry boundedly if needed. Do not reapply older settings when a newer sequence for that field has been accepted. Identical retries within a session do not write EEPROM or restart playback again. If a receiver reset loses RAM duplicate history, EEPROM.update() still avoids writes to unchanged bytes; do not promise exactly-once restart after reset.

Serialize rare message/setting operations in the transmitter. A setting request can be queued/coalesced by field using bounded state while a message transfer completes; a newer message can supersede the earlier transfer. Local changes remain validated and effective; report any remote operation superseded or unable to be scheduled. No mandatory input delays or changes to command syntax. Manual transitions, especially OFF, always take priority over waiting for/retrying a settings or message operation.

### 5.3 Remote manual state and lease

Proposed initial timings: refresh every 100 ms; slave lease 500 ms. Both are engineering starting values requiring hardware measurements. Explicit MANUAL_SET is sent promptly on each deliberate state change, with a small bounded duplicate train; periodic MANUAL_REFRESH carries an absolute state and a fresh sequence. Do not wait for acknowledgments on key transitions or refreshes, even in confirmed profile. An old duplicate or unrelated packet does not refresh the lease.

Slave behavior:

- A valid new MANUAL_SET supersedes an older message/mode operation, cancels playback and takes remote manual ownership, subject to local override and fault policy. Apply OFF immediately; apply ON only if permitted by safety/arbitration. A repeated same-sequence SET has no additional side effects.
- A fresh MANUAL_REFRESH renews the lease only for eligible remote manual control. OFF is always the safe logical state; a fresh OFF refresh may recover a missed explicit OFF transition and establish remote manual OFF when permitted. An ON refresh may maintain an already established ON state, but cannot assert ON from idle, playback, expired manual lease or remotely held OFF. Require an explicit fresh MANUAL_SET ON to initiate an assertion. This trades potential missing ON for fail-safe behavior.
- Arm the lease when valid manual control is accepted. When it expires, force OFF, clear remote ownership of ON, report communication loss and latch a remote-manual-expired condition; do not resume autonomous playback or reassert a previous ON merely because refresh traffic returns. Clear the latch with a fresh valid OFF (SET or refresh) followed by an explicit newer SET ON if desired, or a deliberate successful message resume (^ or new message). A stale OFF cannot clear the latch.
- A new session, hardware fault, or accepted message BEGIN deasserts an old remote manual output. On failed message update from manual mode remain OFF. A slave reset initializes its output OFF, then may play the unchanged stored message normally; ON refresh alone does not re-enter manual mode.
- Manual state is RAM-only; never save it to EEPROM. A master in deliberate local manual mode may hold its own logical signal until user action; the slave is lease-limited.

Off/stop, local key and lease expiry have priority over an in-flight waveform or ordinary transmission. Maintain only the latest pending manual state: replace obsolete queued ON with OFF, never retry a stale ON after a newer OFF. An already airborne frame cannot be recalled; send the current state next. Flush a stale hardware TX entry only when the radio is in a verified safe state; keep at most one radio payload in flight. If a slave is busy in the rare synchronous message save, playback is already stopped; a manual SET may be missed, particularly ON. A later OFF refresh and explicit ON transition recover safely. No concurrency or unsafe automatic ON recovery is required.

Local slave key arbitration remains an application-controller decision. Proposed default: local deliberate manual control has priority over remote assertion; process radio packets and leases without allowing remote ON to override the local key. Require explicit mode release/resume before yielding. Do not let later stale packets restore ON. Confirm this policy with the auxiliary-controller workflow before implementation.

## 6. Cooperative link and scheduling

### 6.1 Radio service states

The link driver is distinct from message assembly and mode policy. It owns the RF24 object, single 32-byte scratch frame and the hardware TX slot. All I/O occurs on the main loop through bounded services, without requiring the IRQ pin to be wired. The application owns stable message/staging buffers and events.

| Link state | Work |
|------------|------|
| DISABLED | No RF operations. |
| RX / IDLE | In listening mode where applicable; drain a bounded RX packet budget, validate/dispatch each frame before reusing the scratch buffer. Master can idle in RX even between local requests. |
| TX_PREPARE | Before submitting exactly one frame, verify no in-flight TX and ready FIFO/status; transition out of listening, configure the existing group writing pipe as required. |
| TX_PENDING | Start once, then poll status on later passes. Never call a blocking retry/standby method. |
| TX_COMPLETE | On TX_DS, distinguish local air transmission from application delivery; advance to next paced request or enter RX for reply window. |
| TX_FAILURE | On MAX_RT, deadline or unexpected FIFO/status, safely quiesce TX and flush stale TX as needed, report outcome, return to listening/idle or controlled reinitialization/backoff. |
| RECOVERY | Bounded attempt to reinitialize/reconfigure; resume normal RX/TX only when ready. |

The same state machine supports the optional slave RESULT transmission; a slave returns to RX immediately after its response. If a high-priority manual request preempts the master's reply window, an in-flight result or request can be lost; bounded manual copies and later refreshes recover the current state, without waiting for that result. In confirmed mode the master returns to RX after each END/setting request, and must be listening before the slave's scheduled result. No slave RESULT in group mode. No second in-flight TX payload, no dynamic queue and no SPI calls from a timer interrupt.

The exact RF24 1.4.7 source at [tag v1.4.7](https://github.com/nRF24/RF24/tree/v1.4.7) provides `startWrite(const void*, uint8_t, bool)`, `whatHappened(bool&, bool&, bool&)`, `isFifo(bool, bool)`, `flush_tx()`, `startListening()` and `stopListening()`. In this version startWrite submits one payload and pulses CE, rather than waiting until delivery; its bool return reports whether TX_FULL was set at submission, not TX success. Use the normal payload command (multicast argument false) with automatic ACK disabled, avoiding dependence on dynamic-ACK support. Poll status centrally; whatHappened reads and clears status bits, so no competing subsystem may consume completion flags. Use radio.available() to drain actual RX FIFO contents even after RX_DR has been cleared. Verify the API behavior, CE pulse, role turnaround and status/FIFO semantics in the compiled minimum version. Short internal hardware settling calls in RF24 are distinct from application waits and must be measured.

Do not use radio.write(), writeBlocking(), txStandBy() or any indefinite FIFO wait in a time-critical service. Do not flush RX as a normal response to a duplicate/invalid packet; it can discard unrelated valid data. Flush stale hardware state during initialization/recovery when justified, not while a live transaction owns it. Check FIFO/IRQ state after timeout and before starting another send; use a bounded software timer even in no-ACK mode. In this mode TX_DS signifies transmission completion only, never receipt.

### 6.2 Main-loop order and physical limits

- Observe time-critical expirations and valid manual OFF/key events before any new output assertion. Service playback due transitions frequently except during deliberately stopped updates.
- Drain pending RX packets with a bounded budget (initially up to three, reflecting FIFO depth); dispatch mode/lease events before allowing new playback or manual marks. Under bursts, return promptly to other work and continue draining on subsequent iterations.
- Process a bounded amount of serial input and select the highest-priority pending radio operation; run at most one new TX submission/transition per service budget. Do not schedule obsolete ON or stale transaction fragments after cancellation.
- Service asynchronous protocol deadlines/pacing, GPIOUtils periodic refresh, PWM/status and bounded diagnostic output. Use monotonic unsigned elapsed time and positive intervals; no delay() between frames.
- Rare synchronous EEPROM commit is the explicit exception. Validate entirely before committing, with playback stopped for message/timing changes. Account for finite commit latency in reply windows/guards. Re-evaluate leases/faults after any synchronous save; no EEPROM task queue or concurrency required.

Use GPIOUtils `SoftWatchdog` for relevant active transaction/lease timeouts and `PeriodicTimer` for manual refresh, or simple rollover-safe elapsed deadlines where the latter more clearly express protocol states and guards. Initialize timers, reset/cancel on state changes, never kick on arbitrary traffic. Keep timeout semantics distinct: link transmission, reply wait, receive inactivity/deadline, manual lease and waveform pause are different timers.

### 6.3 Initial timing and retry budget (not measured)

| Parameter | Proposed starting value |
|-----------|-------------------------|
| Normal radio-service interval | Target ≤ 2 ms (parent architecture); measure actual worst case |
| Frame TX completion deadline | 20 ms after admission |
| Inter-frame start spacing in a message pass | 10 ms, subject to completion and FIFO/turnaround readiness |
| Confirmed result minimum turnaround | 5 ms after request reception, and after save if required |
| Confirmed END/settings result timeout | 1500 ms from TX completion |
| Group inter-pass guard after END | 1500 ms |
| Maximum message passes / confirmed attempts | 3 total (initial + up to 2 retries) |
| Group settings repeat | 3 total requests, each preceded by SESSION, initially 30 ms request spacing, schedule after message save guard |
| Manual SET duplicate train | Up to 3 identical copies spaced initially 10 ms; newer state preempts |
| Manual refresh / lease | 100 ms / 500 ms |
| Manual SESSION refresh | At most once per 100 ms refresh cycle (one announcement before refresh; measure and simplify if unnecessary) |
| Receive inactivity timeout | 2000 ms since relevant valid assembly activity |
| Receive absolute transaction lifetime | 8000 ms since first BEGIN of operation |
| Link reinitialization retry backoff | 1000 ms initially, bounded attempt per due service |

These are proposed starting values, not demonstrated bounds. A maximum pass has one SESSION, BEGIN, twelve DATA frames and END (15 frames). Normal 10 ms pacing is not proof against every stall, so completeness/CRC, retries and FIFO service are also required. Size the inter-pass guard and confirmed response timeout from the measured worst-case synchronous 240-byte message save plus turnaround/processing margin. If measurements require adjustment, revise the deadlines together (inactivity greater than normal inter-pass silence, hard lifetime greater than the full retry schedule). Under no circumstances shall a lost or missing packet cause continuous blocking or indefinite retries.

Manual preemption is independent of these guard timers. If a frame is already in flight, bound its completion/abort time; a newer manual OFF may wait for that short hardware operation but not an entire pass or confirmation window.

## 7. RAM, reliability and diagnostics

Use one active text buffer and one shared staging/editor buffer; no separate full TX copy, received packet array or pulse list. The bitmap, sequence and session values, expected metadata, cursors and timers are small fixed-size state. The master needs only one operation being transmitted plus coalescible pending absolute settings/manual state. The slave has one assembly and a small cache of last completed identity/setting result. The single 32-byte scratch frame can be reused after RF24 has copied its bytes and after receive dispatch, provided no deferred consumer retains a pointer into it.

Do not store any protocol state in EEPROM. Keep existing settings and message offsets byte-for-byte compatible. A synchronous commit may fail to be atomic under power loss with the legacy format; no new persistent journal, checksum, receiver ID or counter is introduced. No incomplete/invalid transaction may start a persistent write.

Diagnostics should identify frame rejection, incomplete transfer, checksum failure, retries, timeouts, supersession, radio fault and manual lease expiry. Use bounded counters and non-blocking logs; repeating invalid frames must not flood the serial transmitter. Distinguish "locally committed", "sent (unconfirmed)", "confirmed remote commit", and "confirmation failed (remote outcome unknown)". Do not claim a link TX_DS flag or a broadcast as proof of remote persistence.

## 8. Verification plan

### 8.1 Host/deterministic logic tests

- Golden wire vectors for every type, both profiles, little-endian fields, CRC, reserved zero bytes, exact 32-byte buffers. Reject v6 markers, unknown types, wrong direction/profile/session, sequence 0 outside SESSION, invalid booleans/timing fields and invalid type-specific padding. No arbitrary invalid packet may assert manual output, clear a message or alter settings.
- Lengths 0, 1, 20, 21, 22, 31, 62, 120, 231, 239, 240 and 241 (reject over-capacity); correct exact-multiple termination, last-fragment count and no extra empty packet. Test all valid ASCII text inputs/modifiers without normalization. Test exceptional full-area sync without writing beyond byte 239 of message storage.
- Loss/duplication/out-of-order DATA, conflicting duplicates, missing BEGIN/END, wrong CRC, unsafe NUL, overlap/index out of range, conflicting metadata; check the old committed text remains intact. Across passes collect missing fragments, independently commit only at validated END, and never write or restart twice on a duplicate completion.
- Confirmed positive/negative result, missing result, stale/mismatched result, retry exhaustion (remote commit unknown), duplicate completed END, reset of either peer, sequence exhaustion, deliberately repeated session tag and stale announcements. Group sends no RESULT, no false delivery guarantee.
- Mode supersession: BEGIN during a mark or pause, abort incomplete update, newer manual SET/OFF during staging or verification, stale END after manual takeover, new text replacing pending TX; no stale restart or ON after OFF. Verify speed/pause interrupt and restart, follower update does not implicitly resume; invalid settings do not change RAM/EEPROM.
- Manual refresh and loss: immediate SET, missed ON/OFF, duplicates, out-of-order refreshes, unrelated packets, lease expiry, OFF recovery and explicit newer ON, no automatic ON after expiry/reboot; test local arbitration and command while receiving. Simulate synchronous save with stopped playback.
- Deterministic clock tests for pacing, bounded service, TX deadline, turnaround, reply windows, receive timeout and lease across millis() wrap. Inject delayed service, no catch-up burst or unbounded retry. Verify buffers and queue bounds.

### 8.2 Target hardware tests

1. Compile Nano/Uno with RF24 1.4.7 and GPIOUtils 2.4.4. Verify status polling, static payload and actual CE/CSN/power/channel/address configuration, TX_DS/MAX_RT/deadline recovery, listening turnaround, FIFO drain and no IRQ wiring.
2. Run the original issue #33 120-character test, then all fragmentation boundary lengths and a long persisted message while a receiver is repeating a different message. Verify exact committed text and settings, no partial update on loss and no residual inter-message pause delaying reception. It is acceptable for the old output stream to stop during the update.
3. One master and one slave: confirmed response after save, deliberately lose/delay a frame or reply, exhaust retries/disconnect radio, reboot either peer and resynchronize with ^. Demonstrate that hardware TX success or timeout is not presented as a confirmed commit.
4. One master with several slaves on the same existing group: no spontaneous slave TX, no ACK collision, independently complete via repeated passes, one disconnected slave does not prevent other receivers from committing. No claim of full group delivery.
5. Use a logic analyzer to measure maximum normal radio-service gap, waveform timing outside deliberate updates, frame pacing, key-to-remote-output latency, lease expiry, guard windows and actual worst-case EEPROM save latency. Stress serial output and simultaneous traffic; no starvation or stale manual ON.
6. Verify no transmission at ordinary master restart, existing slave autonomous playback, separate timing/follower changes, user command compatibility, all channel/bank/power jumper combinations and hardware configurations. Test explicit clear, reset with old EEPROM data, and byte-for-byte EE-01 compatibility. Check radio-disabled standalone does not require RF hardware.
7. Measure flash/static RAM and stack headroom on ATmega328P with both profiles, maximum message and worst normal traffic. Check group/fault diagnostics at the console without blocking waveform timing.

## 9. Decisions for review and implementation boundaries

This is a proposed wire protocol, not implemented firmware. Review these choices before implementation:

1. Default group broadcast with bounded repeated passes, optional explicitly selected confirmed single-receiver profile, and no legacy-wire compatibility. Confirm whether the proposed group reliability trade-off is acceptable; all-member confirmation is not possible from shared-address ACKs alone.
2. Fixed 32-byte frame, little-endian fields, 21 data bytes per fragment, whole-message CRC and 240-byte legacy synchronization handling.
3. Volatile session tag generation/recovery and bounded sequence/result caching, without adding EEPROM state or claiming cross-reset replay protection.
4. Refresh/lease defaults, OFF-gated recovery after expiry, local slave key priority and ^ resume policy; confirm with actual key/auxiliary use. Preserve independent settings commands unless a settings snapshot on ^ is explicitly approved.
5. Initial link/transaction timings, guard margins, retry counts and RAM budget. Measure on hardware before treating the numbers as release limits.

Suggested implementation sequence after approval: codec/frame validation and deterministic transaction tests; async RF24 link service on the minimum library version; one-to-one confirmed transfer and fault injection; group broadcast and manual lease; serial/controller integration and physical hardware verification. Keep each stage separately reviewable.

No source code, wire protocol implementation, EEPROM data, wiring or release version has been changed by this document.
