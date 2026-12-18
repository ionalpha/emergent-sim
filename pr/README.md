# Pull request media

Screenshots and GIFs shown in pull request descriptions, one folder per pull request
(`pr/<number>/`). They live on this branch so that `main`'s history stays free of them.
Every file is stored with Git LFS and carries no timestamp or other metadata.

Pull requests embed them with a URL pinned to a commit of this branch:
`https://media.githubusercontent.com/media/ionalpha/reality-sim/<commit>/pr/<number>/<file>`

Captures are made with the scripts in `hosts/godot/tools/` (`capture.gd` for stills,
`movie.gd` for a scripted shot) and `tools/media/` (GIF encoding and metadata stripping).
