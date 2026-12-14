#include "mmu.h"

// TODO (Integrante 2): Retornar el número de página residente con menor load_tick
int MemoryManager::select_victim_fifo(const PageTable& pt) const {
    (void)pt;
    return -1;
}

// TODO (Integrante 2): Retornar el número de página residente con menor last_used_tick
int MemoryManager::select_victim_lru(const PageTable& pt) const {
    (void)pt;
    return -1;
}

// TODO (Integrante 2): Resolver Page Hit / Page Fault y reemplazo FIFO o LRU
void MemoryManager::access_memory(int pid, int ref_index, int current_tick) {
    (void)pid;
    (void)ref_index;
    (void)current_tick;
}