# ACO: the same comparison with DXIL shaders

`tools/aco-rows` compares two builds of Mesa's shader compiler with shaders from a random generator. This does it with
a folder of compiled D3D12 shaders (DXIL). They are read where they are; none belongs into this repository.

1. `build.sh` makes a kit: RADV without the patches, with one, two and three of them, and with faults on purpose, plus
   [dxil-spirv](https://github.com/HansKristian-Work/dxil-spirv), the translator of vkd3d-proton. All from public sources.
2. `dxil.py extract` takes the shaders out of a folder of files, each once.
3. `run.sh` translates them, picks a sample, compiles it with each driver for a simulated GFX1013 and compares the
   machine code byte for byte, with the time and the peak memory of each compile.

The workflow runs all of this with the test shaders of dxil-spirv.

`console_heap.sh` builds the heap that the driver has on the console as a library for the computer. With it `real` shows
how much direct memory a compile takes and how much of it stays taken afterwards. glibc's figures do not show that.
