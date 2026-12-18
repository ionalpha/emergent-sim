# Media

Screenshots and GIFs shown on GitHub, kept on this branch so that `main`'s history stays
free of them. Every file is stored with Git LFS and carries no timestamp or other metadata.

- `showcase/room.gif`: the GIF at the top of the project README. The README links to it by
  branch name, so a new recording committed here replaces it with no change to `main`.
  Re-record it whenever what the room shows or does changes.
- `pr/<number>/`: pictures for one pull request's description, linked by a URL pinned to a
  commit of this branch so the description keeps showing what that change looked like.

URL forms:
- `https://media.githubusercontent.com/media/ionalpha/reality-sim/media/showcase/room.gif`
- `https://media.githubusercontent.com/media/ionalpha/reality-sim/<commit>/pr/<number>/<file>`

Captures are made with the scripts in `hosts/godot/tools/` (`capture.gd` for stills,
`movie.gd` for a scripted shot) and `tools/media/` (GIF encoding and metadata stripping).
