#ifndef LOADER_H
#define LOADER_H

#include "types.h"
#include "vm.h"

void vm_load_bytecode(VM* vm, const Instruction* bytecode, size_t size);

// v0.5 : charge le constant pool dans constant_zone.
// NB GC : si des constantes sont des pointeurs (strings...), le pool
// DOIT figurer dans les racines de gc_collect (comme le CodeObject).
void vm_load_constants(VM* vm, const Value* constants, size_t count);

// v0.6 (D8) : cree une fonction (CodeObject dans code_zone) SANS en faire
// le programme principal. Retourne le pointeur a boxer (value_ptr) pour
// l'appeler (CALL) ou le poser dans le constant pool.
CodeObject* vm_new_function(VM* vm, const Instruction* code, size_t length,
                            uint16_t max_stacksize);

#endif

