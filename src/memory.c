#include "memory.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// ---- Initialisation ----

static MemoryPage* page_new(void) {
    MemoryPage* page = malloc(sizeof(MemoryPage));
    if (!page) { fprintf(stderr, "heap: echec malloc(page)\n"); exit(1); }
    page->start = malloc(PAGE_SIZE);
    if (!page->start) { fprintf(stderr, "heap: echec malloc(16Mo)\n"); exit(1); }
    page->end      = page->start + PAGE_SIZE;
    page->free_ptr = page->start;
    page->free_list = NULL;
    return page;
}

static void zone_init(MemoryZone* zone) {
    zone->page_count = 0;
    for (int i = 0; i < MAX_PAGES_PER_ZONE; i++) zone->pages[i] = NULL;
}

static MemoryPage* zone_new_page(MemoryZone* zone) {
    if (zone->page_count >= MAX_PAGES_PER_ZONE) {
        fprintf(stderr, "heap: limite de %d pages atteinte\n", MAX_PAGES_PER_ZONE);
        exit(1);
    }
    MemoryPage* page = page_new();
    zone->pages[zone->page_count++] = page;
    return page;
}

Heap* heap_init(void) {
    Heap* heap = malloc(sizeof(Heap));
    if (!heap) { fprintf(stderr, "heap: echec malloc(Heap)\n"); exit(1); }
    zone_init(&heap->object_zone);
    zone_init(&heap->constant_zone);
    zone_init(&heap->code_zone);
    return heap;
}

// ---- Allocation ----
// Contrat :
//  - tailles arrondies a 8 octets (alignement)
//  - header->size = taille TOTALE (header + donnees)
//  - le chunk suivant demarre a (header + header->size) : toujours aligne
//  - retourne NULL si la demande ne tient pas dans une page
// v0.4 : free-list d'abord (premier ajuste, scission du reliquat),
//        puis bump-pointer.

// Detache un chunk libre de la liste, le scinde si le reliquat est
// assez grand (>= header + 8 de donnees), et le retourne comme alloc.
static void* zone_alloc_from_freelist(MemoryZone* zone, size_t total,
                                      ObjectType type) {
    for (uint32_t i = 0; i < zone->page_count; i++) {
        MemoryPage* page = zone->pages[i];
        ChunkHeader** link = &page->free_list;
        while (*link) {
            ChunkHeader* h = *link;
            if ((size_t)h->size >= total) {
                // detache : le successeur est stocke dans les donnees
                *link = *(ChunkHeader**)((uint8_t*)h + sizeof(ChunkHeader));
                size_t rest = (size_t)h->size - total;
                if (rest >= sizeof(ChunkHeader) + 8) {
                    // scission : le reliquat redevient un chunk libre
                    ChunkHeader* rem = (ChunkHeader*)((uint8_t*)h + total);
                    rem->size   = (uint32_t)rest;
                    rem->marked = 0;
                    rem->type   = type;
                    *(ChunkHeader**)((uint8_t*)rem + sizeof(ChunkHeader))
                        = page->free_list;
                    page->free_list = rem;
                    h->size = (uint32_t)total;
                }
                // sinon : reliquat trop petit (< 16) -> absorbe dans le
                // chunk alloue ; sa taille TOTALE reste h->size (parcours ok)
                h->marked = 0;
                h->type   = type;
                return (void*)(h + 1);
            }
            link = (ChunkHeader**)((uint8_t*)h + sizeof(ChunkHeader));
        }
    }
    return NULL;
}

void* heap_alloc(Heap* heap, MemoryZone* zone, size_t size, ObjectType type) {
    (void)heap; // reserve pour un futur suivi statistique
    size = (size + 7) & ~7;

    const size_t total = sizeof(ChunkHeader) + size;
    if (total > PAGE_SIZE) {
        fprintf(stderr, "heap: allocation de %zu octets > page (%d)\n",
                size, (int)PAGE_SIZE);
        return NULL;
    }

    // v0.4 : reutilisation de la memoire liberee, d'abord
    void* reused = zone_alloc_from_freelist(zone, total, type);
    if (reused != NULL) return reused;

    // sinon : bump-pointer, comme en v0.3
    for (uint32_t i = 0; i < zone->page_count; i++) {
        MemoryPage* page = zone->pages[i];
        uintptr_t aligned = ((uintptr_t)page->free_ptr + 7) & ~(uintptr_t)7;
        if (aligned + total <= (uintptr_t)page->end) {
            ChunkHeader* h = (ChunkHeader*)aligned;
            h->size   = (uint32_t)total;
            h->marked = 0;
            h->type   = type;
            page->free_ptr = (uint8_t*)aligned + total;
            return (void*)(h + 1);
        }
    }

    MemoryPage* page = zone_new_page(zone);
    ChunkHeader* h = (ChunkHeader*)page->start;
    h->size   = (uint32_t)total;
    h->marked = 0;
    h->type   = type;
    page->free_ptr = page->start + total;
    return (void*)(h + 1);
}

void heap_free(Heap* heap) {
    MemoryZone* zones[3] = { &heap->object_zone, &heap->constant_zone, &heap->code_zone };
    for (int z = 0; z < 3; z++) {
        for (uint32_t i = 0; i < zones[z]->page_count; i++) {
            free(zones[z]->pages[i]->start);
            free(zones[z]->pages[i]);
            zones[z]->pages[i] = NULL;
        }
    }
    free(heap);
}

// ---- heap_is_ptr : garde de debug/tests (le GC ne l'utilise plus) ----

static bool zone_contains(const MemoryZone* zone, const void* ptr) {
    for (uint32_t i = 0; i < zone->page_count; i++) {
        const MemoryPage* page = zone->pages[i];
        if ((const uint8_t*)ptr < page->start || (const uint8_t*)ptr >= page->free_ptr)
            continue;
        const ChunkHeader* h = (const ChunkHeader*)page->start;
        while ((const uint8_t*)h < page->free_ptr) {
            const uint8_t* data     = (const uint8_t*)(h + 1);
            const uint8_t* data_end = data + (h->size - sizeof(ChunkHeader));
            if ((const uint8_t*)ptr >= data && (const uint8_t*)ptr < data_end)
                return true;
            h = (const ChunkHeader*)((const uint8_t*)h + h->size);
        }
    }
    return false;
}

bool heap_is_ptr(const Heap* heap, const void* ptr) {
    if (ptr == NULL) return false;
    return zone_contains(&heap->object_zone, ptr)
        || zone_contains(&heap->constant_zone, ptr)
        || zone_contains(&heap->code_zone, ptr);
}

// ---- GC mark-and-sweep ----
// v0.3 : gc_mark prend un Value NaN-boxe, test de tag O(1).
// v0.4 : les OBJ_CODE sont traverses (leur tableau d'instructions est
//        marque lui aussi) -- devenu OBLIGATOIRE depuis que le sweep
//        libere reellement : un bytecode non racine serait ecrase.

void gc_mark(Heap* heap, Value v) {
    if (!VALUE_IS_PTR(v)) return;          // O(1), remplace D5

    void* ptr = value_as_ptr(v);
    ChunkHeader* h = (ChunkHeader*)ptr - 1;
    if (h->marked) return;
    h->marked = 1;

    if (h->type == OBJ_ARRAY) {
        ArrayObject* arr = (ArrayObject*)ptr;
        // v0.7 (bug latent v0.4-v0.6) : le CHUNK des elements doit etre
        // marque explicitement -- sinon le sweep reel le liberait alors
        // que l'array vit encore (dangling arr->elements).
        gc_mark(heap, value_ptr(arr->elements));
        for (int64_t i = 0; i < arr->length; i++)
            gc_mark(heap, arr->elements[i]);   // seuls les TAG_PTR descendent
    }
    else if (h->type == OBJ_CODE) {
        CodeObject* co = (CodeObject*)ptr;
        gc_mark(heap, value_ptr(co->code));    // le bytecode est un enfant
    }
    else if (h->type == OBJ_CONST) {
        // v0.6 : le pool est un tableau de Value ; le nombre d'elements
        // se deduit de la taille TOTALE du chunk (D3 encore utile)
        Value* vals = (Value*)ptr;
        size_t n = (h->size - sizeof(ChunkHeader)) / sizeof(Value);
        for (size_t i = 0; i < n; i++)
            gc_mark(heap, vals[i]);
    }
    else if (h->type == OBJ_ARRAYBUF) {
        // v0.7 : donnees d'array = Value[] ; meme traversal que le pool
        Value* vals = (Value*)ptr;
        size_t n = (h->size - sizeof(ChunkHeader)) / sizeof(Value);
        for (size_t i = 0; i < n; i++)
            gc_mark(heap, vals[i]);
    }
}

void gc_mark_roots(Heap* heap, const Value* roots, size_t root_count) {
    for (size_t i = 0; i < root_count; i++)
        gc_mark(heap, roots[i]);
}

// ---- Sweep reel (v0.4) ----
// Une seule passe sequentielle par page (h += h->size, D3) :
//  - les runs de chunks morts adjacents FUSIONNENT en un seul chunk
//    libre (anti-fragmentation, gratuit grace au parcours sequentiel) ;
//  - un run qui touche le sommet (free_ptr) REMBOBINE le bump-pointer
//    au lieu d'entrer en free-list (la page oublie le bout) ;
//  - un run en milieu de page entre en free-list (chaine par ses
//    donnees, taille = taille totale du run fusionne) ;
//  - les survivants gardent leurs marques remises a zero (comme avant).

static void sweep_close_run(MemoryPage* page, ChunkHeader* run,
                            size_t run_size) {
    if ((uint8_t*)run + run_size >= page->free_ptr) {
        // le run touche le sommet : rembobinage, rien en free-list
        page->free_ptr = (uint8_t*)run;
    } else {
        // run en milieu de page : un seul chunk libre, en tete de liste
        run->size   = (uint32_t)run_size;
        run->marked = 0;
        *(ChunkHeader**)((uint8_t*)run + sizeof(ChunkHeader))
            = page->free_list;
        page->free_list = run;
    }
}

void gc_sweep(Heap* heap) {
    MemoryZone* zones[3] = { &heap->object_zone, &heap->constant_zone, &heap->code_zone };
    for (int z = 0; z < 3; z++) {
        MemoryZone* zone = zones[z];
        for (uint32_t i = 0; i < zone->page_count; i++) {
            MemoryPage* page = zone->pages[i];
            // v0.4 : la free-list est RECONSTRUITE a chaque sweep.
            // Les chunks deja libres sont non marques : ils repartent
            // obligatoirement dans un run de cette passe. Sans cela,
            // des entrees perimees d'un cycle precedent pourraient
            // chevaucher les runs fusionnes du cycle courant.
            page->free_list = NULL;
            ChunkHeader* h = (ChunkHeader*)page->start;
            ChunkHeader* run = NULL;
            size_t run_size = 0;
            while ((uint8_t*)h < page->free_ptr) {
                size_t sz = h->size;             // avant toute modification
                if (!h->marked) {
                    if (run == NULL) run = h;    // debut (ou suite) du run
                    run_size += sz;
                } else {
                    if (run != NULL) {           // on ferme le run mort
                        sweep_close_run(page, run, run_size);
                        run = NULL;
                        run_size = 0;
                    }
                    h->marked = 0;               // marque remise a zero
                }
                h = (ChunkHeader*)((uint8_t*)h + sz);
            }
            if (run != NULL)                      // run mort jusqu'au sommet
                sweep_close_run(page, run, run_size);
        }
    }
}

void gc_collect(Heap* heap, const Value* roots, size_t root_count) {
    gc_mark_roots(heap, roots, root_count);
    gc_sweep(heap);
}
