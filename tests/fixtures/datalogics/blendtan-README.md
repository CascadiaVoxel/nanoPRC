# Blend01 with no tangent curve: which derivative stands in for it?

Four files, built 10 December 2026. A Blend01 surface (Table 289) may store a NULL tangent_curve. The text
then uses a derivative in its place, and the readings differ on which one: the first derivative of the CENTRE
curve or of the ORIGIN curve. They differ only when the origin curve is not parallel to the centre curve. In all
64 Blend01 surfaces in prc-db the tangent is NULL and the two curves are parallel, so no public file tells the
readings apart.

## What is drawn

Each file holds two B-rep bodies and no tessellation, so a viewer must evaluate the surface itself:

* **The reference:** a grey planar disc of radius 7 at z = -5, centred on the z axis, under the subject.
* **The subject:** one orange Blend01 face. tangent_curve is NULL. The centre curve is the straight line from
  (0, 0, 0) to (0, 0, 10), and v runs over [0, 1]. Only the origin curve differs between files.

The subject face declares **no loops**, so it covers the whole surface domain, u in [0, 2 pi] and v in [0, 1].
A trim loop would have to be drawn on the surface under one of the readings, and a viewer that projects the loop
onto the surface would then favour that reading. Without a loop, the surface alone decides the shape.

## The readings

Every reading writes the surface as P(u, v) = B(v) + cos(u) R(v) + sin(u) S(v), with R = origin(v) - centre(v).
They differ in T, in S and in the base point B:

| Reading | T | S | B |
|---|---|---|---|
| (a) | the centre curve's first derivative, unitized | T x R | centre(v) |
| (b) | the origin curve's first derivative, unitized | T x R | centre(v) |
| (c) | as (a) | T x R rescaled to the length of R | centre(v) |
| (c') | as (b) | T x R rescaled to the length of R | centre(v) |
| (d) | as (b) | T x R | origin(v), as the clause's pseudocode is written |

The pictures `predicted-blendtan-*.png` show each file under each reading. They are computed from these formulas,
not drawn by any reader.

## The files

| File | Origin curve | R against the centre line | What separates |
|---|---|---|---|
| `blendtan-control` | the line (2, 0, 0) to (2, 0, 10), parallel | 90 degrees throughout | only (d), shifted 2 along +x |
| `blendtan-tilt` | the line (2, 0, 3) to (2, 0, 13), parallel but offset along the spine | 56 degrees throughout | rescaling: (a) = (b), (c) = (c') |
| `blendtan-skew` | the line (2, 0, 0) to (2, 4, 10), not parallel | 90 degrees; 71 to 90 against the origin curve | centre against origin: (a) = (c), against (b) and (c') |
| `blendtan-twist` | a cubic, R turning a quarter turn about the line and tilting from 30 to 140 degrees | 30 to 140 degrees | all five differ, (a) against (b) most clearly at mid-height |

## What to look for

| File | (a) | (b) | (c) | (c') | (d) |
|---|---|---|---|---|---|
| `blendtan-control` | a cylinder of radius 2 standing on the disc's centre, z 0 to 10, flat ends | as (a) | as (a) | as (a) | the same cylinder moved 2 along +x, off the disc's centre |
| `blendtan-tilt` | a slanted tube with ends tilted 56 degrees, z -3 to 13; seen from above, it spans x -2 to 2 and y -2 to 2 | as (a) | as (a), but seen from above it spans y -3.6 to 3.6 | as (c) | as (a), moved 2 along +x and 3 along +z |
| `blendtan-skew` | a flared tube on the disc's centre, radius 2 at the bottom and 4.47 at the top, both ends FLAT (z = 0 and z = 10) | the same flare with both ends TILTED: the top rim runs from z 9.26 to 10.74 | as (a) | as (b), top rim 9.21 to 10.79 | as (b), with its top moved to about (2, 4) |
| `blendtan-twist` | cross-sections nearly level at mid-height (tilted 1.6 degrees); spans x and y -1.79 to 1.79 | mid-height cross-sections tilted 27 degrees | as (a), spans x and y -2 to 2 | as (b), spans x -1.95 to 1.95 | moved off the axis, its top rim near (0, 1.3, 8.5) |

## Read in this order

1. `blendtan-control` must draw a cylinder. If only the disc is drawn, this viewer does not draw a Blend01 face
   without loops, and the other three files cannot be read in it. If the cylinder stands off the disc's centre,
   reading (d) is in force and the other files are read in its column.
2. `blendtan-skew` answers the question: flat ends mean the centre curve's derivative ((a) or (c)); tilted ends
   mean the origin curve's ((b), (c') or (d)).
3. `blendtan-tilt` answers the separate question of rescaling: seen from above, a circle of radius 2 means no
   rescaling; an ellipse 3.6 long in y means T x R is rescaled.
4. `blendtan-twist` is a harder case, in the form of a twisted strip, to check the answer from 2 and 3 against.

## The poster images

None are baked in: a poster drawn by any reader would show that reader's answer.

## The PRC

Each PDF's PRC is also supplied on its own, as `blendtan-*.prc`. SHA-256 of each PRC (the same bytes as the
decompressed stream inside the PDF):

| File | PRC SHA-256 |
|---|---|
| `blendtan-control` | `95e838e06ec78756d99d1812814b4483626ae49b72544a4781e3cbeedcdf8aba` |
| `blendtan-tilt` | `6aed1ea2d550de1f3b732f1b162e37ed33399317d901f80da627573fa641ff91` |
| `blendtan-skew` | `fd7fb6e440124ec9451197d7efd4f183899945ace34d686362e6ebf04286e52a` |
| `blendtan-twist` | `23c8b10110d198d34b9750465520d2f5467a5df29de23f43bb82a049acadd8e0` |

## Result in Acrobat (10 December 2026)

| File | Acrobat |
|---|---|
| `blendtan-control` | a cylinder with flat ends: Acrobat draws a Blend01 face without loops |
| `blendtan-skew` | the flared tube with BOTH ENDS LEVEL, upright and symmetric |
| `blendtan-tilt` | a slanted tube with tilted ends; seen from above, a CIRCLE centred on the disc |
| `blendtan-twist` | a twisted strip with slanted ends |

`blendtan-skew` gives Acrobat's answer: level ends mean that, for a missing tangent, Acrobat uses the CENTRE
curve's derivative, which is reading (a) or (c). The origin curve's derivative ((b), (c')) would tilt both ends by
about 0.74 units each way, and the pseudocode's origin base point (d) would lean the tube 4 units towards +y.

`blendtan-tilt` seen from above is a circle, not an ellipse 3.6 long in y, so T x R is not rescaled. Acrobat
therefore reads every file as (a): the centre curve's derivative, unitized, with no rescaling, about the centre
curve.

The grey reference disc was not seen in the default views. It is drawn, pale, in the view from above.
