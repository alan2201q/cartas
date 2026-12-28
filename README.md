# ExtremeCards 0.1.1 — All Cards Unlocked

This build makes every card in the AREDL collection immediately available for browsing. You do **not** need to beat a level, alter GD save data, or use a completion hack.

## Build targets

GitHub Actions produces two iOS artifacts:
- Geode v6.2.0 / Geometry Dash 2.2091
- Geode v5.11.2 / Geometry Dash 2.2081

The legacy target is pinned to GD 2.2081; do not treat Geode 5.11.2 as a GD 2.2091 build.

## Build

1. Upload the contents of this folder to the root of a GitHub repository.
2. Open **Actions** and run **Build ExtremeCards** (or push to `main`).
3. Download the two iOS artifacts when the workflow completes.

## Unlock behavior

- All AREDL cards are marked unlocked immediately.
- No level completion checks are performed.
- The mod does not modify Geometry Dash save data or completion records.
- Shiny card unlock integration is not implemented in this prototype yet; the all-unlocked setting applies to the currently implemented collection cards.

## Current implementation status

This remains an early prototype. It includes the language setting (English/Spanish/Russian), dual-version GitHub Actions, AREDL list loading, a basic collection popup, and the all-cards-unlocked browsing behavior. Real thumbnail rendering, level search, verifier/attempt/date metadata, verification/showcase links, Shiny integration, pause/search HUD buttons, and the final stacked-card animations remain unfinished.

Level Thumbnails is declared as an optional dependency, but this code does not yet call an undocumented cross-mod API; the image area is still a placeholder. A successful CI build would prove compilation only, not complete in-game behavior.
