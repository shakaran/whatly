# whisper.cpp, CPU part only

Speech recognition for the voice notes. Unmodified files from
<https://github.com/ggml-org/whisper.cpp>, version 1.9.6, MIT licence (see
`LICENSE`). Left out: the GPU and accelerator backends, the processors other than
x86-64 and ARM64, the examples and the bindings.

To update: copy the same files from the new release, and change the version in
`CMakeLists.txt` and `ggml/ggml-version.h`. Those two, `no-aneforge.cpp` and this
file are ours.
