#ifndef MEMORY_H
#define MEMORY_H

#include <stdint.h>
#include <stdbool.h>
#include "types.h"

#define PAGE_SIZE        (16 * 1024 * 1024)  // 16 Mo
#define MAX_PAGES_PER_ZONE 1024

// Types d'objets : #define pour garantir 1 octet
#define OBJ_INT      0
#define OBJ_FLOAT    1
#define OBJ_STRING   2
#define OBJ_ARRAY    3
#define OBJ_OBJECT   4
#define OBJ_CODE     5
#define OBJ_CONST    6   // v0.5 : constant pool (constant_zone)
#define OBJ_CODEBUF  7   // v0.6 : tampon d'instructions BRUT (jamais traverse
                         //        par gc_mark : ce sont des mots, pas des Value)
#define OBJ_ARRAYBUF 8   // v0.7 : donnees d'array = Value[] (traversees par gc_mark)

typedef uint8_t ObjectType;

// Objet Array : elements = Value NaN-boxes (int, ptr, nil, bool, double)
typedef struct {
    int64_t  length;
    Value*   elements;
} ArrayObject;

// Objet Code : un bloc de bytecode
typedef struct {
    size_t        length;   // nombre d'instructions
    Instruction*  code;     // tableau d'instructions (8 octets chacune)
    uint16_t      max_stacksize;  // v0.6 (D8) : fenetre max de la fonction
} CodeObject;

// En-tete de chunk : toujours 8 octets
typedef struct {
    uint32_t size;      // taille TOTALE du chunk (header + donnees)
    uint8_t  marked;    // drapeau GC
    uint8_t  type;      // ObjectType
    uint16_t pad;       // alignement -> sizeof == 8
} ChunkHeader;

typedef struct MemoryPage {
    uint8_t* start;
    uint8_t* end;
    uint8_t* free_ptr;
    // v0.4 : free-list de la page. Les chunks libres y sont chaines
    // par leur premier mot de donnees (*(ChunkHeader**)(h+1)). Le header
    // des chunks libres garde sa taille TOTALE (D3) : le parcours
    // sequentiel h += h->size reste coherent pour tous les outils.
    ChunkHeader* free_list;
} MemoryPage;

typedef struct MemoryZone {
    MemoryPage* pages[MAX_PAGES_PER_ZONE];
    uint32_t    page_count;
} MemoryZone;

typedef struct Heap {
    MemoryZone object_zone;
    MemoryZone constant_zone;
    MemoryZone code_zone;
} Heap;

Heap*  heap_init(void);
void   heap_free(Heap* heap);

// Alloue un chunk. Retourne NULL si size > PAGE_SIZE - sizeof(ChunkHeader).
// v0.4 : reutilise d'abord les chunks libres de la free-list (premier
// ajuste, avec scission du reliquat), puis retombe sur le bump-pointer.
void*  heap_alloc(Heap* heap, MemoryZone* zone, size_t size, ObjectType type);

// Verifie qu'un pointeur brut est une donnee du heap.
// Plus utilise par le GC depuis le NaN-boxing (garde pour les tests/debug).
bool   heap_is_ptr(const Heap* heap, const void* ptr);

// GC mark-and-sweep : les valeurs sont des Value NaN-boxes,
// seuls les TAG_PTR sont suivis (test O(1)).
// v0.4 : le sweep LIBERE REELLEMENT la memoire (free-list + fusion des
// chunks morts adjacents + rembobinage du bump quand un run touche le
// sommet). Toute donnee vivante doit etre racine ou atteignable.
void   gc_mark(Heap* heap, Value v);
void   gc_mark_roots(Heap* heap, const Value* roots, size_t root_count);
void   gc_sweep(Heap* heap);
void   gc_collect(Heap* heap, const Value* roots, size_t root_count);

#endif
