# scene

The scene description: the in-memory form of `content/` that a world is created from, and the parser that builds it from bytes a host hands over.

- Hand-made scenes and generator output use this one type.
- `world/` and systems read it when a world is created; each system takes what it needs (heat reads materials, rigid bodies read collision).
- It includes only `core/` and the public API, so generators can produce it without seeing the world.

Not written yet. Until it is, the room comes from `sim_default_room_desc()`.
