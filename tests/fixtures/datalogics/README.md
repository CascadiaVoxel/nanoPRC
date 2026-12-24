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

## The mkpstipple files (10 December 2026)

Eight files made by Datalogics on 10 December 2026, used here with the same permission and credit, to ask Acrobat
about the line stipple (extra-data type 12) in markup tessellation. The README is Datalogics' own, unchanged:
`mkpstipple-README.md`; it gives the SHA-256 of each file and the picture Acrobat gives.

In every file the markup (MKP_Markup entities, each with its own TESS_Markup) is held by the slab's PartDefinition and
not by a product occurrence. `tests/unit/test_datalogics_markup_on_part_files.c` checks that nanoPRC gives each file a
3D PMI node, with the number of markups below, each markup naming a tessellation. Acrobat draws the markup of a
part definition only where an MKP_AnnotationItem names it, so `mkpgate-bare` has none.
`tests/unit/test_datalogics_markup_stipple_files.c` checks the dashes against the README's account of what Acrobat
draws: the stipple in the entity's own form, the style counted from 1, only the proportions of the line pattern, 29
repeats on each segment. It counts dashes and checks no length: the picture itself has not been compared.

| Files | Markups |
|---|---|
| `mkpgate-annot.prc`, `mkpstip-control.prc`, `mkpstip-entity.prc`, `mkpstip-table.prc` | 1 each |
| `mkpgate-bare.prc` | none: no MKP_AnnotationItem names the markup |
| `mkpstip-r5-index.prc`, `mkpstip-r5-nopat.prc` | 6 each |
| `mkpstip-r6-seglen.prc` | 2 |

## The blenddom files (11 and 13 December 2026)

Nine files made by Datalogics, used here with the same permission and credit, to ask Acrobat what a Blend01 face
does when its own u and v domain does not match the parameter ranges of its curves. The README is Datalogics' own,
unchanged: `blenddom-README.md`; it gives the SHA-256 of each file and the picture Acrobat gives.

Acrobat uses the face's domain as stored and holds each curve at its end point where v lies beyond that curve's
range. `tests/unit/test_datalogics_blenddom_files.c` checks that nanoPRC gives the same extents: the face's v and u
ranges (`blenddom-vnarrow`, `blenddom-uhalf`), nothing above the curves (`blenddom-vwide`, `blenddom-unit`), the
sections that lean where one curve ends before the other (`blenddom-r2-oshort`, `blenddom-r2-cshort`), and one
surface for a NULL tangent curve written inline or as a reference with identifier 0 (`blenddom-r2-tannull`,
`blenddom-r2-tanref0`). It checks heights and widths of the face, not the picture.

## The m911 files (22 December 2026)

Five files made by Datalogics, used here with the same permission and credit, to ask which order Adobe Acrobat reads the
matrix of a 3D Linear function (type 911) in. Each holds one circle of radius 15; in four of them it is the base curve of a
transformed curve (PRC_TYPE_CRV_Transform). The README is Datalogics' own, unchanged: `m911-README.md`; it gives the
SHA-256 of each file and the picture Acrobat gives.

Acrobat reads the nine stored numbers by column: `m911-C` tilts, `m911-R` stays flat, and `m911-vect` is lifted by its
vector. `tests/unit/test_datalogics_m911_files.c` checks that nanoPRC draws the same: the points of each circle, flat, tilted
to z = 0.5 x, or lifted to z = 10. It checks the points, not the picture.
