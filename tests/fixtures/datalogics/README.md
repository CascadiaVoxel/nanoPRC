# Test files from Datalogics

These PRC files were made by Datalogics (Patrick Gallot, the editor of the PRC standard) on 9 December 2026
to settle two questions about entity references (ContentEntityReference), and are used here with Datalogics'
permission (letter of 9 December 2026), with the credit to Datalogics. The README of each set is theirs,
unchanged: `csxfs-README.md` and `refstyle4-README.md`. SHA-256 of each file is in those READMEs.

The result of Adobe Acrobat, read by Datalogics, is in each README. `tests/unit/test_datalogics_entity_reference_files.c`
checks that nanoPRC gives the same:

| Files | Question | Acrobat, and nanoPRC |
|---|---|---|
| `csxfs-control.prc`, `csxfs-ref.prc` | which FileStructure's coordinate systems does an entity reference's index address | the one that declares the reference: system A (translate 40, 0, 0) for the control, system B (rotate 90 degrees about z, translate 0, -40, 0) for `csxfs-ref` |
| `refstyle4-face-noflag.prc`, `-childherit.prc`, `-parentherit.prc` | does a colour flag on an entity reference win over a face's own style | red with neither flag; blue with ChildHeritColor or with ParentHeritColor; the slab is grey in all three |
| `refdup-colour.prc`, `-colour-flag.prc`, `-flag-first.prc` | two entity references name the same item and differ in colour: which applies, and does a colour flag outrank the order | the last, green, in all three: the flag on the earlier reference does not outrank the order |
| `refdup-remove.prc`, `-remove-rev.prc` | the same, in Removed | the last: hidden for `refdup-remove`, drawn for `refdup-remove-rev` |
| `refdup-lcs.prc` | the same, in local coordinate system | the last (B, translate 0, +40, 0); the two are not composed |
| `refdup-proto-occonly.prc`, `-proto-protoonly.prc`, `-proto.prc` | a reference on the occurrence and one on its prototype | each alone reaches the cube (blue, green); with both, the occurrence's wins (blue) |

The refdup files were made on 10 December 2026 and are described, with the Acrobat results, in `refdup-README.md` (Datalogics' own, unchanged;
its proposed sentence in the first paragraph, "the first of them ... applies", is the one the results above overturn).
