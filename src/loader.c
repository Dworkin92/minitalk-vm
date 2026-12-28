#include "loader.h"
#include "memory.h"
#include <stdio.h>
#include <string.h>

// Le bytecode vit entierement dans code_zone (zone dediee du heap) :
//  - un chunk CodeObject (metadonnees)
//  - un chunk pour le tableau d'instructions (8 octets chacune)

static CodeObject* code_alloc(VM* vm, const Instruction* bytecode,
                               size_t length, uint16_t max_stacksize) {
    CodeObject* co = (CodeObject*)heap_alloc(
        vm->heap, &vm->heap->code_zone, sizeof(CodeObject), OBJ_CODE);
    if (!co) { fprintf(stderr, "loader: echec allocation CodeObject\n"); exit(1); }

    // v0.6 : OBJ_CODEBUF et pas OBJ_CODE -- gc_mark traverse les OBJ_CODE
    // en lisant leurs donnees comme un CodeObject ; le tampon d'instructions
    // contient des mots bruts et ne doit JAMAIS etre traverse (0xC0000005).
    // Il est marque (protege du sweep) mais sans descendance.
    Instruction* code = (Instruction*)heap_alloc(
        vm->heap, &vm->heap->code_zone, length * sizeof(Instruction), OBJ_CODEBUF);
    if (!code) { fprintf(stderr, "loader: echec allocation bytecode\n"); exit(1); }

    memcpy(code, bytecode, length * sizeof(Instruction));

    co->length        = length;
    co->code          = code;
    co->max_stacksize = max_stacksize;
    return co;
}

// Programme principal : fenetre par defaut de 16 slots
void vm_load_bytecode(VM* vm, const Instruction* bytecode, size_t size) {
    vm->code_object = code_alloc(vm, bytecode, size, 16);
}

// v0.6 : fonction appelable (a boxer via value_ptr, cf loader.h)
CodeObject* vm_new_function(VM* vm, const Instruction* code, size_t length,
                            uint16_t max_stacksize) {
    return code_alloc(vm, code, length, max_stacksize);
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

