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
