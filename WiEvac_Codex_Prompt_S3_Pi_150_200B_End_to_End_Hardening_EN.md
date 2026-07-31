# CODEX IMPLEMENTATION PROMPT — ESP32-S3 SYNTHETIC-DATA SIMULATOR ↔ RASPBERRY PI 5

Place this file at the root of the existing WiEvac repository. Run Codex from
that repository root. Do not create a new empty project.

This prompt supersedes earlier ESP32 Classic simulator requirements. From this
point onward, the active WiEvac hardware scope is:

```text
ESP32-S3 synthetic-data simulator nodes ↔ Raspberry Pi 5 controller
```

ESP32 Classic is no longer a supported build, test, configuration, protocol
profile, documentation target, or dashboard device type.

This task does not implement real CSI capture or real CSI signal processing.
The ESP32-S3 nodes must generate synthetic original FEATURE bodies whose actual
body length is 150–200 bytes, then send them to the Pi for transport,
orchestration, monitoring, and Web-dashboard testing.

---

## BEGIN PROMPT

You are the lead embedded and distributed-systems engineer responsible for
hardening the WiEvac ESP32-S3 synthetic-node ↔ Raspberry Pi 5
data-orchestration simulator.

This is an implementation task. Audit the existing repository, modify the
source, run the available builds and tests, update the required documentation,
and report any hardware-only verification that could not be performed.

The system must prioritize fresh FEATURE delivery and bounded emergency
reaction latency while preventing uncontrolled sustained traffic from
overloading the Pi, the Wi-Fi network, or the ESP32-S3 nodes.

Target hardware:

```text
Node:        ESP32-S3 only, running synthetic FEATURE simulator firmware
Controller:  Raspberry Pi 5, 8 GB, Raspberry Pi OS 64-bit
Pi IPv4:     10.42.0.1
Wi-Fi SSID:  WiEvac_Pi5 unless the repository's single canonical config says otherwise
```

Out of scope:

```text
Real CSI capture
Wi-Fi promiscuous CSI acquisition
esp_wifi_set_csi() integration
I/Q signal processing
Median/EMA/Welford/SAD DSP modification
Real crowd classification accuracy
Changes to main/app_main.c
Building or flashing the real CSI firmware in main/
```

The synthetic original FEATURE data body is currently variable-length:

```text
150..200 bytes per FEATURE body
```

The 32-byte FEATURE V2 header is additional overhead:

```text
FEATURE V2 UDP payload = 32-byte header + 150..200-byte synthetic original body
                       = 182..232 bytes
```

Do not describe 150–200 bytes as the total FEATURE V2 datagram size.

======================================================================
I. AUTHORITATIVE INPUTS AND PRECEDENCE
======================================================================

Read in full before editing:

```text
AGENTS.md
README.md
LogicProject.md
HUONG_DAN_VAN_HANH_HE_THONG.md
pi_v5_ai_core.py
pi_controller/
simulator/esp32_feature_node/
WiEvac_Codex_Prompt_Hardware_Simulator.md
WiEvac_Hardware_Simulator_Plan.md
WiEvac_Codex_Prompt_FEATURE_First_Node_Hardening.md
WiEvac_Codex_Prompt_FEATURE_V2_150_200B_Orchestration_EN.md
WiEvac_Codex_Prompt_Pi5_Full_System_Integration_EN.md
```

If the simulator directory has already been renamed to
`simulator/esp32s3_feature_node/`, inspect that path instead.

`main/` and `main/app_main.c` are outside this task. They may be mentioned only
to understand an existing legacy wire contract. Do not edit, refactor, build,
flash, or integrate the real CSI firmware.

Also inspect:

- all protocol headers and codec implementations;
- all Kconfig and sdkconfig defaults;
- ESP-IDF component manifests and CMake files;
- S3 target/build scripts;
- on-target and host-side tests;
- Pi protocol, registry, orchestration, API, Web, storage, and deployment code;
- actual golden packet fixtures;
- current git status and uncommitted user changes.

Do not use these as project instructions:

```text
.agent/
.agents/
.claude/
.gitnexus/
CLAUDE.md
AGENT.md
```

Precedence:

1. Explicit user instructions in this prompt.
2. `AGENTS.md`.
3. Tested current wire bytes and protocol golden tests.
4. Current ESP32-S3 and Pi source.
5. `LogicProject.md`.
6. Earlier prompts and prose documentation.

If source, test, and documentation disagree, do not silently choose one.
Identify the discrepancy, select a versioned contract, update all affected
implementations and tests, and record the decision in both required Markdown
documents.

======================================================================
II. NON-NEGOTIABLE CONSTRAINTS
======================================================================

1. ESP32-S3 is the only supported ESP target.
2. Remove active ESP32 Classic code, configuration, tests, build paths, UI
   labels, and instructions.
3. Do not implement or modify real CSI capture, real signal processing, or
   physical crowd analysis.
4. Do not modify any file under `main/`; verify this with `git diff -- main/`
   before finishing.
5. Do not change FEATURE V1's legacy 17-byte ABI if it is retained for
   compatibility.
6. FEATURE V2 synthetic original body remains 150–200 bytes.
7. FEATURE V2 total UDP payload remains 182–232 bytes with the current 32-byte
   header.
8. Do not fragment a FEATURE datagram at the application layer.
9. Do not accumulate an offline FEATURE backlog.
10. FEATURE queues remain bounded and latest-wins.
11. Expired FEATURE data must be dropped before transmission and before
    analysis.
12. Do not block UDP callbacks on parsing, storage, logging, WebSocket, charts,
    or database work.
13. The simulator must not enable CSI capture or use a CSI callback.
14. Do not treat `sendto()` success as Pi delivery.
15. Do not treat a stale, offline, or unidentified node as a safe corridor.
16. Do not claim collision-free, loss-free, hard real-time, or unlimited
    scalability.
17. Use measured latency, loss, throughput, queue pressure, and packet gaps.
18. Preserve unrelated user changes.
19. Do not commit, push, or rewrite git history unless explicitly requested.

Important code must contain concise comments explaining:

- ownership and concurrency;
- deadline/TTL behavior;
- safety fallbacks;
- sequence/replay behavior;
- grant accounting;
- identity binding;
- non-obvious protocol offsets;
- why emergency bootstrap traffic is bounded.

Do not comment every obvious line.

======================================================================
III. AUDIT BEFORE EDITING
======================================================================

Run and summarize:

```text
git status
rg --files
```

Search for at least:

```text
ESP32_CLASSIC
CONFIG_IDF_TARGET_ESP32
CONFIG_IDF_TARGET_ESP32S3
esp32_feature_node
build_esp32
sdkconfig.esp32
board_type
DEVICE_TYPE
SIM_CMD_PING
SIM_CMD_GRANT_V2
GRANT_V2
ALERT_SUMMARY
alert_level
PI_CONTROLLED
HYBRID
AUTONOMOUS
pressure
snapshot.events
retention_days
control_concurrency
event_loop_lag
pending_command
logical node
device_uid
HELLO
DISCOVERY_WINDOW
except Exception
```

Before making changes, report:

1. Current S3-only and Classic-specific files.
2. Current protocol constants and exact byte layouts.
3. Confirmation that the real CSI firmware is excluded and the S3 simulator is
   the only node implementation in scope.
4. Current Pi orchestration behavior.
5. Confirmed defects.
6. Proposed file moves/deletions/edits.
7. Tests that can run locally and tests requiring real hardware.

Do not delete a file merely because its path contains the substring `esp32`.
`esp32s3` is valid. Resolve every deletion target explicitly.

======================================================================
IV. REMOVE ESP32 CLASSIC COMPLETELY
======================================================================

Remove ESP32 Classic from the active project while preserving unrelated user
work.

Required outcome:

- only `esp32s3` is a valid ESP-IDF target;
- no Classic-specific runtime branch remains;
- no Classic-specific sdkconfig/default file remains tracked;
- no Classic-specific build script, CI matrix entry, test target, Kconfig
  option, board label, documentation step, or dashboard filter remains;
- active simulator build instructions are S3-only;
- the S3 device-type numeric wire value is preserved if changing it would break
  compatibility;
- no protocol field is renumbered merely to close an enum gap;
- generated build directories are not treated as source;
- user-owned unrelated local build artifacts are not destructively deleted.

If practical, rename:

```text
simulator/esp32_feature_node/
```

to:

```text
simulator/esp32s3_feature_node/
```

Use a history-preserving move where possible and update every reference,
script, include, test, CMake path, and document. Do not leave a duplicate old
directory.

The simulator root must explicitly reject a non-S3 target with a clear build
error. Document the canonical commands:

```text
idf.py set-target esp32s3
idf.py menuconfig
idf.py build
idf.py -p <PORT> flash monitor
```

Remove raw Classic-only reset and stress options unless they are truly
hardware-independent S3 lab features. If retained for S3 testing, rename and
document them as S3 lab-only options rather than Classic compatibility.

After the refactor, run a repository-wide check and document any historical
mentions that intentionally remain. Active documentation must not instruct the
user to build or flash ESP32 Classic.

======================================================================
V. CANONICAL FEATURE DATA CONTRACT
======================================================================

Keep FEATURE V2:

```text
Magic:             0x32564657 ("WFV2" bytes)
Version:           2
Message type:      1
Header length:     32 bytes
Synthetic body:    150..200 bytes
Total UDP payload: 182..232 bytes
Feature uplink:    ESP32-S3 → Pi UDP 8888
```

Header:

| Offset | Size | Field |
| ---: | ---: | --- |
| 0 | 4 | magic |
| 4 | 1 | version |
| 5 | 1 | message_type |
| 6 | 1 | flags |
| 7 | 1 | header_len |
| 8 | 2 | total_len |
| 10 | 1 | logical_node_id |
| 11 | 1 | encoding |
| 12 | 2 | zone_id |
| 14 | 2 | sample_count |
| 16 | 4 | sequence |
| 20 | 4 | timestamp_ms |
| 24 | 4 | boot_id |
| 28 | 4 | crc32 |
| 32 | 150..200 | synthetic original feature body |

CRC32 is computed over the complete UDP payload with bytes 28–31 zeroed.

Validation order on Pi:

1. datagram minimum/maximum length;
2. magic, version, type;
3. header length;
4. declared total length equals actual datagram length;
5. synthetic original body length is 150–200;
6. valid node, zone, flags, and encoding;
7. CRC;
8. encoding-specific schema and finite numeric fields.

Do not leave the active simulator body as a 16-byte summary followed by
meaningless padding. The active ESP32-S3 simulator must generate an actual
150–200-byte synthetic body. If the current encoding ID represents the old
padding contract, preserve that decoder only for backward compatibility and
add a new versioned S3 simulator body encoding. Do not redefine an existing
encoding ID with incompatible semantics.

For the active structured synthetic body:

- body length must still vary from 150 to 200 bytes;
- retain a versioned summary containing `delta_amp`, `std_dev`, and
  `sad_value` so the existing Pi analysis adapter can operate;
- encode all multibyte fields little-endian explicitly;
- remaining bytes must be deterministic, bounded, and documented synthetic
  source samples or metadata—not uninitialized memory or meaningless filler;
- mark the body as synthetic and never claim it is raw physical CSI;
- reject NaN/Inf;
- provide 150-, 175-, and 200-byte golden fixtures.

The synthetic body generator may use seeded deterministic values so tests are
reproducible. It must support the existing quiet/watch/emergency/spread/
obstruction/drift/noisy/recovery/manual scenarios without reading CSI hardware.

Do not call this body raw CSI, measured CSI, captured CSI, or real crowd data.
It is synthetic original input used to exercise packet size, transport,
analysis adapters, orchestration, persistence, and Web visualization.

Every grant byte budget counts the actual FEATURE UDP payload length, including
the 32-byte header. The sender must consume the exact transmitted datagram
length, not a fixed assumed size.

======================================================================
VI. FEATURE-FIRST S3 TRANSPORT
======================================================================

Maintain one TX owner and bounded queues.

Recommended priority planes:

```text
P0: ACK, ERROR, ALERT, urgent control response
P1: FEATURE, latest-wins
P2: HELLO, HEALTH, discovery response
```

FEATURE remains deadline-aware:

1. ingest newest FEATURE;
2. drop expired pending FEATURE;
3. send a FEATURE whose deadline is due;
4. send at most a bounded P0 burst;
5. re-check FEATURE deadline;
6. send P2 only outside the FEATURE deadline guard;
7. yield at least one FreeRTOS tick.

P0 must not starve FEATURE. FEATURE must not indefinitely starve ACK/ALERT.

Default state rates and TTLs remain configurable:

| State | Desired rate | FEATURE TTL |
| --- | ---: | ---: |
| WARMUP | 1 Hz | 1500 ms |
| NORMAL | 1 Hz | 1500 ms |
| WATCH | 5 Hz | 350 ms |
| EMERGENCY | 10 Hz | 180 ms |
| RECOVERY | 2 Hz | 750 ms |

Use absolute monotonic deadlines. Do not create catch-up bursts after scheduler
delay. Generate at most one new FEATURE when late and increment the missed
deadline counter.

When offline:

- keep at most the latest FEATURE;
- continue advancing deadlines;
- do not replay a backlog after reconnect;
- stale-drop before sending;
- continue safe local state evaluation if the hardware data source permits;
- report connectivity as UNKNOWN/DEGRADED, never NORMAL solely because the
  network is absent.

======================================================================
VII. BOUNDED EMERGENCY BOOTSTRAP
======================================================================

Do not force the first emergency FEATURE to wait for a Pi round trip.

Implement a configurable, bounded emergency bootstrap mechanism:

```text
local transition to EMERGENCY
→ enqueue the freshest emergency FEATURE immediately
→ enqueue ALERT_SUMMARY
→ allow only a very small emergency FEATURE bootstrap budget
→ require GRANT_V2 for sustained high-rate emergency transmission
```

Safe initial defaults:

```text
bootstrap_max_packets: 2
bootstrap_window_ms:   300
bootstrap_rate_cap:    10 Hz
```

The exact values must be configurable and covered by tests.

Rules:

- bootstrap quota is per `(boot_id, emergency_epoch)`;
- retrying the same alert must not reset bootstrap quota;
- re-entering EMERGENCY without first completing a valid recovery transition
  must not create unlimited new quota;
- bootstrap FEATURE uses the normal 180-ms EMERGENCY TTL;
- only the latest FEATURE is eligible;
- no backlog is created;
- counters expose bootstrap used, denied, expired, and sent;
- Pi distinguishes bootstrap FEATURE from grant-controlled FEATURE through a
  versioned flag or documented telemetry field;
- one node cannot obtain unlimited bootstrap bandwidth by toggling state;
- local critical signaling remains possible even if Pi is temporarily
  unreachable.

This mechanism exists to reduce first-evidence latency, not to bypass sustained
network orchestration.

======================================================================
VIII. FIX GRANT_V2 END TO END
======================================================================

The known defect must be fixed:

```text
sim_protocol_decode_control() rejects command type 13 because it compares the
command type against SIM_CMD_PING (12).
```

Define an explicit supported command range or table. `GRANT_V2` command type 13
must reach validation and `apply_command()`.

Canonical GRANT_V2:

```text
command_type = 13
payload_len  = 20 bytes
```

| Offset | Size | Field |
| ---: | ---: | --- |
| 0 | 4 | grant_id |
| 4 | 4 | max_packets |
| 8 | 4 | max_bytes |
| 12 | 4 | duration_ms |
| 16 | 2 | max_rate_x100 |
| 18 | 2 | flags |

Requirements:

- nonzero grant ID;
- bounded duration/rate/quota;
- packet and byte quota checked before enqueue;
- quota checked and consumed again immediately before successful `sendto()`;
- consume exactly one packet and the exact FEATURE UDP payload bytes;
- use local monotonic expiry;
- duplicate command sequence is idempotently re-ACKed;
- retry uses the identical command sequence and frame;
- replacement grant is explicit and versioned;
- expired grant cannot authorize queued FEATURE;
- old boot/grant epochs cannot authorize a rebooted node;
- ACK status reports accepted/rejected/duplicate/invalid accurately;
- no GRANT V1 is used for FEATURE V2 unless an explicit temporary compatibility
  test is enabled.

Add a true cross-component test:

```text
S3 ALERT_SUMMARY
→ Pi decode/dedupe
→ Pi GRANT_V2 encode
→ S3 control decoder
→ S3 grant apply
→ S3 ACK
→ Pi ACK match
→ S3 sustained FEATURE
→ exact packet and byte quota exhaustion
```

Do not accept a test that bypasses the S3 control decoder.

======================================================================
IX. CANONICAL ALERT SEVERITY AND RATE
======================================================================

Define one shared, documented alert severity contract. Do not let Pi and S3 use
different meanings.

Recommended mapping:

```text
0 INFO
1 WATCH
2 EMERGENCY
3 CRITICAL
```

Transport priority must not be confused with proof of a real fire or crowd.

At minimum:

- WATCH alert requests up to 5 Hz when policy permits;
- EMERGENCY alert is Critical transport priority and requests up to 10 Hz;
- CRITICAL alert is Critical transport priority and may preempt future lower
  priority grants;
- Pi may raise urgency using its own analysis;
- Pi must not lower a current local EMERGENCY to WATCH merely because the old
  code only treated level 3 as Critical;
- the dashboard shows ESP-reported severity and Pi-inferred severity
  separately.

Deduplicate alert retries by:

```text
full UID + boot_id + alert_sequence/emergency_epoch
```

Provide a complete lifecycle:

```text
NEW → PENDING → GRANTED → ACTIVE → RECOVERING → CLEARED
                ↘ REJECTED/EXPIRED
```

Every state needs a timestamp, reason, and timeout. A cleared or rebooted alert
must not leave permanent Critical priority.

======================================================================
X. CONTROL-MODE SEMANTICS
======================================================================

Remove ambiguous behavior between AUTONOMOUS, PI_CONTROLLED, and HYBRID.

Required semantics:

### AUTONOMOUS

- local scenario/state logic may select rates within configured safety caps;
- Pi commands are still validated and may apply bounded leases;
- emergency bootstrap is allowed;
- loss of Pi does not erase local emergency state;
- document that autonomous sustained traffic is not centrally guaranteed.

### PI_CONTROLLED

- NORMAL/WATCH behavior follows the documented policy;
- emergency bootstrap is always allowed and bounded;
- sustained EMERGENCY high rate requires GRANT_V2;
- grant expiry stops sustained privileged sending but does not clear emergency
  state.

### HYBRID

- recommended default for real simulation;
- local detection performs emergency bootstrap immediately;
- Pi controls sustained high-rate transmission through GRANT_V2;
- loss of Pi enters an explicit bounded failover policy;
- HYBRID must not silently bypass grant for unlimited 10-Hz transmission.

Separate:

- node operational state;
- node link state;
- node control mode;
- ESP-reported hazard/context;
- Pi-inferred context;
- transport priority;
- active grant state.

No field may implicitly overwrite another.

======================================================================
XI. NETWORK PRESSURE MUST NEVER DEADLOCK CRITICAL DATA
======================================================================

Fix the current behavior where the orchestrator refuses all grants when network
pressure becomes CRITICAL.

CRITICAL pressure means aggressive prioritization, not total silence.

Required degradation policy:

```text
Critical nodes:
  receive short, bounded minimum grants if control path is functioning

High nodes:
  receive reduced or round-robin grants

Medium nodes:
  reduced rate or HEALTH-only depending on measured pressure

Background nodes:
  pause FEATURE temporarily; retain compact health/discovery capability
```

Always reserve capacity for:

- ALERT;
- ACK;
- control;
- compact HEALTH;
- reconnect/identity traffic;
- receiver headroom.

Use configurable weighted allocation with fairness and aging. Do not give a
fixed unconditional “90%” share to hotspots.

Pressure must use multiple signals:

- FEATURE and total PPS;
- FEATURE and total bytes/s;
- exact datagram length distribution;
- ESP queue/drop/deadline counters;
- Pi ingress queue depth and drops;
- parser rejects;
- FEATURE sequence gaps/duplicates/reorder;
- ACK RTT/timeouts;
- RSSI and reconnect rate;
- event-loop lag;
- CPU, memory, disk queue, and socket receive errors;
- active alerts and grants.

Keep Pi software-ingest pressure separate from inferred RF/Wi-Fi pressure.
Application metrics alone do not prove 802.11 collisions.

Apply hysteresis and minimum dwell times so the pressure state does not flap.
Expose the thresholds and current reasons in API and Web UI.

======================================================================
XII. IDENTITY, HELLO, AND PRE-HELLO FEATURE HANDLING
======================================================================

Full S3 UID/MAC is the canonical identity. Logical node ID is an operator label,
not a globally unique key.

FEATURE V2 currently does not contain full UID. Correct the Pi registry without
silently changing the 32-byte header:

- map UID, boot ID, source IP, logical node, and zone from HELLO/HEALTH;
- validate changes in source IP through a new HELLO/boot mapping;
- detect duplicate logical node IDs;
- never merge nodes solely because logical IDs match;
- maintain a small bounded pre-HELLO/orphan map keyed by available transport
  identity such as `(source_ip, logical_node_id, boot_id)`;
- keep only the newest orphan FEATURE per key;
- expire orphan data quickly;
- merge it into the canonical UID only after a valid HELLO/HEALTH mapping;
- prevent duplicate pseudo-node rows in Web/API;
- do not send control to an unvalidated arbitrary IP;
- clear sequence/dedupe domains correctly on boot ID change.

If a future FEATURE protocol version adds UID, introduce it as a versioned
change with backward tests. Do not enlarge or reinterpret V2 silently in this
task.

The ESP32-S3 simulator firmware must send:

- HELLO immediately after obtaining IPv4;
- HELLO after reconnect;
- HELLO after identity/config changes;
- compact HEALTH at the configured cadence;
- extended HEALTH periodically and on meaningful state/error changes.

======================================================================
XIII. DISCOVERY THAT CAN FIND UNKNOWN S3 NODES
======================================================================

The current Pi implementation must not call discovery only for nodes already in
the registry.

Implement one authenticated/versioned zone discovery epoch:

```text
Pi sends one DISCOVERY_WINDOW to the trusted S3 network
→ command target identifies the zone
→ only S3 nodes in that zone participate
→ each node hashes full UID + boot ID + epoch
→ node responds in its bounded slot+jitter
→ Pi registers or refreshes the node
```

Preferred lab transport is subnet broadcast with:

- `SO_BROADCAST`;
- trusted configured interface/subnet;
- valid CRC and HMAC according to the security profile;
- target-zone validation at every S3;
- no Web-supplied arbitrary destination.

If the AP blocks broadcast, implement and document a bounded fallback:

- periodic HELLO;
- known DHCP/AP client list;
- safe unicast sweep only within the configured lab subnet.

Unknown nodes must be discoverable. Do not create a broadcast storm or send one
identical zone command separately to every already-known node without reason.

======================================================================
XIV. STRICT S3 SIMULATOR-ONLY BOUNDARY
======================================================================

The only node firmware implemented by this task is:

```text
simulator/esp32s3_feature_node/
```

or its pre-rename source:

```text
simulator/esp32_feature_node/
```

It runs on real ESP32-S3 hardware but generates synthetic FEATURE bodies. It
does not collect CSI.

Required simulator behavior:

- no promiscuous mode for CSI acquisition;
- no `esp_wifi_set_csi()` or CSI callback;
- no I/Q extraction;
- no median/EMA/Welford/SAD signal-processing pipeline;
- no dependency on a CSI transmitter;
- deterministic synthetic scenario generator;
- configurable body length 150, 175, 200, or bounded variable 150–200;
- versioned FEATURE V2 encoder;
- FEATURE-first transport;
- HELLO/HEALTH/ACK/ALERT/control/discovery;
- bounded emergency bootstrap and GRANT_V2;
- fault injection for loss, jitter, duplicate, reorder, disconnect, and pause.

Do not copy the real DSP implementation into the simulator.

Do not modify, refactor, integrate, build, flash, or test:

```text
main/
main/app_main.c
```

Before finalizing, run:

```text
git diff -- main/
```

The output must be empty. If unrelated pre-existing user changes are present in
`main/`, preserve them and clearly state that they were not made by this task.

Documentation must clearly separate:

```text
Current implemented scope:
  ESP32-S3 synthetic-data simulator ↔ Pi orchestration

Not implemented by this task:
  real CSI collection, real DSP, real crowd-recognition accuracy
```

======================================================================
XV. PI ORCHESTRATION STATE MACHINES
======================================================================

Do not implement orchestration as only:

```text
ALERT → grant
```

Maintain a per-node and per-zone state machine:

```text
UNKNOWN
NORMAL
WATCH
EMERGENCY
RECOVERY
STALE
OFFLINE
DEGRADED
```

For every transition define:

- entry evidence;
- exit evidence;
- minimum sample count;
- confirmation duration;
- hysteresis;
- minimum dwell time;
- timeout;
- multi-node/zone corroboration where appropriate;
- action on entry;
- action on exit;
- logging reason.

Suggested contextual actions:

### NORMAL

- 1-Hz FEATURE;
- compact health;
- baseline update only from eligible stable data;
- no emergency grant.

### WATCH

- local 5-Hz request;
- raise priority;
- optional neighboring/zone discovery;
- do not reset baseline from anomalous data;
- wait for confirmation or recovery hysteresis.

### EMERGENCY

- bounded bootstrap FEATURE;
- ALERT immediately;
- Critical transport priority;
- short renewable GRANT_V2 for sustained 10 Hz;
- deprioritize background traffic;
- inspect adjacent nodes/zones.

### RECOVERY

- 2-Hz FEATURE;
- cooldown and hysteresis;
- expire emergency grants;
- clear alert only after confirmed recovery;
- return to NORMAL without an abrupt baseline jump.

### STALE/OFFLINE/DEGRADED

- never mark safe;
- expose last-seen age;
- stop blindly renewing grants;
- schedule bounded rediscovery/reconnect handling;
- raise an operator-visible event.

Manual overrides must have:

- operator identity;
- reason;
- bounded lease/expiry;
- audit event;
- visible override indicator;
- automatic return to policy after expiry.

======================================================================
XVI. PI CONTROL, ACK, AND COMMAND LIFECYCLE
======================================================================

For every command track:

```text
CREATED → SENT → ACKED
               ↘ REJECTED
               ↘ TIMED_OUT
               ↘ SUPERSEDED
               ↘ EXPIRED
```

Requirements:

- retries reuse the same controller boot ID, sequence, and exact frame;
- exponential or bounded backoff, not three blind copies 2 ms apart;
- match ACK to controller boot ID, sequence, expected source IP, and canonical
  UID mapping;
- one node's ACK cannot satisfy another node's pending command;
- duplicate ACK is idempotent;
- pending commands are periodically cleaned up;
- control dispatch has a configurable concurrency/semaphore limit;
- command state is visible in API/Web;
- changing node boot ID invalidates old pending authority;
- no command is sent outside the configured trusted subnet;
- source ingress filtering is configurable and enabled for deployment.

OBSERVE_ONLY must visibly prevent mutation. AUTOMATIC, MANUAL, and HYBRID Pi
modes must be implemented consistently in API, Web, and orchestrator.

======================================================================
XVII. PI FAST PATH, STORAGE, AND METRICS
======================================================================

UDP callbacks must only:

- capture bytes and source;
- record one monotonic receive timestamp;
- increment minimal counters;
- perform `put_nowait()` into bounded ingress;
- count queue-full drops.

Workers perform parsing, identity resolution, analysis, orchestration events,
and bounded fan-out.

Requirements:

- bounded FEATURE ingress;
- bounded telemetry ingress;
- bounded alert/coalescing structure keyed by UID, not an unbounded FIFO;
- bounded storage queue;
- bounded WebSocket client queues;
- slow clients cannot block ingress;
- SQLite WAL writes are batched off the event loop;
- implement `retention_days`;
- cleanup pending commands, grants, alerts, orphan features, and old series;
- implement a real event-loop-lag measurement;
- expose socket/queue/parser/storage/Web drop counters;
- raw original FEATURE bodies are not stored indefinitely;
- keep a bounded per-node recent series sufficient for dashboard charts;
- export is bounded/paginated and does not block ingestion.

Fix the current dashboard event mismatch:

- either include bounded recent events in the live snapshot; or
- have the dashboard fetch `/api/v1/events`;
- do not have JavaScript read a field the service never returns.

Remove broad silent exceptions. Use narrow exception handling, rate-limited
logs, and explicit counters.

======================================================================
XVIII. LOCAL WEB DASHBOARD
======================================================================

Complete the local dashboard rather than leaving placeholder screens.

Default visible language: Vietnamese.
Runtime must not depend on cloud services or external CDNs.

Required views:

### 1. Tổng quan hệ thống

- Pi mode and health;
- pressure level and reasons;
- online/stale/offline S3 count;
- active WATCH/EMERGENCY/RECOVERY count;
- FEATURE PPS and bytes/s;
- parser/ingress/storage/Web drops;
- active alerts, grants, and pending commands.

### 2. Danh sách ESP32-S3

- UID;
- logical node;
- zone;
- source IP;
- boot ID;
- lifecycle;
- reported state;
- Pi-inferred state;
- transport priority;
- latest body/total packet size;
- desired/generated/sent/Pi-received rates;
- sequence gaps;
- RSSI;
- last-seen age.

No ESP32 Classic label, filter, icon, option, or device type may remain.

### 3. Chi tiết node

- live delta/std/SAD chart;
- packet-size chart for 150–200-byte body;
- generated/sendto/Pi-received comparison;
- sequence/drop/reorder;
- queue/deadline/TTL counters;
- alert lifecycle;
- bootstrap quota;
- current grant and exact remaining packet/byte/time budget;
- command/ACK timeline;
- latest health;
- safe operator controls.

### 4. Zone

- nodes grouped by zone;
- zone inferred context;
- per-zone throughput and pressure;
- discovery action;
- adjacent-zone inspection status;
- no claim that an offline zone is safe.

### 5. Network

- FEATURE/telemetry/control PPS and bytes/s;
- body length and UDP payload length distribution;
- ACK RTT/timeouts;
- sequence gaps;
- queue occupancy;
- pressure history/reasons;
- distinguish Pi software pressure from RF inference.

### 6. Điều khiển và kịch bản

- Pi operating mode;
- S3 mode/state/scenario/rate;
- start/pause/reset with confirmation and reason;
- fault injection for lab simulation;
- discovery by zone;
- manual grant editor with safe validation;
- alert/pressure test controls;
- show command ACK/reject/timeout outcome.

### 7. Experiments

Replace the placeholder with bounded experiment runs:

- select nodes/zones;
- select scenario;
- duration;
- expected rate;
- body size mode: 150, 175, 200, or variable;
- controlled fault profile;
- start/stop;
- live progress;
- result summary;
- export measured data.

The Web app must use authentication, RBAC, CSRF protection for mutations,
HttpOnly sessions, and no hard-coded default production password.

======================================================================
XIX. CONFIGURATION AND SECURITY
======================================================================

Create one canonical S3/Pi configuration source with documented precedence:

```text
compiled safe defaults
→ YAML/Kconfig
→ environment/NVS overlay
→ validated runtime control lease
```

Unify:

- SSID;
- Pi IP;
- ports 8888/8889/8890/8000;
- subnet;
- S3 node/zone/label;
- protocol version/encoding;
- body length mode;
- rates and TTLs;
- bootstrap policy;
- alert levels;
- grant bounds;
- discovery slots;
- pressure thresholds;
- HMAC policy;
- retention;
- Web bind/auth.

Do not commit:

- Wi-Fi password;
- HMAC key;
- session secret;
- admin password.

Lab CRC-only mode may exist only behind an explicit unsafe development setting
and must be visibly marked in logs and Web. Deployment configuration should
require authenticated control.

Run the Pi service as an unprivileged system user. Bind Web to the trusted LAN
and document firewall rules.

======================================================================
XX. REQUIRED TESTS
======================================================================

### ESP32-S3 synthetic simulator build/test

- configure/build only for `esp32s3`;
- fail clearly for Classic target;
- no Classic sdkconfig or CI target;
- on-target Unity tests compile for S3;
- FEATURE V1 compatibility if retained;
- FEATURE V2 exact 150/175/200 body fixtures;
- total lengths 182/207/232;
- CRC corruption/rejection;
- finite numeric data;
- queue latest-wins;
- TTL stale-drop;
- deadline no catch-up;
- bootstrap quota cannot reset through alert retry/state flapping;
- grant packet/byte/time/rate enforcement;
- decoder accepts command 13;
- malformed GRANT_V2 rejects safely;
- control replay/HMAC/target;
- alert severity;
- discovery slot;
- reconnect and boot epoch.

### Pi unit tests

- V1/V2 parsers;
- exact variable body sizes;
- unknown encoding;
- telemetry/control codecs;
- UID mapping and duplicate logical IDs;
- pre-HELLO orphan merge/expiry;
- sequence wrap/gap/duplicate/reorder;
- alert lifecycle;
- grant lifecycle;
- ACK source/UID matching;
- pressure hysteresis;
- Critical pressure still serves minimum Critical grants;
- manual override expiry;
- retention and pending cleanup;
- event-loop lag metric;
- authentication/RBAC/CSRF.

### End-to-end host integration

Test exact S3 wire fixtures:

1. Boot → HELLO → HEALTH → FEATURE.
2. FEATURE arriving before HELLO.
3. NORMAL 1 Hz.
4. WATCH 5 Hz.
5. EMERGENCY immediate bootstrap FEATURE.
6. ALERT → GRANT_V2 → ACK → sustained 10 Hz.
7. Exact packet and byte quota exhaustion for 182-, 207-, and 232-byte frames.
8. ACK loss and idempotent retry.
9. Critical pressure with Background shedding.
10. Two nodes with duplicate logical IDs.
11. Unknown node discovered through zone discovery.
12. Node reboot.
13. Pi restart.
14. AP outage/reconnect without backlog replay.
15. Slow WebSocket client.
16. SQLite delay/failure.
17. Malformed UDP flood from allowed and disallowed sources.
18. Alert recovery and priority clear.

### Software load test

On Pi 5 or equivalent Linux host, sustain at least:

```text
1000 FEATURE packets/s
variable 182..232-byte FEATURE V2 UDP payloads
simultaneous telemetry/control/Web activity
```

Measure:

- CPU;
- RSS memory;
- event-loop lag;
- queue occupancy;
- kernel/application drops;
- parse/analysis throughput;
- Web responsiveness;
- storage backlog;
- p50/p95/p99 ingress-to-analysis latency.

This is not proof of RF capacity.

### Hardware transport/orchestration test with ESP32-S3 simulator firmware only

Do not include ESP32 Classic in the matrix.
Do not build or flash `main/`. Flash only the synthetic simulator firmware.

Test:

1. Build/flash/monitor the S3 synthetic simulator.
2. HELLO identity and zone.
3. 150-, 175-, and 200-byte synthetic original bodies.
4. Wireshark/tcpdump total length verification.
5. NORMAL/WATCH/EMERGENCY/RECOVERY rates.
6. Bootstrap first-FEATURE latency.
7. GRANT_V2/ACK/retry.
8. Multiple S3 hotspot priorities.
9. Zone discovery.
10. Fault injection.
11. Pi service restart.
12. AP outage/reconnect.
13. At least one-hour soak.

Compare:

```text
S3 generated
S3 enqueued
S3 sendto_ok
Pi received
Pi parsed
Pi analyzed
Pi displayed/stored
```

Report each difference explicitly.

======================================================================
XXI. MANDATORY DOCUMENTATION UPDATE FOR THIS AND EVERY TASK
======================================================================

Before declaring this implementation complete, update both of these existing
files:

```text
HUONG_DAN_VAN_HANH_HE_THONG.md
LogicProject.md
```

This requirement is mandatory for this prompt and must also be followed for
every subsequent implementation prompt applied to this repository.

Do not finish a future coding task without updating both documents when the
task changes source behavior, configuration, protocol, build commands, tests,
deployment, UI, or operational workflow.

### `HUONG_DAN_VAN_HANH_HE_THONG.md`

Update it as an operator-facing guide containing:

- ESP32-S3-only prerequisites;
- canonical directory name;
- ESP-IDF environment setup;
- `set-target esp32s3`;
- menuconfig fields;
- build/flash/monitor;
- Pi installation and systemd commands;
- hotspot/network configuration;
- safe secret provisioning;
- dashboard URL/login/admin creation;
- scenario controls;
- 150–200-byte body verification;
- Wireshark/tcpdump filters;
- expected log examples;
- GRANT_V2/ACK troubleshooting;
- discovery troubleshooting;
- outage/recovery;
- test checklist;
- known limitations.

Remove all ESP32 Classic instructions. The active procedure must build and
flash only the ESP32-S3 synthetic simulator. Do not add instructions for
capturing CSI or building/flashing `main/`.

### `LogicProject.md`

Update it from actual final source, not from intended design. It must include:

- current repository map;
- S3 synthetic-simulator ↔ Pi architecture;
- tasks, queues, priorities, ownership;
- exact FEATURE/telemetry/control byte layouts;
- synthetic original body versus total datagram sizes;
- bootstrap logic;
- alert severity;
- grant state and accounting;
- node/control/Pi/zone state machines;
- pressure algorithm;
- identity/pre-HELLO merge;
- discovery;
- Pi workers, storage, API, Web;
- active defaults;
- tests actually present;
- remaining mismatches and limitations.

Delete or rewrite stale Classic sections. Mark real CSI capture/DSP as outside
the implemented scope. Do not claim a feature is implemented unless the source
and tests prove it.

At the end of both documents include:

```text
Last verified date
Verified git commit or "uncommitted working tree"
Build/test commands run
Passed/failed/not-run results
Hardware limitations
```

The final response must explicitly confirm that both Markdown files were
updated and list their major changed sections.

======================================================================
XXII. ACCEPTANCE CRITERIA
======================================================================

Do not declare completion until:

- ESP32 Classic active code/config/build/test/documentation is removed.
- The simulator is ESP32-S3-only and builds for `esp32s3`.
- `git diff -- main/` confirms this task did not modify the real CSI firmware.
- FEATURE V2 synthetic original body is validated as 150–200 bytes.
- FEATURE V2 total UDP payload is validated as 182–232 bytes.
- GRANT_V2 type 13 passes through the actual S3 decoder.
- ALERT → bootstrap FEATURE → GRANT_V2 → ACK → sustained FEATURE works.
- EMERGENCY receives Critical transport handling and up to 10 Hz when allowed.
- Critical pressure does not silence every Critical node.
- HYBRID no longer bypasses sustained grant control.
- UID/pseudo-node handling cannot silently merge duplicate logical IDs.
- discovery can find unknown S3 nodes.
- alert, grant, and pending-command lifecycles clean up correctly.
- Pi fast path remains bounded and non-blocking.
- dashboard has no Classic option and no placeholder experiment page.
- body size, rate, drops, grants, and alerts are visible in Web/API.
- security-sensitive values are not committed.
- required S3, Pi, and integration tests pass or exact blockers are reported.
- `HUONG_DAN_VAN_HANH_HE_THONG.md` is updated.
- `LogicProject.md` is updated.

======================================================================
XXIII. EXECUTION AND FINAL REPORT
======================================================================

Work in phases:

1. Audit and report.
2. Remove Classic scope.
3. Fix protocol/grant/alert defects.
4. Implement bounded bootstrap and control-mode semantics.
5. Harden pressure, identity, discovery, and lifecycle.
6. Complete Pi metrics/storage/API/Web.
7. Verify the strict simulator-only boundary and confirm `main/` is untouched.
8. Run formatting/static checks/build/tests.
9. Update both mandatory Markdown files.
10. Report final results.

After each phase:

- run the narrowest relevant tests;
- do not continue past a newly introduced build failure without diagnosing it;
- preserve a compilable checkpoint where practical;
- report any assumption that changes wire behavior.

The final response must contain:

1. Audit findings.
2. Classic files/configuration removed.
3. Files created, moved, modified, and deleted.
4. Final S3/Pi architecture.
5. Final packet contracts and exact sizes.
6. GRANT_V2 and alert fixes.
7. Emergency bootstrap behavior.
8. Network-pressure behavior.
9. Identity/discovery behavior.
10. Web/API changes.
11. Security changes.
12. Commands run and exact results.
13. Hardware tests not run.
14. Remaining risks.
15. Confirmation that both mandatory Markdown files were updated.

Do not hide failing or skipped tests. Do not claim that synthetic data proves
physical crowd-detection accuracy or evacuation safety.

## END PROMPT
