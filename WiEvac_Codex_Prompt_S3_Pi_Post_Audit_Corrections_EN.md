# CODEX IMPLEMENTATION PROMPT — WIEVAC S3/PI POST-AUDIT CORRECTIONS

Place this file at the root of the existing WiEvac repository and run Codex
from that repository root.

This prompt is a corrective implementation task for the current:

```text
ESP32-S3 synthetic FEATURE simulator
↔ Raspberry Pi 5 controller/orchestrator
↔ local Web dashboard
```

It does not authorize real CSI capture, real DSP work, or changes under
`main/`.

---

## BEGIN PROMPT

Audit and correct the current WiEvac ESP32-S3 synthetic simulator and Raspberry
Pi 5 implementation.

The current implementation is close, but its post-task documentation revealed
protocol ambiguity and several orchestration risks. Implement the corrections
below in source and tests. Do not merely rewrite documentation to hide the
issues.

======================================================================
I. AUTHORITATIVE SCOPE
======================================================================

Read in full:

```text
AGENTS.md
LogicProject.md
HUONG_DAN_VAN_HANH_HE_THONG.md
WiEvac_Codex_Prompt_S3_Pi_150_200B_End_to_End_Hardening_EN.md
simulator/esp32s3_feature_node/
pi_controller/
```

If the simulator has not yet been renamed, resolve the current path explicitly.

Before editing:

1. Run `git status --short`.
2. Run `git diff --stat` and inspect current uncommitted changes.
3. Preserve unrelated and pre-existing user work.
4. Inspect actual S3 encoders/decoders and Pi encoders/decoders.
5. Inspect every golden fixture and protocol test.
6. Inspect the scheduler/TX arbiter, scenario/grant logic, orchestrator,
   registry, experiments, metrics, API, and dashboard.
7. Report a concise implementation plan, then continue automatically.

Strict boundary:

```text
Do not edit main/
Do not build main/
Do not flash main/
Do not implement CSI capture
Do not implement promiscuous CSI acquisition
Do not implement I/Q, Median, EMA, Welford, SAD, or physical crowd DSP
```

Before the final response, run:

```text
git diff -- main/
```

It must show no changes introduced by this task. Preserve any unrelated
pre-existing user changes if they already exist there.

The active simulated data contract remains:

```text
Synthetic original body: 150..200 bytes
FEATURE V2 header:         32 bytes
FEATURE V2 UDP payload:   182..232 bytes
Feature uplink:           UDP 8888
Control downlink:         UDP 8889
Telemetry uplink:         UDP 8890
Web:                      TCP 8000
```

ESP32 Classic remains unsupported.

======================================================================
II. RESTORE THE FEATURE V2 HEADER CONTRACT
======================================================================

The canonical FEATURE V2 header field at offset 14 is:

```text
offset 14
size   2
field  sample_count
type   uint16 little-endian
```

Do not call or use this field `schema_revision` while keeping FEATURE version
2.

Canonical FEATURE V2 header:

| Offset | Size | Field |
| ---: | ---: | --- |
| 0 | 4 | magic `WFV2` |
| 4 | 1 | version = 2 |
| 5 | 1 | message_type = FEATURE_DATA |
| 6 | 1 | flags |
| 7 | 1 | header_len = 32 |
| 8 | 2 | total_len |
| 10 | 1 | logical_node_id |
| 11 | 1 | encoding |
| 12 | 2 | zone_id |
| 14 | 2 | sample_count |
| 16 | 4 | sequence |
| 20 | 4 | timestamp_ms |
| 24 | 4 | boot_id |
| 28 | 4 | crc32 |
| 32 | 150..200 | synthetic original body |

For the current unbatched synthetic body:

```text
FEATURE header sample_count = 1
```

Do not confuse it with the number of `int16` synthetic values stored inside
the `SYN2` body. Rename that body field in code and documentation to an
unambiguous name such as:

```text
synthetic_value_count
```

The `SYN2` schema version remains inside the body. Do not duplicate it by
repurposing FEATURE header offset 14.

Required work:

- correct the S3 encoder;
- correct the Pi decoder;
- correct normalized internal models;
- correct API/Web field names;
- correct packet-inspection tools;
- correct golden fixtures;
- correct host verifier;
- correct Unity/Python tests;
- add a regression test proving offset 14 is `sample_count = 1`;
- reject invalid zero or unsupported batched values according to the current
  unbatched contract;
- do not silently create FEATURE V3.

If source already uses `sample_count` and only documentation is wrong, update
documentation and add the regression test without unnecessary wire changes.

======================================================================
III. PREVENT NORMAL/WATCH DATA SILENCE
======================================================================

The Pi must continue receiving fresh situational data before an emergency.
`PI_CONTROLLED` and `HYBRID` must not remain completely silent while waiting
for an alert-triggered grant.

Implement this explicit entitlement policy:

### WARMUP

```text
Grant-free base entitlement: up to 1 Hz
TTL: 1500 ms
```

### NORMAL

```text
Grant-free base entitlement: up to 1 Hz
TTL: 1500 ms
```

The Pi must always be able to receive baseline/liveness FEATURE data while the
node is online.

### WATCH

```text
Immediate transition evidence: 1 freshest WATCH FEATURE
Fallback/base entitlement without grant: up to 1 Hz
Granted sustained rate: up to 5 Hz
TTL: 350 ms
```

Send the immediate WATCH evidence once per WATCH epoch. Repeated transitions or
alert retries must not create an unlimited burst.

### EMERGENCY

```text
Bootstrap: maximum 2 freshest FEATURE packets
Bootstrap window: 300 ms
Bootstrap cap: 10 Hz
Fallback/base entitlement without a valid grant: up to 1 Hz
Granted sustained rate: up to 10 Hz
TTL: 180 ms
```

The fallback 1-Hz path ensures that losing a control packet or ACK does not
make an online emergency node completely invisible. It is not permission for
unlimited emergency traffic.

### RECOVERY

```text
Grant-free base entitlement: up to 2 Hz
TTL: 750 ms
```

Recovery traffic remains bounded and must not refill an emergency bootstrap
epoch.

### Mode semantics

- `AUTONOMOUS`: may use the state's configured local rate within hard caps.
- `PI_CONTROLLED`: base entitlements above remain active; rates above the base
  entitlement require valid Pi grants.
- `HYBRID`: local scenario detection remains active; base/bootstrap traffic is
  immediate; sustained WATCH/EMERGENCY acceleration requires valid grants.

Recommended simulator default:

```text
HYBRID
```

If changing an established default would break an intentional test profile,
make the deployed example default HYBRID and document any test-only override.

Grant expiry must reduce the node to its current state's fallback entitlement.
It must not clear the operational state and must not suppress every FEATURE.

Add counters for:

- base-entitlement sends;
- WATCH immediate evidence;
- EMERGENCY bootstrap sends;
- grant-authorized sends;
- fallback sends;
- suppression by rate/quota;
- stale/drop/missed deadline.

The dashboard must show these separately.

======================================================================
IV. MAKE TX ARBITRATION TRULY FEATURE-FIRST
======================================================================

Define planes:

```text
P0 = ACK, ERROR_STATUS, ALERT_SUMMARY
P1 = FEATURE, latest-wins and deadline-aware
P2 = HELLO, HEALTH, DISCOVERY_RESPONSE and other background telemetry
```

ALERT_SUMMARY must not be placed in P2.

Implement and document this bounded arbitration loop:

1. ingest/replace the latest FEATURE;
2. stale-drop expired FEATURE;
3. send a due/urgent FEATURE;
4. send at most `max_p0_burst` P0 items;
5. re-check FEATURE after every P0 item;
6. send a due FEATURE;
7. send P2 only outside `feature_deadline_guard_ms`;
8. yield at least one FreeRTOS tick.

Safe initial defaults:

```text
max_p0_burst = 1
feature_deadline_guard_ms = 10
```

Keep them configurable and document actual values.

Required tests:

- ACK flood cannot starve FEATURE;
- ERROR flood cannot starve FEATURE;
- ALERT is transmitted promptly;
- FEATURE flood cannot indefinitely starve ACK/ALERT;
- P2 is shed/coalesced first;
- FEATURE TTL still applies during P0 traffic;
- queue capacities remain bounded;
- no catch-up burst.

======================================================================
V. COMPLETE AND FREEZE THE WIRE CONTRACT
======================================================================

Do not invent prose from memory. Generate the protocol tables from actual
constants/struct offsets or verify them against code and golden tests.

Document and test:

### FEATURE V2

- exact magic value and transmitted bytes;
- version/type values;
- all header offsets and sizes;
- all flag bit meanings and reserved bits;
- encoding IDs 1 and 2;
- `sample_count`;
- CRC coverage and zeroed field;
- body-length rules;
- malformed/rejection behavior.

### SYN2 body

- exact 40-byte metadata header;
- exact magic bytes;
- schema version;
- flag bits;
- length fields;
- `synthetic_value_count`;
- seed/timestamp;
- delta/std/SAD;
- noise scale;
- sample format;
- odd-byte trailer;
- reserved validation;
- endian rules.

### Telemetry

Document the 16-byte common header and exact layouts/sizes for every supported
type:

```text
HELLO
ACK
HEALTH_COMPACT
HEALTH_EXTENDED
DISCOVERY_RESPONSE
ERROR_STATUS if implemented
ALERT_SUMMARY
```

For every payload include:

- offset;
- size;
- signedness/type;
- unit;
- enum/flag meaning;
- total datagram size;
- reserved validation.

Do not claim `ERROR_STATUS` is supported if no exact encoder/decoder exists.

### Control

Document the complete 34-byte header:

- offsets/sizes;
- target kinds;
- controller boot ID;
- command sequence;
- lease/issued-time semantics;
- CRC coverage;
- HMAC coverage and tag placement;
- replay behavior;
- ACK status codes.

Document exact payload layouts for command types 1–14, especially:

```text
13 GRANT_V2
14 SET_FEATURE_BODY
```

For `GRANT_V2.flags`, define the exact replace bit and require all reserved bits
to be zero.

For `SET_FEATURE_BODY`, document:

- exact payload length;
- policy enum;
- fixed body length field;
- variable/scenario-dependent behavior;
- reserved fields;
- validation and ACK errors.

Unknown/reserved values must be rejected consistently by S3 and Pi.

### CRC32

Document the exact CRC variant:

- polynomial;
- reflected/non-reflected;
- initial value;
- final XOR;
- byte range;
- which CRC bytes are zero during calculation.

Use one cross-language implementation contract.

======================================================================
VI. MAKE GOLDEN FIXTURES REPRODUCIBLE
======================================================================

A CRC value is not reproducible from body length alone.

For every 150-, 175-, and 200-byte golden fixture, record:

- header magic/version/type/flags;
- logical node ID;
- encoding;
- zone;
- `sample_count`;
- sequence;
- timestamp;
- boot ID;
- body policy;
- seed;
- profile;
- state;
- noise scale;
- expected body length;
- expected total length;
- expected CRC;
- expected complete bytes or a checked-in binary/hex fixture.

Provide:

- an S3/C fixture;
- a Python fixture;
- a host verifier;
- a corruption test for header, body, length, CRC, reserved bits, and
  `sample_count`;
- a command-14 fixture;
- a GRANT_V2 fixture;
- telemetry/control cross-language fixtures.

The same input must produce the same bytes on S3 and Python.

======================================================================
VII. MAKE SYNTHETIC BODY DATA INTERNALLY COHERENT
======================================================================

This remains synthetic simulation. Do not add real CSI or reuse the real DSP
pipeline.

The `int16[]` payload must not be unrelated pseudorandom filler while the three
summary floats describe a different signal.

Choose and implement one documented simulator-only coherence method:

### Preferred method

1. Generate deterministic profile-shaped synthetic `int16` values.
2. Compute the transmitted synthetic `delta_amp`, `std_dev`, and `sad_value`
   from those values using a small, explicitly simulator-only formula.
3. Preserve clear separation between quiet/watch/emergency/obstruction/drift/
   noisy/recovery profiles.
4. Keep output finite and bounded.
5. Keep deterministic seeded reproduction.

The simulator-only formula must not be described as the real CSI DSP.

If the existing scenario generator must remain the source of target
`delta/std/SAD`, generate sample values conditioned on those targets and add a
coherence test proving the samples reproduce the target summary within defined
tolerances.

Do not claim “every byte is analytically meaningful” unless the relationship is
implemented and tested.

Pi may continue using the summary fields through the existing analysis adapter.
The 150–200-byte synthetic body exists to simulate a realistic structured
source payload and network load, not physical CSI accuracy.

Required tests:

- deterministic reproduction;
- finite/bounded values;
- summary/sample coherence;
- profile separation;
- odd and even body lengths;
- trailer correctness;
- no uninitialized bytes;
- all body lengths 150–200 parse safely.

======================================================================
VIII. IMPROVE PRESSURE SIGNALS AND DEFINE DEFAULTS
======================================================================

Extend pressure inputs where the data already exists:

- FEATURE PPS and bytes/s;
- total PPS and bytes/s;
- exact body/packet-length distribution;
- Pi ingress queue depth and drops;
- parser/CRC rejects;
- S3 generated/enqueued/sent/error/stale/deadline counters;
- FEATURE sequence gap/duplicate/reorder rates;
- ACK RTT, retries, rejects, and timeouts;
- RSSI and reconnect rate;
- socket receive/send errors;
- event-loop lag;
- CPU and RSS memory;
- storage queue/drop;
- WebSocket queue/drop;
- active alerts, priorities, and grants.

Keep separate dimensions:

```text
Pi software pressure
network delivery quality
RF indicators/inference
storage/Web pressure
```

Do not claim application packet loss proves Wi-Fi collision.

Storage or Web overload should shed/coalesce storage/Web work before reducing
Critical FEATURE service.

Define all pressure thresholds in configuration, not scattered constants.

If current values are retained, document exact:

- window length;
- LOW/MODERATE/HIGH/CRITICAL entry thresholds;
- exit thresholds;
- entry dwell;
- exit dwell;
- hysteresis;
- queue percentages;
- byte/PPS thresholds;
- event-loop-lag threshold;
- sequence-gap threshold;
- ACK-timeout threshold;
- `critical_min_rate_x100`;
- Critical grant duration;
- fairness/aging policy.

Tests must prove:

- no state flapping near a threshold;
- Critical pressure never blocks all Critical nodes;
- lower priorities are reduced first;
- one Critical node cannot monopolize every future grant;
- stale/offline nodes stop receiving blind renewals;
- recovery from Critical is delayed by configured hysteresis;
- storage/Web overload does not block UDP ingress.

======================================================================
IX. MAKE EXPERIMENT CLEANUP TRANSACTIONAL ENOUGH FOR LAB USE
======================================================================

An experiment must not silently leave loss, rate, body policy, or scenario
settings active.

Before starting:

- capture the controller's last confirmed configuration for every selected UID;
- record command/ACK state;
- mark the run `PREPARING`;
- fail safely if required setup commands are rejected.

During execution:

- expose which commands were ACKed;
- stop on explicit operator cancel;
- keep duration and run count bounded.

In a `finally` cleanup path for success, failure, cancellation, or timeout:

1. send `SET_FAULTS` clear;
2. restore previous body policy;
3. restore previous rate;
4. restore previous scenario/state/mode where known and safe;
5. use bounded ACK/retry;
6. expire experiment-specific grants;
7. record every cleanup result.

If the protocol cannot query the complete current configuration:

- restore the last Pi-confirmed values;
- at minimum always attempt `fault clear`;
- mark unresolved nodes `CONFIG_DIRTY`;
- show a prominent Web warning;
- provide an explicit operator recovery action;
- do not report the run as cleanly completed.

Add run states:

```text
PREPARING
RUNNING
CANCELLING
CLEANING_UP
COMPLETED
COMPLETED_DIRTY
FAILED
```

Add tests for:

- successful restore;
- cancel restore;
- setup command reject;
- cleanup ACK loss;
- node reboot during run;
- Pi restart recovery;
- `loss_percent=100`;
- one dirty node in a multi-node run.

======================================================================
X. DEFINE LATENCY METRICS CORRECTLY
======================================================================

ESP monotonic time and Pi monotonic time are different clocks.

Never calculate:

```text
Pi monotonic now - ESP monotonic timestamp
```

as one-way latency without an offset/synchronization model.

Expose separately:

- Pi UDP ingress → parse latency;
- Pi ingress → registry/analysis latency;
- Pi ingress → Web publish latency;
- control send → ACK RTT;
- FEATURE inter-arrival interval and jitter;
- S3 scheduling lateness/deadline misses from telemetry;
- optional estimated node-to-Pi age only if a documented clock-offset
  estimator exists.

Label units and definitions in API and dashboard tooltips. Rename any invalid
existing `latency` field instead of preserving a misleading metric.

Test monotonic wrap/reboot and make sure wall-clock changes do not corrupt
duration metrics.

======================================================================
XI. DEFINE AND EXPOSE ACTIVE DEFAULTS
======================================================================

Create one documented configuration/defaults table generated from or verified
against actual source.

Include:

- deployed S3 control mode;
- Pi operating mode;
- WARMUP/NORMAL/WATCH/EMERGENCY/RECOVERY desired rates;
- base/fallback rates;
- TTLs;
- WATCH evidence quota;
- EMERGENCY bootstrap quota/window;
- grant duration/max packets/max bytes/rate;
- ACK timeout/retry;
- compact/extended HEALTH cadence;
- HELLO cadence/reconnect behavior;
- stale/offline thresholds;
- orphan capacity/TTL;
- pending-command retention;
- alert retry/timeout;
- all queue capacities;
- P0 burst and FEATURE deadline guard;
- pressure thresholds/dwell/hysteresis;
- Critical minimum rate;
- control concurrency;
- SQLite retention/batch/queue;
- Web snapshot rate and client queue;
- discovery slots/duration/guard;
- experiment duration/run limits.

Make the dashboard show:

- current Pi mode;
- current node mode;
- whether base, fallback, bootstrap, or grant currently authorizes FEATURE;
- unsafe CRC-only/HMAC-disabled status;
- current effective rate and limiting reason.

The operating guide must state explicitly which Pi mode is required for:

- observe-only capture;
- automatic alert/grant test;
- manual commands;
- hybrid experiments.

======================================================================
XII. PROTECT LOCAL SECRETS
======================================================================

Ensure local secret-bearing files are excluded from git:

```text
sdkconfig.s3.local
wievac.local.yaml
*.env
```

Do not ignore canonical safe examples such as:

```text
sdkconfig.defaults
wievac.example.yaml
.env.example
```

Add safe placeholder examples without real credentials.

Tests or checks must ensure:

- no Wi-Fi password committed;
- no HMAC key committed;
- no session secret committed;
- logs/status do not print secrets;
- Web does not return keys.

Describe compile-time/menuconfig HMAC as lab security unless encrypted NVS,
Secure Boot, Flash Encryption, and key rotation are actually implemented.

Do not claim production-grade key protection without those controls.

======================================================================
XIII. TEST AND VERIFICATION REQUIREMENTS
======================================================================

### S3 simulator

- target is only `esp32s3`;
- FEATURE header offset 14 regression;
- SYN2 lengths 150/175/200/variable;
- complete lengths 182/207/232/variable;
- reproducible golden bytes;
- sample/summary coherence;
- CRC/reserved/malformed rejection;
- base entitlement in NORMAL;
- WATCH immediate evidence and fallback;
- EMERGENCY bootstrap/fallback/grant;
- RECOVERY rate;
- grant expiry reduction to fallback;
- arbitration starvation tests;
- command 13 and 14;
- telemetry/control exact fixtures;
- experiment cleanup commands;
- no Classic target.

### Pi

- FEATURE/telemetry/control codecs;
- `sample_count` interpretation;
- unknown encoding/reserved values;
- identity/orphan/duplicate logical node;
- pressure signals/hysteresis/fairness;
- Critical minimum grant;
- command/ACK binding and cleanup;
- experiment lifecycle/restore/dirty state;
- latency definitions;
- retention;
- API/RBAC/CSRF/WebSocket;
- dashboard data fields.

### End-to-end host

1. HELLO → base NORMAL FEATURE at 1 Hz without grant.
2. WATCH immediate evidence → grant → up to 5 Hz.
3. WATCH grant loss → fallback 1 Hz, not silence.
4. EMERGENCY two-packet bootstrap → ALERT → GRANT_V2 → up to 10 Hz.
5. EMERGENCY grant/ACK loss → fallback 1 Hz, not silence.
6. Grant expiry → fallback rate.
7. Critical pressure → Critical minimum grants and lower-priority shedding.
8. ACK/ERROR flood → no FEATURE starvation.
9. Variable body sizes → exact byte accounting.
10. Experiment success/cancel/failure → cleanup.
11. Unknown node discovery.
12. Duplicate logical IDs.
13. Slow Web/storage.
14. Pi/node reboot.

### Build and hardware honesty

Run all locally available tests and builds. A successful S3 test-app build is
not an executed on-target Unity result.

Do not claim:

- S3 hardware tests ran if no board was flashed;
- RF behavior was measured without packet capture/hardware;
- multi-node capacity was proven by a software generator;
- synthetic samples prove crowd-recognition accuracy.

======================================================================
XIV. MANDATORY DOCUMENTATION UPDATE
======================================================================

Before declaring completion, update both:

```text
HUONG_DAN_VAN_HANH_HE_THONG.md
LogicProject.md
```

This remains mandatory for this and every subsequent implementation prompt.

### `LogicProject.md`

It must reflect actual final source and include:

- exact FEATURE/SYN2/telemetry/control wire tables;
- offset 14 `sample_count`;
- command 13 and 14 payloads;
- CRC/HMAC definitions;
- entitlement/grant/bootstrap state logic;
- TX arbitration;
- exact pressure signals/defaults;
- experiment lifecycle/cleanup;
- latency definitions;
- active configuration defaults;
- tests actually present;
- remaining limitations.

### `HUONG_DAN_VAN_HANH_HE_THONG.md`

It must include:

- exact modes required for each test;
- proof that NORMAL/WATCH do not become silent;
- packet-size/Wireshark verification;
- golden fixture reproduction;
- experiment cleanup/dirty recovery;
- secret-file handling;
- build/flash/monitor;
- Pi service/dashboard;
- hardware tests still required.

At the end of both files include:

```text
Last verified date
Verified git commit hash, or "uncommitted working tree"
Exact commands run
Passed/failed/skipped/not-run results
ESP-IDF version
Python version/dependency environment
Hardware tests not run
Known limitations
```

Do not preserve the old `21 passed` count if new tests change the count. Report
the actual final output.

======================================================================
XV. ACCEPTANCE CRITERIA
======================================================================

Do not declare completion until:

- `main/` has no changes introduced by this task;
- ESP32 Classic remains removed;
- synthetic body remains 150–200 bytes;
- total FEATURE V2 remains 182–232 bytes;
- FEATURE V2 offset 14 is `sample_count`;
- SYN2 body has its own unambiguous value count and schema version;
- NORMAL remains visible at 1 Hz without grant;
- WATCH and EMERGENCY never become completely silent solely because a grant or
  ACK was lost;
- WATCH/EMERGENCY acceleration remains grant-controlled;
- ALERT belongs to P0;
- bounded P0 cannot starve FEATURE;
- wire contracts are fully documented and cross-language tested;
- golden fixtures contain complete reproducible inputs;
- synthetic samples and summary values are coherent;
- pressure includes delivery/control/system signals and documented defaults;
- Critical pressure preserves minimum Critical service;
- experiments always attempt cleanup and expose dirty state;
- latency fields are mathematically valid;
- active defaults are visible and documented;
- secret-bearing local configs are ignored;
- all available builds/tests pass or exact blockers are reported;
- both required Markdown files are updated.

======================================================================
XVI. FINAL REPORT
======================================================================

Report:

1. Audit findings.
2. Files modified.
3. FEATURE offset-14 decision and compatibility.
4. Base/fallback/bootstrap/grant policy.
5. TX arbitration changes.
6. Final wire contracts.
7. Golden fixture inputs/results.
8. Synthetic sample coherence method.
9. Pressure/default changes.
10. Experiment cleanup behavior.
11. Latency definitions.
12. Secret protection.
13. Exact test/build commands and results.
14. Hardware tests not run.
15. Remaining limitations.
16. Confirmation that `LogicProject.md` was updated.
17. Confirmation that `HUONG_DAN_VAN_HANH_HE_THONG.md` was updated.

Do not stop after planning or documentation-only edits. Implement, test, and
document the actual corrections.

## END PROMPT
