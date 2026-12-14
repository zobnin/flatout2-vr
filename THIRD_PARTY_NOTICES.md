# Third-party notices

This project builds on the work of others. FlatOut 2 itself belongs to its rights holders and is not covered by this project's license.

- **[FlatOut 2 for PortMaster](https://github.com/badcats72/flatout2-portmaster/tree/a806cde5e42762fd3c9b836b2b988521303c7c2d)** by badcats72 provided the starting point for this port, including the ARM64 runtime, Direct3D 9 renderer, recompilation scripts and technical notes. Copyright (c) 2026 badcats72. The [MIT license](LICENSE) is included in this repository.
- **[FlatOut 2 VR for PC](https://github.com/Saikava/flatout2-vr/tree/3b609a6dc2e75ec16ca6849cc94929031ba074e2)** by Ivan Filatov (Saikava) provided the cockpit research, driver eye placement, steering animation interpolation, cockpit glass rendering, dashboard layouts and fitting, and race state checks for HUD visibility adapted for Quest. Copyright (c) 2026 Ivan Filatov. The [MIT license](quest/app/src/main/assets/licenses/Saikava-flatout2-vr.txt) is included in the APK.
- **Gradle Wrapper** (`quest/gradle/wrapper/` and launch scripts) uses the Apache License 2.0. The wrapper JAR includes its license in `META-INF/LICENSE`.
- **NFSU2 recompiled port** (https://github.com/manuelpllull/nfsu2-recompiled-r36s): the runtime and part of the scripts come from it. Its code is released under the MIT License.
- **MojoShader** (`third_party/mojoshader`, zlib license, see its `LICENSE.txt`), distributed unmodified.
- **stb** (`third_party/stb`), public domain or MIT.
- **SDL2, EGL, OpenGL ES and other headers** in `runtime/sdk`, under their own licenses.
- **pcrecomp** (https://github.com/sp00nznet/pcrecomp) is used to build the port. Its license:

```
MIT License

Copyright (c) 2026 sp00nz

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```
