#pragma once

#include <array>
#include <random>
#include <string>
#include <unordered_map>
#include <vector>

// ============================================================================
// Constantes fijas de arquitectura de memoria (Fase II)
// ============================================================================
constexpr int RAM_SIZE_KB = 64;
constexpr int PAGE_SIZE_KB = 8;
constexpr int NUM_FRAMES = RAM_SIZE_KB / PAGE_SIZE_KB; // 8 marcos (0..7)
constexpr int MAX_RESIDENT_FRAMES = 3;                 // Conjunto residente fijo

// ============================================================================
// Estructuras de datos de la MMU (desacopladas del PCB, vinculadas por PID)
// ============================================================================

// Representa un marco físico de 8 KB en la Memoria Principal (RAM)
struct Frame {
    int frame_id = -1;
    bool is_free = true;
    int pid = -1;          // PID del proceso propietario (-1 si está FREE)
    int page_number = -1;  // Página lógica alojada (-1 si está FREE)
};

// Entrada individual dentro de la Tabla de Páginas de un proceso
struct PageTableEntry {
    int page_number = 0;
    int frame_number = -1;   // Marco físico asignado (-1 si no está en RAM)
    bool present = false;    // Bit de Presencia (P): true = 1, false = 0
    int load_tick = -1;      // Tick en que se cargó a RAM (usado por FIFO)
    int last_used_tick = -1; // Último tick de acceso (usado por LRU)
};

// Tabla de Páginas y secuencia de referencias asociadas a un proceso (por PID)
struct PageTable {
    int pid = -1;
    std::string process_name;
    int size_kb = 0;
    int total_pages = 0;
    int resident_frames = 0; // Cantidad actual de marcos ocupados (máx. 3)
    std::vector<PageTableEntry> entries;
    std::vector<int> ref_string; // Longitud igual al burst_time inicial
};

// Registro cronológico de cada acceso a memoria (para el comando 'pagefaults')
struct MemoryEvent {
    int tick = 0;
    int pid = -1;
    std::string process_name;
    int page_requested = -1;
    bool is_hit = false;
    int frame_assigned = -1;
    bool had_replacement = false;
    std::string policy_used; // "FIFO" o "LRU"
    int victim_page = -1;    // Página expulsada si hubo reemplazo (-1 si no)
};

// ============================================================================
// Clase Gestora de Memoria (MMU)
// ============================================================================
class MemoryManager {
private:
    std::array<Frame, NUM_FRAMES> frames;
    std::unordered_map<int, PageTable> page_tables; // Mapa PID -> PageTable
    std::vector<MemoryEvent> event_log;

    std::string replacement_policy; // "FIFO" (por defecto) o "LRU"
    int total_hits;
    int total_faults;
    int total_replacements;

    std::mt19937 rng; // Generador aleatorio para secuencias de referencias

    // Selectores locales de víctima (Implementación: Integrante 2 en mmu_replacement.cpp)
    int select_victim_fifo(const PageTable& pt) const;
    int select_victim_lru(const PageTable& pt) const;

public:
    MemoryManager();

    // --- Ciclo de vida y gestión de RAM física (Integrante 1: mmu.cpp) ---
    void register_process(int pid, const std::string& name, int burst_time, int size_kb);
    void free_process(int pid);
    int find_free_frame() const;
    bool assign_frame(int frame_idx, int pid, int page_number);
    int get_occupied_frames_count() const;
    bool has_process(int pid) const;

    // --- Política de reemplazo (Integrante 1: mmu.cpp) ---
    bool set_replacement_policy(const std::string& policy);
    const std::string& get_replacement_policy() const;

    // --- Acceso a memoria por tick y reemplazo (Integrante 2: mmu_replacement.cpp) ---
    void access_memory(int pid, int ref_index, int current_tick);

    // --- Consultas de solo lectura para la CLI (Integrante 3) ---
    const std::array<Frame, NUM_FRAMES>& get_frames() const;
    const PageTable* get_page_table(int pid) const;
    const std::vector<MemoryEvent>& get_event_log() const;
    int get_total_hits() const;
    int get_total_faults() const;
    int get_total_replacements() const;
};

// Instancia global de la MMU (protegida por system_mutex en main.cpp)
extern MemoryManager mmu;