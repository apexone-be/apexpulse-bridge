# APEXpulse Bridge provisioning and battery discovery architecture

**Status: accepted subsystem architecture; not implemented.**

This document defines how APEXpulse provisions a single-battery Bridge, how
the Bridge binds configuration and history to a physical battery, and how it
recovers when DHCP changes the battery's address. The current firmware remains
a transparent Modbus TCP proxy configured at build time; none of the management
operations described here has a transport or implementation yet.

The collection model and storage design are defined in
[history-architecture.md](history-architecture.md). System-wide constraints and
the current implementation are described in [architecture.md](architecture.md).

## Product and safety invariants

- One physical Bridge serves exactly one physical battery.
- The Bridge always exposes its transparent Modbus TCP proxy on TCP port 502.
- Multiple ordinary Modbus clients may share that proxy concurrently.
- A factory-fresh Bridge starts with proxy and mDNS enabled, no collection
  profile installed, and the collector disabled.
- Proxy and mDNS operation never depend on provisioning, history, APEXpulse,
  Internet access, or cloud availability.
- APEXpulse identifies the battery and supplies its constrained declarative
  collection profile; the firmware has no model-specific fallback profile.
- A cached IPv4 address is routing state, never battery identity.
- A Bridge never adopts a responding Modbus endpoint without a positive match
  to its previously bound physical battery identity.
- The single persistent upstream session, serialization, reconnect, timeout,
  and no-automatic-replay rules remain centrally owned.

## Identity model

“Battery” is the correct term for the current product and UI. At durable
profile, identity, history, and cloud boundaries, the more general concept is
one physical upstream device/system served by one Bridge. This distinction is a
contract boundary, not a plan to support gateways containing multiple devices.

The system keeps these concepts distinct:

| Identity or state | Purpose | Changes when |
|---|---|---|
| Bridge physical ID | Stable identity of the appliance, derived from its factory hardware identity | The physical Bridge is replaced |
| Battery physical identity | Stable, normalized value read using the active profile's identity recipe | The physical battery is replaced |
| Battery family/model/generation | Profile selection and compatibility | A different product is attached or identification is corrected |
| Battery firmware metadata | Diagnostics, compatibility evidence, and historical metadata | Battery firmware changes |
| Battery IPv4 route | Current network location used to reach the bound battery | DHCP or network configuration changes |
| History epoch | Continuity of one physical battery's history | The bound physical battery changes |
| Cloud registration and user/site identity | Future service ownership and authorization | Explicit registration or ownership changes |

The current Venus E Gen 3 investigation indicates that the battery-reported MAC
in registers `30304-30309` may be a suitable physical identity. That is an
example, not a firmware-global rule. Each model-specific profile supplies a
bounded, read-only identity recipe and normalization rules using primitives the
Bridge already supports.

The durable identity tuple is physical upstream identity, family/model identity,
firmware/revision metadata, and current routing/transport endpoint. Only the
first determines physical continuity. It need not be a MAC address, Modbus
register value, IPv4 address, or TCP endpoint. Profile/adapter compatibility and
semantic schema continuity are evaluated separately.

A firmware version is metadata, not physical identity. A firmware update on the
same battery does not pause collection or create an epoch. The Bridge appends a
firmware metadata transition and separately evaluates whether the active
profile remains compatible. Compatibility must not require an exact firmware
fingerprint unless a future profile has a specific, justified constraint.

## Factory state and provisioning lifecycle

The initial persistent state is:

```text
profile installed: no
collector enabled: no
battery binding: none
cached battery route: none
```

The transparent proxy may still be configured with temporary build-time
routing during development, but that is not a battery identity or a substitute
for future provisioning.

A normal provisioning flow is:

1. APEXpulse discovers the Bridge through `_apexpulse-bridge._tcp`, resolves its
   stable `axpbridge-<bridge-id>.local` hostname, and reads Bridge status.
2. APEXpulse reaches and identifies the attached battery as precisely as the
   supported product permits.
3. APEXpulse selects a compatible collection profile from its profile catalog.
4. APEXpulse associates the Bridge physical ID with the normalized physical
   battery identity and candidate route.
5. APEXpulse uploads the profile candidate. The Bridge parses and validates it
   completely within fixed limits.
6. The Bridge safely persists and atomically activates the candidate. Until
   activation succeeds, the previous valid profile remains active.
7. Collector enablement is an explicit, separate operation. The collector may
   run only with a valid profile and satisfied battery-binding policy.

Profile validation includes schema/version support, read-only function codes,
register and field bounds, encodings, identity recipe safety, cadence classes,
semantic-key integrity, and polling budget. The complete requirements are in
[history-architecture.md](history-architecture.md#declarative-collection-profiles).

Once activated, the last valid profile operates locally and offline. APEXpulse,
the Internet, a cloud service, and a profile server need not remain available.
An interrupted, invalid, incompatible, or failed update leaves the prior active
profile and collector state usable.

### Persistent state transitions

These are independent states:

| Profile | Collector | Battery binding | Result |
|---|---:|---|---|
| None | Disabled | None or pending | Proxy and mDNS only |
| Valid | Disabled | Bound or pending | Profile inspectable; no collection |
| Valid | Enabled | Validated bound battery | Collection permitted |
| Valid | Enabled | Unreachable | Collection pauses; rediscovery may run |
| Valid | Enabled | Identity mismatch | Collection pauses; confirmation/reprovisioning required |
| None | Enabled | Any | Invalid; reject or normalize to disabled |

On reboot, the collector resumes only after the persisted profile is valid and
the physical-identity policy confirms that the reachable endpoint is the bound
battery. Failure to restore provisioning state must not prevent proxy startup.

## Collection-profile ownership and compatibility

APEXpulse is the authoritative catalog owner. Profile packages are versioned
independently of Bridge firmware and history storage format. They contain:

- semantic sensor definitions and raw encodings;
- model/family/generation and capability constraints;
- a physical-identity read and normalization recipe;
- a transport/protocol binding and adapter schema version;
- a protocol-specific collection plan—initially bounded Modbus TCP FC03 read
  blocks and field mappings;
- cadence/freshness and exact-change/deadband policy;
- profile/schema revisions and compatibility metadata.

Common semantic, compatibility, identity, and policy metadata must not force
every future adapter into Modbus register semantics. Adding a different
transport or information model would require deliberate firmware adapter
support and its own constrained profile primitives, but not a new semantic
history or cloud contract. No such adapter or generic plugin system is part of
the current milestone.

A compatible update for the same physical battery retains the history epoch.
It appends profile/schema transition metadata and leaves old schema mappings
readable; existing history is never rewritten. If an update cannot be validated
or safely activated, the Bridge continues with the previous profile.

The currently implemented APEXpulse application has compiled Swift E3 and E1/2
profiles. Those provide evidence for future declarative packages, but are not
the wire/persistence format and must not be copied into Bridge firmware as a
fallback. The E1/2 identity and collection profile requires its own derivation
and validation.

## Controlled DHCP rediscovery

Rediscovery is a recovery mechanism for an already bound battery, not open-ended
device adoption. The procedure below is specifically the accepted Marstek
Modbus TCP strategy. It is not a universal discovery contract for every future
transport or device class. When the cached route fails, the Bridge proceeds as
follows:

1. Invalidate/close the failed upstream session using the existing connection
   lifecycle and retry the last-known IPv4 route according to bounded reconnect
   policy.
2. If that route remains unavailable, enumerate a bounded set of candidates on
   the directly connected local IPv4 subnet. Do not scan unrelated networks or
   accept addresses supplied by an untrusted remote party.
3. Resolve current `_apexpulse-bridge._tcp` advertisements and exclude known
   Bridge addresses, including the local Bridge, before battery probing where
   possible.
4. Probe remaining candidates conservatively on the configured upstream
   Modbus port. A successful TCP connection or generic Modbus response is not
   sufficient.
5. Execute only the active profile's bounded read-only identity recipe and
   normalize the response deterministically.
6. Accept exactly a positive match to the persisted physical battery identity.
   Reject malformed responses, identity mismatches, ambiguous duplicate
   matches, and candidates whose identity cannot be read.
7. Atomically replace the cached route, establish normal upstream operation
   through the central transaction boundary, and resume collection. Downstream
   clients continue using the Bridge's unchanged address and port 502.

Rediscovery is rate/budget bounded and observable. It must not monopolize the
battery transaction boundary, create aggressive connection storms, or delay
foreground proxy traffic. Exact retry intervals, scan rate, candidate limits,
and interaction with an in-flight foreground request remain implementation
decisions.

### Avoiding Bridge-to-Bridge confusion

Every Bridge intentionally exposes Modbus on port 502, so port choice cannot
distinguish a battery from a proxy. Layered protection is required:

- mDNS/known-Bridge exclusion prevents ordinary candidates from traversing
  another Bridge;
- the persisted physical identity is the definitive positive criterion for a
  real battery candidate;
- a candidate is never accepted because its model or port merely looks right.

A pathological topology can contain two Bridges that proxy the same physical
battery. An identity read through the other Bridge then legitimately returns
the same battery identity, so identity matching alone cannot prove a direct
network path. Known-Bridge exclusion is therefore required even though it is
not the positive identity criterion. If discovery data is incomplete and more
than one route produces the same identity, the Bridge must reject the ambiguous
result rather than bind through another proxy. Product deployment should not
attach two Bridges to one battery.

Bridge discovery and upstream-device rediscovery remain separate. APEXpulse
Bridge discovery uses `_apexpulse-bridge._tcp` independently of the upstream
battery vendor. Current upstream rediscovery uses profile-driven Modbus TCP
identity probing; another explicitly supported transport may need a different,
bounded adapter-specific strategy.

### Battery replacement

If a candidate has a different physical identity, the Bridge does not silently
switch. It pauses collection, retains the old history epoch, reports the
mismatch, and requires explicit APEXpulse confirmation/reprovisioning. A
confirmed replacement creates a new battery binding and history epoch without
erasing the previous battery's history.

## Central battery transaction and observation boundary

External proxy sessions, background collection, future battery-read
diagnostics, and any separately approved future cloud operation share one
conceptual boundary. It owns:

- the single persistent upstream battery socket;
- complete-transaction serialization;
- foreground/background request classes;
- route selection, connection invalidation, and reconnect;
- bounded request-class timeout policy;
- no automatic replay after an uncertain failure;
- association of successful request/response pairs;
- publication of at most one validated observation per physical transaction.

Foreground local Modbus requests have strict foreground admission priority. Background collection
is one transaction per grant and may be observably starved. No internal service
creates a competing connection or bypasses arbitration. This is a conceptual
boundary; a concrete C API is deliberately deferred.

The current boundary may remain implemented in terms of a Modbus TCP socket and
ADUs. Those details are below semantic observation ingestion. History and cloud
must not consume ADUs directly, and a future supported transport adapter could
publish the same semantic observations without sharing the Modbus socket
implementation.

## Logical Bridge management operations

Future local management must support logical operations equivalent to:

- read stable Bridge identity, network, firmware, and runtime status;
- read installed/active profile metadata and validation capabilities;
- upload and validate a bounded candidate profile;
- safely persist and atomically activate a valid profile;
- enable or disable the collector separately from profile installation;
- read collector, history, battery-binding, and rediscovery status;
- confirm/reprovision a physical battery replacement;
- inspect history epochs and later query history through the abstract history
  service.

This list is a behavioral contract, not a REST, BLE, protobuf, or other protocol
design. Transport, pairing, authorization, profile canonicalization, and API
versioning are separate milestones.

## Required APEXpulse Application Changes

The following changes are required in the future APEXpulse application. They
are not implemented by this documentation milestone.

1. **Battery identification and provisioning.** Identify the exact supported
   battery profile, obtain its stable normalized physical identity, associate
   that battery with one Bridge, and distinguish uncertain identification from
   a safe binding.
2. **Collection-profile catalog.** Maintain independently versioned,
   model-specific declarative profiles containing compatibility constraints,
   semantic fields, identity recipe, read blocks, cadence, and change policy.
3. **Profile upload and update.** Query Bridge status/capabilities, compare
   profile revisions, upload a candidate, surface rejection details, activate
   transactionally, and enable/disable collection separately.
4. **Battery firmware handling.** Treat firmware changes as metadata rather
   than battery replacement and select a newer compatible profile when newly
   validated firmware capabilities warrant it.
5. **Bridge/battery association UI and state.** Show Bridge physical identity,
   battery physical identity, current route, active profile/revision, collector
   state, and provisioning-required or mismatch state.
6. **Reprovisioning flow.** Confirm physical replacement, preserve the old
   history epoch, create a new binding/epoch, and avoid automatic history
   deletion.
7. **History retrieval.** Query the future logical Bridge history API, consume
   epoch/profile/schema metadata, use cursors, and remain independent of raw
   flash encoding.
8. **Discovery.** Browse `_apexpulse-bridge._tcp`, resolve the stable
   `axpbridge-<bridge-id>.local` hostname, and never assume that the Bridge IPv4
   address is static.
9. **Profile compatibility.** Match manufacturer, family, generation,
   capabilities, and supported revisions rather than keying solely on an exact
   firmware version.
10. **Future cloud profile distribution.** Optionally distribute the same
    packages through cloud later while retaining local, offline-capable
    provisioning and identical Bridge validation/activation.
11. **History collection policy management.** Provision cadence and deadband
    through profiles, expose policy/revision provenance, and avoid requiring a
    Bridge firmware update for changes expressible in supported primitives.
12. **History schema handling.** Consume stable semantic keys and epoch/profile
    schema metadata, never assume Bridge-local compact IDs are globally stable,
    and preserve interpretation across profile revisions.
13. **History quality and coverage.** Distinguish successful unchanged
    observation from genuine gaps and never fabricate repeated samples to hide
    missing collection.
14. **Future cloud coordination.** Preserve local independence; keep Bridge,
    battery, epoch, account/site, and cloud-registration identity separate; use
    the history/query abstraction rather than flash layout; and reuse the same
    profile validation model for cloud delivery.

### Existing APEXpulse code likely to change

Repository inspection identified these concrete integration points in
`/Users/chris/Dev/marstek-modbus-app/APEXpulse`:

- `Services/BatteryProfileTypes.swift` currently represents battery profiles
  as a compiled enum and will need catalog/package identity and compatibility
  concepts without losing the app's local direct-Modbus profiles.
- `Services/MarstekVenusE3ModbusTCPProfile.swift` and
  `Services/MarstekVenusEV12ModbusTCPProfile.swift` are current model-specific
  sources from which separate constrained Bridge profile packages can be
  derived and validated.
- `Services/ModbusService.swift` currently selects compiled Swift profiles and
  will need to coordinate identified app profiles with Bridge provisioning,
  while direct battery access remains supported.
- `Services/CompatibilityProbeProfiles.swift`,
  `Services/CompatibilityScanTypes.swift`,
  `Services/CompatibilityScanService.swift`, and
  `Services/CompatibilityScanExportService.swift` contain current
  probing/evidence machinery that should inform safe identification and profile
  compatibility.
- `Models/MarstekBattery.swift` and
  `Models/DiscoveredModbusEndpoint.swift` need distinct Bridge identity,
  physical battery identity, route, profile, collector, and epoch state rather
  than conflating an endpoint with identity.
- `Services/SavedBatteryStore.swift` currently persists app battery state and
  defaults legacy records to E3; migration must not silently provision an
  unidentified Bridge as E3.
- `App/BatteryRegistryState.swift`, `App/DiscoveryWorkflowState.swift`, and
  `App/AppModel.swift` will coordinate discovery, association, provisioning,
  replacement confirmation, and status refresh.
- `Services/LocalModbusEndpointScanner.swift` must distinguish direct batteries
  from discovered Bridges and avoid assuming a responding address is identity.
- `Services/BonjourHostnameResolver.swift` currently browses a generic service;
  it needs `_apexpulse-bridge._tcp` browsing and stable Bridge hostname
  resolution.
- `Features/DeviceList/DeviceListView.swift`,
  `Features/BatteryDetail/BatteryDetailView.swift`, and `App/RootView.swift`
  will surface association, profile, collector, mismatch, and history-quality
  states. Existing manual model/profile choices should not bypass positive
  identification for provisioning.
- New, separately named management/profile-client and history-query models and
  services will be needed after their transports are specified. They should not
  be embedded in the raw Modbus transport or depend on flash record layout.

APEXpulse source is unchanged by this documentation work.

## Optional future cloud boundary

Cloud connectivity, if added, is outbound and Bridge initiated. It requires no
inbound port forwarding, public Modbus exposure, router configuration, or cloud
availability for local proxying, rediscovery, profile execution, history, or
local APEXpulse access.

The cloud is not a second poller. Live telemetry consumes the same validated
observation pipeline as local history, asynchronously and through bounded
queues. Durable synchronization reads committed history through its logical
query/cursor abstraction:

```text
committed local history -> upload batch -> acknowledgement -> advance cursor
```

Individual flash records are not marked or rewritten as uploaded. Ring rollover
never waits for cloud. If overwrite invalidates a cloud cursor, synchronization
reports an explicit gap. Slow or absent cloud cannot block Modbus, collection,
or flash rollover and cannot cause unbounded memory growth.

Cloud-originated reads or writes, if ever approved, are separate from history
sync. They must be authenticated and authorized, use the central transaction
boundary, retain no-replay safety, and have explicit priority/conflict policy.
Raw unauthenticated Modbus is never exposed to the Internet. Profile
authenticity remains separate from cloud transport authentication.

## Diagnostics

Provisioning and discovery diagnostics should expose:

- profile installed/active identifier and revision;
- profile validation/activation failures;
- collector enabled and effective running/paused state;
- battery binding and physical-identity validation state;
- current cached battery IPv4 route;
- rediscovery attempts, successes, failures, and current phase;
- candidates probed/rejected, Bridge candidates excluded through mDNS, identity
  mismatches, and ambiguous matches;
- observed battery firmware metadata changes.

They augment, rather than replace, existing proxy, Wi-Fi, heap, socket, and mDNS
diagnostics. History and future cloud counters are specified in
[history-architecture.md](history-architecture.md#diagnostics). Cloud health
must remain separate from local battery/proxy health.

Avoid per-candidate or per-observation log spam. Log important state changes and
use compact periodic counters.

## Failure behavior

| Failure | Required outcome |
|---|---|
| No profile | Proxy/mDNS continue; collector remains disabled |
| Invalid or unsupported profile | Reject atomically; retain prior active profile |
| Power loss during profile update | Recover prior active profile or fully committed candidate, never a partial active profile |
| Cached battery IP unreachable | Invalidate failed route/session and perform bounded rediscovery |
| Port 502 responds without identity match | Reject candidate |
| Different physical battery found | Pause collection and require confirmation/reprovisioning |
| Same battery, new IP | Replace cached route and continue the same epoch |
| Same battery, new firmware | Record metadata transition; retain epoch and compatible profile |
| Ambiguous same-identity routes | Reject ambiguity; do not bind through another Bridge |
| mDNS unavailable | Continue safely; do not weaken positive identity matching |
| APEXpulse/cloud absent | Last valid profile and all local functions continue |
| Uncertain Modbus failure | Fail transaction; never replay automatically |

## Test strategy

The final implementation must cover these cross-subsystem scenarios at the
appropriate portable, ESP-IDF integration, or hardware layer:

1. Multiple APEXpulse Bridges coexist on one LAN.
2. A Bridge rediscovers its battery after a DHCP address change.
3. Another Bridge responding on port 502 is not adopted as a battery.
4. Another real battery of the same model is rejected when physical identity
   differs.
5. The same physical battery at a new IP is accepted transparently.
6. A firmware change on the same battery neither creates an epoch nor pauses
   collection when the profile remains compatible.
7. Physical battery replacement pauses collection and requires
   reprovisioning.
8. External proxy reads satisfy collection freshness.
9. Duplicate external reads or duplicate observation paths do not create
   duplicate history events for one physical response.
10. Background collection fills gaps after external traffic stops.
11. Heavy external traffic may starve/defer collection without degrading proxy
    response.
12. Invalid/interrupted profile updates roll back and activation is atomic.
13. New semantic sensors from a newer profile remain interpretable with old
    schema/history.
14. Reboot with a valid profile resumes collection only after required physical
    identity validation.
15. Indefinite cloud disconnection leaves proxy and local history healthy.
16. Cloud reconnection resumes from the last acknowledged history cursor.
17. Cloud synchronization causes no additional battery reads when observations
    already exist.
18. A slow cloud consumer cannot grow RAM without bound or block ring rollover.
19. Ring overwrite beyond a cloud cursor produces an explicit synchronization
    gap.
20. Live-cloud backpressure does not affect foreground Modbus latency.
21. Cloud registration identity remains distinct from Bridge identity, battery
    identity, and history epoch.
22. Cloud-originated battery operations cannot bypass transaction arbitration.

Portable tests should cover profile/identity normalization, validation,
transactional state changes, candidate selection, ambiguity, route changes,
and epoch rules. Real mDNS, subnet behavior, flash persistence, FreeRTOS
arbitration, and network failure recovery require ESP-IDF/hardware validation.

## Security boundaries

- Profiles are untrusted declarative input even when delivered through an
  authenticated transport; validate bounds and allowed operations before
  persistence and activation.
- Management operations require a future local trust, pairing, authentication,
  and authorization design.
- Rediscovery sends only bounded read-only identity probes on the local subnet.
- Stable physical identifiers may be sensitive and should not automatically be
  exposed outside trusted local management or explicitly authorized cloud
  registration.
- Future cloud uses authenticated encrypted outbound transport and unique,
  rotatable credentials; no universal credential or public port 502.
- Remote battery control, if ever supported, is a separate security milestone
  with authorization, audit, rate, conflict, and replay requirements.

## Recommended implementation sequence

The detailed cross-subsystem order is maintained in
[history-architecture.md](history-architecture.md#recommended-implementation-sequence).
In brief: establish profile/schema validation and foreground observation first;
prove RAM-only freshness/arbitration behavior; then add provisioning and
APEXpulse integration, physical identity and rediscovery, time and durable
storage, hardware fault/soak validation, and only afterward optional cloud.

## Open questions

- Exact profile serialization and canonicalization format.
- Concrete Bridge management/profile-upload transport and API versioning.
- Maximum profile size, blocks, fields, identity-recipe work, and polling budget.
- Fallback/pause policy when no stable physical battery identity can be read.
- Exact rediscovery retry, scan rate, subnet bounds, and ambiguity policy.
- Local authorization/pairing requirements for profile installation and
  battery replacement confirmation.
- Profile signing, provenance, rollback, and trust policy.
- Validated identity recipes for Venus E Gen 1/2 and other models.
- Whether and how profile compatibility expresses firmware capability quirks
  without exact-version coupling.
- History-management/query transport and authorization.
- Cloud protocol, batch/acknowledgement format, and cursor persistence.
- Acceptable unsynchronized retention and cursor-expiry product behavior.
- Live cloud coalescing/backpressure policy.
- Bridge cloud credential provisioning, rotation, revocation, and transfer.
- User/account/site ownership and transfer model.
- Whether cloud-originated control will exist and, if so, its priority and
  conflict semantics.
