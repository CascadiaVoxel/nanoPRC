# Two entity references that name the same item: which one applies?

Nine files, built 10 December 2026. The proposed sentence for the clause on entity references reads: "If more
than one entity reference names the same entity, the first of them, in the order in which the references are
stored, applies and the others are ignored." No public file decides it: the prc-db files with two references to
one item never disagree in colour, Removed or coordinate system. Here each file has two references that disagree
in exactly one thing.

## What is drawn

One part: a 10-unit cube, the representation item of the occurrence `subject` (unique_id 9301). The item names
no style of its own, and its tessellation face's line attribute is 0. A grey slab (or, in `refdup-lcs`, four
grey pads) is drawn by a separate occurrence and is the reference body: it must appear in every file.

Every reference names the cube's item, carries graphics of its own (layer 0, a style, a behaviour), and has
no coordinate system unless stated otherwise. In the first six files both references are on the same occurrence,
`subject`; "first" means the one stored first. Styles: blue, green, grey (the slab), red.

## The files

| File | Reference 1 (stored first) | Reference 2 | First applies | Last applies | Other reading |
|---|---|---|---|---|---|
| `refdup-colour` | 0x0001, blue | 0x0001, green | blue | green | |
| `refdup-colour-flag` | 0x0001, blue | 0x0009 (ChildHeritColor), green | blue | green | the flag decides: green |
| `refdup-remove` | 0x0001, blue | 0x2001 (Show + Removed), blue | blue cube drawn | cube hidden | any Removed hides: hidden |
| `refdup-remove-rev` | 0x2001 (Show + Removed), blue | 0x0001, blue | cube hidden | blue cube drawn | any Removed hides: hidden |
| `refdup-lcs` | 0x0001, red, coordinate system A: translate (+40, 0, 0) | 0x0001, red, coordinate system B: translate (0, +40, 0) | pad 2 | pad 3 | both, composed: pad 4; neither: pad 1 |

`refdup-colour` and `refdup-colour-flag` read together: if `refdup-colour` is blue, the first reference applies
between equals, and a green `refdup-colour-flag` then means the colour flag outranks the order.

`refdup-flag-first` was added after the results below, because `refdup-colour-flag` turned out green under both
"last applies" and "the flag decides":

| File | Reference 1 (stored first) | Reference 2 | Last applies | The flag decides |
|---|---|---|---|---|
| `refdup-flag-first` | 0x0009 (ChildHeritColor), blue | 0x0001, green | green | blue |

`refdup-remove` and `refdup-remove-rev` are a pair, and the pair is its own control:

| `refdup-remove` | `refdup-remove-rev` | Means |
|---|---|---|
| drawn | hidden | the first reference applies |
| hidden | drawn | the last reference applies |
| hidden | hidden | any reference with Removed hides the item |
| drawn | drawn | Removed on an entity reference is not applied at all, and the pair cannot be read |

In `refdup-lcs` the cube is red and the four pads mark where it can land. The cube covers one pad, so the answer
is the pad that is missing. Pad k carries k small marker cubes beside it:

| Pad | Position | Means |
|---|---|---|
| 1 | (0, 0) | no reference's coordinate system applied |
| 2 | (+40, 0) | system A: the FIRST reference |
| 3 | (0, +40) | system B: the LAST reference |
| 4 | (+40, +40) | both, composed |

## A reference on an occurrence and one on its prototype

The last three files ask the related question: an occurrence `subject:1` has no part of its own and draws the
cube through its prototype, the occurrence `subject`, which holds the part. Both are in the same FileStructure.

| File | On `subject:1` (the occurrence) | On `subject` (its prototype) | Expected |
|---|---|---|---|
| `refdup-proto-occonly` | 0x0001, blue | none | blue, if a reference on the drawing occurrence applies |
| `refdup-proto-protoonly` | none | 0x0001, green | green, if a reference on the prototype applies |
| `refdup-proto` | 0x0001, blue | 0x0001, green | occurrence's first: blue; prototype's first, or prototype's last: green |

Read the two controls first. `refdup-proto` can be read only if both controls show their colour. If one of them
shows grey, that reference does not reach the cube at all, and blue or green in `refdup-proto` says nothing about
order.

## The poster images

None are baked in: a poster drawn by any reader would show that reader's answer.

## The PRC

Each PDF's PRC is also supplied on its own, as `refdup-*.prc`. SHA-256 of each PRC (the same bytes as the
decompressed stream inside the PDF):

| File | PRC SHA-256 |
|---|---|
| `refdup-colour` | `9b9ef8083804cde0310d9e42e2e546610e878c3f4a9ee3f0ee5a8e8657872d0f` |
| `refdup-colour-flag` | `6daadc628b67d163cdbf56f0466b167de9f7291d336dacaacefdba02427174b8` |
| `refdup-remove` | `13fdd97327c3a6e1877f8533599cc3830252855cae3b31228b0ffc2d598a4e02` |
| `refdup-remove-rev` | `46da97ef2c70ea0822385a713e5dc1def7601968fdb672e5be5a246a804e817e` |
| `refdup-lcs` | `190d30e995bcb0d8a30cfac641d43551ea7fc5072415c4b301d6bac411d09274` |
| `refdup-proto` | `417189bd396422e60614ff50f8f00bc34987fff37d54c3834c5a0b275e4c8c87` |
| `refdup-proto-occonly` | `f5172e7d8750c55d3bbc1966fb21263aa0992b958d06e8913d4dea0249019b4b` |
| `refdup-proto-protoonly` | `d9114cd393a3f3558c3a4464e867299ad6b877332a3b931424ee84e4128a985a` |
| `refdup-flag-first` | `a6ba8b96214773ca10280ffd41237572a1daa6eb809c435149c886c07d64046d` |

## Result in Acrobat (10 December 2026)

| File | Acrobat | Reading |
|---|---|---|
| `refdup-colour` | green | last |
| `refdup-colour-flag` | green | last (or the flag; this file alone cannot tell them apart) |
| `refdup-remove` | cube hidden | last |
| `refdup-remove-rev` | blue cube drawn | last |
| `refdup-lcs` | pad 3 | last |
| `refdup-proto-occonly` | blue | control holds |
| `refdup-proto-protoonly` | green | control holds |
| `refdup-proto` | blue | the occurrence's reference beats its prototype's |
| `refdup-flag-first` | green | last: the colour flag does not outrank the order |

When two entity references on one occurrence name the same item, Acrobat applies the LAST of them, in colour,
in Removed (in both orders), and in coordinate system. The coordinate systems are not composed. The remove pair
rules out both "first applies" and "any Removed hides". `refdup-flag-first` shows that a colour flag on the earlier
reference does not change this: the later reference's colour still applies.

When the occurrence and its prototype each hold a reference to the item, the occurrence's applies. Both controls
show their colour, so both references reach the cube, and the occurrence's wins.
