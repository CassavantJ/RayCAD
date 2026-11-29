# Licence texts shipped with the Windows package

Qt is used under LGPL-3.0-only, which is a set of extra permissions on top of GPL-3.0, so both texts ship
(`stage.py` copies them into the package's `licenses/` folder as `Qt-LGPL-3.0-only.txt` and
`Qt-GPL-3.0-only.txt`). The prebuilt Qt kit that `tools/fetch_qt.py` installs has no licence files, so the texts
are kept here. They are the Free Software Foundation's verbatim texts, which the FSF allows anyone to copy:

| File | Text | SHA-256 |
|-|-|-|
| `GPL-3.0-only.txt` | GNU General Public License, version 3, 29 June 2007 | `8ceb4b9ee5adedde47b31e975c1d90c73ad27b6b165a1dcd80c7c545eb65b903` |
| `LGPL-3.0-only.txt` | GNU Lesser General Public License, version 3, 29 June 2007 | `a853c2ffec17057872340eee242ae4d96cbf2b520ae27d903e1b2fef1a5f9d1c` |

They were copied from GNU packages' own copies of the texts (GCC's `COPYING3` and libunistring's `COPYING.LIB`,
as Git for Windows installs them); the hashes above are of those files. Every other licence text in the package
comes from the build itself: the `copyright` file vcpkg installs for each port, `LICENSE`, `THIRD_PARTY.md` and
the vendored code's own files under `third_party/`.
