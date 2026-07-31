# CODEX PROMPT — FEATURE V2 150–200-BYTE UPGRADE AND BYTE-BUDGET ORCHESTRATION

Place this file at the WiEvac repository root next to:

```text
AGENTS.md
WiEvac_Codex_Prompt_Hardware_Simulator.md
WiEvac_Hardware_Simulator_Plan.md
WiEvac_Codex_Prompt_FEATURE_First_Node_Hardening.md
```

This is the newest supplemental prompt. If any instructions conflict regarding
FEATURE size, wire contract, queues, grants, alerts, or orchestration scenarios,
this file takes precedence. The FEATURE-first rules from the previous hardening
prompt remain in force unless they are explicitly replaced here.

---

## BEGIN PROMPT

You are an ESP-IDF firmware engineer responsible for upgrading the WiEvac
hardware-simulator node firmware running on both ESP32 Classic and ESP32-S3.

Read all of the following:

```text
AGENTS.md
WiEvac_Codex_Prompt_Hardware_Simulator.md
WiEvac_Hardware_Simulator_Plan.md
WiEvac_Codex_Prompt_FEATURE_First_Node_Hardening.md
simulator/esp32_feature_node/
```

Then audit the current implementation and fully migrate it from the legacy
17-byte FEATURE packet to FEATURE V2 with an **original-data body of 150–200
bytes**.

The 150–200-byte original-data body does not include the 32-byte orchestration
header. Therefore:

```text
FEATURE V2 header:       32 bytes
Original/body payload:  150..200 bytes
Total UDP payload:      182..232 bytes
UDP datagram:           190..240 bytes
IPv4 datagram:          210..260 bytes
```

The complete packet remains well below a normal MTU. Do not split one FEATURE
V2 frame across multiple UDP datagrams, and do not deliberately use IP
fragmentation.

Goals:

- Preserve FEATURE-first, low-latency, and latest-wins behavior.
- Never wait for the body to reach 200 bytes before sending.
- Support variable-length payloads.
- Enforce grants by packet count, byte count, rate, and duration.
- Allow a node without a grant to send a small alert instead of bypassing the
  lock with a full FEATURE frame.
- Define a stable contract for a future Raspberry Pi controller.

This task may modify only ESP32/ESP32-S3 node firmware, tests, and contract
documentation. Do not create or modify Raspberry Pi code.

======================================================================
I. SCOPE AND PROHIBITIONS
======================================================================

You may modify:

```text
simulator/esp32_feature_node/
```

and documentation directly associated with the simulator.

You must not:

- Modify `pi_v5_ai_core.py`, or create a Pi Web UI, service, or controller.
- Modify the real CSI/DSP pipeline in `main/app_main.c`.
- Invent a physical raw-CSI body schema if the repository does not define one.
- Add meaningless padding and claim it represents real CSI data.
- Wait for 200 bytes when a valid 150-byte body is ready at the deadline.
- Split one FEATURE frame across multiple UDP packets.
- Use JSON for FEATURE transport.
- Allocate or free heap memory per packet.
- Increase the FEATURE queue to retain a backlog.
- Retry old FEATURE frames indefinitely.
- Change the timestamp of an old FEATURE and present it as new data.
- Treat a successful `sendto()` call as proof that the Pi received the frame.
- Modify Pi code solely to make the new contract pass tests.
- Commit or push unless the user explicitly asks.

Before editing:

1. Run `git status` if Git metadata is present.
2. Preserve unrelated user changes.
3. Audit:
   - packet structures and encoders;
   - the feature generator;
   - queues and the fault-reorder buffer;
   - the TX arbiter;
   - the control parser and GRANT handling;
   - telemetry enums;
   - Kconfig;
   - tests and README;
   - every location that assumes `sizeof == 17` or `len == 17`.
4. Use `rg` to find all occurrences of:

```text
17
<BfffI
csi_feature_packet_t
GRANT
max_packets
FEATURE_QUEUE
8888
udp.length
```

5. Briefly report the files and assumptions that must change before
   implementation.

======================================================================
II. V1/V2 MIGRATION SUPPORT
======================================================================

Do not immediately remove FEATURE V1. Define two wire modes:

```text
FEATURE_V1_LEGACY
FEATURE_V2_150_200
```

FEATURE V1:

```text
UDP payload: 17 bytes
Wire format: <BfffI
Use only for compatibility with the existing Pi receiver or legacy tests.
```

FEATURE V2:

```text
UDP payload: 182..232 bytes
Header: 32 bytes
Body/original data: 150..200 bytes
New simulator default after this upgrade.
```

Create a Kconfig choice:

```text
WIEVAC_SIM_FEATURE_WIRE_MODE
  WIEVAC_SIM_FEATURE_WIRE_V1_LEGACY
  WIEVAC_SIM_FEATURE_WIRE_V2
```

Do not transmit V1 and V2 simultaneously by default. Doing so would double
traffic and invalidate benchmark results. If a diagnostic dual-send mode is
implemented:

- It must be disabled by default.
- It must clearly warn that it is not suitable for benchmarking.
- It must use a separate test port or another explicit marker so parsers cannot
  confuse the two formats.

======================================================================
III. MANDATORY FEATURE V2 WIRE CONTRACT
======================================================================

FEATURE V2 uses a 32-byte little-endian binary header:

| Offset | Size | Field | Value/meaning |
| ---: | ---: | --- | --- |
| 0 | 4 | magic | `0x32564657`, ASCII bytes `WFV2` |
| 4 | 1 | version | `2` |
| 5 | 1 | message_type | `1 = FEATURE_DATA` |
| 6 | 1 | flags | state/encoding flags |
| 7 | 1 | header_len | always `32` |
| 8 | 2 | total_len | `182..232` |
| 10 | 1 | node_id | `0..254` |
| 11 | 1 | encoding | body schema |
| 12 | 2 | zone_id | logical zone |
| 14 | 2 | sample_count | logical sample count in the body |
| 16 | 4 | sequence | incremented for each generated FEATURE V2 frame |
| 20 | 4 | timestamp_ms | data-generation time, monotonic uint32 |
| 24 | 4 | boot_id | changes after every boot |
| 28 | 4 | crc32 | CRC of the entire frame with this field zeroed |
| 32 | 150..200 | body | original/synthetic body data |

Constants:

```c
#define WIEVAC_FEATURE_V2_MAGIC            0x32564657u
#define WIEVAC_FEATURE_V2_VERSION          2u
#define WIEVAC_FEATURE_V2_HEADER_SIZE      32u
#define WIEVAC_FEATURE_BODY_MIN_SIZE       150u
#define WIEVAC_FEATURE_BODY_MAX_SIZE       200u
#define WIEVAC_FEATURE_V2_MIN_TOTAL_SIZE   182u
#define WIEVAC_FEATURE_V2_MAX_TOTAL_SIZE   232u
```

Add compile-time assertions for offsets and sizes, plus golden-byte tests. Do
not serialize a raw C struct with implicit padding. Prefer explicit
little-endian, byte-wise encoding helpers.

CRC procedure:

1. Set bytes `28..31` to zero.
2. Compute CRC32 over all `total_len` bytes.
3. Write the CRC in little-endian order at bytes `28..31`.

Validate before enqueueing or sending:

- body length is `150..200`;
- total length equals `32 + body_len`;
- header length equals 32;
- node ID is valid;
- sequence and boot ID are initialized;
- simulator-generated floating-point values are finite when the selected body
  schema contains floats;
- CRC and golden wire-contract tests pass.

Minimum flag definitions:

```text
bit 0: emergency
bit 1: compressed
bit 2: batched_samples
bit 3: simulator_body
bit 4: grant_controlled
bit 5..7: reserved and must be zero
```

Never set the `compressed` flag unless the body is actually encoded with a
documented compression schema.

======================================================================
IV. 150–200-BYTE BODY AND THE REAL-DSP BOUNDARY
======================================================================

First determine whether the repository already defines the real 150–200-byte
body schema.

### If the repository already contains the real body schema

- Preserve its byte layout, endianness, and generation algorithm exactly.
- Do not modify DSP or analysis.
- Treat the body as opaque bytes in the transport layer and only wrap it with
  the FEATURE V2 header.
- Implement the smallest necessary adapter and avoid unnecessary copies.
- Document the source of the body definition.

### If the repository does not yet contain the real body schema

Do not invent raw CSI. Implement a schema used **only by the simulator**:

```text
encoding = 1 = SIM_FEATURE_BODY_V1
sample_count = 1
```

Simulator body:

| Body offset | Size | Field |
| ---: | ---: | --- |
| 0 | 4 | delta_amp float32 |
| 4 | 4 | std_dev float32 |
| 8 | 4 | sad_value float32 |
| 12 | 1 | profile |
| 13 | 1 | operational_state |
| 14 | 1 | body_schema_version = 1 |
| 15 | 1 | reserved = 0 |
| 16..body_len-1 | variable | deterministic synthetic extension bytes |

The synthetic extension must:

- Be reproducible from the configured seed.
- Never expose uninitialized memory.
- Never contain secrets.
- Never be described as real CSI.
- Have a deterministic pattern and golden test that detect length/copy errors.

Create a clear provider interface:

```c
esp_err_t sim_feature_body_build(
    uint8_t *out,
    size_t capacity,
    size_t requested_len,
    uint64_t now_us,
    size_t *out_len
);
```

A future real-data provider must be able to replace the simulator provider
without changing the scheduler, queue, grant logic, or transport.

Do not use body-extension bytes to alter the current delta/std/SAD formulas.

======================================================================
V. NEVER WAIT TO FILL 200 BYTES
======================================================================

A valid body may contain any length from 150 through 200 bytes. The scheduler
must not wait until the body reaches 200 bytes.

Required flow:

```text
Feature deadline arrives
→ request the newest body from the provider
→ if the body is valid and 150..200 bytes, encode and enqueue it immediately
→ never delay merely to increase body length
```

If the provider has fewer than 150 bytes:

- Do not send an invalid frame.
- Increment `feature_body_undersize`.
- Do not reuse an old body with a new timestamp.
- Try again at the next valid scheduler tick.
- Report the persistent condition through bounded HEALTH/ALERT reporting.

If the provider returns more than 200 bytes:

- Do not silently truncate it.
- Increment `feature_body_oversize`.
- Reject the frame.
- Allow compression or truncation only when the body schema explicitly marks
  some data as optional.

If all 200 bytes are mandatory, reduce the number or rate of granted nodes
instead of silently dropping required data.

======================================================================
VI. FRAME BUFFER AND FEATURE QUEUE
======================================================================

Replace the fixed 17-byte queue element with:

```c
typedef struct {
    uint16_t length;
    uint16_t body_length;
    uint32_t sequence;
    uint64_t generated_at_us;
    uint64_t scheduled_deadline_us;
    uint64_t expire_at_us;
    uint8_t data[WIEVAC_FEATURE_V2_MAX_TOTAL_SIZE];
} wievac_feature_frame_t;
```

Requirements:

- Use a fixed buffer of at most 232 bytes.
- Never allocate/free memory per packet.
- Keep the default FEATURE queue length at one.
- Use latest-wins/`xQueueOverwrite` when queue length equals one.
- If Kconfig permits queue lengths from two through four, drop the oldest frame
  when full.
- Never send a frame with invalid length, CRC, or body length.
- Never replay a backlog after reconnect.
- Never retry the same frame indefinitely.
- Use a separate bounded fault-reorder buffer, with a default maximum of four
  frames.
- Calculate and document the maximum RAM used by all queues and fault buffers.

The existing FEATURE-first requirements remain:

- absolute deadlines;
- latest-wins queue policy;
- state-specific TTLs;
- a due FEATURE takes priority over HEALTH/DISCOVERY;
- send at most one P0 frame before checking FEATURE again;
- bounded `sendto()` timeout;
- the generator never blocks on networking.

======================================================================
VII. RATES AND TTL
======================================================================

Keep these initial defaults:

| State | Rate | Period | TTL |
| --- | ---: | ---: | ---: |
| WARMUP | 1 Hz | 1000 ms | 1500 ms |
| NORMAL | 1 Hz | 1000 ms | 1500 ms |
| WATCH | 5 Hz | 200 ms | 350 ms |
| EMERGENCY | 10 Hz | 100 ms | 180 ms |
| RECOVERY | 2 Hz | 500 ms | 750 ms |

Do not raise TTL merely to hide stale drops caused by network overload.

If stale drops increase, reduce load in this order:

1. Reduce the number of simultaneously granted nodes.
2. Reduce the rate of Medium/Background nodes.
3. Defer noncritical HEALTH_EXTENDED and discovery traffic.
4. Reduce body size toward 150 bytes only when the schema allows optional data
   to be omitted.
5. Adjust TTL only after obtaining hardware measurements.

UART `rate` behavior:

- `1..10 Hz` is the normal operational range.
- `11..100 Hz` is stress/load-test only.
- Rates above 10 Hz require an explicit lab Kconfig flag and must produce a
  warning.
- Validate:

```text
low_priority_guard_ms < feature_period_ms
send_timeout_ms < feature_period_ms
TTL >= feature_period_ms
```

Do not silently permit 100 Hz with a 10-ms guard and 10-ms send timeout.

======================================================================
VIII. GRANT V2: PACKET + BYTE + RATE + TIME BUDGETS
======================================================================

The current GRANT V1 contains only:

```text
grant_id
max_packets
duration_ms
```

With 182–232-byte frames, a packet quota alone is no longer fair. Preserve
GRANT V1 for legacy testing and add:

```text
command_type 13 = GRANT_V2
```

GRANT_V2 has an exact 20-byte little-endian payload:

| Offset | Size | Field |
| ---: | ---: | --- |
| 0 | 4 | grant_id |
| 4 | 4 | max_packets |
| 8 | 4 | max_bytes |
| 12 | 4 | duration_ms |
| 16 | 2 | max_rate_x100 |
| 18 | 2 | flags |

`max_bytes` counts the complete FEATURE V2 UDP payload, meaning the actual
`total_len` of 182–232 bytes. It does not include IPv4, UDP, or Wi-Fi overhead.
Document this definition explicitly.

A grant is valid only when:

- `grant_id != 0`;
- `max_packets > 0`;
- `max_bytes >= WIEVAC_FEATURE_V2_MIN_TOTAL_SIZE`;
- `duration_ms > 0`;
- `max_rate_x100` is within configured limits;
- target node/zone matches;
- CRC, HMAC, command sequence, and lease are valid.

Stop FEATURE uplink when the first of these conditions becomes true:

```text
sent_packets >= max_packets
or sent_bytes + next_frame_len > max_bytes
or the local grant deadline has expired
or the effective rate would exceed max_rate
```

Counters:

```text
grant_packets_used
grant_bytes_used
grant_expired
grant_packet_exhausted
grant_byte_exhausted
grant_rate_suppressed
```

If the node is in FEATURE V2 mode and receives a GRANT V1:

- Reject it by default with `UNSUPPORTED_FOR_FEATURE_V2`.
- A lab-only Kconfig option may conservatively map it to a byte budget.
- Never treat V1 as byte-unlimited in deployment mode.

For duplicate GRANT_V2 commands:

- Do not apply them again.
- Re-ACK the result of the first processing attempt.
- Do not reset quota or deadline.

Compute lease/grant expiry from the node's local monotonic receive time:

```text
local_expiry = local_receive_time + duration_ms
```

Do not subtract the Pi's `issued_at_ms` directly from the ESP clock unless a
clock-synchronization mechanism exists.

======================================================================
IX. ALERT_SUMMARY FOR NODES WITHOUT A GRANT
======================================================================

A node whose FEATURE uplink is locked or lacks a GRANT must not bypass the lock
by immediately sending a 182–232-byte frame. Add a telemetry event:

```text
message_type 7 = ALERT_SUMMARY
```

Keep the current 16-byte telemetry header. ALERT_SUMMARY uses an exact 32-byte
payload, for a total UDP payload of 48 bytes:

| Payload offset | Size | Field |
| ---: | ---: | --- |
| 0 | 6 | full device UID/MAC |
| 6 | 1 | node_id |
| 7 | 1 | alert_level |
| 8 | 2 | zone_id |
| 10 | 2 | flags |
| 12 | 4 | boot_id |
| 16 | 4 | alert_sequence |
| 20 | 4 | timestamp_ms |
| 24 | 2 | pending_body_length |
| 26 | 2 | desired_rate_x100 |
| 28 | 4 | reason_bits |

Alert levels:

```text
1 = WATCH candidate
2 = EMERGENCY candidate
3 = CRITICAL local condition
```

Minimum flag definitions:

```text
bit 0: feature_blocked_no_grant
bit 1: emergency_latched
bit 2: link_degraded
bit 3: retry
bit 4..15: reserved and must be zero
```

ALERT_SUMMARY represents a local simulator/edge warning. It must not be
presented as a confirmed person count, fire, or other real-world physical
conclusion.

Alert-storm controls:

- Alerts are event-driven, not emitted on every feature tick.
- Apply debounce and a configurable minimum interval.
- Select backoff using:

```text
hash(device_uid || boot_id || alert_epoch) % slot_count
```

- Add small bounded jitter.
- Never use `node_id * 2 ms`.
- Use a finite retry count, default three.
- Retries reuse the same alert sequence and set the retry flag.
- Stop retries after receiving GRANT_V2 or an explicit future-protocol alert
  acknowledgment.
- After retries are exhausted, participate in the next discovery epoch.
- Keep the ALERT queue bounded and coalesce by node + alert sequence.
- ALERT has higher priority than HEALTH/DISCOVERY, but it must not starve a due
  FEATURE.

Counters:

```text
alert_generated
alert_sent
alert_coalesced
alert_retry
alert_suppressed_rate_limit
```

======================================================================
X. UPDATED ORCHESTRATION SCENARIOS
======================================================================

### NORMAL

```text
FEATURE V2: 1 Hz
Body:       150..200 bytes from the provider
HEALTH:     compact, 1 Hz
Power-save: MIN_MODEM
```

Never wait for the body to reach 200 bytes.

### Local WATCH

```text
Hot node:     FEATURE V2 at 5 Hz, TTL 350 ms, PS NONE
Other nodes:  NORMAL at 1 Hz
```

Do not raise an entire zone to 5 Hz when only one node is abnormal.

### EMERGENCY with a small number of hotspots

- The future Pi issues GRANT_V2.
- The node transmits at up to 10 Hz.
- Every frame consumes both packet quota and its actual total byte count.
- Use latest-wins with TTL 180 ms.
- Stop FEATURE when any quota or deadline is exhausted.
- HEALTH, ALERT, and control remain operational.

### Wide-area EMERGENCY

Do not allow all nodes to transmit at 10 Hz. The node contract must support the
rate assigned by the Pi:

```text
Critical:   10 Hz
High:        5 Hz
Medium:      2 Hz
Background:  0..1 Hz or health-only
```

The node firmware does not implement the whole-building scheduler, but it must:

- obey `max_rate_x100`;
- obey packet, byte, and duration budgets;
- report bytes consumed;
- continue ALERT/HEALTH while FEATURE is locked;
- never replay a backlog.

Do not hard-code “hotspots use 90% of bandwidth.” Future Pi contract
documentation must reserve initial headroom:

```text
Hotspot FEATURE:   approximately 60..70%
Control/ACK/ALERT: approximately 10%
HEALTH/discovery:  approximately 10%
Headroom/retries:  approximately 10..20%
```

These are initial experimental budgets, not guarantees.

### Hazard spreading to a locked node

```text
Local anomaly
→ 48-byte ALERT_SUMMARY
→ future Pi issues GRANT_V2
→ full 182..232-byte FEATURE V2
```

### Degraded network

The node must:

- preserve latest-wins;
- never enlarge the queue;
- never send a FEATURE after TTL expiry;
- reduce low-priority telemetry;
- report send errors, stale drops, queue age, and actual byte counts;
- preserve bandwidth for ALERT/control.

The future Pi contract must:

- not use PPS as the only load signal;
- evaluate PPS, bytes/s, packet gaps, stale ratio, receive drops, RSSI, and
  active-node count.

### Pi/AP outage

- The generator continues running.
- The queue retains only the newest frame.
- No backlog is replayed after reconnect.
- Reconnect uses exponential backoff plus jitter.
- Emergency latch is never cleared automatically.
- After reconnect, send HELLO/HEALTH and only the newest FEATURE that remains
  within TTL.

### RECOVERY

```text
FEATURE V2: 2 Hz
TTL:        750 ms
PS NONE during the recovery grace period
```

Return to NORMAL only through a valid state transition.

======================================================================
XI. TX PRIORITY AFTER THE UPGRADE
======================================================================

Preserve deadline-aware arbitration:

```text
1. If a FEATURE is pending and due/overdue, send the newest FEATURE.
2. If no FEATURE is due, send at most one ACK/ERROR/ALERT.
3. Check FEATURE again.
4. Send HELLO/HEALTH/DISCOVERY only when slack remains.
5. Check FEATURE again after every low-priority packet.
```

ALERT_SUMMARY:

- Has higher priority than HEALTH/DISCOVERY.
- Must not create a burst that precedes an already-due FEATURE.
- Must be rate-limited and coalesced.

`sendto()`:

- Uses a bounded timeout, default 10 ms in the standard rate range.
- `sendto_ok` means only that the network stack accepted the datagram.
- Never name this counter `delivered_to_pi`.
- Never retry an old FEATURE solely because `sendto()` failed.

Add counters:

```text
feature_v1_generated/sent
feature_v2_generated
feature_v2_sendto_ok
feature_v2_send_errors
feature_body_bytes_generated
feature_v2_bytes_sendto_ok
feature_body_undersize
feature_body_oversize
feature_length_reject
feature_crc_reject
```

======================================================================
XII. NEW KCONFIG OPTIONS
======================================================================

Add or standardize:

```text
WIEVAC_SIM_FEATURE_WIRE_MODE
WIEVAC_SIM_FEATURE_BODY_MIN_SIZE          default 150
WIEVAC_SIM_FEATURE_BODY_MAX_SIZE          default 200
WIEVAC_SIM_FEATURE_BODY_DEFAULT_SIZE      default 175
WIEVAC_SIM_FEATURE_BODY_SIZE_PATTERN
  FIXED
  SEEDED_RANDOM
  SCENARIO_DEPENDENT
WIEVAC_SIM_ALLOW_STRESS_RATE_OVER_10HZ    default n
WIEVAC_SIM_GRANT_V1_COMPATIBILITY         default y for lab, n for deployment
WIEVAC_SIM_ALERT_SUMMARY_ENABLE           default y
WIEVAC_SIM_ALERT_MIN_INTERVAL_MS
WIEVAC_SIM_ALERT_RETRY_MAX                default 3
WIEVAC_SIM_ALERT_SLOT_COUNT
WIEVAC_SIM_ALERT_SLOT_DURATION_MS
WIEVAC_SIM_ALERT_JITTER_MAX_MS
```

Preserve:

```text
FEATURE queue length = 1
P0 burst = 1
Low-priority guard = 10 ms at standard rates
HEALTH_COMPACT = 1 Hz
HEALTH_EXTENDED = every 30 s or on an event
```

Kconfig validation:

- minimum body size is exactly 150;
- maximum body size is exactly 200;
- default size lies inside that range;
- maximum frame size is exactly 232;
- queue/fault buffers stay inside the documented RAM budget;
- stress-rate mode is disabled by default;
- legacy raw `0xFF` is disabled by default;
- unsigned control is enabled only explicitly in a lab configuration.

Do not commit Wi-Fi passwords or HMAC keys.

Every target/node must use a separate build directory and sdkconfig. Update
README commands so they always include:

```text
-D SDKCONFIG=sdkconfig.<node>
```

Do not merely separate build directories while sharing the project-level
`sdkconfig`.

======================================================================
XIII. TELEMETRY AND FUTURE PI DOCUMENTATION
======================================================================

Do not write a Pi parser, but update the wire contract so a future Pi
implementation knows:

- FEATURE V1 is a legacy 17-byte packet.
- FEATURE V2 is 182..232 bytes.
- FEATURE V2 magic, version, and header offsets.
- body schema/encoding.
- CRC coverage.
- sequence and boot ID.
- GRANT V1 and GRANT_V2.
- ALERT_SUMMARY is telemetry type 7.
- `max_bytes` counts FEATURE UDP-payload bytes.
- `sendto_ok` does not mean delivery.
- node timestamp is uint32 monotonic and wraps after approximately 49.7 days.
- lease/grant expiry is based on local receive time.

Diagnostic host tools are allowed:

- Golden-contract encoder/decoder.
- Diagnostic FEATURE V2 UDP receiver.
- HEALTH/ALERT telemetry decoder.
- GRANT_V2 control-frame builder.

These are wire-format test tools, not a production Pi controller.

Wireshark filter:

```text
udp.dstport == 8888 &&
udp.length >= 190 &&
udp.length <= 240
```

`udp.length` includes the eight-byte UDP header.

======================================================================
XIV. MANDATORY TESTS
======================================================================

### Host/golden tests

- V1 remains exactly 17 bytes.
- FEATURE V2 body 150 → total 182 bytes.
- FEATURE V2 body 175 → total 207 bytes.
- FEATURE V2 body 200 → total 232 bytes.
- Reject body length 149.
- Reject body length 201.
- Reject mismatched `total_len`.
- Reject invalid header length, version, or magic.
- Verify golden CRC32 and detect CRC corruption.
- Verify sequence, boot ID, and timestamp offsets.
- Verify that the same synthetic seed produces the same body bytes.

### Queue/scheduler tests

- Variable lengths 182, 207, and 232 pass through the queue correctly.
- Queue length one remains latest-wins.
- A new small frame overwrites an old large frame, and vice versa.
- No copy exceeds 232 bytes.
- No backlog is replayed after reconnect.
- A body below 150 bytes never causes an old frame to be reused.
- A body above 200 bytes is never silently truncated.
- When FEATURE and HEALTH have the same deadline, FEATURE is selected first.
- ACK/ALERT flooding cannot starve FEATURE.
- The fault-reorder buffer remains bounded with 232-byte frames.
- Generator cadence does not drift because of body encoding or network sends.

### GRANT_V2 tests

- Packet quota exhaustion.
- Exact byte-quota boundary.
- A next frame that would exceed byte quota is not sent.
- Duration expiry.
- Rate cap.
- Duplicate grant does not reset quota.
- GRANT V1 is rejected or mapped according to Kconfig.
- Lease expiry uses local receive time.

### ALERT tests

- A node without a grant sends ALERT rather than FEATURE.
- Debounce/minimum interval.
- Hash slot is deterministic for the same epoch.
- Jitter remains bounded.
- Retry count never exceeds three by default.
- Retries reuse the same sequence.
- Receiving a grant stops retries.
- ALERT queue coalescing works.

### Build

- Build the primary firmware for `esp32`.
- Build the primary firmware for `esp32s3`.
- Build the unit-test image for both targets.
- Run the host verifier.
- Run `git diff --check` when Git metadata is available.

### Hardware/Wireshark

On at least one ESP32 Classic and one ESP32-S3:

- Capture minimum, middle, and maximum FEATURE V2 lengths.
- Confirm UDP payload length is always 182..232 bytes.
- Test NORMAL at 1 Hz.
- Test WATCH at 5 Hz.
- Test EMERGENCY at 10 Hz with GRANT_V2.
- Force HEALTH and FEATURE to share a deadline.
- Test ACK/ALERT bursts.
- Test AP/Pi outage.
- Confirm reconnect never replays a backlog.
- Run a soak test for at least one hour.

Measure separately:

```text
generated
sendto_ok
received_at_host
processed_at_host
```

Never use `sendto_ok` alone to claim a delivery ratio.

Expected traffic including an 80-byte HEALTH_COMPACT packet:

| State | Application payload/node |
| --- | ---: |
| NORMAL | 262..312 B/s |
| WATCH | 990..1240 B/s |
| EMERGENCY | 1900..2400 B/s |
| RECOVERY | 444..544 B/s |

Including IPv4 and UDP:

| State | Network bytes/node |
| --- | ---: |
| NORMAL | 318..368 B/s |
| WATCH | 1158..1408 B/s |
| EMERGENCY | 2208..2708 B/s |
| RECOVERY | 528..628 B/s |

These values exclude Wi-Fi MAC headers, encryption, PHY preambles,
acknowledgments, and retries.

======================================================================
XV. COMMENTS AND DOCUMENTATION
======================================================================

Add clear English comments to all critical code:

- FEATURE V2 offsets, endianness, and CRC coverage.
- Why the body is 150–200 bytes while total frame size is 182–232 bytes.
- Why the scheduler never waits for 200 bytes.
- Buffer ownership and maximum size.
- Latest-wins/drop policy.
- GRANT byte accounting.
- ALERT rate limiting and backoff.
- The difference between `sendto_ok` and delivery.
- Local clock versus `issued_at`.
- V1/V2 compatibility.

Update:

```text
simulator/esp32_feature_node/README.md
HUONG_DAN_VAN_HANH_DAY_DU.md
```

Remove or correct every stale statement claiming:

```text
UDP 8888 is always 17 bytes
The Pi only needs len(data) == 17
GRANT only needs a packet quota
PPS alone is sufficient to measure load
Hotspots receive a fixed 90% of bandwidth
```

Replace them with clear, versioned documentation. Do not let the first section
describe V2 while later sections still instruct users to use only V1.

======================================================================
XVI. HANDOFF
======================================================================

The final report must include:

1. Every 17-byte assumption that was found and changed.
2. Whether a real 150–200-byte body schema exists in the repository.
3. If it does not exist, the simulator-only body schema used and its limits.
4. All files created or modified.
5. FEATURE V1 and V2 wire contracts.
6. GRANT_V2 and ALERT_SUMMARY contracts.
7. Queue and RAM budgets.
8. New Kconfig options.
9. Build results for ESP32 and ESP32-S3.
10. Host, unit, and hardware tests that were actually run.
11. Tests that were not run and why.
12. Evidence that Pi code and real DSP firmware were not modified.

Do not claim real-time completion after compilation alone. Do not claim that a
simulator body represents real CSI.

======================================================================
XVII. DEFINITION OF DONE
======================================================================

The task is complete only when:

- FEATURE V2 body is always 150..200 bytes.
- FEATURE V2 total size is always 182..232 bytes.
- No application-level or IP fragmentation is used.
- V1 legacy has a test or a clearly defined compatibility path.
- The scheduler never waits for the body to reach 200 bytes.
- No memory is allocated/freed per packet.
- Default queue length remains one with latest-wins behavior.
- FEATURE-first, absolute deadlines, and TTL remain functional.
- GRANT_V2 enforces packet + byte + rate + duration budgets.
- ALERT_SUMMARY is bounded, rate-limited, and cannot starve FEATURE.
- The real body schema is preserved, or the simulator schema is clearly marked.
- Diagnostic decoders can read FEATURE V2 and ALERT.
- Both ESP32 Classic and ESP32-S3 builds succeed.
- README and operating instructions contain no V1/V2 contradictions.
- Pi code and real DSP firmware remain untouched.

## END PROMPT
