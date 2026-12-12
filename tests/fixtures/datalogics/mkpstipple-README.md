# mkpstipple: the line stipple (extra-data type 12) in markup tessellation

The clause on markup tessellation gives the line stipple entity two shapes:

* the table of block modes: 0 inner codes, 10 doubles;
* the entity's own description: "the number of inner codes denotes the start (1) or the end (0) of the block",
  so a start carries 1 inner code (a line style) and no doubles, and an end carries neither.

No file in prc-db writes the entity. These files ask Acrobat instead. Each PDF holds one 3D annotation whose PRC
is also given on its own, as the `.prc` file of the same name.

## What every file has in common

* **Reference body:** a grey slab, 1.5 units thick, below the markup.
* **The markup** sits on the slab's PartDefinition, as one or more MKP_Markup entities (type 0, subtype 0, no
  linked items, no leaders), each with its own TESS_Markup. All markup lies at z = 1.
* **Colours** are set by a Color entity (type 11, one inner code). The inner code indexes the doubles of the colour
  array, so inner code 3k selects colour k.

## The files

| File | What it holds | PRC SHA-256 |
|---|---|---|
| `mkpgate-bare` | one markup: Color red, then one polyline, the square (-5, -5) to (15, 15) and its diagonal from (-5, -5) to (15, 15); no MKP_AnnotationItem | `6a507e9794b8ef092b848791391ccf4abd5079657619bf619d0b2b1f3cb7aaa1` |
| `mkpgate-annot` | the same, plus one MKP_AnnotationItem naming the markup by unique_id | `e5dacb769c916eeee9761ade641804bbe9066fc2f5de90584d8722080937d8af` |
| `mkpstip-control` | Color blue, the square (-5, -5) to (15, 15) closed; Color red, the diagonal (-5, 15) to (15, -5) | `9903ef6ce8dcf84cb715c8f03c3aa8681653e7dc44fb52105fb90fc149ed7c06` |
| `mkpstip-entity` | the control, with the square inside a stipple in the entity's own form: start (1 inner code, value 2, no doubles), end (no inner code, no doubles) | `b9ab096ec48b76ae050608121cb6706fcdd6cf996b68c5344ece0d634a5e7c01` |
| `mkpstip-table` | the control, with the table's form before the square: no inner code, 10 doubles (all 2.0; nothing defines them) | `f2ad1a0baa136092b06ac932393307b8f5634fc8a4d458eaff8d7987e431d415` |
| `mkpstip-r5-index` | six squares, each in a stipple in the entity's own form with inner codes 0 to 5; line patterns and styles below | `ee44bb6decf82fb13c15b2f33e1aad5ae34c5fc0650bec5e593a413855b07a65` |
| `mkpstip-r5-nopat` | `mkpstip-r5-index` with no line patterns in the file | `d5a8b697a91ef393ea780ce7ed58510bd012e0445d53d126e2265b38535befaf` |
| `mkpstip-r6-seglen` | two polylines of three segments each, 24, 12 and 6 units long, each in a stipple | `3b55b776afb76afe8ffaf18a1711ac2fa41642d9175c2ee4ba404d8c7d4254a5` |

All the `mkpstip` files have an MKP_AnnotationItem for each markup.

In `mkpstip-control`, `-entity` and `-table`, the file carries one line pattern (2, 2), used by styles 1 and 2.
The diagonal comes AFTER the stipple: if a reader takes the wrong number of codes or doubles for the stipple, the
diagonal is lost or misdrawn.

### mkpstip-r5-index

Six squares of side 10, in two rows. Inner code n is the box's stipple start:

| Inner code | 0 | 1 | 2 | 3 | 4 | 5 |
|---|---|---|---|---|---|---|
| Box | red | orange | yellow | green | cyan | blue |
| Square | (-5, -5) to (5, 5) | (9, -5) to (19, 5) | (23, -5) to (33, 5) | (-5, 9) to (5, 19) | (9, 9) to (19, 19) | (23, 9) to (33, 19) |

Five line patterns, each with a different look:

| Pattern | Lengths | Gap / dash |
|---|---|---|
| P0 | 2, 1 | 0.5 |
| P1 | 2, 2 | 1 |
| P2 | 2, 4 | 2 |
| P3 | 2, 8 | 4 |
| P4 | 4, 1, 1, 1 | dash-dot |

The styles take them in a deliberately scrambled order, so that no two readings of the inner code give the same
picture:

| Style | 0 | 1 | 2 | 3 | 4 | 5 | 6 to 8 |
|---|---|---|---|---|---|---|---|
| Pattern | P2 | P4 | P0 | P1 | none | P3 | none |

| Reading of the inner code | red | orange | yellow | green | cyan | blue |
|---|---|---|---|---|---|---|
| style, counted from 0 | P2 | P4 | P0 | P1 | none | P3 |
| style, counted from 1 | -- | P2 | P4 | P0 | P1 | none |
| line pattern, counted from 0 | P0 | P1 | P2 | P3 | P4 | -- |
| line pattern, counted from 1 | -- | P0 | P1 | P2 | P3 | P4 |

### mkpstip-r6-seglen

| Polyline | Points | Inner code |
|---|---|---|
| red | (0, 0), (24, 0), (24, 12), (18, 12) | 0 |
| blue | (0, -4), (24, -4), (24, -16), (18, -16) | 2 (style 1, which has P0: 2, 1) |

## What Acrobat draws

The dashes are fine at the default view. Zoom in until a dash is at least 10 pixels long; the figures below were
measured on screenshots at that scale.

| File | Acrobat |
|---|---|
| `mkpgate-bare` | the slab only: no line, and no markup node in the model tree |
| `mkpgate-annot` | the slab, and the square and diagonal in red |
| `mkpstip-control` | a solid blue square and a solid red diagonal; in the model tree the markup is a node in a "3D PMI" group under the part |
| `mkpstip-entity` | the square DASHED in blue; the diagonal solid and red |
| `mkpstip-table` | the square solid in blue; the diagonal solid and red |
| `mkpstip-r5-index` | red: equal dash and gap; orange: P2; yellow: P4, dash-dot; green: P0; cyan: P1; blue: P0 |
| `mkpstip-r5-nopat` | red: equal dash and gap; the other five solid |
| `mkpstip-r6-seglen` | both polylines dashed; on each segment about 29 repeats of the pattern, so the dash shrinks from the 24 to the 12 to the 6 unit segment; blue 2 : 1 and red 1 : 1 on the segments measured |

So Acrobat:

* draws a markup on a PartDefinition only when an MKP_AnnotationItem names it;
* applies the stipple in the entity's own form (1 inner code to start, none to end), and reads what follows it
  correctly;
* reads past the table's form (10 doubles, no inner code) correctly, and draws no dashes;
* reads the inner code as a style index counted from 1 (orange to cyan in `mkpstip-r5-index` match that reading
  and no other); inner code 0 gives an equal dash and gap of Acrobat's own, with or without line patterns in the
  file;
* takes from the style's line pattern only the proportions of dash and gap, and fits about 29 repeats of the
  pattern to each segment of the polyline, whatever its length, so the pattern's lengths are not used as lengths;
* draws a style with no line pattern with the file's first pattern (blue in `mkpstip-r5-index`), or solid when the
  file has no line patterns (`mkpstip-r5-nopat`).

This is what one reader does. It does not show which form a writer is meant to produce.
