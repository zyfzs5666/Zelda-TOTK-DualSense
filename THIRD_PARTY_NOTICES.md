# Third-Party Notices

This project contains original native Windows code. The following projects
were consulted as protocol, platform or interoperability references:

- SDL3 by Sam Lantinga and contributors, zlib license. The game already uses
  SDL3 for input; this project observes the SDL rumble imports rather than
  replacing SDL input.
- Linux `hid-playstation` by Sony Interactive Entertainment, Jiri Kosina and
  kernel contributors, GPL-2.0-only. Used as a public protocol reference for
  DualSense report IDs, validation flags and actuator fields. No Linux kernel
  source is compiled into this project.
- DualSense-Windows by Ludwig Füchsl and contributors, MIT license. Used as a
  public reference for trigger effect layouts.
- trigger-control by BananaWorks07 and contributors. Used as a field
  verification reference for trigger flags.
- TotK Recomp by valentderah and contributors, MIT license. This project
  targets its documented runtime interfaces and exact `0.5.0+afae80c9`
  address layout.
- MacNativeGames contributors, MIT license. The existing runtime's player
  position chain and `hid_feedback` behavior are documented in TotK Recomp.

The portable archive includes the project's executables and bridge DLL. They use Windows system DLLs and the Universal C Runtime. Native builds use mingw-w64 startup code and LLVM compiler support under their applicable runtime terms. The LLVM license and runtime exception appear in [docs/llvm-license.txt](docs/llvm-license.txt). SDL3 comes from the user's separate installation of TotK Recomp.
