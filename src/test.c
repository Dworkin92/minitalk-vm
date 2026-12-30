#include "vm.h"
#include "loader.h"
#include "utils.h"
#include "memory.h"
#include <stdio.h>
#include <string.h>

static int tests_run = 0;

#define RUN_TEST(fn)                            \
    do {                                        \
        tests_run++;                            \
        printf("  [%d] %-28s ... ", tests_run, #fn); \
        fn();                                   \
        printf("OK\n");                          \
    } while (0)

// 1. Tailles deterministes des structures
static void test_struct_sizes(void) {
    CHECK(sizeof(ChunkHeader) == 8,  "sizeof(ChunkHeader) != 8");
    CHECK(sizeof(Value) == 8,        "sizeof(Value) != 8");
    CHECK(sizeof(Instruction) == 8,  "sizeof(Instruction) != 8");
    CHECK(sizeof(ArrayObject) == 16, "sizeof(ArrayObject) != 16");
}

// 2. Round-trip encodage/decodage de l'instruction compacte
static void test_instruction_encoding(void) {
    Instruction w = ins_encode(OP_LOAD, 3, 15, 14, 13, 42);
    CHECK(INS_OPCODE(w) == OP_LOAD, "opcode mal encode");
    CHECK(INS_REG1(w) == 3,   "reg1 mal encode");
    CHECK(INS_REG2(w) == 15,  "reg2 mal encode");
    CHECK(INS_REG3(w) == 14,  "reg3 mal encode");
    CHECK(INS_FLAGS(w) == 13, "flags mal encodes");
    CHECK(INS_IMM(w) == 42,   "immediate mal encode");

    w = INST_LOAD(1, -12345);
    CHECK(INS_IMM(w) == -12345, "immediate negatif mal decode");

    w = INST_LOAD(1, INS_IMM_MIN);
    CHECK(INS_IMM(w) == INS_IMM_MIN, "borne basse mal decodee");
    w = INST_LOAD(1, INS_IMM_MAX);
    CHECK(INS_IMM(w) == INS_IMM_MAX, "borne haute mal decodee");

    Instruction prog[] = {
        INST_LOAD(1, 10), INST_ADD(3, 1, 2), INST_SUB(3, 3, 1),
        INST_MUL(3, 3, 2), INST_JUMP(0), INST_JUMP_IF(4, 9),
        INST_PRINT(3), INST_HALT
    };
    CHECK(INS_OPCODE(prog[0]) == OP_LOAD && INS_REG1(prog[0]) == 1
          && INS_IMM(prog[0]) == 10, "macro LOAD incorrecte");
    CHECK(INS_OPCODE(prog[1]) == OP_ADD && INS_REG2(prog[1]) == 1
          && INS_REG3(prog[1]) == 2, "macro ADD incorrecte");
    CHECK(INS_OPCODE(prog[5]) == OP_JUMP_IF && INS_REG1(prog[5]) == 4
          && INS_IMM(prog[5]) == 9, "macro JUMP_IF incorrecte");
    CHECK(INS_OPCODE(prog[7]) == OP_HALT, "macro HALT incorrecte");
}

// 3. Round-trip NaN-boxing (NOUVEAU v0.3)
static void test_nan_boxing(void) {
    // Entiers : zero, positifs, negatifs, bornes 48 bits
    int64_t ints[] = { 0, 42, -123, 100, 200,
                       VALUE_INT_MAX, VALUE_INT_MIN, 549755813887 };
    for (int i = 0; i < 8; i++) {
        Value v = value_int(ints[i]);
        CHECK(VALUE_IS_INT(v), "tag INT non reconnu");
        CHECK(!VALUE_IS_DOUBLE(v) && !VALUE_IS_PTR(v),
              "un int ne doit pas etre confondu avec un autre type");
        CHECK(value_as_int(v) == ints[i], "int round-trip KO");
    }
    // int(0) ne doit pas entrer en collision avec le NaN canonique
    CHECK(value_int(0) != VALUE_QNAN, "collision int(0) / NaN canonique");
    CHECK(!VALUE_IS_DOUBLE(value_int(0)), "int(0) decode comme double");

    // Pointeurs heap : alloue, taggue, retrouve
    Heap* heap = heap_init();
    char* str = heap_alloc(heap, &heap->object_zone, 10, OBJ_STRING);
    Value pv = value_ptr(str);
    CHECK(VALUE_IS_PTR(pv), "tag PTR non reconnu");
    CHECK(value_as_ptr(pv) == (void*)str, "ptr round-trip KO");
    CHECK(!VALUE_IS_INT(pv) && !VALUE_IS_DOUBLE(pv), "ptr confondu");

    // nil / booleans
    CHECK(VALUE_IS_NIL(VALUE_NIL) && !VALUE_IS_NIL(VALUE_TRUE), "nil KO");
    CHECK(VALUE_IS_BOOL(VALUE_TRUE) && VALUE_IS_BOOL(VALUE_FALSE)
          && !VALUE_IS_BOOL(VALUE_NIL), "bool KO");

    // Doubles : natifs, negatif, infini ; NaN canonise
    Value d1 = value_double(3.14);
    CHECK(VALUE_IS_DOUBLE(d1) && !VALUE_IS_INT(d1) && !VALUE_IS_PTR(d1),
          "double 3.14 mal taggue");
    CHECK(value_as_double(d1) == 3.14, "double round-trip KO");
    Value dn = value_double(-0.5);
    CHECK(value_as_double(dn) == -0.5, "double negatif round-trip KO");
    Value dinf = value_double(1.0 / 0.0);
    CHECK(VALUE_IS_DOUBLE(dinf), "infini doit rester un double");
    Value dnan = value_double(0.0 / 0.0);
    CHECK(dnan == VALUE_QNAN, "tout NaN doit etre canonise en VALUE_QNAN");
    CHECK(VALUE_IS_DOUBLE(dnan), "le NaN canonise reste un double");
    heap_free(heap);

    // falsy : nil, false, int 0 ; ni true ni les autres entiers
    CHECK(value_is_falsy(VALUE_NIL), "nil doit etre faux");
    CHECK(value_is_falsy(VALUE_FALSE), "false doit etre faux");
    CHECK(value_is_falsy(value_int(0)), "int 0 doit etre faux");
    CHECK(!value_is_falsy(VALUE_TRUE), "true doit etre vrai");
    CHECK(!value_is_falsy(value_int(7)), "int 7 doit etre vrai");
}

// 4. En-tete de chunk correct apres allocation
static void test_chunk_header(void) {
    Heap* heap = heap_init();
    char* str = heap_alloc(heap, &heap->object_zone, 10, OBJ_STRING);
    ChunkHeader* h = (ChunkHeader*)str - 1;

    size_t expected = sizeof(ChunkHeader) + ((10 + 7) & ~7);
    CHECK(h->size == expected, "taille totale du chunk incorrecte");
    CHECK(h->type == OBJ_STRING, "type du chunk incorrect");
    CHECK(h->marked == 0, "chunk ne doit pas etre marque a l'allocation");
    heap_free(heap);
}

// 5. Deux allocations distinctes, donnees intactes
static void test_multiple_allocations(void) {
    Heap* heap = heap_init();
    char* a = heap_alloc(heap, &heap->object_zone, 10, OBJ_STRING);
    char* b = heap_alloc(heap, &heap->object_zone, 20, OBJ_STRING);
    CHECK(a && b, "allocations echouees");
    strcpy(a, "Hello");
    strcpy(b, "World");
    CHECK(strcmp(a, "Hello") == 0 && strcmp(b, "World") == 0, "donnees corrompues");
    CHECK(a + 24 <= b, "les chunks ne doivent pas se chevaucher");
    heap_free(heap);
}

// 6. Allocation plus grande qu'une page -> doit echouer proprement
static void test_oversized_allocation(void) {
    Heap* heap = heap_init();
    void* too_big = heap_alloc(heap, &heap->object_zone,
                               (size_t)PAGE_SIZE, OBJ_OBJECT);
    CHECK(too_big == NULL, "une allocation > page doit retourner NULL");
    void* ok = heap_alloc(heap, &heap->object_zone, 1024, OBJ_OBJECT);
    CHECK(ok != NULL, "une allocation normale doit reussir");
    heap_free(heap);
}

// 7. Deuxieme page allouee quand la premiere est PLEINE
static void test_page_growth(void) {
    Heap* heap = heap_init();
    CHECK(heap->object_zone.page_count == 0, "zone doit demarrer sans page");
    heap_alloc(heap, &heap->object_zone, 100, OBJ_OBJECT);
    CHECK(heap->object_zone.page_count == 1, "1 page attendue");

    MemoryPage* p1 = heap->object_zone.pages[0];
    size_t rest = (size_t)(p1->end - p1->free_ptr);
    void* big = heap_alloc(heap, &heap->object_zone,
                           rest - sizeof(ChunkHeader), OBJ_OBJECT);
    CHECK(big != NULL, "remplissage de page echoue");
    CHECK(heap->object_zone.page_count == 1, "toujours 1 page apres remplissage");
    CHECK(p1->free_ptr == p1->end, "la page 1 doit etre pleine");

    heap_alloc(heap, &heap->object_zone, 8, OBJ_OBJECT);
    CHECK(heap->object_zone.page_count == 2, "2e page attendue");
    heap_free(heap);
}

// 8. GC : array mixte (ints + ptr) -> le mark suit UNIQUEMENT le ptr
static void test_gc_mixed_array(void) {
    Heap* heap = heap_init();
    ArrayObject* arr = heap_alloc(heap, &heap->object_zone,
                                  sizeof(ArrayObject), OBJ_ARRAY);
    arr->length = 3;
    arr->elements = heap_alloc(heap, &heap->object_zone,
                              3 * sizeof(Value), OBJ_ARRAYBUF);
    char* cible = heap_alloc(heap, &heap->object_zone, 10, OBJ_STRING);
    strcpy(cible, "vive");
    arr->elements[0] = value_int(100);      // entiers : ne doivent PAS
    arr->elements[1] = value_ptr(cible);    // etre suivis ; le ptr oui
    arr->elements[2] = value_int(-45);

    Value roots[] = { value_ptr(arr) };
    gc_collect(heap, roots, 1);

    ChunkHeader* arr_h = (ChunkHeader*)arr - 1;
    ChunkHeader* el_h  = (ChunkHeader*)arr->elements - 1;
    ChunkHeader* ci_h  = (ChunkHeader*)cible - 1;
    CHECK(arr_h->marked == 0 && el_h->marked == 0 && ci_h->marked == 0,
          "les marques doivent etre reinitialisees apres le sweep");
    heap_free(heap);
}

// 9. GC : les objets racine sont bien marques pendant la phase de mark
static void test_gc_marks_reachable(void) {
    Heap* heap = heap_init();
    char* root = heap_alloc(heap, &heap->object_zone, 10, OBJ_STRING);
    char* garbage = heap_alloc(heap, &heap->object_zone, 10, OBJ_STRING);
    (void)garbage;

    Value roots[] = { value_ptr(root) };
    gc_mark_roots(heap, roots, 1);

    ChunkHeader* rh = (ChunkHeader*)root - 1;
    CHECK(rh->marked == 1, "la racine doit etre marquee");
    gc_sweep(heap);
    CHECK(rh->marked == 0, "sweep doit remettre la marque a zero");
    heap_free(heap);
}

// 10. heap_is_ptr distingue pointeur du heap et entier (garde de debug)
static void test_heap_is_ptr(void) {
    Heap* heap = heap_init();
    char* p = heap_alloc(heap, &heap->object_zone, 10, OBJ_STRING);
    CHECK(heap_is_ptr(heap, p), "un pointeur du heap doit etre reconnu");
    CHECK(!heap_is_ptr(heap, (void*)100), "un entier brut doit etre rejete");
    CHECK(!heap_is_ptr(heap, NULL), "NULL doit etre rejete");
    // Depuis le NaN-boxing, le tag PTR est le discriminateur O(1)
    CHECK(VALUE_IS_PTR(value_ptr(p)) && !VALUE_IS_PTR(value_int(100)),
          "le tag doit distinguer ptr et int");
    heap_free(heap);
}

// 11. Bytecode charge comme objet dans code_zone, executable
static void test_bytecode_as_object(void) {
    VM* vm = vm_new();
    Instruction program[] = {
        INST_LOAD(1, 10),
        INST_LOAD(2, 20),
        INST_ADD(3, 1, 2),
        INST_HALT
    };
    vm_load_bytecode(vm, program, sizeof(program) / sizeof(Instruction));

    CHECK(vm->code_object != NULL, "CodeObject non alloue");
    CHECK(vm->code_object->length == 4, "longueur du bytecode incorrecte");
    CHECK(heap_is_ptr(vm->heap, vm->code_object),
          "le CodeObject doit vivre dans le heap");
    CHECK(heap_is_ptr(vm->heap, vm->code_object->code),
          "les instructions doivent vivre dans le heap");

    vm_run(vm);
    CHECK(vm->base[3] == value_int(30), "R3 doit valoir int 30");
    CHECK(VALUE_IS_INT(vm->base[3]), "R3 doit etre un entier NaN-boxe");
    vm_free(vm);
}

// 12. Boucle : somme 0+1+...+5 = 15 via JUMP / JUMP_IF
static void test_loop_bytecode(void) {
    VM* vm = vm_new();
    Instruction program[] = {
        /* 0 */ INST_LOAD(1, 0),    // R1 = i = 0
        /* 1 */ INST_LOAD(2, 6),    // R2 = limite = 6
        /* 2 */ INST_LOAD(5, 1),    // R5 = constante 1
        /* 3 */ INST_LOAD(3, 0),    // R3 = somme = 0
        /* 4 */ INST_ADD(3, 3, 1),  // R3 += R1        <- debut boucle
        /* 5 */ INST_ADD(1, 1, 5),  // R1 += R5
        /* 6 */ INST_SUB(4, 1, 2),  // R4 = R1 - R2
        /* 7 */ INST_JUMP_IF(4, 9), // si R4 == 0 -> fin
        /* 8 */ INST_JUMP(4),       // sinon -> boucle
        /* 9 */ INST_PRINT(3),
        /*10 */ INST_HALT
    };
    vm_load_bytecode(vm, program, sizeof(program) / sizeof(Instruction));
    vm_run(vm);
    CHECK(vm->base[3] == value_int(15), "la somme 0..5 doit valoir 15");
    vm_free(vm);
}


// 13. Free-list : rembobinage du bump quand le chunk mort touche le sommet
static void test_free_list_bump_rewind(void) {
    Heap* heap = heap_init();
    char* a = heap_alloc(heap, &heap->object_zone, 10, OBJ_STRING);
    char* b = heap_alloc(heap, &heap->object_zone, 10, OBJ_STRING);
    strcpy(a, "garde");
    MemoryPage* p1 = heap->object_zone.pages[0];
    uint8_t* top_avant = p1->free_ptr;

    Value roots[] = { value_ptr(a) };
    gc_collect(heap, roots, 1);   // b est mort ET touche le sommet
    CHECK(p1->free_ptr < top_avant, "le sommet doit etre rembobine");
    CHECK(strcmp(a, "garde") == 0, "le survivant ne doit pas etre corrompu");

    char* b2 = heap_alloc(heap, &heap->object_zone, 10, OBJ_STRING);
    CHECK(b2 == b, "le chunk rembobine doit etre reutilise tel quel");
    CHECK(heap->object_zone.page_count == 1, "toujours une seule page");
    heap_free(heap);
}

// 14. Free-list : reuse d'un chunk libere en milieu de page (avec fusion)
static void test_free_list_reuse_midpage(void) {
    Heap* heap = heap_init();
    char* a = heap_alloc(heap, &heap->object_zone, 10, OBJ_STRING);
    char* b = heap_alloc(heap, &heap->object_zone, 10, OBJ_STRING);
    char* c = heap_alloc(heap, &heap->object_zone, 10, OBJ_STRING);
    char* d = heap_alloc(heap, &heap->object_zone, 10, OBJ_STRING);
    strcpy(a, "aaaa");
    strcpy(d, "dddd");

    Value roots[] = { value_ptr(a), value_ptr(d) };
    gc_collect(heap, roots, 2);   // b et c morts, adjacents -> run fusionne

    char* e = heap_alloc(heap, &heap->object_zone, 10, OBJ_STRING);
    CHECK(e == b, "le debut du run fusionne doit etre reutilise");
    char* f = heap_alloc(heap, &heap->object_zone, 10, OBJ_STRING);
    CHECK(f == c, "le reliquat de la scission doit etre reutilise");
    CHECK(heap->object_zone.page_count == 1, "pas de nouvelle page attendue");
    CHECK(strcmp(a, "aaaa") == 0 && strcmp(d, "dddd") == 0,
          "les survivants ne doivent pas etre corrompus");
    heap_free(heap);
}

// 15. Free-list : exact fit dans un run fusionne, sans nouveau bump
static void test_free_list_exact_fit(void) {
    Heap* heap = heap_init();
    char* a = heap_alloc(heap, &heap->object_zone, 10, OBJ_STRING);
    char* b = heap_alloc(heap, &heap->object_zone, 10, OBJ_STRING);
    char* c = heap_alloc(heap, &heap->object_zone, 10, OBJ_STRING);
    char* d = heap_alloc(heap, &heap->object_zone, 10, OBJ_STRING);
    char* e = heap_alloc(heap, &heap->object_zone, 10, OBJ_STRING);

    Value roots[] = { value_ptr(a), value_ptr(e) };
    gc_collect(heap, roots, 2);   // b,c,d morts -> run fusionne de 72 octets

    MemoryPage* p1 = heap->object_zone.pages[0];
    uint8_t* top_avant = p1->free_ptr;
    char* big = heap_alloc(heap, &heap->object_zone, 64, OBJ_STRING);
    // 8 (header) + 64 (donnees) = 72 : exact fit dans le run fusionne
    CHECK(big == b, "l'exact fit doit reprendre la zone fusionnee");
    CHECK(p1->free_ptr == top_avant, "le sommet ne doit pas avoir bouge");
    CHECK(heap->object_zone.page_count == 1, "pas de nouvelle page attendue");
    // remplit explicitement les 64 octets (pas de strcpy : une chaine
    // de 64 + NUL deborderait d'un chunk de 64 octets de donnees)
    for (int i = 0; i < 64; i++) big[i] = (char)('A' + (i % 26));
    CHECK(big[63] == (char)('A' + (63 % 26)),
          "les 64 octets doivent etre utilisables");
    heap_free(heap);
}


// 16. Division et modulo entiers (semantique C99 : troncature vers zero)
static void test_div_mod(void) {
    VM* vm = vm_new();
    Instruction program[] = {
        /* 0 */ INST_LOAD(1, 20),    // R1 = 20
        /* 1 */ INST_LOAD(2, 6),     // R2 = 6
        /* 2 */ INST_DIV(3, 1, 2),   // R3 = 20 / 6  = 3
        /* 3 */ INST_MOD(4, 1, 2),   // R4 = 20 % 6  = 2
        /* 4 */ INST_LOAD(5, -20),   // R5 = -20
        /* 5 */ INST_DIV(6, 5, 2),   // R6 = -20 / 6 = -3 (troncature)
        /* 6 */ INST_MOD(7, 5, 2),   // R7 = -20 % 6 = -2 (signe du dividende)
        /* 7 */ INST_LOAD(9, 1),     // R9 = 1
        /* 8 */ INST_DIV(8, 2, 9),   // R8 = 6 / 1   = 6
        /* 9 */ INST_HALT
    };
    vm_load_bytecode(vm, program, sizeof(program) / sizeof(Instruction));
    vm_run(vm);
    CHECK(vm->base[3] == value_int(3), "20 / 6 doit valoir 3");
    CHECK(vm->base[4] == value_int(2), "20 % 6 doit valoir 2");
    CHECK(vm->base[6] == value_int(-3), "-20 / 6 doit valoir -3 (C99)");
    CHECK(vm->base[7] == value_int(-2), "-20 % 6 doit valoir -2 (C99)");
    CHECK(vm->base[8] == value_int(6), "6 / 1 doit valoir 6");
    vm_free(vm);
}


// 17. Constant pool : LOAD_CONST, porte de sortie des grands entiers
static void test_load_const(void) {
    VM* vm = vm_new();
    Value constants[] = {
        value_int(1000000000000LL),  // 10^12 : trop grand pour l'immediat 40 bits
        value_double(2.5),
        VALUE_NIL,
        VALUE_TRUE
    };
    vm_load_constants(vm, constants, 4);
    CHECK(heap_is_ptr(vm->heap, vm->constants),
          "le pool doit vivre dans constant_zone (heap)");
    CHECK(vm->constant_count == 4, "taille du pool incorrecte");

    Instruction program[] = {
        /* 0 */ INST_LOAD_CONST(1, 0),   // R1 = 10^12
        /* 1 */ INST_LOAD_CONST(2, 1),   // R2 = 2.5
        /* 2 */ INST_LOAD_CONST(3, 2),   // R3 = nil
        /* 3 */ INST_LOAD_CONST(4, 3),   // R4 = true
        /* 4 */ INST_HALT
    };
    vm_load_bytecode(vm, program, sizeof(program) / sizeof(Instruction));
    vm_run(vm);

    CHECK(vm->base[1] == value_int(1000000000000LL),
          "constante entiere 10^12 mal chargee");
    CHECK(VALUE_IS_DOUBLE(vm->base[2]) &&
          value_as_double(vm->base[2]) == 2.5,
          "constante double mal chargee");
    CHECK(VALUE_IS_NIL(vm->base[3]), "constante nil mal chargee");
    CHECK(vm->base[4] == VALUE_TRUE, "constante true mal chargee");
    vm_free(vm);
}


// 18. CALL/RETURN : fonction double(x), retour dans le slot appelant
static void test_call_simple(void) {
    VM* vm = vm_new();
    Instruction fn_code[] = {
        INST_ADD(1, 0, 0),      // slot1 = slot0 + slot0 (arg doublé)
        INST_RETURN(1)
    };
    CodeObject* fn = vm_new_function(vm, fn_code, 2, 2);
    Value constants[] = { value_ptr(fn) };
    vm_load_constants(vm, constants, 1);

    Instruction program[] = {
        INST_LOAD(2, 21),       // slot2 = 21 : argument (slot1 + 1)
        INST_LOAD_CONST(1, 0),  // slot1 = double
        INST_CALL(1, 1),        // double(21) -> retour dans slot1
        INST_PRINT(1),
        INST_HALT
    };
    vm_load_bytecode(vm, program, 5);
    vm_run(vm);
    CHECK(vm->base[1] == value_int(42), "double(21) doit valoir 42");
    CHECK(vm->frame_count == 0, "pile de frames non vide apres retour");
    vm_free(vm);
}

// 19. Recursion : factorielle(5) = 120 (fenetres imbriquees + self-ref)
static void test_call_recursive_fact(void) {
    VM* vm = vm_new();
    Instruction fact_code[] = {
        /* 0 */ INST_LOAD_CONST(1, 0),   // slot1 = fact (self)
        /* 1 */ INST_LOAD(2, 1),         // slot2 = 1
        /* 2 */ INST_SUB(2, 0, 2),       // slot2 = n - 1 (arg recursif)
        /* 3 */ INST_JUMP_IF(2, 7),      // si n-1 == 0 -> cas de base
        /* 4 */ INST_CALL(1, 1),        // fact(n-1) -> retour slot1
        /* 5 */ INST_MUL(0, 0, 1),      // slot0 = n * fact(n-1)
        /* 6 */ INST_RETURN(0),
        /* 7 */ INST_LOAD(0, 1),        // cas de base : slot0 = 1
        /* 8 */ INST_RETURN(0)
    };
    CodeObject* fact = vm_new_function(vm, fact_code, 9, 5);
    Value constants[] = { value_ptr(fact) };
    vm_load_constants(vm, constants, 1);

    Instruction program[] = {
        INST_LOAD(2, 5),
        INST_LOAD_CONST(1, 0),
        INST_CALL(1, 1),        // fact(5) -> retour dans slot1
        INST_PRINT(1),
        INST_HALT
    };
    vm_load_bytecode(vm, program, 5);
    vm_run(vm);
    CHECK(vm->base[1] == value_int(120), "fact(5) doit valoir 120");
    CHECK(vm->frame_count == 0, "frames residuelles : %zu");
    vm_free(vm);
}

// 20. Croissance de la pile pendant un appel (fenetre 100 slots)
static void test_stack_growth(void) {
    VM* vm = vm_new();
    Instruction big_code[] = {
        INST_LOAD(1, 500),
        INST_STORE_EXT(1, 40),  // base[40] = 500
        INST_LOAD_EXT(2, 40),   // slot2 = 500
        INST_ADD(0, 0, 1),      // slot0 = arg + 500
        INST_ADD(0, 0, 2),      // slot0 = arg + 1000
        INST_RETURN(0)
    };
    CodeObject* big = vm_new_function(vm, big_code, 6, 100);
    Value constants[] = { value_ptr(big) };
    vm_load_constants(vm, constants, 1);

    Instruction program[] = {
        INST_LOAD(2, 7),
        INST_LOAD_CONST(1, 0),
        INST_CALL(1, 1),
        INST_HALT
    };
    vm_load_bytecode(vm, program, 4);
    vm_run(vm);
    CHECK((size_t)(vm->stack_limit - vm->stack) > VM_STACK_INITIAL,
          "la pile doit avoir grandi au-dela de 64 slots");
    CHECK(vm->base[1] == value_int(1007), "big(7) doit valoir 1007");
    CHECK(vm->base == vm->stack, "la fenetre principale doit etre restauree");
    vm_free(vm);
}

// 21. LOAD_EXT / STORE_EXT : acces au-dela des 16 slots de la fenetre
static void test_load_store_ext(void) {
    VM* vm = vm_new();
    Instruction program[] = {
        INST_LOAD(2, 7),
        INST_STORE_EXT(2, 20),  // base[20] = 7
        INST_LOAD(2, 99),       // slot2 ecrase
        INST_LOAD_EXT(5, 20),   // slot5 = base[20]
        INST_PRINT(5),
        INST_HALT
    };
    vm_load_bytecode(vm, program, 6);
    vm_run(vm);
    CHECK(vm->base[5] == value_int(7), "EXT doit retrouver la valeur");
    vm_free(vm);
}

// 22. GC : racines = code + pool + pile ; re-execution apres collect
static void test_gc_stack_roots(void) {
    VM* vm = vm_new();
    Instruction id_code[] = { INST_RETURN(0) };   // id(x) = x
    CodeObject* id = vm_new_function(vm, id_code, 1, 2);
    Value constants[] = { value_ptr(id) };
    vm_load_constants(vm, constants, 1);

    Instruction program[] = {
        INST_LOAD(2, 42),
        INST_LOAD_CONST(1, 0),
        INST_CALL(1, 1),
        INST_HALT
    };
    vm_load_bytecode(vm, program, 4);
    vm_run(vm);
    CHECK(vm->base[1] == value_int(42), "id(42) doit valoir 42");

    vm_gc_collect(vm);
    // si le bytecode de id avait ete libere, une allocation de meme
    // taille retomberait sur son adresse (free-list first-fit)
    void* probe = heap_alloc(vm->heap, &vm->heap->code_zone,
                             1 * sizeof(Instruction), OBJ_CODE);
    CHECK(probe != (void*)id->code,
          "le bytecode de id ne doit pas avoir ete libere");
    CHECK(heap_is_ptr(vm->heap, id->code),
          "le bytecode de id doit rester dans le heap");

    vm_run(vm);   // re-execution : le code a survecu au GC
    CHECK(vm->base[1] == value_int(42), "id(42) doit marcher apres le GC");
    vm_free(vm);
}


// 23. Objets du langage : NEW_ARRAY / ARRAY_SET / ARRAY_GET / ARRAY_LEN
static void test_new_array_ops(void) {
    VM* vm = vm_new();
    Instruction program[] = {
        INST_NEW_ARRAY(1, 3),       // slot1 = array[3] de nil
        INST_LOAD(2, 0),            // slot2 = index 0
        INST_LOAD(3, 10),           // slot3 = 10
        INST_ARRAY_SET(1, 2, 3),    // arr[0] = 10
        INST_LOAD(2, 2),            // slot2 = index 2
        INST_ARRAY_SET(1, 2, 3),    // arr[2] = 10
        INST_ARRAY_GET(4, 1, 2),    // slot4 = arr[2]
        INST_LOAD(2, 0),
        INST_ARRAY_GET(5, 1, 2),    // slot5 = arr[0]
        INST_ARRAY_LEN(6, 1),       // slot6 = 3
        INST_LOAD(2, 1),
        INST_ARRAY_GET(7, 1, 2),    // slot7 = arr[1] : jamais ecrit -> nil
        INST_HALT
    };
    vm_load_bytecode(vm, program, 13);
    vm_run(vm);
    CHECK(vm->base[4] == value_int(10) && vm->base[5] == value_int(10),
          "ARRAY_GET doit relire les valeurs posees");
    CHECK(vm->base[6] == value_int(3), "ARRAY_LEN doit valoir 3");
    CHECK(VALUE_IS_NIL(vm->base[7]),
          "un element non ecrit doit etre nil");
    CHECK(heap_is_ptr(vm->heap, value_as_ptr(vm->base[1])),
          "l'array doit vivre dans le heap");
    vm_free(vm);
}

// 24. GC : array imbrique (PTR dans chunk ARRAYBUF), garbage collecte
static void test_gc_nested_arrays(void) {
    VM* vm = vm_new();
    Instruction program[] = {
        INST_NEW_ARRAY(1, 2),       // slot1 = inner
        INST_NEW_ARRAY(2, 2),       // slot2 = outer
        INST_LOAD(3, 0),            // slot3 = index 0
        INST_ARRAY_SET(2, 3, 1),    // outer[0] = inner : PTR dans un ARRAYBUF
        INST_LOAD(4, 7),
        INST_ARRAY_SET(1, 3, 4),    // inner[0] = 7
        INST_NEW_ARRAY(5, 2),       // slot5 = garbage
        INST_HALT
    };
    vm_load_bytecode(vm, program, 8);
    vm_run(vm);

    Value inner = vm->base[1];
    Value outer = vm->base[2];
    Value garbage = vm->base[5];     // sauvegarde avant de rendre le slot mort
    vm->base[5] = value_int(0);      // le garbage devient inaccessible

    vm_gc_collect(vm);

    // inner et outer vivent : une allocation de meme taille ne doit pas
    // retomber sur leurs chunks (free-list first-fit / rembobinage)
    ArrayObject* probe = heap_alloc(vm->heap, &vm->heap->object_zone,
                                    sizeof(ArrayObject), OBJ_ARRAY);
    CHECK(probe != (ArrayObject*)value_as_ptr(inner),
          "inner ne doit pas avoir ete libere");
    CHECK(probe != (ArrayObject*)value_as_ptr(outer),
          "outer ne doit pas avoir ete libere");
    CHECK(probe == (ArrayObject*)value_as_ptr(garbage),
          "le garbage doit avoir ete recycle (free-list ou rembobinage)");
    // inner est intact et toujours atteignable a travers outer[0]
    ArrayObject* oarr = (ArrayObject*)value_as_ptr(outer);
    ArrayObject* iarr = (ArrayObject*)value_as_ptr(oarr->elements[0]);
    CHECK((ArrayObject*)value_as_ptr(inner) == iarr,
          "outer[0] doit toujours designer inner");
    CHECK(iarr->elements[0] == value_int(7),
          "inner[0] doit valoir 7 apres le GC");
    vm_free(vm);
}

void run_all_tests(void) {
    printf("--- Debut des tests ---\n");
    printf("sizeof(ChunkHeader)=%zu sizeof(Value)=%zu sizeof(Instruction)=%zu\n",
           sizeof(ChunkHeader), sizeof(Value), sizeof(Instruction));
    RUN_TEST(test_struct_sizes);
    RUN_TEST(test_instruction_encoding);
    RUN_TEST(test_nan_boxing);
    RUN_TEST(test_chunk_header);
    RUN_TEST(test_multiple_allocations);
    RUN_TEST(test_oversized_allocation);
    RUN_TEST(test_page_growth);
    RUN_TEST(test_gc_mixed_array);
    RUN_TEST(test_gc_marks_reachable);
    RUN_TEST(test_heap_is_ptr);
    RUN_TEST(test_bytecode_as_object);
    RUN_TEST(test_loop_bytecode);
    RUN_TEST(test_free_list_bump_rewind);
    RUN_TEST(test_free_list_reuse_midpage);
    RUN_TEST(test_free_list_exact_fit);
    RUN_TEST(test_div_mod);
    RUN_TEST(test_load_const);
    RUN_TEST(test_call_simple);
    RUN_TEST(test_call_recursive_fact);
    RUN_TEST(test_stack_growth);
    RUN_TEST(test_load_store_ext);
    RUN_TEST(test_gc_stack_roots);
    RUN_TEST(test_new_array_ops);
    RUN_TEST(test_gc_nested_arrays);
    printf("--- %d tests OK ---\n", tests_run);
}

