# Which order does a viewer read the matrix of a 3D Linear function in?

Five files, built 22 December 2026. *PRC_TYPE_MATH_FCT_3D_Linear* (type 911) stores `mat`, nine doubles,
then `vect`, three doubles. Its table says `mat` is "Matrix[3][3] stored row by row". Two readings of the
nine stored values m0 to m8 are in use:

* **row reading:** x' = m0·x + m1·y + m2·z + vect[0], and likewise y' from m3, m4, m5 and z' from m6, m7, m8;
* **column reading:** x' = m0·x + m3·y + m6·z + vect[0], and likewise y' from m1, m4, m7 and z' from m2, m5, m8.

These files show which one Adobe Acrobat uses.

## What is in each file

Each file holds one wire body and no tessellation: a circle of radius 15, centred on the origin in the XY
plane (z = 0). In four of the files the circle is the base curve of a *PRC_TYPE_CRV_Transform* whose function
is a 3D Linear function; only the stored `mat` and `vect` differ.

| File | Stored `mat` (m0 … m8) | `vect` | Row reading | Column reading |
|---|---|---|---|---|
| `m911-circle` | (no transform: the circle itself) | | flat | flat |
| `m911-identity` | 1 0 0, 0 1 0, 0 0 1 | 0 0 0 | flat | flat |
| `m911-R` | 1 0 0, 0 1 0, **0.5** 0 0 | 0 0 0 | z' = 0.5x: **tilted** | x' = x + 0.5z = x: flat |
| `m911-C` | 1 0 **0.5**, 0 1 0, 0 0 1 | 0 0 0 | x' = x + 0.5z = x: flat | z' = 0.5x + z = 0.5x: **tilted** |
| `m911-vect` | 1 0 0, 0 1 0, 0 0 1 | 0 0 **10** | lifted to z = 10, flat | lifted to z = 10, flat |

`m911-R` and `m911-C` store transposed matrices. Under either reading exactly one of them tilts, and the tilted
circle is the same in both cases: it rises from z = −7.5 at x = −15 to z = +7.5 at x = +15, a slope of 0.5.
So the answer is which of the two files tilts, not what the tilt looks like.

`m911-circle` shows that the circle itself draws. `m911-identity` shows that a transformed curve with type 911
draws at all. If `m911-identity` shows nothing, the other three transformed files cannot be read.
`m911-vect` shows that `vect` is added after the matrix product. Its matrix is the identity, so the result
does not depend on the reading.

## The view

All five files have the same default view. It looks along +y from the −y side, 10 degrees above the XY plane,
with world z up on the page. Its `/C2W` is identical in all five. From there:

* a **flat** circle appears as a thin, level ellipse, 30 wide;
* the **tilted** circle appears as an ellipse slanting up to the right at about 27 degrees;
* the **lifted** circle in `m911-vect` appears as a thin, level ellipse above where the flat one sits.

Please take each screenshot in the default view without rotating the model, so that "level" and "slanting"
keep their meaning. The axis triad in the corner of the 3D view also shows which way z points.

## The poster images

None are baked in: a poster drawn by any reader would show that reader's answer.

## The PRC

Each PDF's PRC is also supplied on its own, as `m911-*.prc`. Each PRC is the same bytes as the decompressed
stream inside its PDF.

| File | PDF SHA-256 | PRC SHA-256 |
|---|---|---|
| `m911-circle` | `aa3010b8188183054185c4d984cc19a24ebb34278436089eafd660caa74ce8f4` | `367a8233cc7362be9b7b1a8e9dffeeb0fd9f22207dc08b84f29d4416992d7a0b` |
| `m911-identity` | `64dc3f650c35ee3dcade52bad88cc61692a287f6024f75a3eb1378bc7550374e` | `c764046b24ccf424f5177701b9cb324d5055f5aadd43b25c619f8d628d854ed0` |
| `m911-R` | `b73959b44ddeb04889107f4c737ec5a558ddb4da7323d9fbb897bebdd7eafdb8` | `c8a78d2fd52991b80137c0e7aa3c95beeaca01b411c7c0b4899ae025ede98b94` |
| `m911-C` | `76e96605aacfe4e2a534e37d4d4c2911bd1510aa6228feecc5f4009086324df3` | `be358540eb281986ce6fb1e9366f25437195442d625caca11f16d418feea9944` |
| `m911-vect` | `f2e0b51019ceabcc44478c3f8ec526bab36afa6f1c0c5a3c83420e97bd574dd6` | `92e17a25c0b05b20c1f1446d42811dbf5230de4c9fa7bd5f8db0574fbf5e2348` |

## Read in this order

1. `m911-circle`, then `m911-identity`. Both should show the same level ellipse.
2. `m911-R` and `m911-C`. Note which one slants.
3. `m911-vect`. Note whether the ellipse sits higher than in `m911-identity`.

For each file, it would help to note whether the model tree lists the part, and what the default view shows.

## Result in Acrobat

Read on 22 December 2026 in Adobe Acrobat, Windows 11, default view, not rotated.

- `m911-circle` and `m911-identity`: the same thin, level ellipse. A transformed curve with type 911 draws.
- `m911-R`: a level ellipse, the same as `m911-identity`.
- `m911-C`: an ellipse slanting up to the right, the tilted circle.
- `m911-vect`: a level ellipse, higher on the screen and thinner than in `m911-identity`. The circle is
  lifted to z = 10, so `vect` is added after the matrix product.

**Acrobat uses the column reading:** x' = m0·x + m3·y + m6·z + vect[0], y' = m1·x + m4·y + m7·z + vect[1],
z' = m2·x + m5·y + m8·z + vect[2].

The model tree was not recorded.
