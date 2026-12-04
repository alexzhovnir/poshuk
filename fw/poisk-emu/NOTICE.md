# Чужой код и данные

The emulator's code is our own. Some logic and tables follow these sources:

- **Poisk-1 Emulator**, Dmytro Koshovyi, MIT License, © 2026
  (https://github.com/koshovyi/Poisk1). Used for: the logic of the B504/B942 controllers and the fallback keyboard table.
- **MAME** `src/mame/ussr/poisk1.cpp`, `kb_poisk1.h`, `src/devices/bus/isa/p1_fdc.cpp`, `p1_hdc.cpp`, `cgapal.cpp`.
  License BSD-3-Clause, copyright holders Sergey Svishchev and Wilbert Pol. Used for: port and bit facts, the video model, the CGA palette and the keyboard matrix.
- **tiny386**, BSD-3-Clause. It is only a reference core for the differential CPU test (`tests/diff_cpu.c`) and is not part of the firmware.

BSD-3-Clause: redistribution in source or binary form is allowed if the copyright notice, the license conditions and the disclaimer are kept, and the authors' names are not used to promote derived products.

ROM dumps of the Poisk BIOS, disk images and programs are not in git. You load them yourself (see README.md).
