#include "vm.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// ---- Initialisation ----

VM* vm_new(void) {
    VM* vm = malloc(sizeof(VM));
    if (!vm) { fprintf(stderr, "vm: echec malloc(VM)\n"); exit(1); }

    vm->stack = malloc(VM_STACK_INITIAL * sizeof(Value));
    if (!vm->stack) { fprintf(stderr, "vm: echec malloc(stack)\n"); exit(1); }
    for (int i = 0; i < VM_STACK_INITIAL; i++) vm->stack[i] = VALUE_NIL;
    vm->stack_limit = vm->stack + VM_STACK_INITIAL;
    vm->base        = vm->stack;
    vm->top         = vm->stack;
    vm->pc          = NULL;

    vm->frames = malloc(VM_FRAMES_INITIAL * sizeof(Frame));
    if (!vm->frames) { fprintf(stderr, "vm: echec malloc(frames)\n"); exit(1); }
    vm->frame_count     = 0;
    vm->frames_capacity = VM_FRAMES_INITIAL;

    vm->code_object    = NULL;
    vm->constants      = NULL;
    vm->constant_count = 0;
    vm->heap           = heap_init();
    return vm;
}

void vm_free(VM* vm) {
    free(vm->stack);
    free(vm->frames);
    heap_free(vm->heap);
    free(vm);
}

// ---- Croissance de la pile (realloc x2) ----
// base et top sont recalcules via leurs offsets : jamais de pointeur
// garde sur la pile au-dela de cet appel.

static void stack_grow(VM* vm, size_t needed_slots) {
    size_t capacity = (size_t)(vm->stack_limit - vm->stack);
    if (needed_slots <= capacity) return;

    size_t base_off = (size_t)(vm->base - vm->stack);
    size_t top_off  = (size_t)(vm->top  - vm->stack);

    while (capacity < needed_slots) capacity *= 2;

    Value* ns = realloc(vm->stack, capacity * sizeof(Value));
    if (!ns) { fprintf(stderr, "vm: echec realloc(stack %zu slots)\n", capacity); exit(1); }
    for (size_t i = (size_t)(vm->stack_limit - vm->stack); i < capacity; i++)
        ns[i] = VALUE_NIL;                      // nouveaux slots : nil

    vm->stack       = ns;
    vm->stack_limit = ns + capacity;
    vm->base        = ns + base_off;
    vm->top         = ns + top_off;
}

// ---- Poussee d'une frame (plomberie d'appel) ----

static void frames_push(VM* vm) {
    if (vm->frame_count >= vm->frames_capacity) {
        vm->frames_capacity *= 2;
        Frame* nf = realloc(vm->frames, vm->frames_capacity * sizeof(Frame));
        if (!nf) { fprintf(stderr, "vm: echec realloc(frames)\n"); exit(1); }
        vm->frames = nf;
    }
}

// ---- GC de la VM ----
// Racines : programme + bytecode (OBJ_CODE traverse ses instructions),
// constant pool (OBJ_CONST traverse ses elements), pile entiere.
// Les fenetres recylees contiennent des valeurs stale : elles sont marquees
// aussi (des valeurs mortes restent marquees un cycle : conservateur, SUR).

void vm_gc_collect(VM* vm) {
    if (vm->code_object)
        gc_mark(vm->heap, value_ptr(vm->code_object));
    if (vm->constants)
        gc_mark(vm->heap, value_ptr(vm->constants));
    for (Value* s = vm->stack; s < vm->stack_limit; s++)
        gc_mark(vm->heap, *s);
    gc_sweep(vm->heap);
}

// ---- Boucle d'execution ----
// v0.6 : tous les acces passent par la fenetre (vm->base[slot]).
// Les registres universels de la v0.1-v0.5 ont disparu.

void vm_run(VM* vm) {
    if (!vm->code_object) {
        fprintf(stderr, "vm: aucun bytecode charge\n");
        return;
    }

    // reinitialise la fenetre principale
    vm->base = vm->stack;
    vm->top  = vm->stack;
    vm->pc   = vm->code_object->code;
    vm->frame_count = 0;
    CodeObject* cur = vm->code_object;

    for (;;) {
        if (vm->pc >= cur->code + cur->length)
            return;                             // fin de code : halt implicite

        Instruction word = *vm->pc++;
        uint8_t reg1 = INS_REG1(word);
        uint8_t reg2 = INS_REG2(word);
        uint8_t reg3 = INS_REG3(word);
        Value* R = vm->base;                    // fenetre courante

        switch (INS_OPCODE(word)) {
            case OP_HALT:
                return;

            case OP_LOAD:   R[reg1] = value_int(INS_IMM(word)); break;
            case OP_ADD:     R[reg1] = value_int(value_as_int(R[reg2]) + value_as_int(R[reg3])); break;
            case OP_SUB:     R[reg1] = value_int(value_as_int(R[reg2]) - value_as_int(R[reg3])); break;
            case OP_MUL:     R[reg1] = value_int(value_as_int(R[reg2]) * value_as_int(R[reg3])); break;

            case OP_DIV: {
                int64_t d = value_as_int(R[reg3]);
                if (d == 0) { fprintf(stderr, "vm: division par zero\n"); exit(1); }
                R[reg1] = value_int(value_as_int(R[reg2]) / d);
                break;
            }
            case OP_MOD: {
                int64_t d = value_as_int(R[reg3]);
                if (d == 0) { fprintf(stderr, "vm: modulo par zero\n"); exit(1); }
                R[reg1] = value_int(value_as_int(R[reg2]) % d);
                break;
            }

            case OP_JUMP:
            case OP_JUMP_IF: {
                int64_t target = INS_IMM(word);
                if (target < 0 || (size_t)target >= cur->length) {
                    fprintf(stderr, "vm: saut hors bornes (%lld/%zu)\n",
                            (long long)target, cur->length);
                    exit(1);
                }
                if (INS_OPCODE(word) == OP_JUMP
                    || value_is_falsy(R[reg1]))
                    vm->pc = cur->code + target;
                break;
            }

            case OP_PRINT:
                printf("R%u = ", reg1);
                value_print(R[reg1]);
                printf("\n");
                break;

            case OP_LOAD_CONST: {
                int64_t idx = INS_IMM(word);
                if (idx < 0 || (size_t)idx >= vm->constant_count) {
                    fprintf(stderr, "vm: index de constant pool hors bornes "
                            "(%lld sur %zu constantes)\n",
                            (long long)idx, vm->constant_count);
                    exit(1);
                }
                R[reg1] = vm->constants[idx];
                break;
            }

            case OP_CALL: {
                // R[reg1] = fonction (PTR vers CodeObject) ;
                // args deja poses aux slots reg1+1 .. reg1+k du caller ;
                // la fenetre du callee demarre a base + reg1 + 1 :
                // ses slots 0..k-1 SONT les arguments.
                Value fv = R[reg1];
                if (!VALUE_IS_PTR(fv)) {
                    fprintf(stderr, "vm: CALL sur une valeur non pointeur\n");
                    exit(1);
                }
                CodeObject* fn = (CodeObject*)value_as_ptr(fv);
                ChunkHeader* h = (ChunkHeader*)fn - 1;
                if (h->type != OBJ_CODE) {
                    fprintf(stderr, "vm: CALL sur un objet non fonction\n");
                    exit(1);
                }
                int64_t k = INS_IMM(word);
                if (k < 0 || (int64_t)reg1 + k > 15) {
                    fprintf(stderr, "vm: arguments hors fenetre "
                            "(slot %u, %lld args)\n", reg1, (long long)k);
                    exit(1);
                }

                frames_push(vm);
                Frame* f = &vm->frames[vm->frame_count++];
                f->return_pc   = vm->pc;
                f->caller_base = (size_t)(vm->base - vm->stack);  // OFFSET
                f->caller_code = cur;
                f->func_slot   = reg1;

                size_t new_base_off = f->caller_base + reg1 + 1;
                size_t window = fn->max_stacksize > 16 ? fn->max_stacksize : 16;
                stack_grow(vm, new_base_off + window);

                vm->base = vm->stack + new_base_off;
                vm->top  = vm->base + window;
                cur = fn;
                vm->pc = fn->code;
                break;
            }

            case OP_RETURN: {
                if (vm->frame_count == 0) {
                    fprintf(stderr, "vm: RETURN sans CALL\n");
                    exit(1);
                }
                Value ret = R[reg1];
                Frame* f = &vm->frames[--vm->frame_count];
                vm->base = vm->stack + f->caller_base;   // OFFSET restaure
                vm->top  = vm->base + 16;
                vm->base[f->func_slot] = ret;
                cur = f->caller_code;
                vm->pc = f->return_pc;
                break;
            }

            case OP_LOAD_EXT:    // R[reg1] = base[imm]
            case OP_STORE_EXT: { // base[imm] = R[reg1]
                int64_t off = INS_IMM(word);
                if (off < 0 || vm->base + off >= vm->stack_limit) {
                    fprintf(stderr, "vm: EXT hors pile (offset %lld)\n",
                            (long long)off);
                    exit(1);
                }
                if (INS_OPCODE(word) == OP_LOAD_EXT)
                    R[reg1] = vm->base[off];
                else
                    vm->base[off] = R[reg1];
                break;
            }

            default:
                fprintf(stderr, "vm: opcode inconnu %u\n", INS_OPCODE(word));
                exit(1);
        }
    }
}
