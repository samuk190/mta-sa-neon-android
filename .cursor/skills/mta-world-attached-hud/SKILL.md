---
name: mta-world-attached-hud
description: >-
  Use when implementing or fixing world-attached 3D-to-2D HUD elements on MTA
  Neon Android (player nametags, 3D world labels, floating health/armor bars,
  target markers, vehicle labels) or debugging HUD drift when moving or turning
  the camera.
---

# World-Attached 3D-to-2D HUD on MTA Neon Android

## Why `MtaDxView` Always Drifts for World-Attached HUD

On Android, `MtaDxView` is an Android `View` Canvas overlay drawn on a separate
surface and thread from GTA SA's OpenGL `GLSurfaceView`:

1. `MainThread` renders 3D GTA into `GLSurfaceView` and calls `eglSwapBuffers()`.
2. `mta-net` wakes up asynchronously (~16 ms), reads a cached view matrix and ped
   pose, serializes DX text commands, and posts via JNI `runOnUiThread(...)`.
3. Android UI thread invalidates `MtaDxView`, waits for the next Choreographer
   VSync, and SurfaceFlinger composites `MtaDxView` **2–4 frames (33–70 ms)
   behind** `GLSurfaceView`.

Even if `TheCamera + 0xA10` (`m_mViewMatrix`) is sampled immediately after
`DoGameState()`, two separate surfaces composited on different VSync timestamps
will **always** visibly detach and trail behind 3D entities whenever the camera
turns or the player moves.

## How Desktop MTA Neon Does It

Reference: `mta_neon_source` / `neon-open-transport`:

- `Client/mods/deathmatch/logic/CNametags.cpp:48-375` (`CNametags::DoPulse`,
  `DrawTagForPlayer`): runs inside `CClientGame::DoPulsePostFrame` on the same
  Direct3D thread and backbuffer right before `Present()`.
- `CNametags.cpp:244-249`: reads `pPlayer->GetBonePosition(BONE_PELVIS, vecPosition)`,
  adds `vecPosition.fZ += 0.3f`, and projects with `CGraphics::CalcScreenCoors`
  (`Client/core/Graphics/CGraphics.cpp:649-669`).
- Because 3D peds and 2D nametags are drawn into the **exact same backbuffer**
  before `Present()`, there is **0 frames of lag** and **0 pixels of drift**.

## The Definitive Android Rule

1. **Never render world-attached 3D-to-2D HUD on `MtaDxView`.** Use `MtaDxView`
   only for screen-space UI (menus, login panels, static HUD, chat, Lua `dxDraw*`
   that scripts control directly).
2. **Publish metadata from `mta-net`, project & draw on `MainThread` inside
   `CHud::Draw`.**
   - `LuaPedApi` (or another script module on `mta-net`) filters elements and
     publishes lightweight metadata (element ID, text, color, health/armor) via
     a mutex-guarded snapshot (`Game::SetPlayerNametags`).
   - `GameEngine.cpp` hooks `_ZN4CHud4DrawEv` (`libGTASA.so` 2.10 arm64
     `R_AARCH64_JUMP_SLOT` at `0x845ec8`, called from `Render2dStuff` at
     `0x4d8a2c`) via `BindImports`.
   - At that exact point in `Render2dStuff`, 3D rendering is finished, 2D
     RenderWare states (`ZTEST=0`, `ZWRITE=0`, `VERTEXALPHA=1`, alpha blend)
     are already configured, and `CTouchInterface::DrawAll` + `CFont::RenderFontBuffer`
     run immediately afterward into the **exact same GL framebuffer** before
     `eglSwapBuffers`.
3. **Read live bone position and project with GTA's own `CSprite::CalcScreenCoors`.**
   - `CPed::GetTransformedBonePosition` (`_ZN4CPed26GetTransformedBonePositionER5RwV3djb`):
     check `rawPed + 0x20` (`m_pRwObject`) and `rawPed + 0x18` (`m_matrix`) are
     non-null before calling; pass `boneId = 2` (`BONE_PELVIS`, not `1` which is
     `BONE_PELVIS1`), `updateSkinBones = false`, guard that the returned bone is
     within 3 m of `ReadBodyPos(ped)` (in case `RpHAnim` is uninitialized and
     leaves `(0,0,0)`), then `z += 0.3f`. Fall back to `ReadBodyPos` otherwise.
   - `CSprite::CalcScreenCoors` (`_ZN7CSprite15CalcScreenCoorsERK5RwV3dPS0_PfS4_bb`,
     `0x6e9df8`): uses live `TheCamera + 0xA10` and `RsGlobal.maximumWidth/Height`
     (`RsGlobal` + `0x8` / `+0xC`), eliminating any aspect-ratio, cutout, or
     viewport mismatch. Pass `w = nullptr, h = nullptr, checkMaxVisible = false,
     checkMinVisible = false` and apply desktop's bounds (`z > 0.1f && z < 45.0f`,
     50 px screen margin).

## Verified `libGTASA.so` 2.10 ARM64 ABIs (Do Not Guess!)

Always verify against disassembly before calling GTA 2D functions:

- **`CRGBA` is passed by pointer (`x0`) in `CFont::SetColor` and `CFont::SetDropColor`!**
  - `_ZN5CFont8SetColorE5CRGBA` (`0x6cee0c`) and `_ZN5CFont12SetDropColorE5CRGBA`
    (`0x6cf0f0`) both load `ldrb w9, [x0]`, `[x0, #1]`, `[x0, #2]`, `[x0, #3]`.
  - Passing `uint32_t` by value causes an immediate `SIGSEGV`. Always pass
    `const CRGBA*`.
- **`CRect` field order for `CSprite2d::DrawRect`:**
  - `_ZN9CSprite2d8DrawRectERK5CRectRK5CRGBA` (`0x6ee91c`): `struct CRect { float left, bottom, right, top; };`
    where `top < bottom` in screen pixels (`y = 0` is top of screen).
- **`CFont::PrintString` takes UTF-16 (`uint16_t*`), not `char*`:**
  - `_ZN5CFont11PrintStringEffPt` (`0x6cdeb0`). Sanitize `~` to space so GXT
    color codes in player names cannot corrupt rendering.
- **`CFont::SetOrientation` (`_ZN5CFont14SetOrientationEh`, `0x6cf1dc`):**
  - `0` = `ALIGN_CENTER`, `1` = `ALIGN_LEFT`, `2` = `ALIGN_RIGHT`.
- **`CFont::SetScale` (`_ZN5CFont8SetScaleEf`, `0x6cefbc`):**
  - Single `float` argument (auto-scales X by aspect ratio); scale proportionally
    to `RsGlobal.maximumHeight / 720.0f`.
- **Always flush & reset:** call `CFont::RenderFontBuffer()` (`_ZN5CFont16RenderFontBufferEv`)
  and `CFont::SetDropShadowPosition(0)` before returning from the hook.
