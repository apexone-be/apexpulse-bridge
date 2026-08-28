# APEXpulse Bridge history architecture

**Status: accepted subsystem architecture; not implemented.**

This document defines the durable architecture for local history collection on
APEXpulse Bridge. It separates requirements from provisional encoding choices.
The transparent Modbus TCP proxy remains the production baseline and must keep
working when history is absent, disabled, starved, corrupt, full, or otherwise
unavailable.

The companion
[provisioning and discovery architecture](bridge-provisioning-and-discovery.md)
defines profile installation, battery identity, DHCP rediscovery, and the
APEXpulse application changes required to manage them. The system-wide context
is recorded in [architecture.md](architecture.md).

## Product invariants

- One physical Bridge serves exactly one physical upstream device/system; the
  current product supports one battery.
- The Bridge remains a transparent Modbus TCP proxy on TCP port 502.
- A factory-fresh Bridge has no battery collection profile and keeps its
  collector disabled.
- Proxy and mDNS operation do not require provisioning or history.
- APEXpulse supplies the model-specific collection profile after identifying
  the battery.
- The firmware has no compiled-in fallback Venus E or other battery profile.
- An installed profile and collector enablement are separate persistent states.
- Profiles are constrained declarative data, never executable code.
- Local proxying and history work indefinitely without Internet or cloud.
- Foreground Modbus traffic has strict foreground admission priority over history completeness.
- No uncertain transaction is automatically replayed.
- History is associated with stable physical upstream continuity (a battery in
  the current product), not an IP address, firmware version, app version, or
  compatible profile revision.
- Every persisted history value must be unambiguously interpretable without access to the currently installed profile.

## Factory and runtime states

The valid collector states are:

| Active profile | Collector enabled | Behavior |
|---|---:|---|
| None | No | Factory/fresh state. Proxy and mDNS operate; no history is collected. |
| Valid | No | Profile is retained and inspectable; no collection runs. |
| Valid | Yes | Collection may run after the battery-binding policy is satisfied. |
| None | Yes | Invalid state; activation must be rejected or normalized to disabled. |

Failure to load, validate, or execute history state must not prevent proxy
startup. Collector disablement must not close the upstream connection or affect
downstream clients.

## Separation of concerns

The subsystem has six independent layers:

1. **Semantic history schema** — stable namespaced meanings and raw encodings.
2. **Device-specific collection profile/adapter** — transport/protocol binding,
   identity recipe, compatibility, collection plan, field mapping, cadence, and
   deadband metadata. The initial adapter supports Modbus TCP/FC03 blocks.
3. **Observation pipeline** — validates and normalizes foreground and background
   results into one transport-independent semantic observation stream.
4. **Freshness scheduler** — decides which profile-defined collection units or
   freshness groups are still due.
5. **Battery transaction arbitration** — owns the persistent upstream session,
   priorities, reconnects, timeouts, and no-replay behavior.
6. **History store** — change filtering output, coverage, time anchors, epochs,
   integrity, retention, and queries.

Modbus addresses belong to collection profiles, not to the semantic history
schema. Flash record encoding belongs to the history store, not to profiles.
Profile version and storage-format version are independent.

### Extensibility boundary

The current implementation target remains concrete:

```text
Modbus TCP -> Marstek Venus E Gen 3 profile -> semantic observations -> history
```

The durable layering is:

```text
physical transport / protocol
             |
             v
device-specific profile / firmware adapter
             |
             v
validated semantic observations
             |
        +----+----+
        |         |
        v         v
     history   optional cloud
```

Only the contracts above device-specific interpretation are generalized now.
The transparent proxy and current transaction implementation remain
Modbus-TCP-specific. The firmware does not need a universal protocol engine,
runtime protocol plugins, or support for another device class.

As an architectural test, a future SunSpec-aware adapter could map standardized
DER measurements into the same semantic observation pipeline. A future
non-Modbus adapter could do the same without pretending its operations are
register blocks. Either would require explicit product support and appropriate
firmware, but neither should require a new history store, query model, or cloud
interface.

## Declarative collection profiles

APEXpulse is authoritative for collection-profile definitions. A provisioned
Bridge validates and persists the last successfully activated profile and can
execute it offline without APEXpulse remaining connected.

A profile may use only firmware-supported primitives. Separate conceptually:

- transport/protocol binding and adapter schema version;
- physical-identity recipe;
- manufacturer/family/model/capability compatibility;
- protocol-specific collection/read plan;
- semantic sensor definitions and interpretation metadata;
- cadence/freshness and deadband/change policy.

Initially the only transport/protocol binding is Modbus TCP and the only
collection primitive is read-only holding-register access using FC03. The
initial profile can describe:

- profile identifier, profile revision, and profile schema version;
- manufacturer, family, model/generation, and capability constraints;
- compatibility rules that do not require an exact firmware fingerprint;
- a constrained physical-identity read and normalization recipe;
- read blocks, register counts, and field offsets;
- unsigned and signed 16-bit values;
- unsigned and signed 32-bit values with an explicit supported word order;
- bounded raw byte/register blocks where supported;
- scale and source-resolution metadata;
- stable semantic sensor keys and units;
- cadence/freshness class;
- deadband or exact-change policy;
- static/configuration/telemetry classification.

The validator must reject a candidate that exceeds any firmware limit,
including:

- profile and schema versions unsupported by the firmware;
- an unapproved Modbus function code;
- invalid address, count, field offset, or overlapping field definition;
- unsupported raw encoding, signedness, or word order;
- unknown cadence or change-rule encoding;
- too many blocks or semantic fields;
- a block larger than the safe Modbus limit;
- an excessive total polling budget;
- an unsafe or ambiguous identity recipe;
- duplicate semantic keys with conflicting definitions;
- use of reserved or write-capable operations in a read-only profile.

Limits must be explicit implementation constants and reported through profile
status. Validation must complete before persistence or activation changes the
active profile.

Profile update sequence:

```text
receive candidate
    -> parse within bounded resources
    -> validate completely
    -> persist candidate safely
    -> activate atomically
    -> retain old active profile until activation succeeds
```

An interrupted, incompatible, invalid, or failed update leaves the previous
active profile and collector state usable. A compatible profile update in the
same battery epoch does not rewrite old history; it appends profile/schema
metadata and preserves all earlier semantic mappings.

## Dynamic semantic sensor schema

Bridge firmware must not compile in every sensor the product may ever support.
Profiles introduce stable namespaced semantic keys, for example:

```text
apexpulse.battery_power
apexpulse.ac_power
apexpulse.soc
apexpulse.cell_voltage.01
marstek.some_future_metric
```

The profile also declares raw type, scale, unit, resolution, and change policy.
The Bridge may map semantic keys to compact epoch-local numeric IDs for runtime
and storage efficiency.

The mapping from compact ID to semantic definition must be durably associated
with the history epoch and the profile revision that introduced it. Readers use
the stable semantic key; they must not assume that a compact numeric ID means
the same thing on another Bridge or epoch.

Rules for schema evolution:

- a released semantic key never silently changes physical meaning;
- a corrected interpretation that changes meaning receives a new semantic key
  or an explicitly versioned compatible definition;
- compact local IDs are never reassigned within an epoch;
- old mapping metadata remains readable after profile updates;
- adding a new sensor does not require rewriting existing records;
- storage-format upgrades do not imply profile upgrades, and vice versa.

## Raw-value policy

History stores raw source values sufficient to reproduce presentation and
analytics. Scaling metadata is preserved, but the stored value remains the
source integer or raw word/block.

Do not independently store these values when their raw inputs are retained:

- remaining capacity;
- instantaneous charge/discharge efficiency;
- monthly or lifetime round-trip efficiency;
- cell minimum, maximum, median, delta, or median deviation;
- hottest MOS temperature;
- cell-temperature delta;
- decoded warning or fault labels;
- derived operating-mode text;
- estimated equivalent full cycles.

Raw enums and bitfields are especially important. For example, inverter-state
register `35100` must retain raw value `4`, not permanently encode whichever
label the current app assigns to it.

## Unified observation pipeline

A validated semantic observation contains enough information to interpret it
without transport knowledge:

- stable namespaced semantic sensor key;
- raw value and type;
- applicable schema/profile interpretation metadata;
- monotonic timestamp, UTC mapping/time quality when available;
- observation validity/quality and coverage meaning;
- source/origin diagnostics where useful.

Transport-specific request details may be retained for diagnostics and
request/response validation, but neither a Modbus address nor an ADU defines the
stored semantic identity. Persisted schema metadata must make every value
interpretable without consulting whichever profile is currently installed.

For the current Modbus TCP implementation, foreground proxy reads and background
gap-filling reads feed one pipeline:

```text
successful foreground FC03 response ----+
                                         +-> match active profile/read block
successful background FC03 response ----+   -> validate request and response
                                             -> decode raw fields once
                                             -> update field/group freshness
                                             -> apply one change policy
                                             -> update collection coverage
                                             -> append history events if needed
                                             -> publish one validated observation
```

The origin is retained for diagnostics but does not change sensor meaning,
deadband behavior, or storage rules.

One physical response produces at most one logical observation. Multiple
internal consumers may receive that observation, but must not decode the same
response into duplicate history events.

### Foreground observations

A successful external read can satisfy profile freshness only when:

- the request and response form a valid associated Modbus transaction;
- function, byte count, and returned register data are valid;
- the requested range safely covers one or more active-profile fields;
- the profile decoder can extract complete fields;
- the observation falls within the deterministic freshness policy.

History observation must not mutate the request or response and must not delay
forwarding. The proxy path should publish a bounded observation descriptor or
copy into a bounded nonblocking handoff after it has enough information to
associate the successful response. If the observation handoff is full, dropping
history work is preferable to blocking the client; the loss is diagnosed and
later background polling can fill freshness gaps.

Partial overlap may update only fields fully covered by the response. It must
not infer adjacent registers. Failed, malformed, exception, timed-out, or
uncertain transactions produce no value observation.

### Background polling

Background polling is freshness-driven gap filling, not a second fixed polling
loop. For each profile-defined collection unit or freshness group—the initial
adapter uses Modbus read blocks—the scheduler tracks the latest valid covered
observation. When foreground reads keep a group fresh, the corresponding
internal operation is skipped.

History completeness must not depend on clients: once a freshness deadline is
due and arbitration permits, the collector performs the profile-defined read.
Cadence represents an approximate maximum freshness age, not an obligation to
start a transaction at a wall-clock boundary.

Current planning classes are:

| Class | Planning interval | Meaning |
|---|---:|---|
| FAST | about 15 seconds | Transient power, electrical, state, and fault data |
| NORMAL | about 60 seconds | SoC, cells, temperatures, limits, and configuration |
| SLOW | supported profile-defined intervals, initially 5 minutes or 1 hour | Counters and slowly changing values |
| STATIC | provisioning/boot plus infrequent verification | Identity and metadata |

Implementation must define deterministic boundaries for acceptable observation
age, jitter, due-time coalescing, partial block coverage, and observations that
arrive while a background read is queued. Those exact rules remain open.

## Change and coverage semantics

Each semantic field has a profile-supplied exact-change or numeric deadband
policy. Deadbands are policy metadata, not storage-format behavior.

Do not mutate an older value record or maintain per-sensor repetition counters
when a new sample is unchanged. Store:

- value events when exact-change/deadband policy is met;
- compact, separate collection coverage and gap information.

Coverage must distinguish:

- successfully observed and unchanged;
- skipped because a foreground observation already satisfied freshness;
- deferred or starved by foreground priority;
- not observed because Wi-Fi, transport, battery, decoding, or storage failed.

No historical value is invented for a gap. A query may carry the last known
value across a time range only when it also exposes the applicable coverage and
quality semantics.

### Power deadband experiment

The production power deadband is not decided. During the RAM-only phase, the
same observations must be evaluated against these candidate policies:

- 0 W added deadband (every 1 W source change);
- 5 W;
- 10 W.

Measure logical events/day, estimated bytes/day, idle jitter, visual fidelity,
and analytical effect. Persisted production policy is selected from evidence
and remains profile-configurable.

Current planning values for other initial E3 fields are listed below, but are
also profile policy rather than immutable firmware behavior.

## Initial Venus E Gen 3 profile example

This is the first validated collection-profile example. It is not the global
history schema and must ultimately be represented as provisioned declarative
data. It is based on the production E3 descriptors and read plans currently in
APEXpulse. Research-only registers are excluded.

### Field policy

| Raw fields | Registers | Class | Source resolution | Planning change rule |
|---|---:|---|---:|---|
| Battery, AC, backup power | `30001`, `32202-32203`, `30007` | FAST | 1 W | Experiment with 0/5/10 W; 0 means every source change |
| Pack voltage/current | `30100-30101` | FAST | 0.01 V / 0.01 A | 0.05 V / 0.10 A |
| Inverter state | `35100` | FAST | raw code | Exact raw change |
| Legacy/warning/fault words | `30211`, `36000-36001`, `36100-36103` | FAST | raw bits | Exact raw change |
| Force mode, target SoC, force powers | `42010-42011`, `42020-42021` | FAST | raw code, 1%, 1 W | Exact raw change |
| SoC | `34002` | NORMAL | 0.1% | 0.5 percentage point |
| Cell voltages 1-16 | `34018-34033` | NORMAL | 1 mV | 1 mV per cell |
| BMS cell extrema | `37007-37008` | NORMAL | 1 mV | 1 mV |
| Internal/MOS temperatures | `35000-35002` | NORMAL | 0.1 C | 0.5 C |
| Cell temperature extrema | `35010-35011` | NORMAL | 0.1 C | 0.5 C |
| AC voltage/frequency | `32200`, `32204` | NORMAL | 0.1 V / 0.1 Hz | 0.5 V / 0.1 Hz |
| Charge/discharge limits | `35110-35112` | NORMAL | 0.1 V/A | Exact source step initially |
| Wi-Fi/BLE/cloud state and RSSI | `30300-30303` | NORMAL | raw code / 1 dBm | Exact state; 3 dBm RSSI |
| Backup, RS485, work mode, max powers | `41200`, `42000`, `43000`, `44002-44003` | NORMAL | raw / 1 W | Exact raw change |
| Six five-word schedules | `43100-43129` | NORMAL | raw words | Exact per-field change |
| Six energy counters | `33000-33011` | SLOW 5 min | 0.01 kWh | One raw increment or any reset/decrease |
| Cycle count | `34003` | SLOW 1 hour | integer | Exact change |
| Versions | `30200-30204` | STATIC | raw words | Exact relevant-word change |
| Battery MAC | `30304-30309` | STATIC/identity | raw ASCII/registers | Exact change |
| COM version | `30350-30355` | STATIC | raw ASCII/registers | Exact change |
| Model/device identifier | `31000-31009` | STATIC | raw ASCII/registers | Exact change |
| Nominal capacity | `32105` | STATIC | 0.001 kWh | Exact change |

Battery LAN and gateway registers `30400-30403` are excluded from initial
history. They may remain operational diagnostics. Experimental `30104-30105`
must not enter the profile until controlled validation resolves their semantics.

### Read blocks

| Start | Count | Class | Decoded production fields |
|---:|---:|---|---|
| `30001` | 1 | FAST | Battery power |
| `30007` | 1 | FAST | Backup power |
| `30100` | 2 | FAST | Pack voltage/current |
| `30211` | 1 | FAST | Legacy fault word |
| `32202` | 2 | FAST | AC power |
| `35100` | 1 | FAST | Inverter state |
| `36000` | 2 | FAST | Warning words |
| `36100` | 4 | FAST | Fault words/extension |
| `42010` | 2 | FAST | Force mode/charge target |
| `42020` | 2 | FAST | Force powers |
| `30300` | 4 | NORMAL | Connectivity/RSSI |
| `32200` | 5 | NORMAL | AC voltage, AC power, frequency using the existing validated block |
| `34002` | 1 | NORMAL | SoC |
| `34018` | 16 | NORMAL | Cell matrix |
| `35000` | 3 | NORMAL | Internal/MOS temperatures |
| `35010` | 2 | NORMAL | Cell-temperature extrema |
| `35110` | 3 | NORMAL | Dynamic battery limits |
| `37007` | 2 | NORMAL | BMS cell extrema |
| `41200` | 1 | NORMAL | Backup function |
| `42000` | 1 | NORMAL | RS485 state |
| `43000` | 1 | NORMAL | User work mode |
| `43100` | 30 | NORMAL | Six schedules |
| `44002` | 2 | NORMAL | Maximum powers |
| `33000` | 12 | SLOW 5 min | Energy counters |
| `34003` | 1 | SLOW 1 hour | Cycle count |
| `30200` | 5 | STATIC | Version block |
| `30304` | 6 | STATIC | Battery MAC |
| `30350` | 6 | STATIC | COM version |
| `31000` | 10 | STATIC | Device/model identifier |
| `32105` | 1 | STATIC | Nominal capacity |

On a NORMAL due cycle, the `32200` count-5 response also covers AC power and can
satisfy the corresponding FAST freshness. The scheduler must avoid issuing a
redundant `32202` read in that case.

Without foreground reuse, this example has a planning upper schedule of about
10 transactions per 15 seconds and 52 per minute after coordinated NORMAL work.
This is a load estimate, not an instruction to reserve the battery path. Actual
background work is reduced by foreground observations and may be deferred or
starved.

The APEXpulse repository also contains a distinct Venus E Gen 1/2 profile. It is
not specified here. Its identity recipe, safe blocks, semantics, cadence, and
policy must be derived from the corresponding beta/production profile and
validated separately before creating a Bridge collection profile.

## Central battery transaction and observation boundary

Future services must not depend directly on downstream proxy-session internals.
For the current Marstek/Modbus TCP product, one conceptual battery boundary
owns:

- the single persistent upstream socket;
- complete-transaction serialization;
- connect, invalidate, and reconnect behavior;
- request-class timeout policy;
- no-replay behavior;
- association of successful requests and responses;
- publication of at most one validated observation per physical transaction.

Consumers are:

- foreground external Modbus sessions;
- background history gap filling;
- future diagnostics that require a battery read;
- future cloud-originated operations, if separately approved and implemented.

They must not create independent competing battery connections. No concrete C
API is prescribed at this documentation stage.

This transaction service may remain Modbus-TCP-specific internally, including
its socket, ADU, and reconnect mechanics. Transport/protocol handling ends below
the semantic observation boundary: history and cloud consume validated
observations, not transactions or ADUs. A future explicitly supported protocol
adapter may have different transport operations while publishing through the
same observation boundary; it need not be forced through this Modbus transaction
implementation.

### Foreground priority

Arbitration requirements are:

- foreground proxy requests have the highest priority;
- background work may start only when no foreground waiter is pending;
- one grant permits at most one background transaction;
- the collector releases ownership after every transaction, never after a
  batch;
- persistent foreground load may starve history;
- deferral and starvation are observable;
- incomplete history is preferable to increased client latency.

The existing single mutex does not by itself express these guarantees. The
implementation milestone must introduce explicit request classes while
preserving the tested proxy behavior.

Background timeout is bounded and separate policy, but no duration is accepted
yet. It must be chosen from measured real-battery response distributions.
Foreground timeout and no-replay semantics remain unchanged.

## Time model

History uses two related clocks:

- boot-local monotonic time for ordering and elapsed time;
- UTC obtained from SNTP when available.

Each reboot starts a new `boot_id`. Collection may begin before UTC is trusted.
Records produced in that state carry monotonic time and explicit unknown UTC
quality. When UTC becomes available, append a clock anchor mapping a monotonic
instant in that boot to UTC.

Clock corrections append new anchors. Existing records are never rewritten.
Queries perform piecewise monotonic-to-UTC mapping and retain explicit time
quality. Physical append order remains authoritative if wall time moves
backward. A Bridge that never reaches Internet/SNTP continues local collection;
records remain boot-relative where no trustworthy anchor exists.

## Battery epochs and profile revisions

A history epoch represents continuity of one physical battery. Detailed binding
and rediscovery policy is defined in
[bridge-provisioning-and-discovery.md](bridge-provisioning-and-discovery.md).

“Battery epoch” is correct current-product terminology. The durable history
contract is continuity of one stable physical upstream identity plus its
interpretable semantic schema. It does not encode an IPv4 address, TCP endpoint,
Modbus unit/register address, or Marstek-specific MAC format. That distinction
allows the same epoch/storage model to represent another supported energy-device
class later without changing existing battery behavior.

Start a new epoch or pause for reprovisioning only when stable physical identity
changes. Do not start an epoch because of:

- DHCP address change;
- Bridge reboot or firmware update;
- battery firmware update;
- APEXpulse version change;
- a compatible collection-profile update.

Append significant metadata transitions, including battery firmware and active
profile revision changes. Schema mappings introduced by each profile revision
remain associated with the epoch so old history stays interpretable.

## Storage invariants

The accepted storage direction is:

- a dedicated raw flash partition;
- a bounded append-only ring;
- automatic overwrite of the oldest complete history;
- 4 KiB independently recoverable segments;
- explicit format versioning;
- CRC/integrity validation;
- commit-last semantics;
- no frequently rewritten central head/tail sector;
- buffered writes and distributed erase wear;
- no filesystem or embedded database;
- no PSRAM requirement;
- OTA-capable partition layouts.

The ring never blocks rollover because cloud synchronization is unavailable.
Corrupt or incomplete new data must not invalidate older committed segments.

### Provisional encoding direction

The exact byte layout is deliberately not frozen. A likely implementation uses:

- a segment header with magic, format version, segment sequence, epoch, boot,
  flags, and CRC;
- append-only frames with base time, payload length, record count, CRC, and a
  commit marker written last;
- compact scalar 16/32-bit raw records;
- bitmap change sets for cell and schedule groups;
- byte/block records for identity metadata;
- clock-anchor, schema, profile-transition, and coverage records;
- a segment-start checkpoint sufficient to restore deadband state without a
  hot metadata sector.

This remains a candidate until the portable codec exists and real observations
have been replayed. Required invariants above may not be weakened merely to
simplify encoding.

### Alternatives rejected for the initial implementation

| Alternative | Reason not selected |
|---|---|
| NVS event-per-key | Poor range queries and write/garbage-collection amplification |
| LittleFS/SPIFFS | Adds filesystem metadata, recovery, and compaction behavior without a needed file abstraction |
| FAT plus wear levelling | More layers and overhead than a private append-only event ring requires |
| SQLite/database | Excessive code, RAM, journal, and maintenance cost for this appliance baseline |
| Fixed periodic sample slots | Wastes space on unchanged values and obscures coverage semantics |

## OTA-aware flash planning

Current firmware uses a 1 MiB single-app partition and has no history or OTA
partition. Candidate planning layouts are:

| Flash | Candidate OTA slots | Approximate history area |
|---:|---:|---:|
| 4 MB | two 1.25 MiB slots | 1.4 MiB |
| 8 MB | two 1.5 MiB slots | 4.8-4.9 MiB |
| 16 MB | two 2 MiB slots | 11.6-11.9 MiB |

These are planning values, not committed partition tables or product retention
claims. Final OTA slot sizes must include measured firmware growth margin.

At an illustrative 50-180 KiB/day event density, these areas might retain about
8-28 days on 4 MB, 27-98 days on 8 MB, and 65-235 days on 16 MB. A pathological
high-change trace could be much larger. Representative trace replay must replace
these estimates before any user-facing claim.

Avoid a hot metadata sector: ring ordering should be recoverable from distributed
segment sequence/header data. Pre-erase bounded segments when foreground work is
absent, and measure flash cache/erase latency on hardware.

## Failure and recovery behavior

| Failure | Required result |
|---|---|
| Power loss during buffered work | Previously committed history remains valid; only uncommitted RAM data may be lost |
| Incomplete/corrupt final frame | Reject by commit/CRC; retain earlier valid frames |
| Corrupt segment | Isolate and diagnose it; do not fabricate continuity |
| Full ring | Recycle the oldest complete segment and continue |
| Reboot | Recover segment order, active epoch/schema, last-value checkpoint, coverage, and start a new boot ID |
| Battery/Wi-Fi unavailable | Record coverage failure/gap; append no sensor value |
| Modbus timeout or exception | No observation and no automatic replay |
| Time unavailable | Continue with monotonic time and explicit unknown UTC quality |
| Identity mismatch | Pause collection, retain old epoch, require confirmation/reprovisioning |
| Profile update failure | Continue using the prior active valid profile |
| History storage failure | Disable or degrade persistent history safely. Continue proxy operation and observation processing. Independent consumers such as future live cloud publication may continue. Durable cloud history synchronization is unavailable for observations that could not be committed locally. |
| Cloud unavailable or failing | Continue proxy operation, collection, and local history normally. Do not delay ring rollover or retain unbounded data solely for cloud synchronization. |

## Storage-facing query boundary

Future local clients, export, diagnostics, and cloud synchronization consume an
abstract history service, not partition bytes. It must support logical
operations equivalent to:

- list battery epochs and their schema/profile revisions;
- obtain semantic sensor definitions;
- query raw history by epoch, semantic key/filter, time range, and opaque cursor;
- query collection coverage and time quality;
- report store occupancy and oldest/newest data;
- detect an expired cursor after ring overwrite.

Concrete REST, BLE, local network, or other management transport is a separate
milestone. Compact local IDs and physical segment/frame positions remain
internal.

## Optional future cloud boundary

Cloud is an optional outbound, Bridge-initiated consumer. It is not part of the
initial history implementation and must never require inbound port forwarding,
public Modbus exposure, or Internet availability for local operation.

Validated observations may feed asynchronous live cloud telemetry, while
committed local history supplies durable store-and-forward synchronization:

```text
foreground observations + background gap filling
                       |
                       v
             validated observation
                /              \
               v                v
       local history       optional bounded live cloud feed
               |
               v
      history query/cursor -> upload -> acknowledgement
```

Cloud requirements:

- live and historical cloud data uses semantic keys/schema metadata, not
  Modbus register addresses, ADUs, or Marstek-specific wire fields;
- durable synchronization uses the logical history/query interface, not raw
  flash records;
- cloud demand does not cause duplicate battery polling when observations are
  already available;
- cloud is never an independent battery poller;
- live transmission is asynchronous and may be dropped/coalesced under
  backpressure;
- history upload advances an external logical cursor and never marks or rewrites
  individual flash records;
- disconnect leaves local history operating normally;
- bounded queues prevent unbounded RAM growth;
- ring rollover is never blocked for unsynchronized data;
- cursor overwrite produces an explicit synchronization gap;
- cloud health remains separate from proxy/battery health.

Cloud-originated commands are a distinct future security-sensitive feature. If
ever supported, they pass through the same transaction boundary, validation,
authorization, and no-replay policy. Their priority relative to local clients
must be decided before implementation; they never implicitly outrank local
foreground traffic.

Keep Bridge physical identity, battery epoch identity, user/site identity, and
cloud registration identity distinct. Profile authenticity is also separate
from transport authentication.

### Sink independence

The semantic observation pipeline and its downstream sinks are independently
operable.

Persistent local history and optional live cloud publication are separate
consumers of validated observations. Failure, disablement, or backpressure
in one must not prevent the other from operating.

In particular:

- failure or disablement of persistent history storage must not stop proxy
  operation, battery observation, or optional live cloud publication;
- failure, disablement, authentication problems, or backpressure in the
  cloud path must not stop local collection or persistent history;
- neither history-storage backpressure nor cloud backpressure may propagate
  into foreground Modbus forwarding or battery transaction arbitration;
- failures of the history and cloud sinks must be diagnosed independently.

The two cloud paths have different durability semantics:

- live cloud publication may consume validated observations directly and is
  best-effort under backpressure;
- historical cloud synchronization consumes committed local history and
  therefore depends on the history store.

A local history-storage failure may therefore leave live cloud publication
operational while making durable store-and-forward synchronization
unavailable for observations that could not be committed locally. Live
publication must not be treated as proof that an observation was persisted.

Conversely, loss of cloud connectivity does not affect local durability.
History continues to be committed to the local ring according to the normal
retention policy. Synchronization resumes when possible, but local ring
rollover must never wait for cloud acknowledgement. If unsynchronized
history is overwritten, the cloud synchronization layer must report the
resulting gap explicitly.

Conceptually:

    validated observation
           |
           +----> persistent history
           |           |
           |           +----> historical cloud synchronization
           |
           +----> optional live cloud publication

No downstream sink is allowed to become a prerequisite for producing
validated observations or for normal Modbus proxy operation.

## Diagnostics

History/provisioning summaries should expose at least:

- active profile identifier/revision and collector enabled state;
- observations accepted from foreground reads;
- freshness windows satisfied by foreground reads;
- background reads avoided, attempted, succeeded, and failed;
- observation handoff drops and duplicate suppression;
- foreground waiters, background deferrals, and starvation age;
- current/maximum background transaction latency;
- values observed, suppressed by policy, and written;
- coverage transitions and gaps by cadence group;
- buffer occupancy/high-water mark;
- storage used/free and oldest/newest data;
- frames committed and recovery/corruption failures;
- segment erases and flash errors;
- current boot/UTC quality and unanchored history;
- active battery epoch and profile/firmware metadata transitions.

Future cloud diagnostics remain separate and include connection/contact state,
bounded queue occupancy, live sends/drops, upload cursor, uploaded batches,
failures, oldest unsynchronized history, cursor expiration, and authentication
failures.

Avoid per-observation logging. Important state transitions and compact periodic
counters are sufficient.

## Testing strategy

### Portable host tests

- profile parsing, bounds, budget validation, and atomic update behavior;
- dynamic semantic keys and immutable schema mapping;
- raw signed/unsigned/word-order decoding;
- exact/deadband boundaries, including simultaneous 0/5/10 W measurement;
- request/response matching and partial field coverage;
- one response producing one observation and no duplicate history event;
- foreground observations satisfying freshness;
- gap filling when external traffic stops;
- deterministic due-window/coalescing behavior;
- foreground priority, background deferral/starvation, and no replay;
- unified origin-independent ingestion;
- transport-neutral semantic observations and history records using synthetic
  adapter origins without requiring Modbus addresses or ADUs;
- coverage runs and genuine gap reconstruction;
- monotonic/UTC anchors and clock corrections;
- epoch/schema/profile evolution;
- codec, CRC, commit, sequence wrap, ring rollover, and cursor expiry;
- simulated flash enforcing erase and one-to-zero programming;
- fault injection at every write boundary.

### ESP-IDF integration tests

- bounded profile persistence and activation;
- FreeRTOS arbitration and nonblocking observation handoff;
- partition discovery, alignment, erase, write, and recovery;
- SNTP/time-quality integration;
- heap and task stack high-water measurements.

### Hardware and soak tests

- concurrent HA, APEXpulse macOS/iOS, and collector operation;
- heavy foreground traffic starving history without increased proxy latency;
- external reads satisfying freshness and avoiding background reads;
- collector gap filling after clients stop;
- measured background response distribution and timeout selection;
- real 0/5/10 W event density and visual/analytical effect;
- flash erase/write latency and pre-erase policy;
- battery/Wi-Fi failure, reboot, and power interruption;
- long ring-wrap and corruption recovery;
- valid profile resumption after identity validation;
- indefinite cloud absence with local proxy/history continuity;
- later cloud backpressure/cursor-expiry behavior without extra battery reads.

Provisioning, DHCP, multiple-Bridge, and battery-replacement cases are detailed
in the companion provisioning document.

## Recommended implementation sequence

1. Complete and review durable documentation/specification.
2. Implement a generic semantic profile/schema model and strict portable
   validator.
3. Express the validated E3 example as test/profile data rather than a
   firmware-global assumption.
4. Extract one nonblocking observation from successful foreground proxy
   transactions.
5. Implement a deterministic freshness scheduler with a RAM-only history sink.
6. Add explicit foreground/background arbitration and one-transaction grants.
7. Measure collector load, foreground reuse, latency, and 0/5/10 W policies.
8. Add profile management/provisioning operations and transactional persistence.
9. Add APEXpulse profile selection/upload/status support.
10. Implement physical identity binding and controlled DHCP rediscovery.
11. Add monotonic time records and append-only UTC/SNTP clock anchors.
12. Implement and fault-test the portable ring/codec using simulated flash.
13. Define OTA-aware 4/8/16 MB partition layouts from measured image growth.
14. Implement the raw flash backend, recovery, buffering, and diagnostics.
15. Stabilize the physical-format-independent history query abstraction.
16. Complete hardware soak, flash-latency, and power-loss validation.
17. Stabilize observation/query boundaries suitable for optional cloud consumers.
18. Specify cloud store-and-forward protocol, identity, credentials, and
    security separately.
19. Implement optional cloud only after local history is proven.
20. Treat remote cloud control, if approved, as a separate security milestone.

This order may be adjusted when implementation dependencies are clearer, but
profile/schema semantics and foreground observation extraction should precede
flash persistence so real event density can inform the provisional encoding.

## Open questions

- Exact profile serialization and canonicalization format.
- Concrete local management/profile-upload transport.
- Maximum profile size, blocks, fields, and polling budget.
- Acceptable RAM buffering and power-loss window.
- Fallback when stable physical identity cannot be read.
- Background timeout derived from real latency measurements.
- Final OTA slot sizing and firmware growth margin.
- Measured flash erase/write latency and safe pre-erase behavior.
- Empirical production choice among 0, 5, and 10 W added power deadbands (with
  0 meaning every 1 W source change).
- Exact freshness-window, jitter, partial-coverage, and coalescing semantics.
- Validated Venus E Gen 1/2 identity and collection profile.
- Semantics and eligibility of `30104-30105`.
- Profile signing/authentication and local authorization requirements.
- Cloud synchronization protocol, batches, acknowledgement, and cursor storage.
- Expected unsynchronized retention and cursor-expiry product behavior.
- Live cloud coalescing/backpressure policy.
- Bridge cloud credential provisioning, rotation, revocation, and transfer.
- User/account/site ownership and transfer model.
- Whether cloud-originated control will exist and, if so, its conflict/priority
  semantics.
