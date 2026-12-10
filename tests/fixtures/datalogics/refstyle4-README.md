# Does a colour flag on an entity reference win over a face's own style? (fourth set)

Three files, built 9 December 2026. They follow the first three sets (folders `refstyle`, `refstyle2`
and `refstyle3`).

## Why a fourth set

The first set answered half of the face-level question. In `refstyle-face-noflag` the cube's
tessellation face names red as its own style, and an entity reference to the cube's representation
item names blue with no colour flag; Acrobat draws the cube red.

The other half, that a face's own style yields to a reference that sets a colour flag, was cited to
`refstyle-childherit` and `refstyle-parentherit`. In those two files the face names no style: the red
comes from the representation item's own style. They show the reference's graphics taking the place of
the item's, as `refstyle-noflag` does, and say nothing about a face. These three files ask the face
question with the flag set.

## What is drawn

The layout is the same as in `refstyle-face-noflag`:

* The root occurrence `model` has two children, `subject` and `slab`.
* **`subject`**: a cube, 10 units on a side. Its tessellation face names style 1, RED, as its own.
  Its representation item names no style. Its occurrence holds one entity reference, which names that
  item (by unique identifier, same FileStructure) and carries its own graphics, naming style 2, BLUE.
* **`slab`**: a GREY slab under the cube. Every file must draw it.

There are three styles: 1 RED, 2 BLUE and 3 GREY. The three files differ only in the reference's
behaviour bits.

| File | Reference's bits | If a colour flag wins over the face | If the face's own style always wins |
|---|---|---|---|
| `refstyle4-face-noflag` | 0x0001 (Show) | red | red |
| `refstyle4-face-childherit` | 0x0009 (Show, ChildHeritColor) | **blue** | **red** |
| `refstyle4-face-parentherit` | 0x0011 (Show, ParentHeritColor) | **blue** | **red** |

`refstyle4-face-noflag` is the control. It repeats `refstyle-face-noflag`, whose cube Acrobat drew red;
the two PRCs differ only in the text of the provenance attribute.

## Read in this order

1. `refstyle4-face-noflag` must draw a RED cube, as `refstyle-face-noflag` did.
2. Then `refstyle4-face-childherit` and `refstyle4-face-parentherit` answer the question: blue means the
   reference's colour flag wins over the face's own style; red means the face's own style wins whatever
   the flag.

## The poster images

None are baked in: a poster drawn by any reader would show that reader's answer.

## The PRC

Each PDF's PRC is also supplied on its own, as `refstyle4-*.prc`. SHA-256 of each PRC (the same bytes
as the decompressed stream inside the PDF):

| File | PRC SHA-256 |
|---|---|
| `refstyle4-face-noflag` | `ef82ea11de93bfb42dfc907e846c1ea50195e52cfd1f37c2a6f3289cac08dbbb` |
| `refstyle4-face-childherit` | `9442a2ec22d8cd9a7b8897bd71fd905799568011a30dec6117f58bbc2cc39362` |
| `refstyle4-face-parentherit` | `e4a9565e442bcaf2fee500c2233a251aa084cc8bdc941e15f6e361f2bd4783d0` |

## Result in Acrobat (9 December 2026)

| File | Acrobat draws the cube |
|---|---|
| `refstyle4-face-noflag` | RED |
| `refstyle4-face-childherit` | **BLUE** |
| `refstyle4-face-parentherit` | **BLUE** |

The control holds, and both flags win: a tessellation face's own style yields to an entity reference's
style when the reference sets ChildHeritColor or ParentHeritColor, and stands when it sets neither
(`refstyle4-face-noflag` here, `refstyle-face-noflag` in the first set). The slab is grey in all three.
