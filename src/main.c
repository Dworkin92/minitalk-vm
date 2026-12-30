#include "vm.h"
#include "loader.h"
#include "utils.h"
#include "memory.h"
#include <stdio.h>
#include <string.h>

void run_all_tests(void);

int main(void) {
    printf("== myVM v0.7 (fenetres + objets) ==\n");
    printf("sizeof(ChunkHeader)=%zu  sizeof(Value)=%zu  sizeof(Instruction)=%zu\n\n",
           sizeof(ChunkHeader), sizeof(Value), sizeof(Instruction));

    // 1. Execution de bytecode (addition)
    VM* vm = vm_new();
    Instruction program[] = {
        INST_LOAD(1, 10),
        INST_LOAD(2, 20),
        INST_ADD(3, 1, 2),
        INST_PRINT(3),
        INST_HALT
    };
    vm_load_bytecode(vm, program, sizeof(program) / sizeof(program[0]));
    vm_run(vm);
    vm_free(vm);

    // 2. Heap + objets + GC avec valeurs NaN-boxes
    vm = vm_new();
    char* str = heap_alloc(vm->heap, &vm->heap->object_zone, 10, OBJ_STRING);
    strcpy(str, "Bonjour");
    printf("Chaine allouee : %s\n", str);

    int64_t* num = heap_alloc(vm->heap, &vm->heap->object_zone,
                              sizeof(int64_t), OBJ_INT);
    *num = 42;
    printf("Entier alloue : %lld\n", (long long)*num);

    // Array mixte : deux entiers NaN-boxes + un pointeur vers une string
    ArrayObject* arr = heap_alloc(vm->heap, &vm->heap->object_zone,
                                  sizeof(ArrayObject), OBJ_ARRAY);
    arr->length = 3;
    arr->elements = heap_alloc(vm->heap, &vm->heap->object_zone,
                               3 * sizeof(Value), OBJ_ARRAYBUF);
    arr->elements[0] = value_int(100);
    arr->elements[1] = value_ptr(str);   // le GC devra suivre celle-ci
    arr->elements[2] = value_int(200);
    printf("Array alloue : [%lld, ptr, %lld]\n",
           (long long)value_as_int(arr->elements[0]),
           (long long)value_as_int(arr->elements[2]));

    printf("Affichage type : ");
    value_print(value_int(42));      printf(" ");
    value_print(value_double(3.5));  printf(" ");
    value_print(VALUE_NIL);          printf(" ");
    value_print(VALUE_TRUE);         printf("\n");

    Value roots[] = { value_ptr(str), value_ptr(num), value_ptr(arr) };
    gc_collect(vm->heap, roots, 3);
    printf("GC passe sans crash (tag O(1), plus de heap_is_ptr dans mark).\n");
    vm_free(vm);

    // 3. Tests
    printf("\n");
    run_all_tests();
    return 0;
}
