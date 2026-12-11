# Which FileStructure's coordinate systems does an entity reference's index address?

Two files, built 9 December 2026. An entity reference (ContentEntityReference) can name a coordinate system
for the representation item it names: its *biased_index_local_coordinate_system* is the index plus 1 into "the
array of reference coordinate systems defined in FileStructureInternalGlobalData". The text does not say which
FileStructure's array that is when the reference and the item are in different FileStructures. There are two
readings:

* **The declaring FileStructure:** the one that holds the reference.
* **The item's FileStructure:** the one that holds the item the reference names.

No file we know of tells them apart in Acrobat. The one real file with such a reference and a coordinate system
points into a FileStructure that holds no systems, and the difference between the readings there is 0.04 units
on a model 116 units long.

## What is drawn

Two FileStructures, each holding ONE reference coordinate system, at index 0:

* **FS0 (the part):** a red L (long arm along +x, short arm along +y) as the PartDefinition and representation
  item of the occurrence `subject`. Its reference coordinate system 0 is **A**: translate (+40, 0, 0).
* **FS1 (the root):** the root occurrence `model`, which owns a set of grey pads, and its one child
  `subject:1`, whose prototype is FS0's `subject`. Its reference coordinate system 0 is **B**: rotate +90 degrees
  about z, then translate (0, -40, 0).

The item names no coordinate system of its own, and no occurrence has a location. The grey pads mark where the L
can land. The L covers one pad, so the answer is the pad that is missing. Pad k carries k small marker cubes past
the end of its long arm.

| Pad | Placement | Means |
|---|---|---|
| 1 | B | the DECLARING FileStructure's system (FS1, which holds the reference) |
| 2 | A | the ITEM's FileStructure's system (FS0) |
| 3 | none | the reference's system is not applied |

## The files

| File | Where the entity reference is | Its index | Expected |
|---|---|---|---|
| `csxfs-control` | on FS0's `subject`, in the item's own FileStructure | 0 | pad 2 (A): both readings agree |
| `csxfs-ref` | on FS1's `subject:1`, naming the item in FS0 | 0 | **pad 1** (declaring) or **pad 2** (item's) |

The two files differ only in which occurrence holds the reference, and in the reference's FileStructure flag
and identifier.

## Read in this order

1. `csxfs-control` must cover pad 2. If it does not, the reference's coordinate system is not applied in this
   layout and the other file cannot be read.
2. Then `csxfs-ref`: pad 1 missing means the declaring FileStructure; pad 2 missing means the item's. Pad 3
   missing means the reference's system is not applied when the reference is held by an occurrence whose
   prototype holds the item. The question is then still open, and a different layout is needed.

## The poster images

None are baked in: a poster drawn by any reader would show that reader's answer.

## The PRC

Each PDF's PRC is also supplied on its own, as `csxfs-*.prc`. SHA-256 of each PRC (the same bytes as the
decompressed stream inside the PDF):

| File | PRC SHA-256 |
|---|---|
| `csxfs-control` | `f599af66f1254ed9d5f8a0c0e2b99dc6916868afff8b4d9b574eb2e5e5c2605c` |
| `csxfs-ref` | `131958c5637dafe892ae22dec40aaf1f8f270f8cd262ae3fb0f1be7676807709` |

## Result in Acrobat (9 December 2026)

| File | Pad the L covers | Pads left visible |
|---|---|---|
| `csxfs-control` | 2 | 1 and 3 |
| `csxfs-ref` | **1** (the L turned) | 2 and 3 |

The control holds. In `csxfs-ref` Acrobat places the item by system B, the one in the FileStructure that holds
the reference, and not by system A, at the same index in the FileStructure of the item. So the index addresses
the reference coordinate systems of the DECLARING FileStructure.
