# OxCAM

OxCAM is a clean-room, open-source CAM program: it turns a STEP model into toolpaths and G-code
for milling machines and lathes, with stock simulation and collision checks along the way.

!!! warning "Dry-run every program"
    The G-code has not been validated on a physical controller yet. Dry-run every program on
    your machine before you cut.

- [Getting started](getting-started.md): from a model to a G-code program.
- [Formulas and variables](formulas.md): fields worked out from the tool, the cutting values and
  your own variables.
- [Post processors](posts/README.md): how posting works, and how to write a post for your
  machine.

The source, the releases and the issue tracker are on
[GitHub](https://github.com/just-push-it/OxCAM). Questions, ideas and show-and-tell: the
[OxCAM Discord server](https://discord.gg/kUUKaJesYF).
