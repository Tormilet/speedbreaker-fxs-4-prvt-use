# NFS MW 2005 cheat implementation research

Status: research only; this file does not enable cheats.

## PC-version reference globals (not yet mapped to the Xbox 360 XEX)

The NFSPluginSDK header and a separate PC reverse-engineering project corroborate these **PC `speed.exe` virtual addresses**:

- `Tweak_InfiniteNOS`: bool at `0x00937804`
- `Tweak_InfiniteRaceBreaker`: bool at `0x00988E1C`

References: [NFSPluginSDK MW05.h](https://github.com/berkayylmao/NFSPluginSDK/blob/master/NFSPluginSDK/Game.MW05/MW05.h), [independent mod recipes](https://github.com/s-b-repo/nfsmw-2005-re/blob/main/docs/MOD_RECIPES.md), [reference trainer](https://github.com/s-b-repo/nfsmw-2005-re/blob/main/mods/infinite_trainer/nfsmw_trainer.c).

**Important platform correction:** those are PC `speed.exe` addresses (the PC PE image-base layout), not verified Xbox 360 guest addresses. SpeedBreaker loads and recompiles the Xbox 360 `default.xex`; its guest image is mapped in a different address space/layout. Treating `0x937804` or `0x988E1C` as XEX guest offsets would be unsafe and likely wrong. These are research leads only; no direct write should be made to them in SpeedBreaker.

## Verified candidate globals

The SDK's `MemoryFieldWrapper` abstracts PC process memory; that does not make these addresses portable to the Xbox 360 XEX. SpeedBreaker guest memory is `g_memory.base + guest_address`, and the regional translator maps Xbox executable addresses, so the Xbox-specific globals must be found in the XEX/recompiled map before use.

## Implementation constraints

- Do not expose a UI toggle until it drives a runtime write/read path and has been verified in-game.
- Infinite NOS and Infinite Racebreaker should be live bool options, applied safely on the guest runtime's main-thread/frame path; avoid writes from arbitrary UI threads.
- Max Money / +10,000 / Custom Money are not yet mapped to a verified career/profile field. Do not guess an address or write to a save/profile structure without identifying the correct active profile and validating bounds.
- Custom money must clamp to the game's supported range and avoid changing money while a profile/save operation is in progress.

## Next steps

1. Locate the corresponding Xbox 360 globals in the USA `default.xex` and validate PAL equivalents (do not reuse PC VAs).
2. Identify a stable runtime tick or guest hook to enforce the two bools.
3. Find the active career money field and its save semantics before implementing money actions.
4. Add settings schema/menu entries only alongside working consumers and tests.
