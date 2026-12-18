# materials

What a thing is made of. One folder per material: `material.json`, its textures and `SOURCE.md`.

```json
{
  "id": "oak",
  "physical": {
    "density": 700.0,
    "conductivity": 0.17,
    "heat_capacity": 2400.0,
    "ignition_temperature": 573.0
  },
  "visual": { "albedo": "albedo.png", "normal": "normal.png", "roughness": "roughness.png" }
}
```

- **Physical** values are read by the simulation systems that need them (heat, rigid bodies, later damage). Units: density kg/m³, conductivity W/(m·K), heat capacity J/(kg·K), temperatures kelvin. A system that needs a new value adds it here and documents it in its own README.
- **Visual** paths are relative to this folder and read only by the host.

Physical values change how the world behaves, so a change to one is a simulation change and needs a test like any other.
