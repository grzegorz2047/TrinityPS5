# ACO: one large allocation less

`aco-postra-rows.patch` changes one pass of Mesa's shader compiler ACO (MIT, as Mesa). The pass kept
an array of 4 KiB for each block of a shader in one piece. With the patch it keeps an array only
while a later block can still read it. The machine code must stay the same.

`run.sh` proves that on a PC without an AMD card. It builds the driver with and without the patch,
compiles random shaders from `gen.py` with both for several simulated GPUs, and compares the results
byte for byte. Four drivers with one fault each show that the comparison would notice a mistake.
