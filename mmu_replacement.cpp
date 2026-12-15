#include "mmu.h"

// Selecciona la víctima local según FIFO: página residente con menor load_tick
int MemoryManager::select_victim_fifo(const PageTable& pt) const {
    int victim_page = -1;
    int min_load_tick = 0;

    for (const auto& entry : pt.entries) {
        if (!entry.present) {
            continue;
        }
        if (victim_page == -1 || entry.load_tick < min_load_tick) {
            min_load_tick = entry.load_tick;
            victim_page = entry.page_number;
        }
    }

    return victim_page;
}

// Selecciona la víctima local según LRU: página residente con menor last_used_tick
int MemoryManager::select_victim_lru(const PageTable& pt) const {
    int victim_page = -1;
    int min_last_used = 0;

    for (const auto& entry : pt.entries) {
        if (!entry.present) {
            continue;
        }
        if (victim_page == -1 || entry.last_used_tick < min_last_used) {
            min_last_used = entry.last_used_tick;
            victim_page = entry.page_number;
        }
    }

    return victim_page;
}

// Resuelve un acceso a memoria por tick: Page Hit, Page Fault con marco libre o reemplazo local
void MemoryManager::access_memory(int pid, int ref_index, int current_tick) {
    auto it = page_tables.find(pid);
    if (it == page_tables.end()) {
        return;
    }

    PageTable& pt = it->second;
    if (ref_index < 0 || ref_index >= static_cast<int>(pt.ref_string.size())) {
        return;
    }

    int page = pt.ref_string[ref_index];
    if (page < 0 || page >= static_cast<int>(pt.entries.size())) {
        return;
    }

    PageTableEntry& entry = pt.entries[page];

    MemoryEvent ev;
    ev.tick = current_tick;
    ev.pid = pid;
    ev.process_name = pt.process_name;
    ev.page_requested = page;
    ev.policy_used = replacement_policy;

    // Caso 1: Page Hit (la página ya reside en RAM)
    if (entry.present) {
        ++total_hits;
        // Se actualiza siempre last_used_tick para mantener precisión si se cambia a LRU a mitad de corrida
        entry.last_used_tick = current_tick;

        ev.is_hit = true;
        ev.frame_assigned = entry.frame_number;
        ev.had_replacement = false;
        ev.victim_page = -1;
        event_log.push_back(ev);
        return;
    }

    // Caso 2: Page Fault (la página no está en RAM)
    ++total_faults;
    ev.is_hit = false;

    // Si el proceso tiene menos de 3 marcos residentes, intentar asignar un marco FREE en RAM
    if (pt.resident_frames < MAX_RESIDENT_FRAMES) {
        int free_frame = find_free_frame();
        if (free_frame != -1) {
            assign_frame(free_frame, pid, page);
            entry.present = true;
            entry.frame_number = free_frame;
            entry.load_tick = current_tick;
            entry.last_used_tick = current_tick;
            ++pt.resident_frames;

            ev.frame_assigned = free_frame;
            ev.had_replacement = false;
            ev.victim_page = -1;
            event_log.push_back(ev);
            return;
        }
    }

    // Alcanzó su cuota de 3 marcos o no hay marcos libres globales: reemplazo local
    int victim_page = (replacement_policy == "LRU")
                          ? select_victim_lru(pt)
                          : select_victim_fifo(pt);

    // Resguardo si la RAM está llena (8/8) y el proceso aún no tiene páginas residentes propias
    if (victim_page == -1) {
        ev.frame_assigned = -1;
        ev.had_replacement = false;
        ev.victim_page = -1;
        event_log.push_back(ev);
        return;
    }

    PageTableEntry& victim = pt.entries[victim_page];
    int target_frame = victim.frame_number;

    // Expulsar página víctima (Bit de Presencia a 0)
    victim.present = false;
    victim.frame_number = -1;
    victim.load_tick = -1;
    victim.last_used_tick = -1;

    // Cargar nueva página en el marco físico liberado de la víctima
    assign_frame(target_frame, pid, page);
    entry.present = true;
    entry.frame_number = target_frame;
    entry.load_tick = current_tick;
    entry.last_used_tick = current_tick;

    ++total_replacements;

    ev.frame_assigned = target_frame;
    ev.had_replacement = true;
    ev.victim_page = victim_page;
    event_log.push_back(ev);
}
