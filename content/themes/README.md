# themes

A theme (industrial, retro) decides what fills each role a structure produces, and may adjust the generator's parameters. One file per theme: `<id>.json`.

```json
{
  "id": "retro",
  "extends": "industrial",
  "roles": {
    "door": ["door_wood_panel", "door_steel_riveted"],
    "wall": ["wall_brick_painted"]
  },
  "params": { "ceiling_height": 3.2, "window_ratio": 0.4 }
}
```

- `roles` maps a role to the prop ids that may fill it. With more than one, the seed picks.
- `params` overrides the structure's parameters, so a theme can change the shape of a building as well as its look.
- `extends` names another theme. Roles and params not given here come from it, so a theme lists only what differs.

Because props carry their own collision and material, changing the theme changes how the building blocks movement, conducts heat and breaks. That is part of the choice.
