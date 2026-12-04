# NFS MW 2005 cheat implementation research

Status: research only; this file does not enable cheats.

## Verified candidate globals

The NFSPluginSDK MW05 header identifies these fields in its game's Variables namespace:

- `Tweak_InfiniteNOS`: bool at guest address `0x937804`
- `Tweak_InfiniteRaceBreaker`: bool at guest address `0x988E1C`

Source: https://github.com/berkayylmao/NFSPluginSDK/blob/master/NFSPluginSDK/Game.MW05/MW05.h

The SDK's `MemoryFieldWrapper` uses guest-memory access through its MemoryEditor abstraction; these values should be treated as Xbox 360 guest addresses, not host pointers. SpeedBreaker maps guest memory as `g_memory.base + guest_address`. The current runtime's region system translates USA guest addresses for PAL releases through `region::Addr()`; before writing either field, confirm whether these data addresses are represented in the PAL tables or are identical across the supported builds.

## Implementation constraints

- Do not expose a UI toggle until it drives a runtime write/read path and has been verified in-game.
- Infinite NOS and Infinite Racebreaker should be live bool options, applied safely on the guest runtime's main-thread/frame path; avoid writes from arbitrary UI threads.
- Max Money / +10,000 / Custom Money are not yet mapped to a verified career/profile field. Do not guess an address or write to a save/profile structure without identifying the correct active profile and validating bounds.
- Custom money must clamp to the game's supported range and avoid changing money while a profile/save operation is in progress.

## Next steps

1. Trace the SDK's MemoryEditor mapping and verify these two globals against the USA XEX and PAL variants.
2. Identify a stable runtime tick or guest hook to enforce the two bools.
3. Find the active career money field and its save semantics before implementing money actions.
4. Add settings schema/menu entries only alongside working consumers and tests.
