# lieflat chart ports

React ports of lieflat-charts template blocks (https://lieflat.work/skills/charts/, repository commit
4b4e75bde11cbef44263de769f3705db54bbb277, `templates/basics-gallery.html`). Each port keeps the block's ratios,
stroke widths and the `rnd(i, k)` jitter; tokens are the Graphite custom palette in `src/styles/theme.css`.

| Port | Template block | Catalogue |
|---|---|---|
| `HairlineLine.tsx` | `B2 · hairline line` | F2 Hairline Line |
| `HairlineArea.tsx` | `B3 · hairline area` | F3 Hairline Area |
| `TickDonut.tsx` | `B4 · tick donut` | F4 Tick Donut |
| `TickRows.tsx` | `C1 · tick rows` | F5 Tick Rows |
| `TickGauge.tsx` | `C7 · tick gauge` | F11 Tick Gauge |
| `Sparkline.tsx` | anet-relay `bench/MiniChart.tsx` (lieflat floor + line) | live row |

The table skin (`[data-lf-table]` in `theme.css`) follows `templates/reports/report-10.zh.html` `table.log`.

License: PolyForm Noncommercial 1.0.0 (`LICENSE`). Commercial distribution or product integration needs a license
from lieflat.work. `THIRD_PARTY_NOTICES.md` is the upstream notice file; none of the third-party projects it lists
(Chart.js, ECharts, Inter from Google Fonts) are used by these ports.
