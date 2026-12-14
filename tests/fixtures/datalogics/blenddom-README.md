# blenddom: a Blend01 face whose domain does not match its curves' parameter ranges

A Blend01 face carries its own u and v domain, and its centre and origin curves carry their own parameter ranges.
Nothing in the Blend01 clause says what a reader does when the two disagree: whether it honours the face's
domain, holds v to the curves' range, or evaluates the curves past their ends, and if so how. A curve can be
extended past its range in more than one way: a line extrapolates naturally, while a NURBS curve can be
extrapolated or clamped to its end point.

These five files ask those questions one at a time, on a shape whose answer can be read from a picture. Each PDF
holds one 3D annotation, brep only (no tessellation), whose PRC is also given on its own as the `.prc` file of
the same name. Each PDF opens with the page height fitted to the window.

## What every file has in common

* **One Blend01 face**, tangent_curve NULL, no loops.
* **Centre curve:** a line from (0, 0, 0) along +z, parameterised by z (its parameter t gives the point (0, 0, t)).
* **Origin curve:** a degree-1 NURBS from (2, 0, 0) to (2, 0, L), knots {0, 0, L, L}, so its parameter also gives z.
  Past its range it can be extrapolated, to (2, 0, t), or clamped to its end point.
* **On the curves' range** the face is a cylinder of radius 2 about the z axis.
* **Reference body:** a grey disc of radius 7 at z = -5, centred on the centre line. Its material is matte (black
  specular, shininess 0), so it shows no highlight.

## The files

| File | Face u | Face v | Curves on (L) | PRC SHA-256 |
|---|---|---|---|---|
| `blenddom-control` | [0, 2 pi] | [0, 10] | [0, 10] | `99ee1e56ae666be54f35fe30a91f90ac203abed79b977c78a18c6e989675b8e3` |
| `blenddom-vnarrow` | [0, 2 pi] | [2, 8] | [0, 10] | `a0d18c5955f9d8a7492895a5f0bafadfef2ee38a5cbad2c9a2196976fd78fc04` |
| `blenddom-vwide` | [0, 2 pi] | [0, 20] | [0, 10] | `484cbfc03e6e3c52ea4e4455d8ec93d88b88454957d6ed6789e9e27622d1f963` |
| `blenddom-uhalf` | [0, pi] | [0, 10] | [0, 10] | `1bcaa1247311c2f5547a91bb2f187a0db648891704321d47eab69d09ff54fefb` |
| `blenddom-unit` | [0, 2 pi] | [0, 10] | [0, 1] | `9d72752bd444601c68b8e6ff9278fe34cbb16dd710de2d95f3fb2314a83c546a` |

`blenddom-unit` has the arrangement of a strip whose curves are defined on [0, 1] while the face asks for a v of
[0, 10]: here, on a cylinder.

## Readings

Every prediction takes the tangent as blendtan found it in Acrobat: the centre curve's derivative, unitized, with
T x R not rescaled and the centre curve as the base point, so P(u, v) = C(v) + cos(u) R + sin(u) (T x R), with
R = O(v) - C(v) and T = (0, 0, 1). Only the handling of the domain differs:

1. the face's domain, with v held to the curves' range;
2. the face's domain as stored, the line extrapolated and the NURBS clamped;
3. the face's domain as stored, both curves extrapolated;
4. u forced to [0, 2 pi] whatever the face says, v as stored, the line extrapolated and the NURBS clamped;
5. the face's domain ignored: v over the curves' range and u over [0, 2 pi].

Where the NURBS is clamped and the line is not, R leans: at v past the end, R = (2, 0, L - v). Each section is
then an ellipse in a tilted plane, which still projects onto the radius-2 circle seen from above, but reaches up
to z = v + (v - L) = 2v - L.

## Predictions

| File | (1) held | (2) as stored, NURBS clamped | (3) as stored, both extrapolated | (4) u forced | (5) domain ignored |
|---|---|---|---|---|---|
| `blenddom-control` | cylinder, z 0 to 10 | the same | the same | the same | the same |
| `blenddom-vnarrow` | cylinder, z 2 to 8 | z 2 to 8 | z 2 to 8 | z 2 to 8 | cylinder, z 0 to 10 |
| `blenddom-vwide` | cylinder, z 0 to 10 | cylinder to z 10, then tilted sections up to z 30 | cylinder, z 0 to 20 | as (2) | cylinder, z 0 to 10 |
| `blenddom-uhalf` | HALF cylinder (y >= 0), z 0 to 10 | half cylinder | half cylinder | FULL cylinder | full cylinder |
| `blenddom-unit` | a band, z 0 to 1 | a band at z 0 to 1, then tilted sections up to z 19 | cylinder, z 0 to 10 | as (2) | a band, z 0 to 1 |

`predicted-<file>.png` draws each reading for each file, computed from the formulas above; the figure under each
picture gives its z range. They are not the output of any reader.

How the files separate the readings:

* `vnarrow` separates (5) from the rest: does a reader honour the face's v at all?
* `uhalf` separates (4) and (5) from the rest: does it honour the face's u?
* `vwide` separates (1), (2) and (3) by height: 10, 30 or 20, with (2)'s top half visibly tilted.
* `unit` asks the same as `vwide`, with the curves on [0, 1].
* `control` is the reference: the same cylinder under every reading.

## What Acrobat draws

Measured on screenshots at Acrobat's default view, with the disc (14 units across) as the scale:

| File | Acrobat | Reading |
|---|---|---|
| `blenddom-control` | the cylinder, z 0 to 10 | every reading |
| `blenddom-vnarrow` | a shorter cylinder, clear of the disc: z 2 to 8 | not (5) |
| `blenddom-uhalf` | a half cylinder | not (4) or (5) |
| `blenddom-vwide` | the cylinder, z 0 to 10, with nothing above it | (1), or both curves clamped |
| `blenddom-unit` | a band, z 0 to 1 | (1), or both curves clamped |

So Acrobat honours the face's u and v domain. Past the curves' ranges, `blenddom-vwide` and `blenddom-unit` show
nothing; but they cannot tell v held to the curves' range, reading (1), from both curves CLAMPED: with both held at
their end points, every section past the end is the same circle, and the surface there has no area. Round 2
separates the two, and it is the clamping (see below). `blenddom-vnarrow` rules out stretching the face's domain
onto the curves' range, because its narrower domain is drawn narrower.

## Round 2 (11 December 2026)

Two more questions, each a pair. All four files have the same reference disc (matte) and open with the page height
fitted to the window.

### Whose parameter range holds v?

In the five files above both curves are defined on the same range, so they cannot say whether a face is held to
the centre curve's range, the origin curve's, or where both are defined. These two give the curves different
ranges. The face is u [0, 2 pi], v [0, 10] in both.

| File | Centre line on | Origin NURBS on | PRC SHA-256 |
|---|---|---|---|
| `blenddom-r2-oshort` | [0, 10] | [0, 5] | `000c80fc3dd20e7673ae2b0e8cc5aa20fbceb99cbf4a5bfa941faf46097b3f1c` |
| `blenddom-r2-cshort` | [0, 5] | [0, 10] | `603d0ac78563c635019c3ef89966d7e0080078e178e8d4314f0c68d1e4042381` |

| v is held to | `blenddom-r2-oshort` | `blenddom-r2-cshort` |
|---|---|---|
| (i) where both curves are defined | cylinder, z 0 to 5 | cylinder, z 0 to 5 |
| (ii) the centre curve's range, the origin curve extrapolated | cylinder, z 0 to 10 | cylinder, z 0 to 5 |
| (iii) the centre curve's range, the origin curve clamped | cylinder to z 5, then tilted sections up to z 15 | cylinder, z 0 to 5 |
| (iv) the origin curve's range, the line extrapolated | cylinder, z 0 to 5 | cylinder, z 0 to 10 |

`predicted-blenddom-r2-oshort.png` and `predicted-blenddom-r2-cshort.png` draw each reading.

### A NULL tangent curve written as a reference

A pointer to a curve can be written inline, or as a reference to a curve already written, by its identifier. A
NULL tangent curve is written inline here (as the type ROOT, 0), and in nanoPRC's strip as a reference with
identifier 0. If identifiers count from 1, identifier 0 names nothing and is NULL; if they count from 0, it names the
first curve written.

These two files have exactly blendtan-twist's curves (a NURBS line along z for the centre, the cubic origin curve,
the face domain u [0, 2 pi], v [0, 1]) and differ only in how the NULL tangent is written:

| File | tangent_curve | PRC SHA-256 |
|---|---|---|
| `blenddom-r2-tannull` | inline, ROOT | `fdcbeae3719ce8132483cb68de0d2b56a03d6015349883f9ca550b03d59cfc82` |
| `blenddom-r2-tanref0` | a reference, identifier 0 | `1c08427a2a323ba984ec572d6bd894d3fac65e08908598896bcf5c8b987cec1d` |

If the two draw the same, identifier 0 is read as no tangent curve; `blenddom-r2-tannull` draws as blendtan-twist
did (the centre curve's derivative). If `blenddom-r2-tanref0` draws differently, or not at all, identifier 0 is read
as something else.

### What Acrobat draws in round 2

Measured on screenshots at the default view, against the control's height-to-width ratio of 2.3 for a cylinder 10
high:

| File | Acrobat |
|---|---|
| `blenddom-r2-oshort` | the cylinder to about z 5, then sections leaning up to about z 15 (ratio 3.7) |
| `blenddom-r2-cshort` | an open rim at about z 5, with a sheet leaning up from it to about z 10 on one side (ratio 2.3) |
| `blenddom-r2-tannull` | blendtan-twist's twisted surface |
| `blenddom-r2-tanref0` | the same surface, pixel for pixel the same size |

`blenddom-r2-oshort` is reading (iii): v runs to 10 and the origin curve is held at its end. `blenddom-r2-cshort` is
none of (i) to (iv): v runs to 10 there too, and it is the CENTRE line that is held at its end, at z 5, while the
origin curve goes on. Its sections tilt about the fixed centre point, so one side rises to z 10 while the other
falls inside the cylinder.

So on all nine files Acrobat runs u and v over the face's domain as stored, and evaluates each curve CLAMPED to its
own parameter range: past its end, a curve stays at its end point. Where both curves are past their ends, the
surface has no area, which is why `blenddom-vwide` and `blenddom-unit` show nothing there.

A NULL tangent curve written as a reference with identifier 0 is read as no tangent curve: `blenddom-r2-tanref0`
draws as `blenddom-r2-tannull` does.
