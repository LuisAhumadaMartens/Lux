# Theme directions for review

Candidate material for [#2082](https://github.com/LuisAhumadaMartens/Lux/issues/2082). Nothing here is listed in
`themes/index.json`, and the branch is not meant to be merged without the maintainer's choice.

| Folder | What it is |
|--------|------------|
| `summit/` | Draft direction: play and pause in the centre of the picture, one line of time and progress below. |
| `ridge/` | Draft direction: lean-back, with a full-width scrubber and transport beside the time. |
| `after/` | The three official themes with the ranked changes applied, for the before and after renders. |
| `renders/` | Contact sheets from the desktop renderer. In two-column sheets the columns are named in the issue report. |

Summit suits touch: the largest target area is the picture itself and the bottom of the frame stays quiet. Ridge
suits a television and a remote: two rows, few focus stops and the time split to the ends of the scrubber.

Both drafts reuse the icons of `classic`. An official theme would need its own set.

Check a folder with `lux-theme check --strict <folder>`. The sheets come from
`test/antumbra/desktop_ui/theme_renders_test.cc` on this branch, which reads a job list from `LUX_RENDER_JOBS` and
writes PNG files to `LUX_RENDER_OUT`.
