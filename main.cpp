#include "simulador.h"
#include "mmu.h"
#include <iostream>
#include <sstream>
#include <vector>
#include <pthread.h>
#include <unistd.h>
#include <algorithm>
#include <cctype>
#include <fstream>
#include <iomanip>
#include <atomic>

// Definicion de variables globales declaradas en simulador.h
std::queue<PCB> ready_queue;
std::vector<PCB> process_list;
int clock_ticks = 0;
// EL MUTEX, Se inicializa al arrancar el programa.
pthread_mutex_t system_mutex = PTHREAD_MUTEX_INITIALIZER;
int next_pid = 1;
std::atomic<bool> is_running(true); 
std::string current_algo = "RR"; 
int current_quantum = 2;         
int speed_ms = 1000;             
bool is_cpu_running = false;     
std::vector<GanttEvent> gantt_log;

void gantt_record(int pid, const std::string& name, int tick) {
    if (!gantt_log.empty() && gantt_log.back().pid == pid && gantt_log.back().end == tick) {
        gantt_log.back().end = tick + 1;
    } else {
        gantt_log.push_back({pid, name, tick, tick + 1});
    }
}

// Funcion auxiliar para verificar si un string es un numero
bool is_number(const std::string& s) {
    return !s.empty() && s.size() <= 9 && std::find_if(s.begin(), s.end(), [](unsigned char c) { return !std::isdigit(c); }) == s.end();
}

// Funcion auxiliar para convertir el estado a String
std::string state_to_string(ProcessState state) {
    switch(state) {
        case NUEVO: return "NEW";
        case LISTO: return "READY";
        case EJECUCION: return "RUNNING";
        case PAUSADO_BLOQUEADO: return "BLOCKED";
        case FINALIZADO: return "TERMINATED";
        default: return "UNKNOWN";
    }
}

// Hilo 1: Interfaz de Consola (CLI) 
void* cli_thread_func(void* arg) {
    std::cout << "[CLI] Hilo de consola iniciado. Esperando comandos...\n";
    std::string input_line;

    while (is_running) {
        std::cout << "> ";
        if (!std::getline(std::cin, input_line)) break;
        if (input_line.empty()) continue;

        std::istringstream iss(input_line);
        std::vector<std::string> tokens;
        std::string token;
        while (iss >> token) {
            tokens.push_back(token);
        }

        if (tokens.empty()) continue;

        std::string command = tokens[0];

        if (command == "exit") {
            is_running = false;
            break;
        }
        else if (command == "create") {
            if (tokens.size() < 4 || tokens.size() > 5) {
                std::cout << "[ERROR DE SINTAXIS]: Parametros insuficientes o en exceso.\n"
                          << "Uso correcto: create <nombre> <burst_time> <tam_kb> [prioridad]\n";
                continue;
            }

            std::string name = tokens[1];
            std::string burst_str = tokens[2];
            
            if (!is_number(burst_str)) {
                std::cout << "[ERROR DE TIPO]: El burst_time debe ser un numero entero positivo.\n";
                continue;
            }
            int burst = std::stoi(burst_str);
            if (burst <= 0) {
                 std::cout << "[ERROR DE RANGO]: El burst_time debe ser mayor a 0.\n";
                 continue;
            }

            std::string size_str = tokens[3];
            if (!is_number(size_str)) {
                std::cout << "[ERROR DE TIPO]: El tam_kb debe ser un numero entero positivo.\n";
                continue;
            }
            int size_kb = std::stoi(size_str);
            if (size_kb <= 0) {
                std::cout << "[ERROR DE RANGO]: El tam_kb debe ser mayor a 0.\n";
                continue;
            }

            int priority = 3;
            if (tokens.size() == 5) {
                std::string prio_str = tokens[4];
                if (!is_number(prio_str)) {
                    std::cout << "[ERROR DE TIPO]: La prioridad debe ser un numero entero.\n";
                    continue;
                }
                priority = std::stoi(prio_str);
                if (priority < 1 || priority > 5) {
                    std::cout << "[ERROR DE RANGO]: La prioridad debe ser un valor entre 1 y 5.\n";
                    continue;
                }
            }

            // --- SECCION CRITICA ---
            pthread_mutex_lock(&system_mutex);//hace lock para que se puede escribir o leer
            
            PCB new_process;
            new_process.pid = next_pid++;
            new_process.name = name;     
            new_process.state = NUEVO;  
            new_process.priority = priority;
            new_process.arrival_time = clock_ticks; 
            new_process.initial_burst = burst;
            new_process.remaining_burst = burst;
            new_process.waiting_time = 0;
            new_process.turnaround_time = 0;
            new_process.response_time = 0;
            new_process.is_first_response = false;

            process_list.push_back(new_process);
            
            new_process.state = LISTO; 
            ready_queue.push(new_process);

            mmu.register_process(new_process.pid, new_process.name, burst, size_kb);

            std::cout << "Proceso '" << name << "' creado exitosamente con PID " << new_process.pid
                      << " (Burst: " << burst << ", Tam: " << size_kb << " KB, Prioridad: " << priority << ").\n";

            pthread_mutex_unlock(&system_mutex);//hace unlock para seguir corriendo

        }
        else if (command == "ps") {
            if (tokens.size() > 1) {
                std::cout << "[ERROR DE SINTAXIS]: El comando 'ps' no recibe argumentos.\n";
                continue;
            }

            pthread_mutex_lock(&system_mutex);//hacer lock para imprimir datos
            std::cout << std::left 
                      << std::setw(5)  << "PID" << " | "
                      << std::setw(12) << "NOMBRE" << " | "
                      << std::setw(10) << "ESTADO" << " | "
                      << std::setw(15) << "BURST RESTANTE" << " | "
                      << "PRIORIDAD\n";
            std::cout << std::string(60, '-') << "\n";
            
            for (const auto& p : process_list) {
                std::cout << std::left 
                          << std::setw(5)  << p.pid << " | "
                          << std::setw(12) << p.name << " | "
                          << std::setw(10) << state_to_string(p.state) << " | "
                          << std::setw(14) << (std::to_string(p.remaining_burst) + "s") << " | "
                          << p.priority << "\n";
            }
            pthread_mutex_unlock(&system_mutex);
        }
        else if (command == "pcb") {
            if (tokens.size() != 2) {
                std::cout << "[ERROR DE SINTAXIS]: Uso correcto: pcb <PID>\n";
                continue;
            }
            
            if (!is_number(tokens[1])) {
                std::cout << "[ERROR DE TIPO]: El PID debe ser un numero entero positivo.\n";
                continue;
            }
            
            int pid_target = std::stoi(tokens[1]);
            bool found = false;
            
            pthread_mutex_lock(&system_mutex);
            for (const auto& p : process_list) {
                if (p.pid == pid_target) {
                    found = true;
                    std::cout << "=================================\n";
                    std::cout << "CONTROL BLOCK DE PROCESO (PCB)\n";
                    std::cout << "PID: " << p.pid << "\n";
                    std::cout << "=================================\n";
                    std::cout << "Nombre del Proceso : " << p.name << "\n";
                    std::cout << "Estado Actual      : " << state_to_string(p.state) << "\n";
                    std::cout << "Prioridad          : " << p.priority << "\n";
                    std::cout << "Tiempo de Llegada  : " << p.arrival_time << " ticks\n";
                    std::cout << "Rafaga Inicial     : " << p.initial_burst << " ticks\n";
                    std::cout << "Rafaga Restante    : " << p.remaining_burst << " ticks\n";
                    std::cout << "Tiempo de Espera   : " << p.waiting_time << " ticks\n";
                    
                    if (p.state == FINALIZADO) {
                        std::cout << "Tiempo de Retorno  : " << p.turnaround_time << " ticks\n";
                    } else {
                        std::cout << "Tiempo de Retorno  : N/A (En ejecucion o listo)\n";
                    }
                    std::cout << "Tiempo de Respuesta: " << p.response_time << " ticks\n";
                    break;
                }
            }
            pthread_mutex_unlock(&system_mutex);
            
            if (!found) {
                std::cout << "[ERROR]: El PID " << pid_target << " no existe en el sistema.\n";
            }
        }
        else if (command == "load") {
            if (tokens.size() != 2) {
                std::cout << "[ERROR DE SINTAXIS]: Uso correcto: load <archivo> (columnas: NOMBRE, BURST, PRIO, ARRIVAL, TAM_KB)\n";
                continue;
            }

            std::string filename = tokens[1];
            std::ifstream file(filename);

            if (!file.is_open()) {
                std::cout << "[ERROR]: No se pudo abrir o encontrar el archivo '" << filename << "'.\n";
                continue;
            }

            std::string line;
            int loaded_count = 0;

            while (std::getline(file, line)) {
                if (!line.empty() && line.back() == '\r') line.pop_back();
                
                if (line.empty() || line[0] == '#') continue; 
                std::stringstream lineStream(line);
                std::string cell;
                std::vector<std::string> row;
                
                while (std::getline(lineStream, cell, ',')) {
                    cell.erase(0, cell.find_first_not_of(" \t"));
                    cell.erase(cell.find_last_not_of(" \t") + 1);
                    row.push_back(cell);
                }
                if (row.size() != 5) {
                    std::cout << "[ADVERTENCIA]: Formato incorrecto omitido en la linea: " << line << "\n";
                    continue;
                }

                std::string name = row[0];
                bool numeric = !name.empty();
                for (int c = 1; c < 5; c++) {
                    if (!is_number(row[c])) numeric = false;
                }
                if (!numeric) {
                    std::cout << "[ADVERTENCIA]: Valores invalidos omitidos en la linea: " << line << "\n";
                    continue;
                }

                int burst = std::stoi(row[1]);
                int priority = std::stoi(row[2]);
                int arrival = std::stoi(row[3]);
                int size_kb = std::stoi(row[4]);
                if (burst <= 0 || priority < 1 || priority > 5 || size_kb <= 0) {
                    std::cout << "[ADVERTENCIA]: Valores fuera de rango omitidos en la linea: " << line << "\n";
                    continue;
                }

                // --- SECCION CRITICA ---
                pthread_mutex_lock(&system_mutex);
                
                PCB new_process;
                new_process.pid = next_pid++;
                new_process.name = name;
                new_process.state = NUEVO;
                new_process.priority = priority;
                new_process.arrival_time = arrival;
                mmu.register_process(new_process.pid, new_process.name, burst, size_kb);
                new_process.initial_burst = burst;
                new_process.remaining_burst = burst;
                new_process.waiting_time = 0;
                new_process.turnaround_time = 0;
                new_process.response_time = 0;
                new_process.is_first_response = false;

                process_list.push_back(new_process);
                if (arrival <= clock_ticks) {
                    new_process.state = LISTO;
                    ready_queue.push(new_process);
                }
                
                pthread_mutex_unlock(&system_mutex);
                
                loaded_count++;
            }
            file.close();
            std::cout << "Carga masiva finalizada. Se insertaron " << loaded_count << " procesos en el sistema.\n";
        }
        else if (command == "set_sched") {
            if (tokens.size() < 2 || tokens.size() > 3) {
                std::cout << "[ERROR DE SINTAXIS]: Uso correcto: set_sched <algoritmo> [quantum]\n";
                continue;
            }

            std::string algo = tokens[1];
            if (algo != "RR" && algo != "SRTF") {
                std::cout << "[ERROR DE PARAMETRO]: Algoritmo no reconocido. Algoritmos validos: RR, SRTF.\n";
                continue;
            }

            int quantum = 2; 
            if (algo == "RR" && tokens.size() == 3) {
                if (!is_number(tokens[2])) {
                    std::cout << "[ERROR DE TIPO]: El quantum debe ser un numero entero positivo.\n";
                    continue;
                }
                quantum = std::stoi(tokens[2]);
                if (quantum <= 0) {
                    std::cout << "[ERROR DE RANGO]: El quantum debe ser mayor a 0.\n";
                    continue;
                }
            } else if (algo == "SRTF" && tokens.size() == 3) {
                std::cout << "[ADVERTENCIA]: SRTF no utiliza quantum. Se ignorara el valor ingresado.\n";
            }

            pthread_mutex_lock(&system_mutex);
            current_algo = algo;
            current_quantum = quantum;
            pthread_mutex_unlock(&system_mutex);

            std::cout << "Algoritmo de planificacion actualizado a: " << current_algo;
            if (current_algo == "RR") std::cout << " (Quantum: " << current_quantum << ")";
            std::cout << "\n";
        }
        else if (command == "set_speed") {
            if (tokens.size() != 2) {
                std::cout << "[ERROR DE SINTAXIS]: Uso correcto: set_speed <ms_por_tick>\n";
                continue;
            }
            if (!is_number(tokens[1])) {
                std::cout << "[ERROR DE TIPO]: La velocidad debe ser un valor numerico valido.\n";
                continue;
            }
            
            int speed = std::stoi(tokens[1]);
            if (speed < 50 || speed > 5000) {
                std::cout << "[ERROR DE RANGO]: La velocidad debe estar entre 50 y 5000 ms.\n";
                continue;
            }

            pthread_mutex_lock(&system_mutex);
            speed_ms = speed;
            pthread_mutex_unlock(&system_mutex);

            std::cout << "Velocidad del reloj del sistema configurada a " << speed_ms << " ms por tick.\n";
        }
        else if (command == "start" || command == "pause") {
            if (tokens.size() > 1) {
                std::cout << "[ERROR DE SINTAXIS]: El comando '" << command << "' no recibe argumentos.\n";
                continue;
            }

            bool target = (command == "start");
            pthread_mutex_lock(&system_mutex);
            bool already = (is_cpu_running == target);
            is_cpu_running = target;
            pthread_mutex_unlock(&system_mutex);

            if (already) {
                std::cout << (target ? "La simulacion ya esta en ejecucion.\n" : "La simulacion ya esta pausada.\n");
            } else {
                std::cout << (target ? "Simulacion iniciada.\n" : "Simulacion pausada.\n");
            }
        }
        else if (command == "gantt") {
            if (tokens.size() > 1) {
                std::cout << "[ERROR DE SINTAXIS]: El comando 'gantt' no recibe argumentos.\n";
                continue;
            }

            pthread_mutex_lock(&system_mutex);
            if (gantt_log.empty()) {
                std::cout << "El historial de ejecucion esta vacio.\n";
            } else {
                for (size_t i = 0; i < gantt_log.size(); i++) {
                    const GanttEvent& e = gantt_log[i];
                    if (i > 0) std::cout << " -> ";
                    std::cout << "[" << e.start << "-" << e.end << "s: "
                              << (e.pid == 0 ? "IDLE" : e.name) << "]";
                }
                std::cout << "\n";
            }
            pthread_mutex_unlock(&system_mutex);
        }
        else if (command == "stats") {
            if (tokens.size() > 1) {
                std::cout << "[ERROR DE SINTAXIS]: El comando 'stats' no recibe argumentos.\n";
                continue;
            }

            pthread_mutex_lock(&system_mutex);
            int total = process_list.size();
            int finished = 0;
            double sum_wt = 0, sum_tat = 0;
            for (const auto& p : process_list) {
                if (p.state == FINALIZADO) {
                    finished++;
                    sum_wt += p.waiting_time;
                    sum_tat += p.turnaround_time;
                }
            }
            int busy = 0, elapsed = 0;
            for (const auto& e : gantt_log) {
                elapsed += e.end - e.start;
                if (e.pid != 0) busy += e.end - e.start;
            }
            pthread_mutex_unlock(&system_mutex);

            double avg_wt = finished ? sum_wt / finished : 0.0;
            double avg_tat = finished ? sum_tat / finished : 0.0;
            double usage = elapsed ? 100.0 * busy / elapsed : 0.0;

            std::cout << std::fixed << std::setprecision(2);
            std::cout << "Procesos finalizados : " << finished << " / " << total << "\n";
            std::cout << "Tiempo Promedio de Espera  : " << avg_wt << " ticks\n";
            std::cout << "Tiempo Promedio de Retorno : " << avg_tat << " ticks\n";
            std::cout << "Uso de CPU : " << usage << "%\n";
        }
        else if (command == "set_repl") {
            if (tokens.size() != 2) {
                std::cout << "[ERROR DE SINTAXIS]: Uso correcto: set_repl <algoritmo>\n";
                continue;
            }

            pthread_mutex_lock(&system_mutex);
            bool ok = mmu.set_replacement_policy(tokens[1]);
            std::string policy = mmu.get_replacement_policy();
            pthread_mutex_unlock(&system_mutex);

            if (!ok) {
                std::cout << "[ERROR DE PARAMETRO]: Algoritmo no reconocido. Algoritmos validos: FIFO, LRU.\n";
                continue;
            }
            std::cout << "Politica de reemplazo actualizada a: " << policy << "\n";
        }
        else if (command == "mem") {
            if (tokens.size() > 1) {
                std::cout << "[ERROR DE SINTAXIS]: El comando 'mem' no recibe argumentos.\n";
                continue;
            }

            pthread_mutex_lock(&system_mutex);
            const auto& frames = mmu.get_frames();
            std::string border(50, '=');
            std::cout << border << "\n";
            std::cout << "       MAPA DE MEMORIA PRINCIPAL (" << RAM_SIZE_KB << " KB / " << NUM_FRAMES
                      << " Marcos de " << PAGE_SIZE_KB << " KB)\n";
            std::cout << "       Politica de Reemplazo: " << mmu.get_replacement_policy()
                      << " | Conjunto Residente: " << MAX_RESIDENT_FRAMES << " marcos\n";
            std::cout << border << "\n";
            int half = NUM_FRAMES / 2;
            for (int i = 0; i < half; i++) {
                for (int idx : {i, i + half}) {
                    const Frame& f = frames[idx];
                    std::ostringstream cell;
                    cell << "Marco " << std::setw(2) << std::setfill('0') << f.frame_id << " : ";
                    if (f.is_free) cell << "[FREE]";
                    else cell << "[PID " << f.pid << " - Pag " << f.page_number << "]";
                    std::cout << std::left << std::setw(30) << cell.str();
                }
                std::cout << "\n";
            }
            int occupied = mmu.get_occupied_frames_count();
            std::cout << border << "\n";
            std::cout << std::fixed << std::setprecision(2);
            std::cout << "Marcos Ocupados: " << occupied << " / " << NUM_FRAMES
                      << " (" << (100.0 * occupied / NUM_FRAMES) << "%)\n";
            pthread_mutex_unlock(&system_mutex);
        }
        else if (command == "pagetable") {
            if (tokens.size() != 2) {
                std::cout << "[ERROR DE SINTAXIS]: Uso correcto: pagetable <PID>\n";
                continue;
            }
            if (!is_number(tokens[1])) {
                std::cout << "[ERROR DE TIPO]: El PID debe ser un numero entero positivo.\n";
                continue;
            }

            int pid_target = std::stoi(tokens[1]);

            pthread_mutex_lock(&system_mutex);
            const PageTable* pt = mmu.get_page_table(pid_target);
            if (!pt) {
                pthread_mutex_unlock(&system_mutex);
                std::cout << "[ERROR]: El PID " << pid_target << " no existe en el sistema.\n";
                continue;
            }

            auto center = [](const std::string& s, size_t w) {
                size_t pad = w > s.size() ? w - s.size() : 0;
                return std::string(pad / 2, ' ') + s + std::string(pad - pad / 2, ' ');
            };
            std::string border(50, '=');
            std::cout << border << "\n";
            std::cout << "     TABLA DE PAGINAS - Proceso: " << pt->process_name << " (PID: " << pt->pid << ")\n";
            std::cout << "     Tamano: " << pt->size_kb << " KB | Total Paginas: " << pt->total_pages
                      << " | Marcos: " << pt->resident_frames << "/" << MAX_RESIDENT_FRAMES << "\n";
            std::cout << "     Secuencia Generada (" << pt->ref_string.size() << " ticks): [";
            for (size_t i = 0; i < pt->ref_string.size(); i++) {
                if (i > 0) std::cout << ", ";
                std::cout << pt->ref_string[i];
            }
            std::cout << "]\n";
            std::cout << border << "\n";
            std::cout << "Pag. Logica | Marco Fisico | Bit Presencia (P) | Info (Carga/Uso)\n";
            std::cout << std::string(64, '-') << "\n";
            for (const auto& e : pt->entries) {
                std::string info = e.present
                    ? "Tick carga: " + std::to_string(e.load_tick) + " | Ultimo uso: " + std::to_string(e.last_used_tick)
                    : "No cargada";
                std::cout << center(std::to_string(e.page_number), 11) << " | "
                          << center(e.present ? std::to_string(e.frame_number) : "-", 12) << " | "
                          << center(e.present ? "1" : "0", 17) << " | "
                          << info << "\n";
            }
            std::cout << border << "\n";
            pthread_mutex_unlock(&system_mutex);
        }
        else if (command == "pagefaults") {
            if (tokens.size() > 1) {
                std::cout << "[ERROR DE SINTAXIS]: El comando 'pagefaults' no recibe argumentos.\n";
                continue;
            }

            pthread_mutex_lock(&system_mutex);
            const auto& log = mmu.get_event_log();
            int hits = mmu.get_total_hits();
            int faults = mmu.get_total_faults();
            int replacements = mmu.get_total_replacements();

            std::cout << "HISTORIAL DE FALLOS DE PAGINA Y REEMPLAZOS:\n";
            if (log.empty()) {
                std::cout << "No hay accesos a memoria registrados.\n";
            }
            for (const auto& ev : log) {
                std::cout << "[Tick " << ev.tick << "] PID " << ev.pid << " (" << ev.process_name
                          << ") -> Ref Pag " << ev.page_requested << " : ";
                if (ev.is_hit) {
                    std::cout << "PAGE HIT   -> En Marco " << ev.frame_assigned;
                } else if (ev.had_replacement) {
                    std::cout << "PAGE FAULT (Cuota llena) -> REEMPLAZO " << ev.policy_used << ": Sale Pag "
                              << ev.victim_page << " (Marco " << ev.frame_assigned << "), Entra Pag "
                              << ev.page_requested;
                } else if (ev.frame_assigned >= 0) {
                    std::cout << "PAGE FAULT -> Asignado Marco " << ev.frame_assigned;
                } else {
                    std::cout << "PAGE FAULT (Sin marco disponible)";
                }
                std::cout << "\n";
            }

            int total = hits + faults;
            std::cout << std::fixed << std::setprecision(1);
            std::cout << "\nRESUMEN DE MEMORIA:\n";
            std::cout << "- Total Referencias : " << total << "\n";
            std::cout << "- Page Hits         : " << hits << " (" << (total ? 100.0 * hits / total : 0.0) << "%)\n";
            std::cout << "- Page Faults       : " << faults << " (" << (total ? 100.0 * faults / total : 0.0) << "%)\n";
            std::cout << "- Total Reemplazos  : " << replacements << "\n";
            pthread_mutex_unlock(&system_mutex);
        }
        else if (command == "help") {
            if (tokens.size() > 1) {
                std::cout << "[ERROR DE SINTAXIS]: El comando 'help' no recibe argumentos.\n";
                continue;
            }
            std::cout << "=== MANUAL DE USUARIO CLI ===\n"
                      << "create <nombre> <burst> <tam_kb> [prio] : Crea un nuevo proceso.\n"
                      << "load <archivo>                          : Carga procesos (NOMBRE, BURST, PRIO, ARRIVAL, TAM_KB).\n"
                      << "ps                                      : Muestra el estado de todos los procesos.\n"
                      << "pcb <PID>                               : Muestra el detalle del PCB de un proceso.\n"
                      << "set_sched <algoritmo> [quantum]         : Cambia algoritmo activo (RR o SRTF).\n"
                      << "set_speed <ms_por_tick>                 : Ajusta retardo real del reloj simulado.\n"
                      << "set_repl <algoritmo>                    : Cambia politica de reemplazo (FIFO o LRU).\n"
                      << "start                                   : Inicia o reanuda la simulacion de CPU.\n"
                      << "pause                                   : Pausa la simulacion de CPU.\n"
                      << "mem                                     : Muestra el mapa de los marcos de RAM.\n"
                      << "pagetable <PID>                         : Muestra la tabla de paginas de un proceso.\n"
                      << "pagefaults                              : Muestra la traza de hits, fallos y reemplazos.\n"
                      << "gantt                                   : Muestra diagrama de Gantt.\n"
                      << "stats                                   : Muestra estadisticas del sistema.\n"
                      << "exit                                    : Finaliza la ejecucion de forma limpia.\n";
        }
        else {
             std::cout << "[ERROR]: Comando no reconocido.\n";
        }
    }
    
    return nullptr;
}

// Hilo 2: Motor de Planificacion y Algoritmos de CPU
static int running_pid = -1;   // PID 
static int quantum_used = 0;   // Ticks 

// proceso por PID en la lista global
static PCB* find_process(int pid) {
    for (auto& p : process_list) {
        if (p.pid == pid) return &p;
    }
    return nullptr;
}

static bool in_ready_queue(int pid) {
    bool found = false;
    size_t n = ready_queue.size();
    for (size_t i = 0; i < n; i++) {
        PCB p = ready_queue.front();
        ready_queue.pop();
        if (p.pid == pid) found = true;
        ready_queue.push(p);   
    }
    return found;
}

// Quita de la cola de listos la entrada de un PID 
static void remove_from_ready_queue(int pid) {
    size_t n = ready_queue.size();
    for (size_t i = 0; i < n; i++) {
        PCB p = ready_queue.front();
        ready_queue.pop();
        if (p.pid != pid) ready_queue.push(p);
    }
}

// Elimina de la cola entradas de procesos que ya no estan LISTOS
static void purge_ready_queue() {
    size_t n = ready_queue.size();
    for (size_t i = 0; i < n; i++) {
        PCB p = ready_queue.front();
        ready_queue.pop();
        PCB* real = find_process(p.pid);
        if (real && real->state == LISTO && p.pid != running_pid) ready_queue.push(p);
    }
}

// Gestion de llegadas: los procesos NUEVOS cuyo arrival_time ya se cumplio
static void admit_arrivals() {
    for (auto& p : process_list) {
        if (p.state == NUEVO && p.arrival_time <= clock_ticks) {
            p.state = LISTO;
            if (!in_ready_queue(p.pid)) ready_queue.push(p);
        }
    }
}

// Devuelve el proceso que debe usar la CPU en este tick segun el algoritmo
static PCB* pick_next_process() {
    PCB* current = (running_pid != -1) ? find_process(running_pid) : nullptr;
    if (current && current->state != EJECUCION) {
        current = nullptr;
        running_pid = -1;
        quantum_used = 0;
    }

    if (current_algo == "SRTF") {
        PCB* best = nullptr;
        size_t n = ready_queue.size();
        for (size_t i = 0; i < n; i++) {
            PCB entry = ready_queue.front();
            ready_queue.pop();
            ready_queue.push(entry);
            PCB* cand = find_process(entry.pid);
            if (cand && cand->state == LISTO &&
                (!best || cand->remaining_burst < best->remaining_burst)) {
                best = cand;
            }
        }

        if (current && (!best || current->remaining_burst <= best->remaining_burst)) {
            return current;
        }
        if (current) {
            current->state = LISTO;          
            ready_queue.push(*current);
        }
        if (best) {
            remove_from_ready_queue(best->pid);
            best->state = EJECUCION;
            running_pid = best->pid;
            quantum_used = 0;
        } else {
            running_pid = -1;
        }
        return best;
    }

    // --- Round Robin ---
    if (current && quantum_used < current_quantum) {
        return current;                    
    }
    if (current) {
        current->state = LISTO;
        ready_queue.push(*current);
        running_pid = -1;
        quantum_used = 0;
    }
    while (!ready_queue.empty()) {
        PCB entry = ready_queue.front();
        ready_queue.pop();
        PCB* next = find_process(entry.pid);
        if (next && next->state == LISTO) {
            next->state = EJECUCION;
            running_pid = next->pid;
            quantum_used = 0;
            return next;
        }
    }
    return nullptr;
}

// Ejecuta un tick completo del planificador
static void scheduler_tick() {
    admit_arrivals();
    purge_ready_queue();

    PCB* proc = pick_next_process();
    int t = clock_ticks;

    if (proc) {
        if (!proc->is_first_response) {
            proc->response_time = t - proc->arrival_time;
            proc->is_first_response = true;
        }
        // Acceso sincrono a memoria (MMU) antes de consumir el ciclo de CPU
        int ref_index = proc->initial_burst - proc->remaining_burst;
        mmu.access_memory(proc->pid, ref_index, clock_ticks + 1);

        proc->remaining_burst--;
        quantum_used++;
        gantt_record(proc->pid, proc->name, t);
    } else {
        bool pending = false;
        for (const auto& p : process_list) {
            if (p.state == NUEVO || p.state == LISTO) { pending = true; break; }
        }
        if (pending) gantt_record(0, "IDLE", t);
    }

    for (auto& p : process_list) {
        if (p.state == LISTO) p.waiting_time++;
    }

    clock_ticks++;

    if (proc) {
        if (proc->remaining_burst <= 0) {
            proc->remaining_burst = 0;
            proc->state = FINALIZADO;
            proc->turnaround_time = clock_ticks - proc->arrival_time;
            // Liberar los marcos fisicos ocupados por el proceso al finalizar
            mmu.free_process(proc->pid);
            running_pid = -1;
            quantum_used = 0;
        } else if (current_algo == "RR" && quantum_used >= current_quantum) {
            admit_arrivals();
            proc->state = LISTO;
            ready_queue.push(*proc);
            running_pid = -1;
            quantum_used = 0;
        }
    }
}

// Hilo 2: Motor de Scheduling (CPU) 
void* cpu_thread_func(void* arg) {
    std::cout << "[CPU] Hilo del motor de scheduling iniciado.\n";
    while (is_running) {
        pthread_mutex_lock(&system_mutex);
        bool running = is_cpu_running;
        int delay = speed_ms;
        pthread_mutex_unlock(&system_mutex);

        if (!running) {
            usleep(100000);  
            continue;
        }

        // SECCION CRITICA DE LA CPU: 
        // Durante la ejecucion de un "tick", el hilo CLI no podra mostrar resultados
        pthread_mutex_lock(&system_mutex);
        if (is_cpu_running) scheduler_tick();
        pthread_mutex_unlock(&system_mutex);
        usleep(delay * 1000);
    }
    return nullptr;
}

int main() {
    pthread_t cli_thread;
    pthread_t cpu_thread;

    std::cout << "=== Simulador de Kernel y Gestor de Procesos ===\n";

    if (pthread_create(&cpu_thread, nullptr, cpu_thread_func, nullptr) != 0) {
        std::cerr << "Error al crear el hilo CPU.\n";
        return 1;
    }

    if (pthread_create(&cli_thread, nullptr, cli_thread_func, nullptr) != 0) {
        std::cerr << "Error al crear el hilo CLI.\n";
        return 1;
    }

    pthread_join(cli_thread, nullptr);
    pthread_join(cpu_thread, nullptr);

    pthread_mutex_destroy(&system_mutex);

    std::cout << "Simulacion cerrada correctamente.\n";
    return 0;
}
