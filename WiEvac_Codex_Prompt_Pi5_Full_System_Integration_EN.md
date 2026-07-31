# CODEX PROMPT — COMPLETE WIEVAC PI 5 CONTROLLER, ORCHESTRATOR, AND LOCAL WEB DASHBOARD

Place this file at the root of the WiEvac repository next to:

```text
AGENTS.md
WiEvac_Codex_Prompt_Hardware_Simulator.md
WiEvac_Hardware_Simulator_Plan.md
WiEvac_Codex_Prompt_FEATURE_First_Node_Hardening.md
WiEvac_Codex_Prompt_FEATURE_V2_150_200B_Orchestration_EN.md
```

This prompt starts the Raspberry Pi 5 integration phase. The existing
ESP32/ESP32-S3 simulator firmware and its current protocol implementation are
the hardware-side source of truth. If documentation and firmware disagree,
inspect the implementation, tests, and wire bytes, report the discrepancy, and
resolve it explicitly. Never silently invent a different protocol on the Pi.

---

## BEGIN PROMPT

You are the lead systems engineer responsible for completing the WiEvac
simulation platform.

The repository already contains ESP32 Classic/ESP32-S3 firmware that:

- generates or carries WiEvac feature data;
- supports FEATURE-first transmission;
- implements operational states and scenario profiles;
- receives UDP control commands;
- sends HELLO, ACK, HEALTH, DISCOVERY_RESPONSE, ERROR_STATUS, and ALERT_SUMMARY;
- supports GRANT/GRANT_V2, leases, discovery, fault injection, and health
  metrics.

Your task is to implement the Raspberry Pi 5 side and turn the repository into
a complete, locally deployable simulation system with:

- UDP ingestion;
- protocol validation;
- node registry;
- existing feature-analysis compatibility;
- dynamic context orchestration;
- command/ACK/grant/discovery scheduling;
- network and Pi monitoring;
- bounded persistence;
- REST and WebSocket APIs;
- a local Vietnamese Web dashboard for observation and control;
- automated tests and Raspberry Pi deployment documentation.

Target hardware:

```text
Raspberry Pi 5, 8 GB RAM
Raspberry Pi OS 64-bit
Default Pi/hotspot IPv4: 10.42.0.1
```

This is an implementation task, not a planning-only task. Audit the repository,
implement the full system, run all tests available in the current environment,
and clearly report hardware tests that could not be run.

======================================================================
I. AUTHORITATIVE INPUTS AND PRECEDENCE
======================================================================

Read in full:

```text
AGENTS.md
README.md
main/app_main.c
pi_v5_ai_core.py
csi-algorithm-review.md
WiEvac_Codex_Prompt_Hardware_Simulator.md
WiEvac_Hardware_Simulator_Plan.md
WiEvac_Codex_Prompt_FEATURE_First_Node_Hardening.md
WiEvac_Codex_Prompt_FEATURE_V2_150_200B_Orchestration_EN.md
simulator/esp32_feature_node/
simulator/esp32_feature_node/README.md
simulator/esp32_feature_node/HUONG_DAN_VAN_HANH_DAY_DU.md
```

Also inspect all firmware protocol headers, encoders, decoders, golden tests,
and Kconfig options.

Precedence:

1. `AGENTS.md` and explicit user instructions.
2. Actual tested firmware wire implementation.
3. FEATURE V2 150–200-byte prompt.
4. FEATURE-first hardening prompt.
5. Earlier simulator prompt and plan.
6. Older prose documentation.

Do not use `.agent/`, `.agents/`, `.claude/`, `.gitnexus/`, `CLAUDE.md`, or
`AGENT.md` as project instructions.

Before editing:

1. Run `git status`.
2. Preserve unrelated user changes.
3. Identify the exact current ESP protocol constants and byte layouts.
4. Identify the existing Pi analysis functions and all side effects.
5. Search for:

```text
except Exception
pass
math.sqrt
len(data) == 17
struct.unpack
8888
8889
8890
NodeState
update_congestion
```

6. Report a concise implementation plan and expected file tree.
7. Do not commit or push unless requested.

======================================================================
II. SCOPE AND NON-GOALS
======================================================================

Implement:

- A production-structured but lab-friendly Pi service.
- Support for FEATURE V1 and FEATURE V2.
- Telemetry parsing and node registry.
- Context classification adapters.
- Dynamic orchestration.
- Control V1/GRANT_V2 transmission and ACK tracking.
- Discovery scheduling.
- Local Web dashboard and API.
- Configuration, logging, persistence, export, tests, and systemd deployment.

Do not:

- Rewrite the ESP firmware from scratch.
- Modify the real CSI/DSP formulas without explicit permission.
- Claim simulator data represents actual crowd size or fire.
- Use cloud services as a runtime dependency.
- Require Internet access for the dashboard after installation.
- Use external CDN assets at runtime.
- Store Wi-Fi passwords, HMAC keys, or admin passwords in source control.
- Run the Pi service as root.
- Perform blocking database, chart, or logging work in UDP receive callbacks.
- Store unbounded raw packet history.
- Start a diagnostic receiver on the same UDP port as the main service.
- Treat a missing/stale node as a safe corridor.
- Treat `sendto_ok` reported by a node as proof of Pi delivery.
- Blindly broadcast each command three times at 2-ms intervals.
- Claim the network is collision-free or infinitely scalable.

Minimal ESP changes are allowed only when:

- a verified protocol defect prevents integration;
- the change is backward-compatible or explicitly versioned;
- DSP/CSI processing remains unchanged;
- firmware tests and documentation are updated;
- the final report explains why the ESP change was necessary.

======================================================================
III. RECOMMENDED PROJECT STRUCTURE
======================================================================

Inspect the existing repository first, then create an equivalent clear
structure. Prefer:

```text
pi_controller/
  pyproject.toml
  requirements.lock or pinned requirements.txt
  README.md
  .env.example
  config/
    wievac.example.yaml
  src/
    wievac_pi/
      __init__.py
      main.py
      config.py
      logging_setup.py
      models.py
      clocks.py
      protocol/
        feature_v1.py
        feature_v2.py
        telemetry.py
        control.py
        crc.py
        hmac_auth.py
      ingest/
        feature_server.py
        telemetry_server.py
        bounded_queue.py
      registry/
        node_registry.py
        node_models.py
      analysis/
        legacy_adapter.py
        feature_decoder_registry.py
        context_classifier.py
      orchestration/
        state_machine.py
        network_pressure.py
        priority_allocator.py
        grant_scheduler.py
        discovery_scheduler.py
        command_dispatcher.py
        ack_tracker.py
      metrics/
        rolling_stats.py
        pi_health.py
        network_metrics.py
      storage/
        database.py
        repositories.py
        retention.py
        export.py
      api/
        app.py
        auth.py
        dependencies.py
        routes_system.py
        routes_nodes.py
        routes_zones.py
        routes_control.py
        routes_scenarios.py
        routes_experiments.py
        routes_events.py
        websocket.py
      web/
        static/
        templates/
  tests/
    unit/
    integration/
    load/
    golden/
  tools/
    diagnostic_receiver.py
    protocol_inspector.py
    load_generator.py
    pcap_report.py
  deploy/
    wievac-pi.service
    install_pi.sh
  migrations/
```

Names may change to fit repository conventions, but responsibilities must stay
separated.

Do not copy large blocks of ESP C code into Python. Mirror constants and wire
contracts with golden test vectors.

======================================================================
IV. RUNTIME ARCHITECTURE AND DATA FLOW
======================================================================

Implement one main Pi service with independent asynchronous tasks:

```text
UDP 8888 FEATURE
  → minimal receive timestamp
  → length/magic/CRC validation
  → bounded ingress
  → node registry + decoder
  → existing analysis adapter
  → rolling metrics/context
  → orchestration input

UDP 8890 TELEMETRY
  → header/CRC validation
  → bounded ingress
  → HELLO/ACK/HEALTH/DISCOVERY/ERROR/ALERT handlers
  → registry/ACK tracker/orchestrator

Orchestrator
  → state/grant/discovery decisions
  → command dispatcher
  → UDP 8889 per-node control

Metrics snapshots
  → in-memory time-series rings
  → batched persistence
  → REST/WebSocket dashboard
```

Hard rules:

- UDP callbacks perform no database writes.
- UDP callbacks perform no template rendering or WebSocket broadcast.
- UDP callbacks do not run heavy analysis.
- Every queue and ring buffer is bounded.
- Overload policy is explicit and measured.
- Feature freshness is preferred over retaining an old backlog.
- UI updates use snapshots at a configurable 2–5 Hz, not one update per packet.
- Database writes are batched outside the receive path.
- The service owns UDP ports 8888 and 8890 exclusively.
- Diagnostic tools must refuse to bind those ports when the service is active,
  or use PCAP/metrics/API instead.

Use Python `asyncio` unless the repository already has a safer equivalent.
Avoid mixing unmanaged threads with asyncio. If a thread/process is required
for CPU-heavy work, use a bounded executor and document ownership.

======================================================================
V. NETWORK PORTS AND SOCKET CONFIGURATION
======================================================================

Defaults:

```text
FEATURE uplink:   Pi UDP 8888
Node control:     ESP UDP 8889
Telemetry uplink: Pi UDP 8890
Web UI/API:       TCP 8000
Pi IPv4:          10.42.0.1
```

Requirements:

- Bind address is configurable; default UDP bind is `0.0.0.0`.
- Web bind defaults to `0.0.0.0` for LAN access but is configurable.
- Configure a sufficiently large `SO_RCVBUF`; report the effective value.
- Record kernel/socket receive errors where available.
- Use one receive timestamp immediately after datagram arrival:
  - monotonic nanoseconds for durations;
  - UTC wall clock for logs/export.
- Truncate no datagram silently.
- Reject oversize datagrams before parsing.
- Validate source IP/UID mapping after HELLO.
- Keep a configurable allowlist/subnet restriction for control targets.
- Never send control to an unvalidated arbitrary IP supplied by a Web request.

Document firewall rules:

```text
8888/udp
8890/udp
8000/tcp for trusted LAN only
```

Do not automatically rewrite NetworkManager/hotspot configuration. Provide
separate, safe instructions and checks.

======================================================================
VI. FEATURE V1 PARSER
======================================================================

Support the legacy packet:

```text
Length: 17 bytes
Format: <BfffI
Fields:
  node_id
  delta_amp
  std_dev
  sad_value
  timestamp_ms
```

Requirements:

- Accept only exactly 17 bytes.
- Reject NaN/Inf.
- Record parser errors with rate-limited logs.
- Convert into a normalized internal `FeatureObservation`.
- Mark:

```text
wire_version = 1
body_encoding = legacy
sequence = unavailable
boot_id = inferred from telemetry registry
```

- Do not infer exact packet loss from V1 because it has no sequence.
- Preserve compatibility with the existing analysis behavior.

======================================================================
VII. FEATURE V2 PARSER
======================================================================

Support the current FEATURE V2 contract:

```text
Magic:             0x32564657, ASCII WFV2
Version:           2
Header:            32 bytes
Body:              150..200 bytes
Total UDP payload: 182..232 bytes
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
| 10 | 1 | node_id |
| 11 | 1 | encoding |
| 12 | 2 | zone_id |
| 14 | 2 | sample_count |
| 16 | 4 | sequence |
| 20 | 4 | timestamp_ms |
| 24 | 4 | boot_id |
| 28 | 4 | crc32 |
| 32 | 150..200 | body |

Validate in this order:

1. Datagram length.
2. Magic/version/message type.
3. Header length.
4. `total_len == len(datagram)`.
5. Body length `150..200`.
6. Node and zone ranges.
7. Reserved flag bits.
8. CRC with bytes `28..31` zeroed.
9. Encoding-specific body validation.

For:

```text
encoding = 1 = SIM_FEATURE_BODY_V1
```

decode:

```text
body[0..3]   delta_amp float32
body[4..7]   std_dev float32
body[8..11]  sad_value float32
body[12]     reported profile
body[13]     reported operational state
body[14]     body schema version
body[15]     reserved
```

Reject non-finite values. Preserve the remaining extension bytes only for
optional diagnostics; do not store them indefinitely.

For unknown encodings:

- Validate and register packet metadata.
- Mark `analysis_supported = false`.
- Do not feed opaque bytes into the existing classifier.
- Show a clear unsupported-encoding warning.
- Keep the decoder registry extensible.

Do not assume the simulator body equals a future real CSI body.

======================================================================
VIII. TELEMETRY PARSER
======================================================================

Mirror the exact firmware implementation. The known common header is 16 bytes:

```text
<IBBHII
magic
version
message_type
payload_len
sequence
crc32
```

Known message types:

```text
1 HELLO
2 ACK
3 HEALTH_EXTENDED
4 DISCOVERY_RESPONSE
5 ERROR_STATUS
6 HEALTH_COMPACT
7 ALERT_SUMMARY
```

Known sizes:

| Type | Header | Payload | Total UDP payload |
| --- | ---: | ---: | ---: |
| HELLO | 16 | 40 | 56 |
| ACK | 16 | 16 | 32 |
| HEALTH_EXTENDED | 16 | 144 | 160 |
| HEALTH_COMPACT | 16 | 64 | 80 |
| DISCOVERY_RESPONSE | 16 | 16 | 32 |
| ALERT_SUMMARY | 16 | 32 | 48 |

Do not guess undocumented ERROR_STATUS or ACK fields. Read firmware protocol
headers/tests and implement exact layouts. If code and documentation disagree:

- add a golden cross-language test;
- select one versioned contract;
- update both sides only if necessary;
- report the discrepancy.

HEALTH_COMPACT must expose:

- UID/MAC;
- node ID, zone, device type;
- profile, operational state, link state, control mode;
- flags;
- uptime;
- desired/generated/sent rates;
- RSSI;
- queue depth;
- generated/sendto/error/drop/miss counters;
- latest delta/std/SAD.

HEALTH_EXTENDED must expose its full current firmware contract, including:

- 64-bit counters;
- heap/minimum heap;
- reconnect information;
- grant/lease status;
- queue high-water;
- fault-injection counters;
- timing metrics.

ALERT_SUMMARY must be handled immediately by the orchestration input queue, but
the packet remains a candidate alert, not a confirmed real-world emergency.

======================================================================
IX. NODE REGISTRY AND IDENTITY
======================================================================

Registry primary key:

```text
full device UID/MAC
```

Secondary indexes:

```text
node_id
zone_id
source IPv4
boot_id
```

Never use only `node_id` as permanent identity.

Track:

- current and previous boot ID;
- board type and firmware/build version;
- source IP and last port;
- first seen/last feature/last telemetry;
- reported state/profile/link/control mode;
- Pi-inferred context state;
- FEATURE wire version and encoding;
- desired/generated/sendto/received rates;
- sequence gaps, duplicates, reorders, CRC errors;
- packet size distribution;
- RSSI and heap;
- queue/drop/stale/deadline counters;
- current grant and lease;
- pending command/ACK state;
- active alert;
- stale/offline status.

Detect and prominently report:

- duplicate node IDs;
- one UID changing node ID unexpectedly;
- one node ID used by multiple UIDs;
- source IP changing without HELLO/reconnect;
- boot ID changes;
- unsupported firmware/protocol versions.

Lifecycle:

```text
UNKNOWN
ONLINE
STALE
OFFLINE
REBOOTED
DEGRADED
```

Stale/offline cleanup must run from an independent periodic task, not only when
a UDP socket times out.

A stale or offline node must never be classified as NORMAL merely because it
stopped sending data.

======================================================================
X. PRESERVE THE EXISTING ANALYSIS LOGIC
======================================================================

The user owns transport/orchestration work and has requested that existing CSI
processing/analysis remain unchanged.

Requirements:

- Preserve the existing delta/std/SAD analysis formulas and thresholds unless
  explicitly configured.
- Preserve `NodeState.update_congestion()` behavior or its exact equivalent.
- Add characterization/golden tests before refactoring.
- Normalize V1 and supported V2 observations into the existing analysis input.
- Keep the ESP-reported state separate from the Pi-inferred state.
- Display both in the dashboard.

Fix known reliability defects:

- Add the missing `math` import where `math.sqrt()` is used.
- Remove `except Exception: pass`.
- Catch expected exceptions explicitly.
- Rate-limit malformed-packet logs.
- Increment parser/analysis error counters.
- Never silently drop a programming error.
- Separate receiver, analysis, scheduler, storage, and Web concerns.
- Synchronize shared state or keep it under one event-loop owner.

If the old Pi module starts its own blocking receive loop on import, refactor it
behind an adapter without changing the analysis results. Do not run the old and
new receivers simultaneously.

======================================================================
XI. NORMALIZED INTERNAL MODELS
======================================================================

Define typed models equivalent to:

```text
FeatureObservation
TelemetryEnvelope
NodeIdentity
NodeSnapshot
PiInferredState
NetworkPressureSnapshot
ControlCommand
PendingCommand
GrantV2
AlertEvent
ScenarioRun
ExperimentRun
SystemEvent
```

`FeatureObservation` must retain:

- UID if resolved;
- node ID and zone;
- source IP;
- wire version and encoding;
- boot ID and sequence when available;
- node timestamp;
- Pi receive monotonic/UTC timestamps;
- total/body length;
- decoded delta/std/SAD when supported;
- reported profile/state when present;
- CRC/validation result;
- estimated age only when clock mapping is valid.

Never use untyped dictionaries as the only internal contract.

======================================================================
XII. CLOCKS, TIMESTAMPS, AND PACKET AGE
======================================================================

Node timestamp is a uint32 monotonic millisecond value and wraps after
approximately 49.7 days. Pi and ESP clocks have different origins.

Implement per-UID + boot-ID timestamp tracking:

- detect uint32 wrap;
- detect reboot from HELLO/boot ID;
- extend timestamps inside one boot session;
- retain Pi arrival monotonic time;
- calculate packet gaps without requiring wall-clock synchronization.

Do not display:

```text
Pi receive time - raw ESP timestamp
```

as exact network latency.

Label measurements:

```text
packet gap
arrival jitter
node queue age reported by HEALTH
estimated end-to-end age
control ACK latency
```

Only show end-to-end age as estimated when a valid offset/mapping exists.

Control/grant expiry on the node is based on the node's local receive time. The
Pi must not assume its `issued_at_ms` shares the ESP monotonic epoch.

======================================================================
XIII. PI-INFERRED CONTEXT STATE MACHINE
======================================================================

Maintain separate state machines for:

1. Each node.
2. Each zone.
3. The overall system.

Node inferred states:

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

Do not conflate:

- simulator scenario/profile;
- ESP-reported operational state;
- Pi-inferred context;
- network/link health.

Transitions must use:

- existing feature analysis;
- configurable hysteresis;
- minimum hold times;
- consecutive-sample confirmation;
- data freshness;
- alert candidates;
- network health;
- manual operator overrides with audit logs.

Safety rules:

- One isolated noisy sample must not force a system-wide EMERGENCY.
- A stale/offline node must become UNKNOWN/STALE, not NORMAL.
- Emergency clear requires a valid RECOVERY path or an authorized explicit
  operation.
- Controller restart must not silently clear node emergency latch.
- Manual override must expire or be explicitly cleared.
- Automatic and manual decisions must be distinguishable in logs/UI.

Do not invent new physical crowd thresholds when the repository already
contains them. Make orchestration hold times and network thresholds
configurable separately from the preserved analysis formulas.

======================================================================
XIV. NETWORK PRESSURE MODEL
======================================================================

Do not trigger overload mode using PPS alone.

Calculate rolling metrics over bounded windows:

- FEATURE PPS and total PPS;
- FEATURE bytes/s and total bytes/s;
- average/p50/p95/p99 packet size;
- packet-gap p50/p95/p99;
- receive queue depth/high-water;
- ingress drops;
- parser/CRC errors;
- stale-feature ratio;
- sequence gap/duplicate/reorder ratio;
- active WATCH/EMERGENCY node count;
- control ACK latency/timeouts;
- RSSI distribution;
- Pi event-loop lag;
- Pi CPU/RAM/temperature.

Produce:

```text
LOW
MODERATE
HIGH
CRITICAL
```

network-pressure levels using configurable thresholds and hysteresis.

Pressure handling order:

1. Defer periodic HEALTH_EXTENDED.
2. Defer nonurgent discovery.
3. Reduce Background and Medium node rates.
4. Reduce simultaneously active grants.
5. Preserve Critical hotspots where possible.
6. Preserve control/ACK/ALERT headroom.
7. Never enlarge queues or replay stale data.

Do not increase FEATURE TTL merely to improve apparent delivery statistics.

======================================================================
XV. PRIORITY AND BANDWIDTH ALLOCATOR
======================================================================

Classify nodes for data allocation:

```text
CRITICAL
HIGH
MEDIUM
BACKGROUND
HEALTH_ONLY
```

Initial target rates:

| Priority | Target rate |
| --- | ---: |
| CRITICAL | up to 10 Hz |
| HIGH | up to 5 Hz |
| MEDIUM | up to 2 Hz |
| BACKGROUND | 0..1 Hz |
| HEALTH_ONLY | no FEATURE |

Inputs:

- Pi-inferred state;
- active ALERT_SUMMARY;
- zone role such as exit/critical corridor;
- data freshness;
- time since last service;
- RSSI/link health;
- grant consumption;
- network pressure;
- operator pin/override.

Implement fairness:

- weighted round-robin or deficit-based allocation;
- zone fairness;
- aging so a Medium node is not ignored indefinitely;
- explicit Critical cap;
- no fixed “90% to hotspots” rule.

Initial configurable airtime budget guidance:

```text
Hotspot FEATURE:   60..70%
Control/ACK/ALERT: about 10%
HEALTH/discovery:  about 10%
Headroom/retries:  10..20%
```

Treat these as lab defaults, not guarantees. Since exact 802.11 airtime is not
known from UDP length alone, begin with byte/rate budgets and expose measured
results.

======================================================================
XVI. GRANT_V2 SCHEDULER
======================================================================

Mirror current firmware:

```text
command_type 13 = GRANT_V2
payload length = 20 bytes
```

Fields:

| Offset | Size | Field |
| ---: | ---: | --- |
| 0 | 4 | grant_id |
| 4 | 4 | max_packets |
| 8 | 4 | max_bytes |
| 12 | 4 | duration_ms |
| 16 | 2 | max_rate_x100 |
| 18 | 2 | flags |

`max_bytes` counts FEATURE UDP-payload bytes, not IP/Wi-Fi overhead.

Grant generation:

- unique nonzero grant ID;
- packet count derived from rate × duration;
- byte budget derived from allowed packets and negotiated/current frame-size
  range;
- explicit duration;
- explicit maximum rate;
- bounded values validated against firmware limits.

Track:

- grant issued/ACKed/active/expired;
- packets and bytes expected/reported;
- remaining time;
- reason and priority;
- retries/timeouts;
- replacement/supersession.

Do not repeatedly renew a grant that a node does not acknowledge.

When pressure rises:

- shorten or reduce future grants;
- do not mutate an already-sent grant locally without sending a versioned
  replacement command;
- avoid synchronized grant boundaries across all nodes by applying bounded
  scheduling jitter.

Do not use GRANT V1 for FEATURE V2 unless explicit lab compatibility is enabled
and documented.

======================================================================
XVII. ALERT_SUMMARY HANDLING
======================================================================

Handle telemetry type 7 immediately after validation.

ALERT workflow:

```text
Receive ALERT_SUMMARY
→ validate UID/node/zone/boot/sequence
→ deduplicate retries
→ update active alert candidate
→ raise node priority
→ evaluate network pressure and zone state
→ issue GRANT_V2 when policy permits
→ record command/ACK/grant timeline
```

Rules:

- Same alert sequence is idempotent.
- Alert retry does not create duplicate UI events.
- New boot ID starts a new dedupe domain.
- Alert is rate-limited in logs/WebSocket.
- CRITICAL alert may preempt Medium/Background future grants.
- Alert alone does not prove a real fire or crowd count.
- Show reported alert reason bits and Pi interpretation separately.

If the controller cannot grant immediately:

- keep the alert pending;
- show the reason in UI;
- schedule zone discovery if useful;
- do not mark the node safe;
- do not generate an unbounded retry loop.

======================================================================
XVIII. DISCOVERY SCHEDULER
======================================================================

Implement per-zone discovery epochs matching firmware:

```text
epoch
target zone
slot_count
slot_duration_ms
guard_ms
flags
```

Rules:

- Round-robin zones.
- Prioritize zones with stale/unknown nodes or spreading alerts.
- Do not open overlapping windows unless the firmware contract explicitly
  supports it.
- Window duration must account for all slots and guards.
- Known nodes receive unicast control where practical.
- Discovery commands use ACK/retry/idempotence rules.
- Record responses and missed epochs.
- Do not claim discovery is collision-free.
- Do not use `node_id * 2 ms`.

During high network pressure:

- preserve urgent alert discovery;
- defer routine background discovery;
- never consume reserved control/ALERT headroom.

======================================================================
XIX. CONTROL DISPATCHER AND ACK TRACKER
======================================================================

Mirror the exact 34-byte Control V1 header and optional HMAC-16 contract from
firmware:

```text
magic
version
command_type
flags
header_len
payload_len
target_kind
target_id
target_zone
controller_boot_id
sequence
lease_ms
issued_at_ms
crc32
optional HMAC-16
```

Support all implemented commands:

```text
SET_MODE
SET_STATE
SET_SCENARIO
SET_RATE
SET_PROFILE_PARAMS
START
PAUSE
RESET
GRANT
DISCOVERY_WINDOW
SET_FAULTS
PING
GRANT_V2
```

Requirements:

- Generate one random controller boot ID per service start.
- Use monotonically increasing command sequence numbers within that boot ID.
- Retry the exact same frame with the same sequence.
- Never create a new sequence for a retry.
- Track pending ACKs by controller boot ID + sequence + target UID.
- Validate ACK status and command correlation.
- Retry with configurable timeout, count, and backoff.
- Never send blind triple broadcasts 2 ms apart.
- Use per-node unicast after registry resolution.
- Zone/all-lab operations fan out through a bounded scheduler, not an immediate
  burst.
- Keep command concurrency bounded.
- Record command creation/send/retry/ACK/failure times.

Dangerous commands:

```text
RESET
emergency latch clear
all-node PAUSE/RESET
fault injection
unsigned control enable
```

must require:

- authenticated admin role;
- explicit UI confirmation;
- target summary;
- audit-log reason;
- backend validation.

Do not allow lease expiry or Pi disconnect to clear emergency latch.

======================================================================
XX. AUTOMATIC, MANUAL, AND HYBRID ORCHESTRATION
======================================================================

System operating modes:

```text
OBSERVE_ONLY
AUTOMATIC
MANUAL
HYBRID
```

`OBSERVE_ONLY`:

- Receive/analyze/display.
- Send no control except optional operator PING.
- Safe default on first run.

`AUTOMATIC`:

- Context state machine controls rate/grant/discovery.
- Dangerous reset/latch-clear remains manual.

`MANUAL`:

- Operator controls node/zone commands.
- Automatic engine observes but does not overwrite manual actions until the
  override expires or is cleared.

`HYBRID`:

- Automatic safety/grant management remains active.
- Operator can pin priorities, scenarios, and bounded rates.

Every manual override must have:

- creator;
- reason;
- creation time;
- optional expiry;
- affected targets;
- clear/revoke action.

======================================================================
XXI. SCENARIO ORCHESTRATOR
======================================================================

Support hardware-simulator profiles:

```text
QUIET_BASELINE
LOCAL_WATCH
EMERGENCY_HOTSPOT
ZONE_SPREAD
STATIC_OBSTRUCTION
BASELINE_DRIFT
NOISY_SENSOR
RECOVERY_RAMP
MANUAL
```

Provide:

- per-node scenario control;
- per-zone scenario control;
- bounded fan-out;
- start/pause/reset;
- seed and optional duration;
- rate and profile parameters;
- fault-injection configuration;
- repeatable presets;
- timeline runner;
- stop/cancel;
- run status and progress;
- event markers.

Predefined experiment templates:

1. Quiet baseline.
2. One local WATCH node.
3. One emergency hotspot.
4. Multiple hotspots.
5. Hazard spreading across a zone.
6. Static obstruction.
7. Baseline drift.
8. Noisy sensor.
9. Packet loss/jitter.
10. ACK duplicate/retry.
11. Pi receiver restart.
12. AP outage/reconnect.
13. Recovery.

Do not automatically describe synthetic profiles as actual physical events.
Use “simulated candidate” wording in the UI.

======================================================================
XXII. PERSISTENCE AND RETENTION
======================================================================

Use SQLite in WAL mode unless the repository already uses a suitable embedded
database.

Persist:

- node identity metadata;
- configuration and Web users;
- scenario definitions/runs;
- commands, retries, ACKs, and grants;
- state transitions;
- alerts and errors;
- experiment summaries;
- aggregated time-series data;
- audit events.

Do not synchronously persist every raw FEATURE packet in the receive callback.

Use:

- in-memory bounded per-node rings for recent high-rate charts;
- periodic/batched aggregate writes;
- configurable retention;
- optional explicit raw-capture mode for short experiments;
- CSV/JSON export.

Suggested default retention:

```text
High-resolution in-memory: 5–15 minutes per node
1-second aggregates:       configurable days
Events/commands:           configurable weeks
Raw packet storage:        off by default
```

Implement:

- database migrations;
- safe startup/recovery;
- bounded transaction batches;
- disk-space monitoring;
- retention cleanup task;
- export without blocking ingestion.

Never store:

- plaintext admin password;
- plaintext HMAC key;
- Wi-Fi password in database exports/logs;
- raw secret environment values.

======================================================================
XXIII. REST API
======================================================================

Implement versioned endpoints, equivalent to:

```text
GET  /api/v1/health
GET  /api/v1/system
GET  /api/v1/network
GET  /api/v1/nodes
GET  /api/v1/nodes/{uid}
GET  /api/v1/nodes/{uid}/series
GET  /api/v1/nodes/{uid}/events
GET  /api/v1/zones
GET  /api/v1/zones/{zone_id}
GET  /api/v1/events
GET  /api/v1/scenarios
GET  /api/v1/experiments

POST /api/v1/control/node/{uid}
POST /api/v1/control/zone/{zone_id}
POST /api/v1/control/grant
POST /api/v1/control/discovery
POST /api/v1/scenarios/run
POST /api/v1/scenarios/{run_id}/stop
POST /api/v1/experiments/start
POST /api/v1/experiments/{id}/stop
POST /api/v1/exports
```

Requirements:

- Typed request/response schemas.
- Strict bounds for every rate, duration, byte budget, node, zone, and fault
  value.
- Pagination for events/history.
- UTC timestamps in API.
- Clear distinction between reported and inferred state.
- Clear command acceptance versus ACK completion.
- Idempotency key for dangerous Web/API actions where practical.
- Consistent error bodies.
- OpenAPI documentation in development/lab mode.
- Read-only endpoints available to viewer role.
- Mutating endpoints require operator/admin role.

The API must never accept a raw target IP from a browser as command authority.
Resolve targets through the validated node registry.

======================================================================
XXIV. WEBSOCKET LIVE API
======================================================================

Provide:

```text
/ws/live
```

or an equivalent authenticated WebSocket.

Send bounded snapshots/deltas at a configurable 2–5 Hz:

- system state;
- Pi health;
- network metrics;
- node table changes;
- latest feature values;
- state transitions;
- active alerts;
- command/ACK/grant events;
- scenario progress.

Do not emit one WebSocket message for every FEATURE packet.

Implement:

- per-client bounded output queue;
- slow-client disconnect/drop policy;
- reconnect/resubscribe;
- heartbeat;
- optional subscriptions by node/zone/page;
- no secret fields.

One slow browser must never affect UDP ingestion.

======================================================================
XXV. LOCAL WEB DASHBOARD
======================================================================

Build a complete usable dashboard, not placeholder cards.

Default visible language: Vietnamese. Technical protocol identifiers may remain
English. Keep strings centralized so English localization can be added later.

No runtime CDN dependency. Bundle all JavaScript/CSS/chart assets locally.

Required screens:

### 1. Tổng quan hệ thống

- Global inferred state.
- Operating mode: Observe/Automatic/Manual/Hybrid.
- Active WATCH/EMERGENCY alerts.
- Online/stale/offline node counts.
- FEATURE PPS and bytes/s.
- Network-pressure level.
- Pi CPU, RAM, temperature, disk, uptime, event-loop lag.
- Active grants and pending ACKs.
- Recent state-transition timeline.

### 2. Danh sách node

Columns:

- UID/MAC;
- node ID;
- zone;
- source IP;
- ESP32 type;
- firmware version;
- V1/V2 and encoding;
- reported state/profile;
- Pi-inferred state;
- link state;
- desired/generated/sendto/received rate;
- latest packet size;
- RSSI;
- feature age/gap status;
- current grant;
- active alert;
- last seen.

Support filtering, sorting, search, zone grouping, stale highlighting, and
duplicate-ID warnings.

### 3. Chi tiết node

Real-time charts:

- delta/std/SAD;
- received rate;
- packet gap/jitter;
- packet size/body size;
- sequence gaps/duplicates/reorders;
- RSSI;
- heap;
- queue/stale/deadline counters;
- send duration and queue age reported by node.

Show:

- reported versus inferred state;
- current scenario;
- grant packet/byte/time usage;
- command/ACK history;
- alerts;
- boot/reconnect history;
- manual controls.

### 4. Khu vực/zone

- Zone cards/map-like layout.
- Normal/Watch/Emergency/Unknown/Stale counts.
- Critical exit/corridor marker.
- Aggregate rate/bytes.
- Active discovery window.
- Zone alerts and priority.
- Zone-level scenario/control panel.

Do not require a physical floor-plan image. Allow a simple configurable zone
layout first.

### 5. Mạng và hiệu năng

- PPS and bytes/s over time.
- Packet size distribution.
- Packet-gap p50/p95/p99.
- Stale/drop/CRC/parser errors.
- ACK latency and timeout count.
- Receive queue/high-water.
- Active grants and allocated budgets.
- Estimated traffic shares.
- Network-pressure reason list.

### 6. Điều khiển

- Select target node/zone.
- SET_MODE.
- SET_STATE.
- SET_SCENARIO.
- SET_RATE.
- START/PAUSE.
- GRANT_V2 editor.
- Discovery-window editor.
- Fault-injection editor.
- PING.
- RESET with strong confirmation.

Display command lifecycle:

```text
created → sent → retried → ACKed/rejected/timed out
```

### 7. Kịch bản thử nghiệm

- Scenario presets.
- Node/zone assignment.
- Seed/duration.
- Start/pause/stop.
- Timeline.
- Expected state changes.
- Live metrics.
- Result summary.
- CSV/JSON export.

### 8. Sự kiện và nhật ký

- Filter by severity, node, zone, event type, and time.
- State changes.
- Alerts.
- Commands/ACKs.
- Grant changes.
- Reconnect/reboot.
- Parser/security errors.
- Operator audit events.

### 9. Cài đặt

- Read-only display of network ports and bind addresses.
- Orchestration thresholds/hold times.
- Retention.
- UI update rate.
- Control-security status.
- User/role management.
- Never display full secrets.

UI requirements:

- Responsive on desktop/tablet.
- Accessible labels and keyboard controls.
- Do not communicate state by color alone.
- Confirm dangerous actions.
- Prominent “LAB UNSIGNED CONTROL” warning when enabled.
- Prominent “SIMULATED DATA” badge.
- Prominent stale/unknown warning.
- No fake metrics or decorative random numbers.

======================================================================
XXVI. WEB SECURITY AND CONTROL AUTHORIZATION
======================================================================

Even on a local network, control actions affect an emergency-simulation
system.

Implement:

- authenticated sessions;
- salted password hashes using an established library;
- first-run admin creation through CLI/setup, not a hard-coded password;
- roles:

```text
viewer
operator
admin
```

- secure, HttpOnly, SameSite cookies;
- CSRF protection or a documented safe same-origin token mechanism for state
  changes;
- login rate limiting;
- session expiry;
- audit logging;
- backend authorization on every mutating route;
- input validation;
- no secret leakage in logs/API/WebSocket.

Permissions:

| Action | Viewer | Operator | Admin |
| --- | --- | --- | --- |
| View dashboard | yes | yes | yes |
| Run safe scenarios | no | yes | yes |
| Set bounded rate/grant | no | yes | yes |
| Fault injection | no | optional | yes |
| RESET/all-node action | no | no | yes |
| Manage users/security | no | no | yes |

Control HMAC:

- Load from a protected environment file or external provisioning path.
- Never embed the production key in source or browser code.
- Never return the key through API.
- Warn when unsigned lab control is active.
- Refuse unsigned control in deployment profile.

======================================================================
XXVII. CONFIGURATION
======================================================================

Provide one validated configuration model and an example file.

Groups:

```text
network
web
security
protocol
ingest
analysis_adapter
orchestration
grants
discovery
metrics
storage
retention
logging
lab
```

Important defaults:

```text
Pi IP:                 10.42.0.1
Feature UDP:           8888
Control UDP:           8889
Telemetry UDP:         8890
Web TCP:               8000
Initial mode:          OBSERVE_ONLY
FEATURE body:          150..200 bytes
FEATURE V2 total:      182..232 bytes
WebSocket rate:        2..5 Hz configurable
Raw packet retention:  off
Unsigned control:      off in deployment
```

Environment variables override secrets and machine-specific paths.

Fail startup with a clear error for:

- conflicting ports;
- invalid bind address;
- unreadable database path;
- missing required deployment HMAC;
- invalid rate/byte/retention bounds;
- incompatible protocol configuration.

Do not fail startup merely because no ESP node is online.

======================================================================
XXVIII. PI HEALTH AND OBSERVABILITY
======================================================================

Collect without blocking ingestion:

- CPU percent/load;
- RAM/swap;
- process RSS;
- temperature;
- disk usage/free space;
- network interface counters;
- process uptime;
- event-loop lag;
- UDP datagrams received;
- ingress queue depth/high-water/drops;
- parser/CRC/HMAC errors;
- analysis errors;
- database queue/latency/errors;
- WebSocket clients/drops;
- command/ACK metrics.

Use structured, rate-limited logs.

No `except Exception: pass`.

Provide:

- console/journald logs;
- rotating file logs only if configured;
- `/api/v1/health`;
- clear readiness and liveness status;
- startup summary without secrets.

Health status must distinguish:

```text
service healthy
no nodes online
network degraded
storage degraded
control security misconfigured
```

======================================================================
XXIX. DEPLOYMENT ON RASPBERRY PI 5
======================================================================

Target Raspberry Pi OS 64-bit.

Provide:

- supported Python version;
- virtual-environment installation;
- pinned dependencies;
- database initialization/migration;
- admin creation command;
- development run command;
- production systemd unit;
- service user and writable directories;
- environment/config file paths;
- firewall guidance;
- hotspot/network verification;
- backup/restore guidance;
- upgrade steps.

Systemd requirements:

- non-root user;
- restart on unexpected failure with bounded delay;
- environment file outside repository;
- working directory and venv executable explicit;
- clean SIGTERM shutdown;
- reasonable file/process limits;
- journald integration;
- no secret values in unit file.

The install script must:

- be idempotent where practical;
- avoid destructive network changes;
- not overwrite an existing config without confirmation;
- never generate or print a production HMAC key unless explicitly requested;
- explain commands requiring `sudo`.

======================================================================
XXX. TEST STRATEGY
======================================================================

### Protocol unit tests

- FEATURE V1 exact 17-byte golden vector.
- FEATURE V2 body 150/175/200 and total 182/207/232.
- FEATURE V2 malformed length/header/version/magic.
- CRC corruption.
- unknown encoding.
- telemetry type 1..7 golden vectors from firmware.
- Control V1 CRC/HMAC.
- GRANT_V2 exact 20-byte payload.
- command/ACK correlation.
- uint32 timestamp wrap.

### Registry tests

- HELLO creates node.
- HEALTH updates node.
- duplicate node ID across UIDs.
- IP change/reconnect.
- boot ID change.
- stale/offline timers.
- unsupported firmware/encoding.

### Analysis tests

- V1 and supported V2 normalize to equivalent existing analysis inputs.
- Existing congestion calculation remains unchanged.
- NaN/Inf rejected.
- reported and inferred state stay separate.
- no silent exceptions.

### Orchestration tests

- NORMAL → WATCH → EMERGENCY → RECOVERY → NORMAL.
- hysteresis and hold times.
- stale node never becomes NORMAL automatically.
- single noisy sample does not cause global emergency.
- alert raises priority.
- Critical/High/Medium/Background allocation.
- packet/byte/rate/duration grant bounds.
- network-pressure escalation/de-escalation.
- discovery zone fairness.
- manual override and expiry.
- emergency latch clear authorization.

### Control tests

- same sequence retry.
- duplicate ACK handling.
- rejected command status.
- timeout/backoff.
- bounded command fan-out.
- Pi restart/new controller boot ID.
- HMAC required in deployment.

### API/security tests

- auth/session/roles.
- CSRF/state-change protection.
- strict request bounds.
- viewer cannot mutate.
- operator cannot RESET all nodes.
- admin confirmation path.
- no secret fields in API/WebSocket.

### Integration tests

Create host-side UDP fixtures that emulate the exact current firmware wire
contract. This is for Pi software load testing only and must not be described
as RF/collision testing.

Test:

- node boot → HELLO → HEALTH → FEATURE;
- V1 and V2 nodes together;
- ALERT → GRANT_V2 → FEATURE;
- ACK duplicate/retry;
- discovery response;
- node reboot;
- Pi receiver restart;
- malformed flood;
- slow WebSocket client;
- database temporarily unavailable;
- export during ingestion.

### Load tests

On Pi 5 or equivalent Linux host, target at least:

```text
1000 FEATURE packets/s
approximately 300 KB/s application/network test load
multiple telemetry/control events
```

for a sustained test with:

- bounded queues;
- no unbounded memory growth;
- no event-loop starvation;
- measured drops;
- responsive dashboard;
- batched persistence.

This is a software-ingest target, not proof of Wi-Fi RF capacity.

### Hardware end-to-end tests

With ESP32 Classic and ESP32-S3:

1. Boot and register.
2. Confirm FEATURE V2 182..232 bytes.
3. NORMAL 1 Hz.
4. WATCH 5 Hz.
5. EMERGENCY 10 Hz with GRANT_V2.
6. ALERT from a locked node.
7. Multiple hotspot priorities.
8. Discovery by zone.
9. ACK retry.
10. Fault loss/jitter/duplicate/reorder.
11. Pi service restart.
12. AP outage/reconnect.
13. RECOVERY.
14. One-hour minimum soak.

Use Wireshark/tcpdump to compare:

```text
node generated
node sendto_ok
Pi received
Pi parsed
Pi processed
```

Never report `sendto_ok` as delivery.

======================================================================
XXXI. ACCEPTANCE CRITERIA
======================================================================

The task is complete only when:

- Pi service starts cleanly on Raspberry Pi OS 64-bit or the exact environment
  blocker is documented.
- UDP 8888 parses V1 and V2 safely.
- UDP 8890 parses every current firmware telemetry type.
- Node registry uses full UID and detects identity conflicts.
- Existing feature analysis behavior is preserved and tested.
- No broad silent exception remains.
- Ingress, analysis, storage, and Web queues are bounded.
- FEATURE receive path does not block on database or UI.
- Pi context states are separate from ESP-reported states.
- Network pressure uses bytes, gaps, drops, and health—not PPS alone.
- GRANT_V2 enforces packet, byte, rate, and duration budgets.
- ALERT_SUMMARY affects priority without creating duplicate events.
- Control retries reuse the same sequence.
- HMAC/deployment security is supported without embedding keys.
- Web dashboard contains all required functional screens.
- Web controls execute real command workflows and show ACK outcomes.
- Authentication and role authorization protect mutations.
- SQLite retention/export does not block ingestion.
- Pi health and network metrics are visible.
- Unit and integration tests pass.
- Both software load tests and hardware test limitations are reported honestly.
- Documentation covers installation, operation, troubleshooting, and recovery.

Do not call the system “real-time guaranteed,” “collision-free,” “immortal,” or
“infinitely scalable.” Report measured latency, loss, and capacity instead.

======================================================================
XXXII. DOCUMENTATION AND FINAL HANDOFF
======================================================================

Create/update:

```text
README.md
pi_controller/README.md
simulator/esp32_feature_node/README.md if contract corrections are required
HUONG_DAN_VAN_HANH_DAY_DU.md
protocol contract documentation
Pi installation and operation guide
Web dashboard user guide
test report
```

Documentation must include:

- architecture and data flow;
- process/task/queue ownership;
- ports and firewall;
- V1/V2/telemetry/control wire contracts;
- node registry identity rules;
- context state machines;
- network-pressure logic;
- priority/grant/discovery policy;
- Web pages and permissions;
- configuration;
- install/systemd commands;
- admin creation;
- hardware setup;
- scenario walkthroughs;
- Wireshark filters;
- troubleshooting;
- backup/export/retention;
- known limitations.

Final response must report:

1. Audit findings.
2. Files created/modified.
3. Architecture.
4. Protocol compatibility decisions.
5. Existing analysis behavior preserved.
6. Orchestration rules implemented.
7. API/Web dashboard functionality.
8. Security design.
9. Build/test commands and results.
10. Pi/hardware tests not run.
11. Remaining risks and next actions.

Do not hide failing or unexecuted tests. Do not claim that synthetic feature
data proves real crowd-detection accuracy.

## END PROMPT
