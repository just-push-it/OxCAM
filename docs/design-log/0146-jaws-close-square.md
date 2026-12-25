# DL-0146: A vise's jaws close square to the fixed jaw

- **Status:** implemented
- **Module:** libs/document (workholding templates, cache keys)
- **Patent gate:** none (geometry of a vise)
- **Author(s):** OxCAM contributors

## Problem

The setup wizard sent the moving jaw along the line between the middles of the two picked faces,
and the pose laid the stock's X along the same line. The middles are opposite only when the faces
are: a jaw that is shorter, stepped or has a hole at one end has its middle elsewhere. The jaw then
closed at a slant and the stock was held turned from the jaws (#569).

## Approach

- **The way across** (`squareAcross`) is face A's normal, square to up, on the side face B is on.
  The wizard's member directions and `holdingAxis` both use it. The line between the middles is
  left where face A is not flat, and where it is within 1e-6 of the normal: a vise with opposite
  faces keeps its numbers to the last bit.
- **Where the stock sits along the jaws** is as before: centred on the middle of face A.
- **Saved vises** (`straightenJawTravel`, when a workholding file or a project is read). The file does
  not say who set a member's direction, but the wizard's is the line between the middles, which the
  saved datums give again. A direction within 1e-8 of it, on faces that are not opposite, becomes
  square. Any other direction stays. The travel range is worked out again from the openings, since
  the opening along the slant was longer than the gap. The file on disk changes only when it is saved.
- **A member that moves several jaw pairs** is worked out once, from the values in the file. It
  becomes straight only where all its pairs ask for the same direction, and stays as stored where
  they don't. Reading a saved file again changes nothing more.
- **Limit:** where a jaw face or up was picked again after the wizard, the direction is no longer the
  line between the saved middles. It looks typed, and stays.
- **Cache keys:** a straightened vise is another input, so its setups' toolpaths are out of date. A
  vise with a typed direction on offset faces reads the same as before but holds the stock elsewhere:
  `keyText` marks it (`square_to_jaws`). `kToolpathRevision` stays, so no other project is
  regenerated.

## Tests

- `tests/unit/document/JawTravelTest.cpp`
