# MTA Neon Desktop vs. Android Port — Investigative Discrepancy Report

- **Android repo audited:** `/home/samuel/projects/mta-sa-contribution` (`HEAD` `fecc2dd`)
- **Desktop reference audited:** `/home/samuel/projects/neon-open-transport` (`HEAD` `e448d8098`)
- **Scope:** Wire protocol, bitstream structures, packet handlers, RPCs, entity lifecycle, ped/player/vehicle/weapon/projectile sync, `libGTASA.so` hooks, world streaming, shaders/models/IFP/radar, Lua VM isolation/API/events/OOP/files/browser, DX2D/3D/CEGUI/HUD, camera, audio/voice, input/controls, and transport/anti-cheat/lifecycle.

---

## 1. Executive Summary & Why `docs/PARITY_MATRIX.md` Reports "100.0%"

Although `docs/PARITY_MATRIX.md:10-22` reports **100.0%** across all tracked categories (`1581/1581` Lua functions, `63/63` OOP classes, `144/144` events, `62/62` inbound packets, `31/31` outbound packets, `224/224` RPCs, `17/17` entity types), that metric measures **symbol presence rather than behavioral equivalence**:

1. **Broken/partial functions are counted as "Implemented":** `tools/parity_matrix.py:208-218, 295-312, 485-528` marks a C++ binding as a "stub" only if *every* statement in its body matches `C_STUB_STATEMENTS` (`lua_pushnil`, boolean constants, empty strings). Any function that checks arguments, updates an in-memory map, logs `DIAG`, or returns a hardcoded string (e.g., `l_getPedMoveState` returning `"stand"` at `app/src/main/cpp/shared/LuaVMStub.cpp:1507-1510`) counts as 100% implemented.
2. **Dead event emitters are counted as "Fired":** `PARITY_MATRIX.md` counts every `"onClient*"` string literal inside `app/src/main/cpp/` even when the C++ helper wrapping it has **zero callers** (e.g., `ActiveVmOnPedStep`, `ActiveVmOnVehicleCollision`, `ActiveVmOnVehicleWeaponHit`, `ActiveVmOnPlayerTarget`, `ActiveVmOnPlayerStunt`, `ActiveVmOnNativeDamageAttempt`, `ActiveVmOnPedChoke`, `ActiveVmOnPlayerStealthKill`, `ActiveVmOnHitByWaterCannon`, `ActiveVmOnPedNativeBikeJackAttempt`, `ActiveVmOnPedCarryStateChange`).
3. **Outdated desktop baseline in the generator:** `docs/PARITY_MATRIX.md:3-5` defaults `--desktop` to `/home/samuel/projects/world-rpg-br-en-eu/mta_neon_source` rather than the newer `/home/samuel/projects/neon-open-transport` (`e448d8098`, which includes updated water flags, QUIC transport, `0x003D` bitstream features, and `Release189` protocol updates).

Across the codebase, there are **critical wire-format bugs**, **active math/native-ABI mismatches**, **over 266 state-only/no-op Lua APIs**, **dozens of unhooked `libGTASA.so` gameplay callbacks**, **50+ state-only RPCs** (many where `WorldNative` hooks already exist), and major **Lua VM, rendering, input, audio, and security divergences**.

---

## 2. Highest-Severity Bugs (Wire Corruptions, Broken Logic, & Silent Failures)

| Severity | Area | Bug / Mismatch | Android Location | Desktop Reference |
|---|---|---|---|---|
| **Critical** | `ENTITY_ADD` Custom Data | **Swapped Lua argument type IDs:** Android treats `kind == 9` as `LUA_TSTRING_LONG` (with 4-byte compressed len + byte-align + skip) and `kind == 10` as `LUA_TTABLEREF` (4-byte compressed ref). On Desktop, **`LUA_TTABLEREF = 9`** and **`LUA_TSTRING_LONG = 10`**. Any `ENTITY_ADD` custom data containing a cyclic/shared table ref (`9`) or long string (`10`) misaligns and corrupts the bitstream. | `shared/entity/EntityAddCore.cpp:49-56, 68-71` | `Client/mods/deathmatch/logic/lua/CLuaArgument.h:25-26`, `CLuaArgument.cpp:544-615` |
| **Critical** | OOP `Matrix` Math | **`Matrix.setRotation` / `Matrix(..., rot)` uses the wrong Euler convention & sign:** computes `R_z * R_x * R_y`-like rows (`m._r = (cz*cy - sz*sx*sy, ...)`), whereas Desktop `CMatrix::SetRotation` uses `R_z * R_y * R_x` with negated X/Y (`vRight = (cy*cz, cy*sz, -sy)`). Multi-axis rotations produce wrong transform matrices and `Matrix:getRotation()` disagrees with `CMatrix::GetRotation`. | `shared/LuaOopApi.cpp:327-336, 399-406` | `Shared/sdk/CMatrix.h:225-279` |
| **Critical** | Weapon Properties | **Property name mismatch silently drops native writes:** `LuaWeaponApi.cpp` passes `"firing_speed"` and `"required_skill_level"` to `WorldNative::SetWeaponProperty`, but `WorldNativeHooks.cpp` checks `"speed"` and `"req_stat_level"`. Both properties never mutate GTA `CWeaponInfo`. | `shared/LuaWeaponApi.cpp:127, 147, 274` vs `gtasa/WorldNativeHooks.cpp:2640, 2652` | `CStaticFunctionDefinitions.cpp` / `CWeaponStat.cpp` |
| **Critical** | RPC `107` `SET_CONTROL_STATE` | **Local player check fails:** `PedSetServerControlState` calls `Game::SetOwnedPedControl` only if `ElementKindName(id) == "ped"`, while `ServerWorld::LocalPlayer()` has kind `"player"`, so server `setPedControlState` / `setControlState` never drives the local ped. | `shared/LuaPedApi.cpp:5069-5078`, `shared/ServerRpc.cpp:519-527` | `CInputRPCs.cpp:220-239` |
| **Critical** | Ped Native Hooks | **Broken fighting-style & restore-head behavior:** `NativeSetPedFightingStyle` unconditionally zeroes `m_nAllowedAttackMoves` (`+0x8FE = 0`), whereas Desktop `CPedSA::SetFightingStyle` (`styleExtra = 6`) ORs `(1 << (styleExtra - 1))` (`0x20`) into `bFightingStyleExtra` so combo attacks actually unlock. `NativeSetPedHeadless` calls `RemoveBodyPart(ped, 3, 0)` only when enabling headless and only clears `bRemoveHead` (`0x8000`) in `+0x584` when disabling instead of calling Desktop's `RemoveBodyPart((bHeadless) ? 2 : 1, 0)` restoration path (`CClientPed::SetHeadless`). Note also that `RpcSetPedFightingStyle` and `RpcSetPedHeadless` don't call these `WorldNative` setters at all. | `gtasa/WorldNativeHooks.cpp:1475-1529`, `shared/LuaPedApi.cpp:5019-5047` | `Client/game_sa/CPedSA.cpp:850-860, 871-876`, `CClientPed.cpp:9350-9356` |
| **Critical** | Lua Sandbox (`load`) | **`load()` bypasses resource environment on Lua 5.3:** `LuaVmSet::LoadScriptChunk` only inherits the caller's environment on Lua 5.1 (`Is51(L)`). Lua 5.3 chunks fall back to shared global `_G`, leaking resource state across resources. | `shared/LuaVmSet.cpp:208-237` | `CLuaMain.cpp` (1 VM per resource) |
| **Critical** | World Shaders | **`engineApplyShaderToWorldTexture` is non-functional on 3D geometry:** `InstallWorldShaderHook` only `dlsym`-probes `emu_glDrawElements` and `emu_TextureSet` and sets `SetNativeDrawHookInstalled(false)`. World shaders never execute on GTA world/vehicle/ped geometry and `engineGetVisibleTextureNames` always returns `{}`. | `gtasa/WorldShaderHook.cpp:12-28`, `shared/EngineAssets.cpp:1178-1249` | `CGraphics` / `CRenderItemManager.TextureReplace.cpp` |
| **High** | Outbound PureSync Camera | **Broken `WriteCameraOrientation`:** reuses `GetCameraRotation()` yaw as `camZ`, hardcodes pitch `camX = 128`, relative mode `0`, and 3-bit offsets **`4, 4, 4`** (introducing a fixed `+0.57m` offset bias instead of `0`). | `net/NeonJoinProtocol.cpp:685-694` | `CNetAPI.cpp:1023-1114` |
| **High** | Outbound Vehicle Damage | **`SendVehicleDamageSync` is dead & wrong:** has **0 callers** and unconditionally writes `true` + state for every part instead of Desktop's per-part `bChanged[i]` dirty delta bits. | `shared/CorePackets.cpp:1992-2015` | `SyncStructures.h:1683-1738` |
| **High** | Cursor / Click Raycasts | **`getCursorPosition`, `onClientClick`, `onClientDoubleClick`, `onClientCursorMove` push player coords & `clickedElement = false`:** no screen-to-world camera raycast (`CWorld::ProcessLineOfSight` from screen cursor) is performed. | `shared/LuaVMStub.cpp:1096-1109, 3281-3385` | `CLuaFunctionDefs.GUI.cpp`, `CClientGame.cpp:6660-6812` |
| **High** | CEGUI Gridlist | **`gui-gridlist` hard-caps rendering at 8 rows** (`row < 8`) and ignores vertical/horizontal scroll offsets completely. | `shared/LuaGuiApi.cpp:820-850` | `CGUIGridList_Impl` |
| **High** | Vehicle Streaming | **Vehicles are never filtered or hidden by `dimension` or `interior`:** unlike peds and objects, vehicles remain visible across dimensions and interiors. | `gtasa/GameEngine.cpp:5379-5517`, `shared/LuaFieldApi.cpp:654` | `CClientVehicle.cpp` / `CClientStreamElement` |
| **High** | Bullet Sync & `SYNC_SETTINGS` | **`SYNC_SETTINGS` stores flags and never applies them** (`vehExtrapolate*`, `fastSprintFix`, `badDrivebyHitboxFix`, `shotgunDamageFix`, `useAltPulseOrder`, `allowMultiCommandHandlers`); `ReadPlayerBulletSync` hardcodes `22..34` instead of using the server's bullet-sync weapon bitmask. | `shared/CombatSync.cpp:105-206`, `shared/PacketHandler.cpp:1447-1477` | `CPacketHandler.cpp:5854-5891` |

---

## 3. Networking, Bitstream (`0x0030` vs `0x003D`), Packets, & `ENTITY_ADD`

### 3.1 Bitstream Version Pinning & Transport Gaps
- **Bitstream pinned to `0x0030` vs Desktop `0x003D`** (`Shared/sdk/net/bitstream.h:117-130`):
  - Missing `0x31` `15.10` (`25`-bit) extended XY world coordinates (`SWorldPositionSync`).
  - Missing `0x32` `Glitch_FastWeaponStrafe` bit in `MAP_INFO`.
  - Missing `0x33`/`0x34` `ServerModelRegistry` handling (`ALLOCATE_SERVER_MODEL` / `FREE_SERVER_MODEL` are broken stubs in `ServerRpc.cpp:1178-1197`).
  - Missing `0x3C` `SNativeTaskLocomotionSync` in on-foot pure sync (`NeonJoinProtocol.cpp:607-613`).
  - Missing `0x3D` `SNativeTaskWeaponPresentationSync` / `SNativeTaskAnimationPresentationSync`.
  - Note: `EntityAddCore.cpp:240-265` accepts a `currentWaterFlags` toggle for the `e448d8098` water `shallow` + `visible` wire layout, whereas legacy `0x0030` assumes single-bit flags unless explicitly flagged.
- **Unwired / Dead Outbound Packet Senders (`shared/CorePackets.cpp`):**
  - `SendVehicleDamageSync` (`1992-2015`): 0 callers; writes `true` for every part rather than delta bits.
  - `SendCameraSync` (`2035-2056`): 0 callers; camera sync is never sent upstream during gameplay.
  - `SendObjectSync` (`2058-2093`): 0 callers; only encodes a single object (Desktop batches multiple dynamic objects and includes linear/angular velocity).
  - `SendWeaponBulletSync` (`2218-2249`): 0 callers in `app/src/main/cpp`.

### 3.2 Outbound Player, Vehicle, Ped, & Weapon Sync Divergences (`net/NeonJoinProtocol.cpp`, `shared/VehicleSync.cpp`)
- **`WritePlayerPuresync` (`NeonJoinProtocol.cpp:502-731` vs `CNetAPI.cpp:1116-1304`):**
  - `SFloatSync<14,10>` clamps *after* `* 1024` (max `+8191.999` vs Desktop `+8191.0`) and does **not** clamp Z to `[-99999, 99999]`.
  - `SPlayerPuresyncFlags`: `bIsOnGround` is hardcoded **`true`**; `bHasContact`, `bWearsGoogles`, `bStealthAiming`, `animInterrupted`, and `hangingDuringClimb` are hardcoded **`false`**; no contact-relative position (`pContactEntity`).
  - `SFullKeysyncSync`: `LeftShoulder1`, `ButtonTriangle`, and `PedWalk` are always `false`; optional analog square/cross presence bits are always written as `0` (`false`).
  - Camera orientation (`685-694`): yaw reuses `GetCameraRotation()`, pitch is fixed at `128`, relative mode fixed `0`, and 3-bit offsets fixed `4, 4, 4`.
- **`WriteVehiclePuresync` (`NeonJoinProtocol.cpp:230-303`, `VehicleSync.cpp:448-563` vs `CNetAPI.cpp`):**
  - Rejects trains (`IsTrainModel` falls back to on-foot `PLAYER_PURESYNC` 32).
  - Does not resolve custom vehicle model IDs to parent GTA model IDs.
  - Hardcodes `hasTrailer = false` (no trailer chain written).
  - Hardcodes `wearingGoggles`, `isOnGround`, `inWater`, and `heliSearchLightOn` to `false`.
  - `SDoorOpenRatioSync` (`SyncStructures.h:1445-1467`) omits `preserveGreaterThanMin = true` on quantized ratios.
  - Aircraft camera orientation pitch/offsets hardcoded.
- **`WriteKeysync` (`NeonJoinProtocol.cpp:332-389, 736-814`, `VehicleSync.cpp:567-618` vs `CNetAPI.cpp:462-547, 729-828`):**
  - Driver keysync hardcodes `isDucked = false`, `isChoking = false`, and hydraulics right-stick `0, 0`.
  - Missing analog/aim/camera-orbit triggers and `LeftShoulder1`/`ButtonTriangle`/`PedWalk`.
- **`WritePedSync` (`NeonJoinProtocol.cpp:823-990` vs `CPedSync.cpp:125-165, 733-767, 924-1133`):**
  - Hardcodes `onFire`, `inWater`, `reloading`, and `cameraRotation` (`flags2 & 0x01/0x02/0x04/0x08`) to `false`/`0`, and skips empty `PED_SYNC` pulses.
- **`WriteUnoccupiedVehicleSync` (`NeonJoinProtocol.cpp:1000-1100` vs `CUnoccupiedVehicleSync.cpp`):**
  - Omits boat `1.2f` Z tolerance, `SyncDamageModel`, exiting-vehicle grace window, and hardcodes `derailed=false`, `inWater=false`, `hasTrailer=false`.
- **`VehicleInOut` (`NeonJoinProtocol.cpp:1108-1154, 1613-1666` vs `CPacketHandler.cpp:1804-2310`):**
  - Sends `bIsOnWater = 0` and `door = min(seat, 3)` on `REQUEST_IN`; omits 2-bit exit door on `REQUEST_OUT`; never sends `NOTIFY_IN_ABORT` (`2`) or `NOTIFY_FELL_OFF` (`8`); sends closed door ratio and `alreadyStartedJacking = false` on `NOTIFY_JACK_ABORT` (`5`).
- **`SendWeaponSwitch` (`NeonJoinProtocol.cpp:482-491`):**
  - Returns early when unarmed instead of sending `PLAYER_WEAPON` slot `0` + `bClearedWeapon`.

### 3.3 Inbound Packet & `ENTITY_ADD` Discards / Divergences
- **`ENTITY_ADD` (`shared/entity/EntityAddCore.cpp`, `EntityAddObject.cpp`, `EntityAddOther.cpp`, `shared/ServerWorld.cpp`):**
  - Swapped `LUA_TTABLEREF` (`9`) vs `LUA_TSTRING_LONG` (`10`) in `EntityAddCore.cpp:49-71`.
  - `ReadLuaValue` discards strings `> 512` bytes and ignores decoded tables/table-refs (`EntityAddCore.cpp`).
  - `common.parent` and `common.callProp` are parsed and ignored; `ServerWorld::OnEntityAdd` prematurely fires `onClientElementDataChange` during initial `ENTITY_ADD`.
  - `EntityAddObject.cpp`: `SkipPositionRotationAnimation` parses and **discards** moving object animations (`CPositionRotationAnimation`); `PublishServerObjects` discards `breakable`, `broken`, `respawnEnabled`, and `lowLodId`.
  - `EntityAddOther.cpp`: `PATH_NODE` discards `rx, ry, rz, time, style, nextNode`; `COLSHAPE` zeros `z` on 2D shapes.
  - `BUILDING` (`EntityAddCore.cpp:292-321`): stores metadata only with `DIAG` (`CClientBuilding` creation and `ResolveModelID` unhooked).
- **`PLAYER_LIST` (`ServerWorld.cpp:1911-2125`):**
  - Hard-caps reading at `64` spawned players (`players < 64`).
  - Reads and **discards** `team`, `ucFightingStyle` (only parsed, never applied to ped), `alpha`, `moveAnim`, nametag text/color/showing, `jetpack`/`headless`/`frozen`, and the `animation` block (`DIAG` only).
  - Dead spawned players (`flags & 0x80`) do not get `LockHealth(0)` / `LockArmor(0)`.
- **`PLAYER_QUIT` (`ServerWorld.cpp:1828-1851`):** does not remove quitting player from `team->players`, causing stale entries in `CopyTeam` / `getPlayersInTeam`.
- **`ENTITY_REMOVE` (`ServerWorld.cpp:1535-1575`):** does not recursively destroy client-created children attached to removed server elements.
- **`PLAYER_PURESYNC` (`PacketHandler.cpp:1038-1161`, `GameEngine.cpp:5203-5254`):** discards goggles, stealth-aim, reload, and climb flags; skips `CPhysical::SetMoveSpeed` when velocity is zero; non-`serverPed` path uses a hardcoded `0.35f` position lerp.
- **`PLAYER_VEHICLE_PURESYNC` (`VehicleSync.cpp:620-671`, `RemoteVehicle.cpp:115-174`, `LuaVehicleApi.cpp:4255-4302`):** discards driver keys/look bits and passenger health/armor/weapon/aim; `VehicleApplyOccupiedSync` only pushes `sirensOn` natively (`smokeTrail`, `landingGearDown`, `derailed`, train speed/track/pos, turret, adjustable, door ratios, and damage parts are stored in `g_vehicleFlags` only).
- **`CHAT_ECHO` (`PacketHandler.cpp:169-182, 1978-2013`, `LuaVMStub.cpp:3203-3218`):** parses and **discards** `speaker`, `messageType`, and `colorCoded`, always firing `onClientChatMessage` on `root` with `messageType = 0`.
- **`PLAYER_CHANGE_NICK` (`CorePackets.cpp:1138-1165`):** pushes `""` instead of `false` when old nick is empty and skips updating nick CVar.
- **`MAP_INFO` (`CorePackets.cpp:1518-1842`):** discards `bShowNametags` and `bShowRadar` bits; omits `bFastWeaponStrafe` (`>=0x0032`); applies most world flags only to Lua state maps.
- **`PED_TASK` (`CorePackets.cpp:1068-1098`):** logs `DIAG` (`BeHit` unhooked) and wrongly fires `onClientPlayerTask` on `LocalPlayer`.
- **`PACKET_ID_WEAPON_BULLETSYNC` (`PacketHandler.cpp:1447-1477`):** fires `onClientWeaponFire` with dummy arguments (`nil`, `0,0,1`, `0`, `0.0`, `0`) without running raycast hit detection.
- **`LATENT_TRANSFER` (`CorePackets.cpp:931-1065`):** uses a single global `g_latentRx`, does not check if `resourceNetId` is still running before dispatching, and drops non-`PACKET` categories.
- **`SERVER_DISCONNECTED` (`CorePackets.cpp:1456-1490`):** post-join disconnect only writes chat + stores `g_lastDisconnect` without closing network or resetting mod state; `INVALID_PASSWORD` lacks password retry UI.

---

## 4. Server-to-Client RPCs (`0..224`, `shared/ServerRpc.cpp`)

1. **No-op / broken ID / `DIAG`-only RPCs:**
   - `0` (`DONT_USE_0`), `108` (`FORCE_RECONNECT`), `138` (`TOGGLE_DEBUGGER`), `174` (`TAKE_PLAYER_SCREEN_SHOT`), `206` (`SET_DISCORD_JOIN_PARAMETERS`), `220` (`SET_WORLD_SEABED_OUTER_BOUNDARY`), `224` (`TOGGLE_DEVTOOLS`).
   - `221` (`ALLOCATE_SERVER_MODEL` at `ServerRpc.cpp:1178-1190`): only handles object allocation and **discards both `logicalId` and the allocated native ID** (never maps logical -> native).
   - `222` (`FREE_SERVER_MODEL` at `1192-1196`): passes `logicalId` directly to `NativeFreeModel` instead of looking up the mapped native ID.
2. **Thread ordering discrepancy (`ServerRpc.cpp:1280-1465` vs `1213-1277`):**
   - Ped RPCs (`GivePedJetpack`, `SetPedFightingStyle`, etc.) enqueue onto the VM thread via `Enqueue(...)`, whereas most Vehicle RPCs (`SetVehicleSireneOn`, `SetVehicleDamageState`, `SetVehicleDoorOpenRatio`, `SetVehiclePlateText`, `FixVehicle`, `BlowVehicle`, etc.) run **directly on the net thread** inside `HandleElementExtended`.
3. **50+ State-Only RPCs (many despite `WorldNative` setters already existing in `WorldNativeHooks.cpp`):**
   - **Ped (`LuaPedApi.cpp:4991-5096`):** `27/28` (`GIVE/REMOVE_PED_JETPACK`), `30` (`SET_PED_GRAVITY`), `31` (`SET_PED_CHOKING`), `32` (`SET_PED_FIGHTING_STYLE` — doesn't call `WorldNative::SetPedFightingStyle`), `33` (`SET_PED_MOVE_ANIM` — doesn't call `WorldNative::SetPedWalkingStyle`), `40` (`SET_PED_HEADLESS` — doesn't call `WorldNative::SetPedHeadless`), `42` (`RELOAD_PED_WEAPON` — only fires event, no reload task), `107` (`SET_CONTROL_STATE` — broken `"ped"` vs `"player"` check).
   - **Vehicle (`LuaVehicleApi.cpp:3889-4176`):** `48` (`SET_VEHICLE_COLOR` only queues for `VehiclePaint::Track`), `50..53`, `55` (`ADD_ALL_VEHICLE_UPGRADES` only installs nitro `1010`), `57` (`SET_VEHICLE_DAMAGE_STATE` — discards `spawnFlyingComponent`/`breakGlass` and doesn't call `WorldNative::SetVehicle*State`), `58` (`SET_VEHICLE_OVERRIDE_LIGHTS`), `60` (`SET_VEHICLE_DIRT_LEVEL`), `61` (`SET_VEHICLE_DAMAGE_PROOF`), `62` (`SET_VEHICLE_PAINTJOB`), `63`, `64` (`SET_VEHICLE_WHEEL_STATES`), `66..69` (`SET_TRAIN_*`), `70` (`SET_TAXI_LIGHT_ON`), `71` (`SET_VEHICLE_HEADLIGHT_COLOR`), `72` (`SET_VEHICLE_DOOR_OPEN_RATIO` — discards `timeMs`, doesn't call native), `134..137` (`*VEHICLE_HANDLING*`), `146` (`SET_VEHICLE_TURRET_POSITION`), `170` (`SET_VEHICLE_VARIANT`), `176..178` (`*VEHICLE_SIRENS`), `194` (`SET_VEHICLE_PLATE_TEXT`), `196..197` (`SET_TRAIN_TRACK/POSITION`), `217` (`SPAWN_VEHICLE_FLYING_COMPONENT` discards `removalTime`).
   - **World / Water / Object / Misc:** `139..143` (`SET/RESET_*WATER_LEVEL` — `141`/`142` omit `WorldNative::SetWorldWaterLevel`), `120` (`SET_GRAVITY`), `128`, `131` (`SET_TRAFFIC_LIGHT_STATE`), `144`, `145`, `149`, `153`, `155`, `168`, `180`, `191`, `212`, `216`, `209/211/214/215/223` (`BREAK_OBJECT` doesn't call `WorldObjects::BreakObject`/`WorldNative::BreakObject`), `101..104` (`BIND_KEY`/`COMMAND` — `KeyBindsServerFire` skips all `bind.control` bindings).

---

## 5. Gameplay: Players, Peds, Vehicles, Weapons, Combat, & Native Hooks

### 5.1 Missing `libGTASA.so` Gameplay Hooks (`gtasa/GameEngine.cpp`, `gtasa/WorldNativeHooks.cpp`, `gtasa/PlayerPedPort.cpp`)
- **No vehicle damage/collision/weapon-hit hooks:** no `CVehicle` damage hook (`onClientVehicleDamage`), no `VehicleCollision` hook (`onClientVehicleCollision` / `PACKET_ID_VEHICLE_PUSH_SYNC`), no `VehicleWeaponHit` hook (`onClientVehicleWeaponHit` / `onClientPlayerHitByWaterCannon`).
- **No ped footstep / heli-kill / stealth-kill / native damage hooks:** `CPed::DoFootLanded` (`onClientPedStep`), `CHeli::ProcessHeliKill` (`ActiveVmOnHeliKilled` only called via `PacketHandler.cpp:785`), stealth-kill hook (`onClientPlayerStealthKill`), `onClientPlayerDamage` / `onClientPedDamage` native damage-attempt hooks, and local `CExplosion::AddExplosion` / `CProjectileInfo::AddProjectile` hooks are absent.
- **No remote melee attack animation trigger (`RemoteCombat::StartRemoteMelee` missing):** remote punches/melee rely only on keysync pad buttons rather than Desktop's `StartMeleeAttack`.
- **Legacy `EngineOffsets::forVersion("2.10")` (`GameEngine.cpp:8950-8985`):** 19 of 21 struct fields are zeroed (only usable via newer `PlayerPedPort` / `WorldNativeHooks` symbol/offset paths).

### 5.2 Ped & Player Discrepancies (`shared/LuaPedApi.cpp`, `shared/LuaFieldApi.cpp`, `gtasa/GameEngine.cpp`)
- **`ApplyPedSpawnRecord` (`GameEngine.cpp:3317-3400`):** leaves `hasJetpack`, `headless`, `moveAnim`, `weapons`, and `currentSlot` unapplied at entity spawn.
- **`setElementHealth` / `NoteLocalHealth` (`LuaFieldApi.cpp:701-726`, `GameEngine.cpp:6137-6147`):** clamps ped health to `200.f` rather than deriving max HP from `STAT_MAX_HEALTH` (stat `24`, `569..1000` -> `100..200`).
- **`setPedArmor` (`LuaPedApi.cpp:1710-1733`):** skips writing armor natively when `spawn.synced` is true.
- **`setPedFightingStyle` / `setPedWeaponSlot` / `getPedAnimation*`:**
  - `setPedFightingStyle` rejects players & server peds.
  - `setPedWeaponSlot` skips client `createPed` peds.
  - `getPedAnimation` (`LuaPedApi.cpp:2443-2450`) always returns `false`; `getPedAnimationProgress`/`Speed`/`Length` (`2461-2468`) always return `-1`; `setPedAnimation` discards `blend`/`restore`.
- **`l_getPedMoveState` (`LuaVMStub.cpp:1507-1510`):** always returns `"stand"`.
- **Unported ped vehicle & AI/task APIs:** `warpPedIntoVehicle`, `removePedFromVehicle`, `setPedEnterVehicle`, `setPedExitVehicle` (local/script state vs native tasks), and ~40 ped task/carry/noise/voice Lua APIs are state-only maps or `TaskFalse` stubs.

### 5.3 Vehicle & Weapon / Projectile Discrepancies (`shared/LuaVehicleApi.cpp`, `shared/LuaWeaponApi.cpp`, `shared/ProjectileEngine.cpp`)
- **`VehicleApplyEntityAdd` (`LuaVehicleApi.cpp:4179-4246`):** out of all decoded `VehicleSpawn` fields, only `sirensOn` and `engineOn` are applied natively to `CVehicle` (`GameEngine.cpp:2551-2664` also tracks paint colors, frozen, loadCollision, collisions, alpha, door lock, and nitro `1010`). Initial `paintjob`, `damage` states, non-nitro `upgrades`, `plate`, `overrideLights`, `landingGearDown`, `taxiLightOn`, `damageProof`, `doorRatios`, `handling`, `headlightColor`, and custom `sirens` remain unapplied natively.
- **Custom Weapons (`LuaWeaponApi.cpp:544-567`):** `createWeapon` allocates a tracked metadata struct with no GTA `CObject`/`CWeapon` entity.
- **`setWeaponProperty` / `getWeaponProperty` (`LuaWeaponApi.cpp:127, 147, 274` vs `WorldNativeHooks.cpp:2640, 2652`):** `"firing_speed"` and `"required_skill_level"` silently fail to hit `CWeaponInfo`.
- **Projectiles (`ProjectileEngine.cpp`):** ignores initial `rotation` and custom `model` overrides, lacks satchel `CorrectPhysics()` pulse & `Destroy(true)` detonation on creator leave, and omits X/Y rotation matrix inversion.

---

## 6. Entities, Streaming, World, Shaders, Models, IFP, & Sight

- **World Shaders (`WorldShaderHook.cpp:12-28`, `EngineAssets.cpp:1178-1249`):** `SetNativeDrawHookInstalled(false)` means `engineApplyShaderToWorldTexture` / `engineRemoveShaderFromWorldTexture` only track rules in C++; live GTA world/vehicle/ped textures are never substituted, and `engineGetVisibleTextureNames` always returns `{}`.
- **Models, TXD, IMG, IFP, & Clothing (`EngineAssets.cpp:945-1060`, `EngineModelLoader.cpp`):**
  - `engineRequestModel`: only allocates native GTA object IDs (`< 20000`); `"ped"` and `"vehicle"` fall back to virtual IDs (`AllocateVirtualModelId`).
  - `engineRequestTXD`: assigns virtual IDs `4000..4999` without allocating `CTxdStore` slots.
  - `engineImageLinkTXD`: loads TXD pointer without registering into `CTxdStore` / `CStreaming`.
  - `engineLoadIFP`: only supports `ANP2` / `ANP3` (`ANPK` v1 fails); `engineReplaceAnimation` hooks future animation starts (`CAnimManager`) but does not swap already-running animations on live peds.
  - `engineAddClothingTXD` & `engineAddClothingModel` immediately throw `luaL_error` (`EngineAssets.cpp:1031-1033`).
  - `engineReplaceEncryptedModel`, `engineGetModelTextures`, `engineSetPoolCapacity`, and `engineRestreamWorld` / `Model` always fail / return `false`.
- **Custom Radar Tiles (`EngineRenderer.cpp:220-311`, `PlayerMapView.java:359-377`):**
  - `engineGetRadarMapStats` hardcodes `hooksInstalled = true`, `loadedTiles = registeredTiles`, `failedTiles = 0`, while `PlayerMapView.drawRadarTile` only paints flat tinted green rectangles instead of decoded TXD textures and GTA's native mini-map is untouched.
- **Dimension, Interior, Streaming, & World Elements (`LuaFieldApi.cpp:56, 650-666`, `LuaSpatialApi.cpp:346-353`, `WorldObjects.cpp`):**
  - `isElementStreamable` defaults to **`false`** (`LuaFieldApi.cpp:56`) vs Desktop `true`.
  - `isElementStreamedIn` returns `true` for streamed-out objects, markers, and pickups.
  - `onClientElementStreamIn` / `onClientElementStreamOut` only fire inside `setElementDimension`, never on distance-based streaming (`WorldObjects.cpp`, `GameEngine::ApplyRemotePeds`).
  - Marker hit/leave checks omit Desktop's `GetInterior()` guard (`LuaSpatialApi.cpp:346-353`).
  - Radar blips and point/search lights ignore dimension and interior.
  - `createMarker`, `createPickup`, `createWater`, `createBlip`, `createRadarArea`, `createBuilding`, `createEffect`, `createRope`, `createSearchLight`, `createBird`, `createFoliage`, and `createObjectBreakEffect` have **no GTA native world rendering** (only map/radar overlay markers or Lua state).
- **`processLineOfSight` & `processLineAgainstMesh` (`LuaSightApi.cpp:121-175`, `GameEngine.cpp:1935-1973`):**
  - Returns **11** values instead of Desktop's **26** (omits world/building/vehicle-part/tyre metadata).
  - Pushes raw `CColPoint::lightingB` integer byte instead of Desktop's float `GetLightingForTimeOfDay()`.
  - Mislabels argument 18 as `wantBuildings` vs Desktop `includeBuildingModels` semantics.
  - `processLineAgainstMesh` returns `false`.

---

## 7. Lua VM, Events, Element Data, OOP, Files, XML, & WebBrowser

### 7.1 Dual-VM Architecture & Sandbox Leaks (`shared/LuaVMStub.cpp:2594-2707`, `shared/LuaVmSet.cpp:88-260`)
- **2 Shared VMs vs 1 VM Per Resource:** Android shares one Lua `5.3` VM and one Lua `5.1` VM across all resources.
- **Missing per-resource environment globals:** `RunResourceJob` (`LuaVMStub.cpp:3160-3170`) sets `resourceRoot` in the env table, omitting Desktop's **`resource`**, **`resourceName`**, and **`guiRoot`**.
- **`load()` / `loadstring()` sandbox escape (`LuaVmSet.cpp:208-237`):** only sets caller `env` on Lua 5.1 (`neon_lua51_setfenv`); Lua 5.3 chunks inherit shared `_G`.
- **Cross-VM `Copy()` strips metatables (`LuaVmSet.cpp:88-143`):** passing `Vector2/3/4`, `Matrix`, `File`, `XML`, or `Timer` through `call()` or `OnPrimary<SetElementData>` strips their metatables across `5.1 <-> 5.3`.
- **Missing protections & libs:** no instruction-count infinite-loop debug hook (`CLuaMain.cpp:195-215`); `debug` table stripped to `debug.traceback` only; missing `coroutine_debug` and `inspect`; Lua 5.3 loads stock `lutf8lib.c` (lacking MTA's `utf8.sub`/`lower`/`upper`/`find`/`match`/`gsub`); `utfLen`/`utfSub`/`utfChar`/`utfCode` (`LuaUtilApi.cpp:296-449`) diverge from Desktop UTF-16 semantics.

### 7.2 Events, Element Data, & OOP (`LuaVMStub.cpp`, `LuaApiExtra.cpp`, `LuaOopApi.cpp`)
- **Event System Divergences:**
  - `addEventHandler` ignores `priority`.
  - **`this` and `eventName` globals are NEVER set** inside event callbacks.
  - `cancelEvent` accepts optional bool and returns `0` values instead of returning `bool`.
  - `ActiveVmOnServerEvent` and `RunResourceStop` overwrite `_G.source` without saving/restoring prior `_G.source`.
  - `triggerServerEvent`: does not block clientside elements, writes floats instead of doubles, and truncates strings at `65535` bytes; `triggerLatentServerEvent` transmits immediately and returns synthetic handle status.
  - **Dead / missing `onClient*` events:** >20 events are never triggered natively or sit inside 0-caller C++ emitters (`onClientPlayerDamage`, `onClientPedDamage`, `onClientVehicleDamage`, `onClientVehicleCollision`, `onClientVehicleWeaponHit`, `onClientPedStep`, `onClientPlayerTarget`, `onClientPlayerStuntStart`/`Finish`, `onClientNativeUI`, `onClientPaste`, `onClientPedChoke`, `onClientPlayerChoke`, `onClientPlayerStealthKill`, `onClientPlayerHitByWaterCannon`, `onClientPedHitByWaterCannon`, `onClientPedCarryStateChange`).
  - **Wrong event arg signatures:** `onClientPlayerWeaponReload` passes `(weapon, ammoInClip)` rather than Desktop's `(weapon, ammo, ammoInClip)`; `onClientNativeUI`, `onClientBrowserConsoleMessage`, `onClientChatMessage` (`type` hardcoded `0`), `onClientWeaponFire` (`BULLETSYNC` dummy args), and `onClientClick` (`clickedElement = false`, world coords = player coords) diverge from Desktop.
- **Element Data (`LuaApiExtra.cpp:386-481`):**
  - `setElementData` ignores arg 4 (`sync` — never sends `CUSTOM_DATA` packet to server!).
  - `getElementData` ignores arg 3 (`inherit` — never walks parent chain) and returns **`nil`** instead of **`false`** when a key is missing.
  - Setting a key to `nil` falls through to stale `ServerWorld::GetData` rather than treating client deletion/override cleanly.
  - Cross-VM (`5.1 -> 5.3`) table proxy copies break `lua_rawequal(old, new)`, causing spurious `onClientElementDataChange` fires when setting identical tables.
- **Query / Debug APIs:** `getElementsByType` ignores `startat` and only filters `streamedIn` for peds/players/vehicles; `addDebugHook` is unhooked; `getUserdataType` returns `"userdata"` or `false`.
- **OOP (`LuaOopApi.cpp`):**
  - Always installed globally instead of respecting `<oop>true</oop>`, and overrides global `type()` (returning `"table"` for `Vector*`/`File`/`XML`/`Timer`).
  - `unpackOopArgs` flattens `Vector*` values into scalars (breaking `el:setData("pos", Vector3(...))`).
  - `Matrix:setRotation` / `getRotation` math is wrong (`327-336, 399-406`).
  - `SVG` and `DxFont` inherit wrong base classes; `Resource("name")` fails (`Resource.create` missing); `.guiRoot` vs `.guiElement` property mismatch.

### 7.3 Files, XML, Remote Calls, & WebBrowser (`LuaFileApi.cpp`, `LuaXmlApi.cpp`, `ResourceFiles.cpp`, `LuaBrowserApi.cpp`, `BrowserEngine.java`, `RemoteCalls.cpp`)
- **No resource file sandboxing:** `LuaFileApi.cpp` resolves paths under one flat shared `files/lua/` tree across all resources instead of isolated per-resource cache directories (`mods/deathmatch/resources/<name>/`).
- **XML & `<config>` broken:** `LuaXmlApi.cpp` does not resolve inside resource caches (breaking `xmlLoadFile` & `getResourceConfig`), and `ResourceFiles.cpp:140` sets `autoDownload = (type == kResourceFileTypeClientScript)`, skipping `<config type="client">` downloads.
- **`fetchRemote` (`RemoteCalls.cpp`):** runs callbacks via `ActiveVmRunIn` instead of `ActiveVmRunAsOwner`, ignores `resource` parameter in `getRemoteRequests`, and leaks `postData`/`headers` globally across resources.
- **WebBrowser (`LuaBrowserApi.cpp`, `BrowserEngine.java:450-514`):**
  - Uses raw `luaL_ref` instead of `Vms::Ref` (corrupting Lua 5.1 callback refs).
  - Local browsers do not block external `http`/`https` URLs (`shouldOverrideUrlLoading` missing external block for `isLocal`) and check `local/` relative to the wrong root.
  - `setBrowserVolume`, `focusBrowser`, `setBrowserAjaxHandler`, and `toggleBrowserDevTools` are ignored/unwired; browser domain whitelist checks are not enforced on navigation or `fetchRemote`.

---

## 8. Rendering, DX2D/3D, CEGUI, HUD, Camera, Audio, Voice, Input, & Transport

### 8.1 DX2D/3D, Shaders, CEGUI, & HUD (`MtaDxView.java`, `LuaDxApi.cpp`, `LuaDx3DApi.cpp`, `DxShader.cpp`, `LuaGuiApi.cpp`)
- **Overlay latency & logical DPI:** `MtaDxView` draws onto an Android Canvas via an async thread hop (`mta-net` -> `runOnUiThread` -> Choreographer), lagging 1–3+ frames behind GTA's GL thread, while `guiGetScreenSize()` returns scaled logical units (`InterfaceScale`) instead of framebuffer pixels. (Nametags were moved into `CHud::Draw`, so nametags track 3D peds without lag, unlike DX/CEGUI.)
- **Blend mode & Aspect ratio:** `MtaDxView.setBlendMode` (`439-445`) treats `blend`, `add`, and `modulate_add` identically as `SRC_OVER` (only `overwrite` = mode `3` sets `PorterDuff.Mode.SRC`). `dxSetAspectRatioAdjustmentEnabled` only stores a bool with zero coordinate scaling.
- **ScreenSource & Pixel APIs (`MtaDxView.java:580-615`, `LuaDxApi.cpp`):** `dxCreateScreenSource`/`dxUpdateScreenSource` uses async `PixelCopy` on `SurfaceView` (captures GTA GL only, misses DX/CEGUI, ignores `resampleNow`). `dxGetTexturePixels`/`dxConvertPixels` cannot encode `"dds"` and rejects surface index `> 0`. `dxDrawMaterialPrimitive` requires API 29+ (`drawVertices`) and drops point/line topology.
- **2D `DxShader` (`DxShader.cpp`):** compiles via a 1x1 Pbuffer context + synchronous `glReadPixels` CPU readback per draw; rejects `#if`/`#ifdef`/`#include`, multi-pass techniques, custom blend/alpha-test/cull states, `overwrite` blend mode, and `DEPTHBUFFER` textures.
- **3D DX (`LuaDx3DApi.cpp`):** rejects `"prefx"` and `postGUI = true`; `dxDrawModel3D` rejects `lighting != 0` and all ped/vehicle models; `dxDrawLine3D` uses a single constant color across segments.
- **CEGUI (`LuaGuiApi.cpp:733-918`):** renders unskinned flat boxes without `CorrectEdges()` margins, draggable/resizable window chrome, or scrollpane scrollbar thumbs; `gui-gridlist` (`836`) caps at 8 rows and never scrolls; `gui-memo` ignores scroll/word-wrap; `gui-edit` lacks horizontal scrolling, text selection, and click-to-caret; checkboxes/radios omit `onClientGUIStateChanged`; `setTransferBoxVisible` does not toggle `MtaTransferBox`; `outputChatBox` ignores `colorCoded = false`; `SHOW_CHAT` ignores `inputBlocked`.

### 8.2 Camera (`LuaCameraApi.cpp`, `GameEngine.cpp`, `WorldNativeHooks.cpp`)
- `setCameraMatrix` hardcodes `up = {0,0,1}` (roll has no native camera tilt effect).
- `getCameraMatrix` returns stale cached `g_cam` values rather than reading `TheCamera` when attached to a target entity.
- `setCameraViewMode` clamps both vehicle and ped view modes to `0..2`.
- `setCameraTarget(x, y, z)` orbital aiming, `setCameraClip`, `setCameraAimDirection`, `setScriptCameraNearClip` (hook exists in `WorldNativeHooks`, unwired), and `requestFileCutscene` are ignored/unwired.

### 8.3 Audio & Voice (`LuaAudioApi.cpp`, `VoiceRuntime.cpp`, `VoiceAudioEngine.java`)
- **Audio (`LuaAudioApi.cpp`):**
  - Uses 64 Android `MediaPlayer` instances with hybrid linear/inverse distance attenuation (instead of Desktop BASS exponential rolloff), no Doppler shift, and no distance unload/stream resume.
  - `tempo`, `pitch`, and `speed` collapse into `setPlaybackParams().setSpeed()` (no pitch/tempo independence and no `reversed` playback).
  - All 9 BASS DSP effects (`setSoundEffectEnabled`), ID3/ICY `getSoundMetaTags` / `onClientSoundChangedMeta`, and `playSFX` (from GTA SFX archives) are stubs/state-only.
  - FFT/levels use `Visualizer` (`RECORD_AUDIO` permission required; mono `left == right`); `setWorldSoundEnabled` and `setAmbientSoundEnabled` are state-only; `setSoundSpeed`/`Properties`/`Effects`/`FFT`/`Level` fail when passed a `player` element.
- **Voice (`VoiceRuntime.cpp`, `VoiceAudioEngine.java`):** `setPlayerPan` is ineffective because `VoiceAudioEngine.writePlaybackPcm` outputs mono; lacks Speex preprocessor (AGC/denoise/VAD); returning `false` / `cancelEvent()` in `onClientPlayerVoiceStart` cannot cancel local mic transmission.

### 8.4 Input & Controls (`LuaKeyBindApi.cpp`, `LuaApiExtra.cpp`, `ControlMask.cpp`)
- **`bindKey` control binds never fire (`LuaKeyBindApi.cpp:616, 709-711`):** `KeyBindsCollect` and `KeyBindsServerFire` skip `if (bind.control)`, so binding a GTA control name (e.g. `"fire"`, `"jump"`, `"horn"`) never triggers client or server callbacks.
- **Incomplete `ControlMask` (`ControlMask.cpp:30-75`):** 10 of 44 GTA controls (`action`, `walk`, `vehicle_secondary_fire`, `vehicle_mouse_look`, `special_control_left/right/up/down`, `radio_user_track_skip`, `sub_mission`) are missing `CPad` GOT wrappers, and 19 of 21 MTA mod commands are state-only.
- **`getAnalogControlState` / `setAnalogControlState` (`LuaApiExtra.cpp:245-330`):** `setAnalogControlState` never writes to GTA `CPad`; `getAnalogControlState` always returns `0` for `vehicle_left/right` & `steer_*` and reads `keys.sprint`/`keys.jump` for `accelerate`/`brake_reverse`.

### 8.5 Transport, Anti-Cheat, Checksums, & Activity Lifecycle (`RakNetWrapper.cpp`, `AntiCheatValidator.cpp`, `Checksums.cpp`, `GameActivity.kt`)
- **Transport Stats & Timeouts (`RakNetWrapper.cpp:1185-1287`):** `GetPing()` and `GetNetworkStatistics()` skip `pImpl_->quic` (returning `0` on QUIC sessions); `SetTimeoutTime` is ignored for native UDP and QUIC.
- **Anti-Cheat (`AntiCheatValidator.cpp`):** class is **never instantiated or called anywhere**; `PACKET_ID_PLAYER_TRANSGRESSION` (91) and `DIAGNOSTIC` (92) are never transmitted.
- **Checksums & `.luac` Decryption (`LuaVmSet.cpp:211-223`, `Checksums.cpp`):** no persistent `resource-checksums-v2.bin` cache; `.luac` (`0x1B`/`0x1C`) chunks only decrypt when running under Unicorn `PcNetwork` (`netc.dll`), failing under native MTA UDP and QUIC.
- **Legacy Activity (`GameActivity.kt`):** does not call `nativeSetNetworkSerial` (random serial per run), `nativeSetPcNetwork`, `nativeSetNetcodeRelease`, or `nativeOnIdentityRequest`; pauses net/VM pulses in `onPause()`; omits `\x1F` structured disconnect splitting (`EngineHostActivity.java` handles the modern flow).
