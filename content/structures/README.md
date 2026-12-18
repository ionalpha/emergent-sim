# structures

A structure type is a kind of building or space (factory, gallery wing, flat), described as rules a generator in `sim/gen/` turns into a layout. One file per type: `<id>.json`.

```json
{
  "id": "factory",
  "generator": "structure",
  "footprint": { "min": [20, 30], "max": [40, 60] },
  "rooms": ["floor_hall", "office", "store"],
  "params": { "ceiling_height": 6.0, "window_ratio": 0.2 }
}
```

A structure says nothing about how anything looks. Its output is **roles** with sizes and positions: a door 1.2 m wide here, a 6 m wall run there, a pipe along the ceiling. A theme decides which prop fills each role.

Lengths are metres.
