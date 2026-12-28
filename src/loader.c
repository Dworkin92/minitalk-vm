#include "loader.h"
#include "memory.h"
#include <stdio.h>
#include <string.h>

// Le bytecode vit entierement dans code_zone (zone dediee du heap) :
//  - un chunk CodeObject (metadonnees)
//  - un chunk pour le tableau d'instructions (8 octets chacune)

void vm_load_bytecode(VM* vm, const Instruction* bytecode, size_t size) {
    CodeObject* co = (CodeObject*)heap_alloc(
        vm->heap, &vm->heap->code_zone, sizeof(CodeObject), OBJ_CODE);
    if (!co) { fprintf(stderr, "loader: echec allocation CodeObject\n"); exit(1); }

    Instruction* code = (Instruction*)heap_alloc(
        vm->heap, &vm->heap->code_zone, size * sizeof(Instruction), OBJ_CODE);
    if (!code) { fprintf(stderr, "loader: echec allocation bytecode\n"); exit(1); }

    memcpy(code, bytecode, size * sizeof(Instruction));

    co->length = size;
    co->code   = code;

    vm->code_object = co;
    vm->ip = 0;
}

// v0.5 : le constant pool vit dans constant_zone (zone dediee du heap).
// Porte de sortie des constantes trop grandes pour l'immediat 40 bits
// et des valeurs non immediates (doubles, nil, booleans, strings...).
void vm_load_constants(VM* vm, const Value* constants, size_t count) {
    if (count == 0) return;

    Value* pool = (Value*)heap_alloc(
        vm->heap, &vm->heap->constant_zone, count * sizeof(Value), OBJ_CONST);
    if (!pool) { fprintf(stderr, "loader: echec allocation constant pool\n"); exit(1); }

    memcpy(pool, constants, count * sizeof(Value));

    vm->constants = pool;
    vm->constant_count = count;
}

