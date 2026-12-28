#ifndef VM_H
#define VM_H

#include "types.h"
#include "memory.h"

// v0.6 (D8) : pile d'execution unique, decoupee en fenetres par appel.
// Les registres 4 bits de l'instruction deviennent des OFFSETS relatifs
// a `base` (slots 0..15 de la fenetre courante).

#define VM_STACK_INITIAL   64    // slots Value au demarrage (croissance x2)
#define VM_FRAMES_INITIAL  16    // frames C au demarrage (croissance x2)

// Plomberie d'appel : JAMAIS dans les slots de la pile Value.
// La pile etant realloc-able, caller_base est un OFFSET (pas un pointeur)
// -> un retour apres croissance reste valide (lecon de la simulation).
typedef struct Frame {
    Instruction* return_pc;    // adresse de reprise dans le code du caller
    size_t       caller_base;   // offset de la fenetre du caller
    CodeObject*  caller_code;  // fonction en cours d'execution cote caller
    uint8_t      func_slot;    // slot ou poser la valeur de retour
} Frame;

typedef struct VM {
    // pile d'execution (les fenetres y sont decoupees par CALL)
    Value*       stack;        // pile physique
    Value*       stack_limit;  // fin de la pile allouee
    Value*       base;         // debut de la fenetre courante
    Value*       top;          // borne haute indicative de la fenetre
    Instruction* pc;           // compteur de programme
    // plomberie d'appel (hors slots)
    Frame*       frames;
    size_t       frame_count;
    size_t       frames_capacity;
    // programme et constantes
    CodeObject*  code_object;  // programme principal
    Value*       constants;    // v0.5 : constant pool (constant_zone)
    size_t       constant_count;
    Heap*        heap;
} VM;

VM*  vm_new(void);
void vm_free(VM* vm);
void vm_run(VM* vm);

// GC de la VM : racines = code + tableau d'instructions + constant pool
// + pile ENTIERE (les slots nil sont inoffensifs pour le marquage).
void vm_gc_collect(VM* vm);

#endif
