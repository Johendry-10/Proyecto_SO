#include "mmu.h"
#include <cmath>

// Definición de la instancia global de la MMU
MemoryManager mmu;

// Inicializa los 8 marcos físicos en estado FREE, la política FIFO y el generador aleatorio
MemoryManager::MemoryManager()
    : replacement_policy("FIFO"),
      total_hits(0),
      total_faults(0),
      total_replacements(0),
      rng(std::random_device{}()) {
    for (int i = 0; i < NUM_FRAMES; ++i) {
        frames[i].frame_id = i;
        frames[i].is_free = true;
        frames[i].pid = -1;
        frames[i].page_number = -1;
    }
}

// Crea la Tabla de Páginas y genera la secuencia aleatoria de referencias para un nuevo proceso
void MemoryManager::register_process(int pid, const std::string& name, int burst_time, int size_kb) {
    if (pid <= 0 || burst_time <= 0 || size_kb <= 0) {
        return;
    }

    int total_pages = static_cast<int>(std::ceil(size_kb / static_cast<double>(PAGE_SIZE_KB)));

    PageTable pt;
    pt.pid = pid;
    pt.process_name = name;
    pt.size_kb = size_kb;
    pt.total_pages = total_pages;
    pt.resident_frames = 0;

    // Inicializar todas las páginas lógicas con Bit de Presencia en 0
    pt.entries.resize(total_pages);
    for (int i = 0; i < total_pages; ++i) {
        pt.entries[i].page_number = i;
        pt.entries[i].frame_number = -1;
        pt.entries[i].present = false;
        pt.entries[i].load_tick = -1;
        pt.entries[i].last_used_tick = -1;
    }

    // Generar secuencia aleatoria de longitud burst_time con valores en [0, total_pages - 1]
    pt.ref_string.reserve(burst_time);
    std::uniform_int_distribution<int> dist(0, total_pages - 1);
    for (int i = 0; i < burst_time; ++i) {
        pt.ref_string.push_back(dist(rng));
    }

    page_tables[pid] = std::move(pt);
}

// Libera todos los marcos físicos de RAM ocupados por el PID al finalizar el proceso
void MemoryManager::free_process(int pid) {
    // 1. Devolver marcos físicos a estado FREE en RAM
    for (auto& frame : frames) {
        if (!frame.is_free && frame.pid == pid) {
            frame.is_free = true;
            frame.pid = -1;
            frame.page_number = -1;
        }
    }

    // 2. Actualizar la Tabla de Páginas (se conserva en el mapa para poder consultarla con 'pagetable')
    auto it = page_tables.find(pid);
    if (it != page_tables.end()) {
        it->second.resident_frames = 0;
        for (auto& entry : it->second.entries) {
            entry.present = false;
            entry.frame_number = -1;
            entry.load_tick = -1;
            entry.last_used_tick = -1;
        }
    }
}

// Busca el primer marco físico disponible en RAM (0..7); retorna -1 si no hay marcos FREE
int MemoryManager::find_free_frame() const {
    for (int i = 0; i < NUM_FRAMES; ++i) {
        if (frames[i].is_free) {
            return i;
        }
    }
    return -1;
}

// Asigna un marco físico específico a una página lógica de un proceso
bool MemoryManager::assign_frame(int frame_idx, int pid, int page_number) {
    if (frame_idx < 0 || frame_idx >= NUM_FRAMES) {
        return false;
    }
    frames[frame_idx].is_free = false;
    frames[frame_idx].pid = pid;
    frames[frame_idx].page_number = page_number;
    return true;
}

// Retorna cuántos marcos físicos de los 8 totales están actualmente ocupados
int MemoryManager::get_occupied_frames_count() const {
    int count = 0;
    for (const auto& frame : frames) {
        if (!frame.is_free) {
            ++count;
        }
    }
    return count;
}

// Verifica si un PID tiene una Tabla de Páginas registrada en la MMU
bool MemoryManager::has_process(int pid) const {
    return page_tables.find(pid) != page_tables.end();
}

// Cambia la política de reemplazo activa (solo acepta exactamente "FIFO" o "LRU")
bool MemoryManager::set_replacement_policy(const std::string& policy) {
    if (policy != "FIFO" && policy != "LRU") {
        return false;
    }
    replacement_policy = policy;
    return true;
}

const std::string& MemoryManager::get_replacement_policy() const {
    return replacement_policy;
}

const std::array<Frame, NUM_FRAMES>& MemoryManager::get_frames() const {
    return frames;
}

const PageTable* MemoryManager::get_page_table(int pid) const {
    auto it = page_tables.find(pid);
    if (it == page_tables.end()) {
        return nullptr;
    }
    return &(it->second);
}

const std::vector<MemoryEvent>& MemoryManager::get_event_log() const {
    return event_log;
}

int MemoryManager::get_total_hits() const {
    return total_hits;
}

int MemoryManager::get_total_faults() const {
    return total_faults;
}

int MemoryManager::get_total_replacements() const {
    return total_replacements;
}