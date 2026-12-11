# Test files from Datalogics

These PRC files were made by Datalogics (Patrick Gallot, the editor of the PRC standard) on 9 December 2026
to settle two questions about entity references (ContentEntityReference), and are used here with Datalogics'
permission (letter of 9 December 2026), with the credit to Datalogics. The README of each set is theirs,
unchanged: `csxfs-README.md` and `refstyle4-README.md`. SHA-256 of each file is in those READMEs. The `blendtan` files
were made on 10 December 2026, on the same terms, with `blendtan-README.md`.

The result of Adobe Acrobat, read by Datalogics, is in each README. `tests/unit/test_datalogics_entity_reference_files.c`
checks that nanoPRC gives the same:

| Files | Question | Acrobat, and nanoPRC |
|---|---|---|
| `csxfs-control.prc`, `csxfs-ref.prc` | which FileStructure's coordinate systems does an entity reference's index address | the one that declares the reference: system A (translate 40, 0, 0) for the control, system B (rotate 90 degrees about z, translate 0, -40, 0) for `csxfs-ref` |
| `refstyle4-face-noflag.prc`, `-childherit.prc`, `-parentherit.prc` | does a colour flag on an entity reference win over a face's own style | red with neither flag; blue with ChildHeritColor or with ParentHeritColor; the slab is grey in all three |
| `blendtan-control.prc`, `-tilt.prc`, `-skew.prc`, `-twist.prc` | a Blend01 surface with no tangent curve and no loops: does the missing tangent come from the centre curve or the origin curve, and is T x R rescaled | the centre curve's first derivative, unitized, about the centre curve, with no rescaling: `skew` has level ends, `tilt` is a circle of radius 2 seen from above, `twist` spans x and y -1.79 to 1.79 (`blendtan-README.md`, Datalogics' own, unchanged; checked by `tests/unit/test_datalogics_blend01_tangent_files.c`) |
