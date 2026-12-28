#ifndef LOADER_H
#define LOADER_H

#include "types.h"
#include "vm.h"

void vm_load_bytecode(VM* vm, const Instruction* bytecode, size_t size);

// v0.5 : charge le constant pool dans constant_zone.
// NB GC : si des constantes sont des pointeurs (strings...), le pool
// DOIT figurer dans les racines de gc_collect (comme le CodeObject).
void vm_load_constants(VM* vm, const Value* constants, size_t count);

#endif

