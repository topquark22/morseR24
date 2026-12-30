# Long Pasta — Spaghetti Code Report

This document tracks tangled control flow and misplaced responsibilities found during the refactoring of morseR24. Findings are recorded as technical debt, not as additional changes to the current extraction step. See [IMPLEMENTATION.md](IMPLEMENTATION.md) for the planned sequence of work.

## Phase 2.5 — ManualControl

Recorded after the ManualControl extraction (`440860f`). All of these findings are pre-existing; the extraction deliberately preserves the existing blocking behavior.

| ID | Finding | Planned resolution |
| --- | --- | --- |
| LP-01 | `displayMessage()` invokes the blocking manual-keying loop from within its own playback loop. When manual keying returns because serial input is available, playback can still execute the entire configured repetition pause before processing the waiting command. If the key was held at exit, the output can remain asserted during that pause. | Steps 2.6 and 2.9 |
| LP-02 | The master checks for manual-mode entry in both `loop_XMIT()` and `displayMessage()`. The slave checks only through `displayMessage()`, so its local key is ignored when playback is disabled or the message is empty. | Phases 3–4 |
| LP-03 | Manual-mode entry is level-triggered rather than edge-triggered, and any available serial byte terminates the manual-keying loop. A held key can cause re-entry. The current active-low key sampling uses blocking 10 ms polling, not software debouncing. The slave's required reset-only exit from local keying is not yet implemented. | Phases 3–4 |
| LP-04 | `loop_XMIT()` intermingles serial command parsing, message editing, playback and radio transmission. | Steps 2.7–2.9 |
| LP-05 | `transmitMessage()` controls playback as well as transmitting messages. `decodeInteger()` is implemented in the transmitter source file even though the receiver uses it. | Step 2.8 |

LP-01 is particularly undesirable: playback and manual keying should be coordinated by the mode controller rather than one blocking operation invoking another.

The remaining behavior changes, including non-blocking operation and the agreed mode-transition rules, are deferred to the appropriate phases. Revisit these findings as the corresponding work is completed.

## Phase 2.6 — PlaybackEngine

The playback loop and its enable flag now belong to `PlaybackEngine`; the blocking encoder cursor remains local to each playback pass. LP-01 and LP-02 now refer to `PlaybackEngine::playMessage()` instead of `displayMessage()`. Their behavior is unchanged.

| ID | Finding | Planned resolution |
| --- | --- | --- |
| LP-06 | Playback itself checks the key and pending serial or radio input, selecting the interruption source by role. This couples waveform generation to application-level mode decisions and transport/console servicing. Even when interrupted at a character boundary, it still waits for the full repetition pause. | Steps 2.7–2.9, Phase 3 |
| LP-07 | The serial editor's `messageChanged` flag in `loop_XMIT()` separately gates playback, skipping the first idle iteration after an edit, while `transmitMessage()` independently enables playback (LP-05). Receive completion instead enables playback and attempts it immediately. Playback scheduling and ownership of mode transitions are still split among the role-specific loops. | Steps 2.7–2.9 |

Both findings are pre-existing and deliberately retained in the blocking extraction.

## Phase 2.7 — SerialConsole

LP-04 is partially resolved: `SerialConsole` now owns line collection, command parsing, editing and the UART interface. The transmitter loop retains the existing role scheduling and edit-completion gate (LP-07), and the radio helpers still own the existing packet protocol. The agreed Phase 1 serial-framing and representation findings in [TODO_PHASE1.md](TODO_PHASE1.md) are resolved using a blocking, delimiter-based collector rather than a burst reader with a per-byte sleep. Non-blocking service is deferred.

| ID | Finding | Planned resolution |
| --- | --- | --- |
| LP-08 | The legacy role headers include `morse.h`, which in turn includes both role headers. Both also declare the shared RF24 object; `morse_xmit.h` declares `clearCommBuffer()` with no argument although its implementation requires a token. These circular dependencies and a stale declaration obscure ownership. | Steps 2.8–2.9 |
| LP-09 | Shared setting application functions in `morse.cpp` perform both persistence and console feedback or follower-output application. Serial and receiver dispatch still call these free functions directly, rather than submitting validated setting actions to a common mode controller. | Step 2.9 |

Follower commands and packets are now serviced at character boundaries without abandoning the current playback pass. This removes their unnecessary restart but retains the role-specific servicing dependency (LP-06); other input still interrupts the blocking pass. Non-follower radio packets detected during playback are retained in the existing communication buffer for the receiver loop.

The console still waits for complete lines and emits diagnostics synchronously; Phase 3.4 will make ordinary input and diagnostic output cooperative. LP-05 and LP-07 remain open.

## Phase 2.8 — RadioTransport

LP-05 is resolved: `RadioTransport` owns RF24, its packet buffer, the legacy integer codec, blocking message transmission and reception, and pending-packet handling. Transmitting a message no longer enables playback as a side effect; the existing callers explicitly enable it when committing, clearing or resuming. Receive assembly commits through MessageStore and returns success/failure to the receiver loop, which remains responsible for output and playback. The circular role-header dependencies, duplicate RF24 declarations and stale buffer-clear declaration in LP-08 are removed.

| ID | Finding | Planned resolution |
| --- | --- | --- |
| LP-10 | The legacy buffer-clearing loop clears payload bytes 1–30 but leaves byte 31 unchanged. That byte can contain data from a previous packet. The complete legacy frame representation is retained during extraction; the receiver stops at the first zero. | Phase 4 |
| LP-11 | The receiver's character-boundary interruption check still dispatches follower settings itself, whereas other packet types are dispatched by `loop_RECV()`. This preserves playback position for follower changes, but reception and application-level dispatch are coupled to playback (LP-06). | Step 2.9, Phase 3 |

LP-07 and LP-09 remain open for Application. Blocking fragment waits, the repetition pause after an interrupted pass and the legacy framing limitations remain unchanged.

## Phase 2.9 — Application

LP-04, LP-07 and LP-09 are structurally resolved: `Application` owns startup, fault entry, role scheduling, validated command actions and received-packet dispatch. The old `morse.cpp`, `morse.h`, `morse_xmit.*` and `morse_recv.*` files are removed; `morse.ino` now delegates setup and loop. The former global `messageChanged` gate is retained as the private `skipPlaybackOnce_` flag to preserve the existing first-idle-iteration behavior. SerialConsole owns parsing and editor staging, while Application alone coordinates manual output, setting transmission, playback and message synchronization. Both top-level and in-playback follower packets are dispatched by the same Application method; valid serial and radio setting changes share the same setting actions, with transmission restricted to serial-originated settings.

The structural parts of LP-01, LP-06 and LP-11 are implemented: PlaybackEngine delegates its character-boundary interruption check to Application, and ManualControl delegates the key-loop exit decision and local-state transmission. These are intentionally synchronous callbacks into Application during its blocking service operations. The key loop can still be nested within playback, partial input can still block service, and an interrupted playback pass still waits for the full repetition pause. Remove these transitional paths when the respective components are converted in Phase 3; do not introduce a separate scheduler or duplicate mode controller.

LP-02, LP-03 and LP-10 remain deferred as planned. No blocking behavior, legacy packet format, EEPROM layout or serial grammar was changed.

Host verification: all existing regression suites passed in PWM, no-PWM Nano and Uno configurations. In each configuration, 65 full application action traces (24 master, 24 standalone, 17 slave) matched the preceding source exactly, including serial diagnostics, GPIO operations, EEPROM contents and updates, radio packets and delays. The 3,753 playback traces and 30,295 radio traces also matched exactly. Physical master/slave verification and actual AVR flash/SRAM measurements remain pending for steps 2.8–2.9.

## Chronological technical-debt resolution plan

This is the working backlog for the LP findings above, ordered by the existing implementation plan. Keep the historical findings intact; update the status and verification notes in this table as each step is completed, and add new findings to the appropriate milestone. A finding that spans several steps is not closed until its final milestone and applicable tests are complete. "Implemented" means the code change is in place; hardware verification is recorded separately. Do not bring forward Phase 3 non-blocking changes or Phase 4 protocol/mode-policy changes merely to close a finding early.

| Step | Finding(s) | Resolution and closure criteria | Status / verification |
| --- | --- | --- | --- |
| 2.7 — SerialConsole | LP-04 (partial) | Move UART collection, parsing and message editing out of the transmitter loop. Keep existing blocking operation and defer application-level actions to 2.9. | Implemented; editor and serial regressions passed, hardware tested. Remainder in 2.9. |
| 2.8 — RadioTransport | LP-05, LP-08; LP-04 (partial) | Encapsulate RF24 and the packet buffer, move the codec and message transport to one class, remove circular role-header inclusions and stale declarations, and make playback enable/disable an explicit caller decision. Verify legacy frame bytes, delays, receive rollback and unchanged EEPROM. | Implemented; host regression tests passed. Master/slave hardware verification pending. LP-04 continues in 2.9. |
| 2.9 — Application | LP-04, LP-07, LP-09 | Consolidate role loops, setup/fault coordination and command dispatch into Application; eliminate the residual role source/header split. Make Application responsible for playback scheduling and setting actions, including the post-edit gate, without changing the agreed blocking behavior. Preserve clear/commit/resume, manual state, persistence, diagnostics, and one-way radio sends. | Implemented; LP-04, LP-07 and LP-09 resolved in code; host regressions and full application trace comparisons passed. Hardware verification pending. |
| 2.9 — Application | LP-01, LP-06, LP-11 (structural part) | Move mode decisions and common serial/radio action dispatch to Application. Isolate the remaining blocking boundary checks as transitional coordination; do not make PlaybackEngine a second application controller. Route follower changes through the same action path whether received during playback or while idle; preserve message position. | Structural part implemented; host regressions and full application trace comparisons passed. Timing and service issues remain open through Phase 3; hardware verification pending. |
| 3.2 — ManualControl | LP-02, LP-03 (service/sampling part) | Replace blocking key loop and 10 ms polling with debounced cooperative key sampling. Provide one key-service path independent of the encoder cursor and message length/enabled state; prepare edge information for Application. Keep role-policy changes for Phase 4. | Cooperative key servicing implemented; local key takeover skips the repetition pause and is available even with playback disabled or an empty message. Legacy level-triggered entry and pending-serial exit retained for Phase 4. Hardware verification pending. |
| 3.3 — PlaybackEngine | LP-01, LP-06 (timing part) | Schedule marks, gaps and repetition pause as cancellable non-blocking phases. Do not run a manual-key loop from playback, wait out the entire repetition pause after a cancellation, or leave an unowned signal asserted. Preserve agreed Morse timing and whitespace; allow follower changes without restarting the cursor. | Implemented: a persistent Encoder and reusable GPIOUtils one-shot timer replace blocking playback and nested interruption callbacks. Cancellation and full-pause restart are explicit; the Application polls serial and radio independently of the waveform. All 3,741 uninterrupted normalized waveform/console traces and all radio traces match the previous baseline in three host configurations; the 12 cancellation traces intentionally change. 475 cooperative playback regression cases passed per configuration. Hardware timing and memory measurements pending. |
| 3.4 — SerialConsole | LP-03, LP-06 (serial part) | Collect and validate ordinary serial input cooperatively and bound diagnostic output. Distinguish pending bytes from complete validated command actions; do not block normal playback/key service on partial input. Preserve the exclusive blocking text editor exception and the current editor grammar. | Partial implementation advanced to 3.3: bounded top-level command collection and best-effort playback logging prevent indefinite waits during a mark. The exclusive editor remains blocking after local deassertion, and other console diagnostics remain synchronous. Remaining diagnostic policy and integration verification pending. |
| 3.5 — RadioTransport | LP-06, LP-11 (radio part) | Service legacy receive assembly, transmit fragments and deadlines cooperatively. Deliver packet actions to Application independently of playback boundaries, retaining follower continuity, staging/rollback and one-way operation. Do not change the legacy packet format yet. | Packet dispatch is now independent of playback boundaries; legacy message assembly/transmission still block with playback suspended. Verify cooperative transfer deadlines and simultaneous service in 3.5. LP-10 remains open. |
| 3.6 — Application | LP-01, LP-06, LP-11; LP-02, LP-03 (integration) | Integrate cooperative component services, remove the remaining transitional playback interruption/key/packet-dispatch paths, and verify that Application alone coordinates ownership and mode decisions. No application-level blocking in normal playback or control service; measure service latency and test simultaneous input. | Planned; close LP-01, LP-06 and LP-11 after tests. Final role/edge policy for LP-02 and LP-03 remains in Phase 4. |
| 4 — Radio protocol | LP-10 | Replace the legacy frame codec with the agreed v7 BEGIN/DATA/END and control frames. Initialize every byte, validate lengths, reserved bytes and CRC, and reject incomplete or invalid messages without changing committed text. Verify deliberate clear and one-way operation. | Planned; close LP-10 after protocol and hardware tests. |
| 4 — Mode-policy integration | LP-02, LP-03 | Implement the agreed edge-triggered transmitter key entry and validated mode-changing exits, without re-entry from a held key; ordinary follower/timing commands do not change manual ownership. Support slave local keying even with no message or disabled playback, ignore all traffic in that mode until physical reset, and integrate remote manual refresh/timeout. Verify every relevant playback/manual/editor/paused transition. | Planned; close LP-02 and LP-03 after mode and hardware tests. |
| 4 — Final technical-debt review | LP-01–LP-11 | Review closure evidence against the above findings and the detailed design. Recheck the actual hardware, EEPROM compatibility, timing, radio faults, flash/SRAM and normal service latency. Record any new or unverified debt rather than silently declaring it resolved. | Planned; release readiness review, not a new behavior change. |

