# RELAY shooter UI — reference study and original design decisions

## Primary references reviewed

- [Riot: VALORANT UI settings](https://support.riotgames.com/en-us/valorant/gameplay/valorant-ui-settings-faq): independent map, teammate-loadout, HUD and combat-report visibility. The linked official combat-report screenshot was visually inspected: compact weapon silhouettes, pale diagram lines, differentiated team marks, compact numeric columns and small labels.
- [Epic: User Interface Settings](https://dev.epicgames.com/documentation/en-us/fortnite/user-interface-settings-in-fortnite-creative): health/shield, elimination feed, objectives, nameplates, score, resources and communication-marker controls.
- [Epic: HUD Controller](https://dev.epicgames.com/documentation/fortnite/using-hud-controller-devices-in-fortnite-creative): equipped-item information, reticle status, HUD groups and override priorities.
- [W3C: contrast minimum](https://www.w3.org/WAI/WCAG22/Understanding/contrast-minimum.html): luminance contrast, ordinary/large text distinctions and inactive-control exceptions.
- [Rajdhani OFL](https://github.com/google/fonts/blob/main/ofl/rajdhani/OFL.txt): the included typeface is licensed under SIL OFL 1.1. The original license is distributed with the font.

The games provide reference use cases and hierarchy. RELAY's artwork, fictional
weapons, names, minimap, palette and layouts were authored for this pack. Screenshots
were used for research and are excluded from the distribution.

## Color decisions

| Role | Token | Purpose |
| --- | --- | --- |
| Ink | #111A21 | Stable dark backing for numeric and interaction information |
| Panel | #18252E | Slightly raised functional groups without luminous borders |
| Warm white | #EDF3F3 | Primary text and weapon silhouettes |
| Secondary | #A1B2BA | Metadata, reserve counts, descriptions |
| Amber | #FFC46B | Interaction, focus, objective and selected action |
| Ally | #70C6FF | Allied information with shield/defend marks |
| Enemy | #FF858B | Hostile information with attack/danger marks |
| Health | #9ADABF | Vitality bars |

These are original chosen tokens, not sampled proprietary palette values.
`contrast-report.json` computes the actual named-pair ratios using the sRGB
luminance formula. Text/muted/amber/team colors are checked against opaque ink;
muted is also checked against panel, and dark text against the amber primary
button. The HUD includes a lower-edge dark scrim for changing scene backgrounds.
Arbitrary gameplay images still require in-engine contrast checks.

## Shape and typography decisions

- One 8px clipped top-right corner on controls/panels; fixed 24-unit icon grid
  and 1.8-unit square-ended strokes. Focus has an additional high-contrast edge.
- Distinct silhouettes for rifle, SMG, shotgun, sniper, pistol and knife: separate
  stocks, receivers, magazines, grips, scopes and barrels; consistent orientation.
- Semantics guide ability shapes: grenade shell, expanding smoke, scan brackets,
  barrier segments and drone rotors. Decorative emblem generation is not used.
- State differences have explicit jobs: hover brightens, pressed darkens, focus
  gains an edge, disabled recedes, cooldown masks readiness, empty removes content.
- Rajdhani SemiBold supplies consistent condensed numerals and labels. Each glyph
  is outlined natively from the licensed font, so SVG rendering is font-independent.
  The original font is also included for runtime dynamic/localized text.
- Combat HUD leaves the center clear. Tactical and battle-royale layouts differ
  in grouping: round/ability information versus squad, inventory and zone status.

## Review limits

This is an authored asset library and static layout system. Engine integration,
controller navigation, animation timing, localization expansion, ultrawide/safe-area
layout and actual combat readability need testing in the target game. Numerical
checks establish file/geometry/token integrity; visual quality remains a design
judgment. The preview background is an original synthetic vector test fixture.
